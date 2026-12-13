// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// Cached draw of the octree display (#176): each display mode draws from GPU buffers, with the picture of the old path
// (glBegin for WIRE, a display list for the other modes). The reference of each picture is a new octree drawn on the
// old path (the GPU copies of the clouds off): a new octree compiles its display list for the state of that draw.

// qCC_db
#include <ccCameraSensor.h>
#include <ccColorBasedEntityPicking.h>
#include <ccGLBufferSlot.h>
#include <ccGLCacheList.h>
#include <ccGLDrawContext.h>
#include <ccGLDrawStats.h>
#include <ccGLInstancing.h>
#include <ccGLMemoryResidency.h>
#include <ccOctree.h>
#include <ccOctreeProxy.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "ReleaseCommandLookAlike.h"
#include "TestControl.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <iterator>
#include <limits>
#include <memory>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;

	//! Number of points of the cloud of the tests
	constexpr unsigned PointCount = 20000;

	//! What the cloud of the octree shows (the octree display takes its colors and normals from it)
	enum class Look
	{
		Plain,
		Colors,
		SF,
		Normals,
		ColorsNormals,
		SFNormals,
		Picking
	};

	const char* LookName(Look look)
	{
		switch (look)
		{
		case Look::Plain:
			return "plain";
		case Look::Colors:
			return "colors";
		case Look::SF:
			return "sf";
		case Look::Normals:
			return "normals";
		case Look::ColorsNormals:
			return "colors+normals";
		case Look::SFNormals:
			return "sf+normals";
		case Look::Picking:
			return "picking";
		}
		return "?";
	}

	const char* ModeName(ccOctree::DisplayMode mode)
	{
		switch (mode)
		{
		case ccOctree::WIRE:
			return "WIRE";
		case ccOctree::MEAN_POINTS:
			return "MEAN_POINTS";
		case ccOctree::MEAN_CUBES:
			return "MEAN_CUBES";
		}
		return "?";
	}

	//! Sets the display state of the cloud and the flags of the context for a look
	void ApplyLook(ccPointCloud& cloud, CC_DRAW_CONTEXT& ctx, Look look)
	{
		const bool colors  = (look == Look::Colors || look == Look::ColorsNormals);
		const bool sf      = (look == Look::SF || look == Look::SFNormals);
		const bool normals = (look == Look::Normals || look == Look::ColorsNormals || look == Look::SFNormals);
		cloud.showColors(colors);
		cloud.showSF(sf);
		cloud.showNormals(normals);
		ctx.drawingFlags = CC_DRAW_3D;
		if (normals)
		{
			ctx.drawingFlags |= CC_LIGHT_ENABLED;
		}
		if (look == Look::Picking)
		{
			ctx.drawingFlags |= CC_ENTITY_PICKING;
		}
	}

	//! A new octree of the cloud, built, at a level and in a mode
	ccOctree::Shared MakeOctree(ccPointCloud& cloud, int level, ccOctree::DisplayMode mode)
	{
		ccOctree::Shared octree(new ccOctree(&cloud));
		if (octree->build() <= 0)
		{
			return ccOctree::Shared(nullptr);
		}
		octree->setDisplayedLevel(level);
		octree->setDisplayMode(mode);
		return octree;
	}

	//! An octree that tells the line width runs of its frustum intersector (the cells in order, from the intersector itself)
	class ProbeOctree : public ccOctree
	{
	  public:
		using ccOctree::ccOctree;

		//! Number of runs of cells of equal line width at a level: the old path draws a cell outside the frustum
		//! with the current width, and the others with width 2
		std::uint64_t widthRuns(int level)
		{
			struct Count
			{
				const ccOctreeFrustumIntersector* intersector;
				std::uint64_t                     runs  = 0;
				bool                              thick = false;
			} count{m_frustumIntersector};
			void* parameters[]{&count};
			executeFunctionForAllCellsAtLevel(
			    static_cast<unsigned char>(level),
			    [](const CCCoreLib::DgmOctree::octreeCell& cell, void** p, CCCoreLib::NormalizedProgress*)
			    {
				    Count&     c     = *static_cast<Count*>(p[0]);
				    const bool thick = c.intersector->positionFromFrustum(cell.truncatedCode, cell.level) != ccOctreeFrustumIntersector::CELL_OUTSIDE_FRUSTUM;
				    if (c.runs == 0 || thick != c.thick)
				    {
					    ++c.runs;
					    c.thick = thick;
				    }
				    return true;
			    },
			    parameters);
			return count.runs;
		}
	};

	//! One draw of an octree
	struct Shot
	{
		QImage             image;
		ccOctree::DrawPath path = ccOctree::DrawPath::None;
		ccGLDrawStats      stats;
	};

	//! Draws the octree alone, with the GPU copies on (the cached path may draw) or off (the old path draws)
	/** The picking table of the context starts empty at each draw: the picking color is the same on each one. **/
	Shot Draw(GLTestHarness& h, const ccOctree::Shared& octree, bool gpuCopies)
	{
		Shot shot;
		ccGLCacheTestAccess::SetCloudCacheEnabled(gpuCopies);
		ccOctreeProxy proxy(octree, QString()); // no name: no PNG file
		proxy.setVisible(true);
		h.context().entityPicking.reset();
		h.context().drawStats = &shot.stats;
		shot.image            = RenderWithViewRule(h, proxy);
		h.context().drawStats = nullptr;
		shot.path             = octree->lastDrawPath();
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		return shot;
	}

	//! The picture of the old path for the current state of the cloud: a new octree, drawn with the GPU copies off
	Shot DrawReference(GLTestHarness& h, ccPointCloud& cloud, int level, ccOctree::DisplayMode mode)
	{
		ccOctree::Shared reference = MakeOctree(cloud, level, mode);
		if (!reference)
		{
			return {};
		}
		return Draw(h, reference, false);
	}

	//! Gives the octree a frustum intersector: a camera above the cloud (a box of 10 x 10 x 1), at 'x', looking down
	/** A part of the cells is in its frustum. **/
	bool IntersectFromAbove(ccOctree& octree, float x)
	{
		ccCameraSensor::IntrinsicParameters parameters;
		parameters.vFOV_rad    = 0.5f;
		parameters.arrayWidth  = 100;
		parameters.arrayHeight = 100;
		parameters.zNear_mm    = 0.1f;
		parameters.zFar_mm     = 20.0f;
		ccCameraSensor sensor(parameters);
		ccGLMatrix     pose;
		pose.setTranslation(CCVector3(x, 5, 6));
		sensor.setRigidTransformation(pose);
		std::vector<unsigned> inFrustum;
		return octree.intersectWithFrustum(&sensor, inFrustum);
	}

	//! Pixels of an image, by color: the ones of 'color', and the ones of neither 'color' nor the clear color
	struct PixelCount
	{
		int ofColor = 0;
		int other   = 0;
	};
	PixelCount CountPixels(const QImage& image, const ccColor::Rgb& color)
	{
		// the clear color, from an image that no draw touched
		const QRgb clear = GLTestHarness::BlankImage().pixel(0, 0);
		PixelCount count;
		for (int y = 0; y < image.height(); ++y)
		{
			for (int x = 0; x < image.width(); ++x)
			{
				const QRgb p = image.pixel(x, y);
				if (qRed(p) == color.r && qGreen(p) == color.g && qBlue(p) == color.b)
				{
					++count.ofColor;
				}
				else if (qRed(p) != qRed(clear) || qGreen(p) != qGreen(clear) || qBlue(p) != qBlue(clear))
				{
					++count.other;
				}
			}
		}
		return count;
	}

	//! The cloud of the tests: colors, normals and one SF (displayed, and the output SF: the mean of a cell reads it)
	std::unique_ptr<ccPointCloud> MakeTestCloud()
	{
		std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(PointCount);
		if (cloud)
		{
			cloud->setCurrentScalarField(0);
		}
		return cloud;
	}
	//! The names of the GL display lists of the current context, among the first 4096 names (read from GL: glIsList)
	std::vector<GLuint> LiveDisplayLists(QOpenGLFunctions_2_1* gl)
	{
		std::vector<GLuint> names;
		for (GLuint name = 1; name <= 4096; ++name)
		{
			if (gl->glIsList(name))
			{
				names.push_back(name);
			}
		}
		return names;
	}

	//! The display lists of 'now' that 'before' does not hold
	std::vector<GLuint> NewDisplayLists(const std::vector<GLuint>& before, const std::vector<GLuint>& now)
	{
		std::vector<GLuint> made;
		std::set_difference(now.begin(), now.end(), before.begin(), before.end(), std::back_inserter(made));
		return made;
	}
} // namespace

Q_DECLARE_METATYPE(Look)
Q_DECLARE_METATYPE(ccOctree::DisplayMode)

class TestOctreeCachedDraw : public QObject
{
	Q_OBJECT

  private:
	//! Rows: every look at two levels
	static void AddPictureRows()
	{
		QTest::addColumn<int>("level");
		QTest::addColumn<Look>("look");
		for (int level : {2, 4})
		{
			for (Look look : {Look::Plain, Look::Colors, Look::SF, Look::Normals, Look::ColorsNormals, Look::SFNormals})
			{
				QTest::newRow(qPrintable(QString("L%1 %2").arg(level).arg(LookName(look)))) << level << look;
			}
		}
	}

	//! The cached picture of a mode equals the picture of the old path, and the cached path drew it
	static void CachedPictureEqualsOldPath(ccOctree::DisplayMode mode, ccOctree::DrawPath expectedPath = ccOctree::DrawPath::Cached)
	{
		QFETCH(int, level);
		QFETCH(Look, look);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), look);

		const Shot reference = DrawReference(h, *cloud, level, mode);
		QVERIFY2(!reference.image.isNull(), "the old path gives no image (GL or the view rule)");
		QCOMPARE(reference.path, ccOctree::DrawPath::OldPath);
		// the observer is alive: the old path drew something
		QVERIFY(GLTestHarness::DrawnFraction(reference.image) > 0.0);

		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		const Shot cached = Draw(h, octree, true);
		QVERIFY(!cached.image.isNull());
		QCOMPARE(cached.path, expectedPath);
		QCOMPARE(DifferingPixels(cached.image, reference.image), 0);
		QCOMPARE(h.arrayBufferBinding(), 0);

		// a second draw: the same picture from the same buffers
		const unsigned builds = octree->glBufferBuildCount();
		const Shot     again  = Draw(h, octree, true);
		QCOMPARE(again.path, expectedPath);
		QCOMPARE(DifferingPixels(again.image, reference.image), 0);
		QCOMPARE(octree->glBufferBuildCount(), builds);
		if (expectedPath == ccOctree::DrawPath::Cached)
		{
			QVERIFY(builds > 0);
		}
	}

	//! Draw calls of one cached draw of a mode, and of one draw of the old path
	static void DrawCalls(ccOctree::DisplayMode mode, std::uint64_t oldPathCallsPerCell, std::uint64_t oldPathCallsFixed, std::uint64_t instancedCalls)
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);
		constexpr int level = 4;

		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		// the cell count from the octree structure, not from a draw
		const std::uint64_t cells = octree->getCellNumber(level);
		QVERIFY(cells > 100);

		const Shot old = DrawReference(h, *cloud, level, mode);
		QCOMPARE(old.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(old.stats.octreeDrawCalls, oldPathCallsPerCell * cells + oldPathCallsFixed);
		QCOMPARE(old.stats.octreeInstancedCalls, std::uint64_t(0));
		QCOMPARE(old.stats.octreeCellsSent, cells);

		for (int frame = 0; frame < 2; ++frame)
		{
			const Shot cached = Draw(h, octree, true);
			QCOMPARE(cached.path, ccOctree::DrawPath::Cached);
			QCOMPARE(cached.stats.octreeDrawCalls, std::uint64_t(1));
			QCOMPARE(cached.stats.octreeInstancedCalls, instancedCalls);
			QCOMPARE(cached.stats.octreeCellsSent, cells);
			// built in the first frame only
			QCOMPARE(cached.stats.bytesBufferBuilds > 0, frame == 0);
		}
	}

  private Q_SLOTS:
	void init()
	{
		// room for every buffer; a test that needs less sets its own limit
		ccGLProcessMemoryResidency().budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	}

	void cleanup()
	{
		ccGLProcessMemoryResidency().budget().setLimit(ccGLMemoryBudget::FallbackLimit);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		ccGLInstancing::TestHooks::forceUnsupported = false;
	}

	// --- WIRE ---

	void wirePicture_data()
	{
		AddPictureRows();
	}
	void wirePicture()
	{
		CachedPictureEqualsOldPath(ccOctree::WIRE);
	}
	void wireDrawCalls()
	{
		// old path: 3 glBegin/glEnd pairs per cell, in each frame
		DrawCalls(ccOctree::WIRE, 3, 0, 0);
	}

	void wireWithFrustumIntersector()
	{
		// the three colors and the two line widths of the frustum intersector, as the old path draws them:
		// one draw call per run of cells of equal line width, in the order of the cells (owner ruling 2026-12-03, #176)
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Plain);
		constexpr int level = 4;

		const auto intersect = [](ccOctree& octree, float x)
		{
			return IntersectFromAbove(octree, x);
		};
		const auto oldPathPicture = [&](float x)
		{
			ccOctree::Shared reference = MakeOctree(*cloud, level, ccOctree::WIRE);
			if (!reference || !intersect(*reference, x))
			{
				return Shot();
			}
			return Draw(h, reference, false);
		};

		QSharedPointer<ProbeOctree> octree(new ProbeOctree(cloud.get()));
		QVERIFY(octree->build() > 0);
		octree->setDisplayedLevel(level);
		octree->setDisplayMode(ccOctree::WIRE);
		QVERIFY(intersect(*octree, 5));
		const std::uint64_t cells = octree->getCellNumber(level);
		const std::uint64_t runs  = octree->widthRuns(level);
		// the observer is alive: the cells have both line widths
		QVERIFY2(runs > 1 && runs < cells, qPrintable(QString("%1 runs, %2 cells").arg(runs).arg(cells)));

		const Shot reference = oldPathPicture(5);
		QVERIFY(!reference.image.isNull());
		QCOMPARE(reference.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(reference.stats.octreeDrawCalls, 3 * cells);

		for (int frame = 0; frame < 2; ++frame)
		{
			const Shot cached = Draw(h, octree, true);
			QCOMPARE(cached.path, ccOctree::DrawPath::Cached);
			QCOMPARE(DifferingPixels(cached.image, reference.image), 0);
			QCOMPARE(cached.stats.octreeDrawCalls, runs);
			QCOMPARE(cached.stats.octreeCellsSent, cells);
			QCOMPARE(cached.stats.bytesBufferBuilds > 0, frame == 0);
		}

		// the observer is alive: the picture holds the three colors
		int green   = 0;
		int magenta = 0;
		int blue    = 0;
		for (int y = 0; y < reference.image.height(); ++y)
		{
			for (int x = 0; x < reference.image.width(); ++x)
			{
				const QRgb p = reference.image.pixel(x, y);
				green += (qRed(p) == 0 && qGreen(p) == 255 && qBlue(p) == 0) ? 1 : 0;
				magenta += (qRed(p) == 255 && qGreen(p) == 0 && qBlue(p) == 255) ? 1 : 0;
				blue += (qRed(p) == 0 && qGreen(p) == 0 && qBlue(p) == 255) ? 1 : 0;
			}
		}
		QVERIFY2(green > 0 && magenta > 0 && blue > 0, qPrintable(QString("green %1, magenta %2, blue %3").arg(green).arg(magenta).arg(blue)));

		// another frustum: the colors and the runs are built again
		const unsigned builds = octree->glBufferBuildCount();
		QVERIFY(intersect(*octree, 2));
		const Shot moved          = Draw(h, octree, true);
		const Shot movedReference = oldPathPicture(2);
		QVERIFY(!movedReference.image.isNull());
		QVERIFY(DifferingPixels(movedReference.image, reference.image) > 0);
		QCOMPARE(moved.path, ccOctree::DrawPath::Cached);
		QVERIFY(octree->glBufferBuildCount() > builds);
		QCOMPARE(DifferingPixels(moved.image, movedReference.image), 0);
		QCOMPARE(moved.stats.octreeDrawCalls, std::uint64_t(octree->widthRuns(level)));
	}

	// --- GPU memory budget: the buffers of the octree are part of its cloud (owner ruling 2026-12-03, #176) ---

	void bytesCountInTheOwnerOfTheCloud()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Plain);
		constexpr int        level     = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		const std::uint64_t  inUse     = residency.budget().inUse();
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));

		ccOctree::Shared octree = MakeOctree(*cloud, level, ccOctree::WIRE);
		QVERIFY(octree);
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		// the bytes of the wire buffer, from the structure: 24 vertices of 3 floats per cell
		const std::uint64_t wireBytes = std::uint64_t(octree->getCellNumber(level)) * 24 * 3 * sizeof(float);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes);
		QCOMPARE(residency.budget().inUse(), inUse + wireBytes);

		// another mode: the bytes of the wire buffer go, those of the points come (3 floats per cell)
		octree->setDisplayMode(ccOctree::MEAN_POINTS);
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(octree->getCellNumber(level)) * 3 * sizeof(float));

		// the old path takes over, then the octree ends: no byte stays
		octree->setDisplayMode(ccOctree::WIRE);
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QCOMPARE(Draw(h, octree, false).path, ccOctree::DrawPath::OldPath);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes);
		octree.reset();
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(residency.budget().inUse(), inUse);
	}

	void aRefusedBudgetDrawsOnTheOldPath()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Plain);
		constexpr int        level     = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		const Shot       reference = DrawReference(h, *cloud, level, ccOctree::WIRE);
		ccOctree::Shared octree    = MakeOctree(*cloud, level, ccOctree::WIRE);
		QVERIFY(octree);
		const std::uint64_t wireBytes = std::uint64_t(octree->getCellNumber(level)) * 24 * 3 * sizeof(float);

		// one byte short: nothing is built, the old path draws the same picture
		residency.budget().setLimit(residency.budget().inUse() + wireBytes - 1);
		for (int frame = 0; frame < 2; ++frame)
		{
			const Shot refused = Draw(h, octree, true);
			QCOMPARE(refused.path, ccOctree::DrawPath::OldPath);
			QCOMPARE(DifferingPixels(refused.image, reference.image), 0);
			QCOMPARE(refused.stats.bytesBufferBuilds, std::uint64_t(0));
			QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		}
		QCOMPARE(octree->glBufferBuildCount(), 0u);

		// the room comes: the next draw is cached
		residency.budget().setLimit(residency.budget().inUse() + wireBytes);
		const Shot fits = Draw(h, octree, true);
		QCOMPARE(fits.path, ccOctree::DrawPath::Cached);
		QCOMPARE(DifferingPixels(fits.image, reference.image), 0);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes);
	}

	void evictedWithItsCloud()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Plain);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		ccOctree::Shared octree = MakeOctree(*cloud, 4, ccOctree::WIRE);
		QVERIFY(octree);
		const std::uint64_t live = ccGLBufferSlot::LiveBufferCount();
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QVERIFY(residency.bytesOf(cloud->glResidencyKey()) > 0);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > live);
		const unsigned builds = octree->glBufferBuildCount();

		// the residency evicts the cloud (a whole object): the buffers of its octree go with it
		residency.evictOwnerNow(cloud->glResidencyKey());
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live);

		// the room is still there: the next draw builds again
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QVERIFY(octree->glBufferBuildCount() > builds);
		QVERIFY(residency.bytesOf(cloud->glResidencyKey()) > 0);
	}

	// --- "Refresh GPU cache": the buffers of the octree go with every other GPU store of the process (#273) ---

	//! The command (ccGLCacheList::ReleaseAll) frees the buffers of a shown octree, with no current context
	/** Control (TestOctreeCachedDrawReleaseMissesTheOctreeControl): the release of the list of before #273. **/
	void refreshGPUCacheFreesTheBuffersOfTheOctree()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Plain);
		constexpr int        level     = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		ccOctree::Shared octree = MakeOctree(*cloud, level, ccOctree::WIRE);
		QVERIFY(octree);
		const std::uint64_t live = ccGLBufferSlot::LiveBufferCount();
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		// positive control: the octree holds the bytes of the wire buffer (24 vertices of 3 floats per cell), in a GL buffer
		const std::uint64_t wireBytes = std::uint64_t(octree->getCellNumber(level)) * 24 * 3 * sizeof(float);
		QVERIFY(wireBytes > 0);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > live);
		const unsigned builds = octree->glBufferBuildCount();

		h.doneCurrent();
		if (TestControl::Is("release-misses-the-octree"))
		{
			ReleaseCommandLookAlike::ReleaseOfBefore273(*cloud);
		}
		else
		{
			ccGLCacheList::ReleaseAll();
		}
		const std::uint64_t bytesLeft = residency.bytesOf(cloud->glResidencyKey());
		QVERIFY2(bytesLeft == 0, qPrintable(QString("the octree keeps %1 GPU bytes after the release").arg(bytesLeft)));
		QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live);

		// the next draw builds the buffer again: the size reports are those of before the command
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QVERIFY(octree->glBufferBuildCount() > builds);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes);
	}

	//! "Reset all VBOs" keeps its upstream scope (the clouds of the tree): the buffers of the octree of a cloud stay
	/** The owner of the buffers of an octree in the list is the octree, not its cloud.
	    Control (TestOctreeCachedDrawResetReachesTheOctreeControl): a release whose owners include the octree. **/
	void resetAllVBOsLeavesTheBuffersOfTheOctree()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		ccHObject                     root("root");
		std::unique_ptr<ccPointCloud> made = MakeTestCloud();
		QVERIFY(made && root.addChild(made.get()));
		ccPointCloud* cloud = made.release(); // the tree owns it
		ApplyLook(*cloud, h.context(), Look::Plain);
		constexpr int        level     = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		ccOctree::Shared octree = MakeOctree(*cloud, level, ccOctree::WIRE);
		QVERIFY(octree);
		const std::uint64_t live = ccGLBufferSlot::LiveBufferCount();
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		// positive control: the octree holds the bytes of the wire buffer, in a GL buffer
		const std::uint64_t wireBytes = residency.bytesOf(cloud->glResidencyKey());
		QVERIFY(wireBytes > 0);
		const std::uint64_t liveWithTheOctree = ccGLBufferSlot::LiveBufferCount();
		QVERIFY(liveWithTheOctree > live);
		const unsigned builds = octree->glBufferBuildCount();

		h.doneCurrent();
		std::size_t reported = 0;
		if (TestControl::Is("reset-reaches-the-octree"))
		{
			reported = ccGLCacheList::ReleaseOwnedBy({ccGLCacheList::Owner(cloud), ccGLCacheList::Owner::OfObject(octree.data(), *cloud)});
		}
		else
		{
			reported = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes();
			reported += cloud->releaseGPUMemory().bytes();
		}
		QVERIFY2(reported == 0, qPrintable(QString("\"Reset all VBOs\" freed %1 bytes of a cloud that holds only the buffers of its octree").arg(reported)));
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes);
		QCOMPARE(ccGLBufferSlot::LiveBufferCount(), liveWithTheOctree);

		// the next draw uses the buffer that stayed
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QCOMPARE(octree->glBufferBuildCount(), builds);
	}

	// --- MEAN_POINTS ---

	void pointsPicture_data()
	{
		AddPictureRows();
	}
	void pointsPicture()
	{
		CachedPictureEqualsOldPath(ccOctree::MEAN_POINTS);
	}
	void pointsDrawCalls()
	{
		// old path: the display list replays one glBegin/glEnd pair
		DrawCalls(ccOctree::MEAN_POINTS, 0, 1, 0);
	}

	// --- MEAN_CUBES ---

	void cubesPicture_data()
	{
		AddPictureRows();
	}
	void cubesPicture()
	{
		CachedPictureEqualsOldPath(ccOctree::MEAN_CUBES);
	}
	void cubesDrawCalls()
	{
		// old path: the display list replays one glBegin/glEnd pair per cube
		DrawCalls(ccOctree::MEAN_CUBES, 1, 0, 1);
	}

	void cubesWithoutInstancingUseOldPath_data()
	{
		QTest::addColumn<int>("level");
		QTest::addColumn<Look>("look");
		QTest::newRow("L4 colors+normals") << 4 << Look::ColorsNormals;
	}
	void cubesWithoutInstancingUseOldPath()
	{
		ccGLInstancing::TestHooks::forceUnsupported = true;
		CachedPictureEqualsOldPath(ccOctree::MEAN_CUBES, ccOctree::DrawPath::OldPath);
	}

	void cubesWithInstancingAreCached()
	{
		// positive control of the test above: the same draw with instancing is cached (the hook decides, not the machine)
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		if (!ccGLInstancing::For(h.context().qGLContext))
		{
			QSKIP("This OpenGL context has no instancing: the cubes are drawn on the old path");
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::ColorsNormals);
		ccOctree::Shared octree = MakeOctree(*cloud, 4, ccOctree::MEAN_CUBES);
		QVERIFY(octree);
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
	}

	void sfWithHiddenValues_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::addColumn<bool>("cachedExpected");
		// a point with no SF color is grey on both paths
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS << true;
		// a cube with no SF color takes the color of the cube before it on the old path: the old path draws
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES << false;
	}
	void sfWithHiddenValues()
	{
		QFETCH(ccOctree::DisplayMode, mode);
		QFETCH(bool, cachedExpected);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::SF);
		// the values go from 0 to 999: the cells whose mean is below 500 have no color
		ccScalarField::Shared sf = cloud->getCurrentDisplayedScalarField();
		QVERIFY(sf);
		sf->showNaNValuesInGrey(false);
		sf->setMinDisplayed(500);
		constexpr int level = 4;

		const Shot reference = DrawReference(h, *cloud, level, mode);
		QVERIFY(!reference.image.isNull());
		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		for (int frame = 0; frame < 3; ++frame)
		{
			const Shot shot = Draw(h, octree, true);
			QCOMPARE(shot.path, cachedExpected ? ccOctree::DrawPath::Cached : ccOctree::DrawPath::OldPath);
			QCOMPARE(DifferingPixels(shot.image, reference.image), 0);
			if (!cachedExpected && frame > 0)
			{
				// refused once: the later frames build nothing
				QCOMPARE(shot.stats.bytesBufferBuilds, std::uint64_t(0));
			}
		}
	}

	// --- every mode ---

	void pickingPicture_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::addColumn<int>("level");
		QTest::addColumn<Look>("look");
		for (ccOctree::DisplayMode mode : {ccOctree::WIRE, ccOctree::MEAN_POINTS, ccOctree::MEAN_CUBES})
		{
			for (int level : {2, 4})
			{
				QTest::newRow(qPrintable(QString("%1 L%2").arg(ModeName(mode)).arg(level))) << mode << level << Look::Picking;
			}
		}
	}
	void pickingPicture()
	{
		// an entity picking draw of a new octree draws from the GPU buffers, with the picture of the old path (#230)
		QFETCH(ccOctree::DisplayMode, mode);
		CachedPictureEqualsOldPath(mode);
	}

	void pickingDrawsThePickingColor_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::addColumn<bool>("gpuCopies");
		QTest::addColumn<bool>("frustum");
		for (bool gpuCopies : {true, false})
		{
			const QString path = gpuCopies ? "cached" : "old path";
			QTest::newRow(qPrintable("WIRE " + path)) << ccOctree::WIRE << gpuCopies << false;
			QTest::newRow(qPrintable("WIRE with a frustum intersector " + path)) << ccOctree::WIRE << gpuCopies << true;
			QTest::newRow(qPrintable("MEAN_POINTS " + path)) << ccOctree::MEAN_POINTS << gpuCopies << false;
			QTest::newRow(qPrintable("MEAN_CUBES " + path)) << ccOctree::MEAN_CUBES << gpuCopies << false;
		}
	}
	void pickingDrawsThePickingColor()
	{
		// #230: every drawn pixel of an entity picking draw has the picking color, in each mode and on each path,
		// whatever the cloud shows (colors and normals here) and whatever the draw before it showed
		QFETCH(ccOctree::DisplayMode, mode);
		QFETCH(bool, gpuCopies);
		QFETCH(bool, frustum);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		constexpr int level = 4;
		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		if (frustum)
		{
			QVERIFY(IntersectFromAbove(*octree, 5));
		}
		const ccOctree::DrawPath expectedPath = gpuCopies ? ccOctree::DrawPath::Cached : ccOctree::DrawPath::OldPath;

		// the picking color of the first entity of an empty picking table (the proxy of the octree), from the table itself
		const ccColor::Rgb pickingColor = ccColorBasedEntityPicking::IDToColor(1);

		// the shown draw first: the old path of MEAN_POINTS and MEAN_CUBES compiles its display list for it
		ApplyLook(*cloud, h.context(), Look::ColorsNormals);
		const Shot shown = Draw(h, octree, gpuCopies);
		QCOMPARE(shown.path, expectedPath);
		// the observer is alive: the shown picture has other colors than the picking color
		QVERIFY(CountPixels(shown.image, pickingColor).other > 0);

		// the picking draw: the flags of the context change, the cloud shows the same
		h.context().drawingFlags = CC_DRAW_3D | CC_ENTITY_PICKING;
		const Shot picking       = Draw(h, octree, gpuCopies);
		QCOMPARE(picking.path, expectedPath);
		const PixelCount pixels = CountPixels(picking.image, pickingColor);
		QVERIFY2(pixels.ofColor > 0, "the picking draw drew no pixel in the picking color");
		QCOMPARE(pixels.other, 0);
		QCOMPARE(h.arrayBufferBinding(), 0);

		// the shown draw after it: its picture is not the one of the picking draw
		ApplyLook(*cloud, h.context(), Look::ColorsNormals);
		const Shot shownAgain = Draw(h, octree, gpuCopies);
		QCOMPARE(shownAgain.path, expectedPath);
		QCOMPARE(DifferingPixels(shownAgain.image, shown.image), 0);
	}

	void pickingAfterACachedDraw_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::newRow("WIRE") << ccOctree::WIRE;
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS;
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES;
	}
	void pickingAfterACachedDraw()
	{
		// a picking draw between two cached draws: it draws from the buffers of the shown draw (nothing is built),
		// the buffers stay, and the old path draws the shown state when it takes over after it
		QFETCH(ccOctree::DisplayMode, mode);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		constexpr int level = 4;

		ApplyLook(*cloud, h.context(), Look::Colors);
		const Shot shownReference = DrawReference(h, *cloud, level, mode);
		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		const unsigned builds = octree->glBufferBuildCount();

		ApplyLook(*cloud, h.context(), Look::Picking);
		const Shot pickingReference = DrawReference(h, *cloud, level, mode);
		const Shot picking          = Draw(h, octree, true);
		QCOMPARE(picking.path, ccOctree::DrawPath::Cached);
		QCOMPARE(DifferingPixels(picking.image, pickingReference.image), 0);
		// the positions of the cells are the ones of the shown draw
		QCOMPARE(octree->glBufferBuildCount(), builds);

		ApplyLook(*cloud, h.context(), Look::Colors);
		const Shot shown = Draw(h, octree, true);
		QCOMPARE(shown.path, ccOctree::DrawPath::Cached);
		QCOMPARE(DifferingPixels(shown.image, shownReference.image), 0);
		QCOMPARE(octree->glBufferBuildCount(), builds);

		// the GPU copies go off: the old path draws the shown picture
		const Shot oldPath = Draw(h, octree, false);
		QCOMPARE(oldPath.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(DifferingPixels(oldPath.image, shownReference.image), 0);
	}

	void pickingIgnoresTheFrustumIntersector_data()
	{
		QTest::addColumn<bool>("gpuCopies");
		QTest::newRow("cached") << true;
		QTest::newRow("old path") << false;
	}
	void pickingIgnoresTheFrustumIntersector()
	{
		// #230: an entity picking draw of WIRE reads no frustum intersector: every cell has the current line width.
		// The reference is the picking draw of an octree of the same cloud with no intersector.
		QFETCH(bool, gpuCopies);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		constexpr int            level        = 4;
		const ccOctree::DrawPath expectedPath = gpuCopies ? ccOctree::DrawPath::Cached : ccOctree::DrawPath::OldPath;

		ccOctree::Shared plain = MakeOctree(*cloud, level, ccOctree::WIRE);
		QVERIFY(plain);
		QSharedPointer<ProbeOctree> probe(new ProbeOctree(cloud.get()));
		QVERIFY(probe->build() > 0);
		probe->setDisplayedLevel(level);
		probe->setDisplayMode(ccOctree::WIRE);
		QVERIFY(IntersectFromAbove(*probe, 5));
		const std::uint64_t cells = probe->getCellNumber(level);
		const std::uint64_t runs  = probe->widthRuns(level);
		// the cells of the intersector have both line widths
		QVERIFY2(runs > 1 && runs < cells, qPrintable(QString("%1 runs, %2 cells").arg(runs).arg(cells)));

		// positive control: the shown draws. The intersector gives a part of the cells the line width 2, so its picture
		// has more drawn pixels: the pictures and the draw calls below can tell a second line width
		ApplyLook(*cloud, h.context(), Look::Plain);
		const Shot shownPlain = Draw(h, plain, gpuCopies);
		const Shot shownProbe = Draw(h, probe, gpuCopies);
		QCOMPARE(shownPlain.path, expectedPath);
		QCOMPARE(shownProbe.path, expectedPath);
		QVERIFY(GLTestHarness::DrawnFraction(shownPlain.image) > 0.0);
		QVERIFY(GLTestHarness::DrawnFraction(shownProbe.image) > GLTestHarness::DrawnFraction(shownPlain.image));
		if (gpuCopies)
		{
			// one draw call per run of cells of equal line width
			QCOMPARE(shownPlain.stats.octreeDrawCalls, std::uint64_t(1));
			QCOMPARE(shownProbe.stats.octreeDrawCalls, runs);
		}

		// the picking draws: the picture of the octree with the intersector is the one of the octree with none
		h.context().drawingFlags = CC_DRAW_3D | CC_ENTITY_PICKING;
		const Shot pickingPlain  = Draw(h, plain, gpuCopies);
		const Shot pickingProbe  = Draw(h, probe, gpuCopies);
		QCOMPARE(pickingPlain.path, expectedPath);
		QCOMPARE(pickingProbe.path, expectedPath);
		QVERIFY(GLTestHarness::DrawnFraction(pickingPlain.image) > 0.0);
		QCOMPARE(DifferingPixels(pickingProbe.image, pickingPlain.image), 0);
		// the same pixels as the shown draw with no intersector (one line width), fewer than the shown draw with it
		QCOMPARE(GLTestHarness::DrawnFraction(pickingProbe.image), GLTestHarness::DrawnFraction(shownPlain.image));
		QCOMPARE(pickingProbe.stats.octreeCellsSent, cells);
		// cached: one call for every cell (a line width cannot change inside a draw call); old path: 3 glBegin per cell
		QCOMPARE(pickingProbe.stats.octreeDrawCalls, gpuCopies ? std::uint64_t(1) : 3 * cells);
	}

	void oldPathPickingNeverUsesTheDisplayList_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS;
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES;
	}
	void oldPathPickingNeverUsesTheDisplayList()
	{
		// #230: on the old path an entity picking draw draws its cells each time (glBegin): it neither compiles nor
		// replays the display list, which holds the colors of a shown draw
		QFETCH(ccOctree::DisplayMode, mode);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		constexpr int    level  = 4;
		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		const std::uint64_t cells = octree->getCellNumber(level);
		// the glBegin/glEnd pairs of one draw of the cells: one for the points, one per cube
		const std::uint64_t pairs        = (mode == ccOctree::MEAN_POINTS) ? std::uint64_t(1) : cells;
		const ccColor::Rgb  pickingColor = ccColorBasedEntityPicking::IDToColor(1);

		const auto pickingDraws = [&](unsigned listBuilds, const char* what)
		{
			ApplyLook(*cloud, h.context(), Look::Colors);
			h.context().drawingFlags = CC_DRAW_3D | CC_ENTITY_PICKING;
			for (int click = 0; click < 3; ++click)
			{
				const Shot picking = Draw(h, octree, false);
				QVERIFY2(picking.path == ccOctree::DrawPath::OldPath, what);
				// no compilation
				QVERIFY2(octree->glListBuildCount() == listBuilds, what);
				// drawn each time
				QVERIFY2(picking.stats.octreeDrawCalls == pairs, what);
				QVERIFY2(picking.stats.octreeCellsSent == cells, what);
				// no replay of a list of a shown draw: it holds the colors of the cells
				const PixelCount pixels = CountPixels(picking.image, pickingColor);
				QVERIFY2(pixels.ofColor > 0, what);
				QVERIFY2(pixels.other == 0, what);
			}
		};

		// the first draws of a new octree are picking draws: no display list exists, and the cells are drawn
		QCOMPARE(octree->glListBuildCount(), 0u);
		pickingDraws(0, "picking draws of a new octree");
		if (QTest::currentTestFailed())
		{
			return;
		}

		// positive control: the shown draw of the same octree compiles the list once, and replays it at the next draw.
		// The counter sees a compilation, and the pixel count sees the colors that a replay of the list draws
		ApplyLook(*cloud, h.context(), Look::Colors);
		const Shot shown = Draw(h, octree, false);
		QCOMPARE(shown.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(octree->glListBuildCount(), 1u);
		QVERIFY(CountPixels(shown.image, pickingColor).other > 0);
		const Shot replayed = Draw(h, octree, false);
		QCOMPARE(octree->glListBuildCount(), 1u);
		QCOMPARE(DifferingPixels(replayed.image, shown.image), 0);

		// picking draws with a list of the shown state: the list is neither replayed nor compiled again
		pickingDraws(1, "picking draws after a shown draw");
		if (QTest::currentTestFailed())
		{
			return;
		}

		// the list still holds the shown state
		ApplyLook(*cloud, h.context(), Look::Colors);
		const Shot shownAgain = Draw(h, octree, false);
		QCOMPARE(octree->glListBuildCount(), 1u);
		QCOMPARE(DifferingPixels(shownAgain.image, shown.image), 0);
	}

	void pickingUnderARefusingBudgetBuildsOnce_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::newRow("WIRE with a frustum intersector") << ccOctree::WIRE;
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS;
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES;
	}
	void pickingUnderARefusingBudgetBuildsOnce()
	{
		// #230, "no per-click buffer build" (#244): the budget has room for the buffers of a picking draw (the positions
		// only) and refuses those of the shown draw (the positions and the colors of the cells). Each click is, as in
		// the window, a shown paint then a picking draw. The buffer builds must not grow with the clicks.
		QFETCH(ccOctree::DisplayMode, mode);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		if (mode == ccOctree::MEAN_CUBES && !ccGLInstancing::For(h.context().qGLContext))
		{
			QSKIP("This OpenGL context has no instancing: the cubes are drawn on the old path");
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		constexpr int        level     = 4;
		constexpr int        Clicks    = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		const auto makeOctree = [&]()
		{
			ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
			// WIRE: the colors of the shown draw come from a frustum intersector
			if (octree && mode == ccOctree::WIRE && !IntersectFromAbove(*octree, 5))
			{
				octree.reset();
			}
			return octree;
		};
		//! One click: the shown paint, then the picking draw
		struct Click
		{
			ccOctree::DrawPath shownPath;
			ccOctree::DrawPath pickingPath;
			std::uint64_t      bytesAfterShown; //!< bytes of the cloud in the budget after the shown paint
			unsigned           builds;          //!< buffer builds of the octree after the click
		};
		const auto click = [&](const ccOctree::Shared& octree)
		{
			Click c;
			ApplyLook(*cloud, h.context(), Look::Colors);
			c.shownPath              = Draw(h, octree, true).path;
			c.bytesAfterShown        = residency.bytesOf(cloud->glResidencyKey());
			h.context().drawingFlags = CC_DRAW_3D | CC_ENTITY_PICKING;
			c.pickingPath            = Draw(h, octree, true).path;
			c.builds                 = octree->glBufferBuildCount();
			return c;
		};

		// the bytes of the buffers, from the structure (ccOctreeBufferKind): the positions of a picking draw, and the
		// colors that the shown draw adds
		std::uint64_t pickingBytes = 0;
		std::uint64_t colorBytes   = 0;
		{
			ccOctree::Shared octree = makeOctree();
			QVERIFY(octree);
			const std::uint64_t cells = octree->getCellNumber(level);
			switch (mode)
			{
			case ccOctree::WIRE: // WireLines, WireColors
				pickingBytes = cells * 24 * 3 * sizeof(float);
				colorBytes   = cells * 24 * 4;
				break;
			case ccOctree::MEAN_POINTS: // GravityCenters, CellColors
				pickingBytes = cells * 3 * sizeof(float);
				colorBytes   = cells * 4;
				break;
			case ccOctree::MEAN_CUBES: // CubeCorners and CubeCenters, CellColors
				pickingBytes = (36 + cells) * 3 * sizeof(float);
				colorBytes   = cells * 4;
				break;
			}

			// positive control, with room for every buffer: the shown paint builds, each picking draw uses its buffers.
			// The sequence of clicks can end with no build per click, and the counter sees the builds of a draw
			const Click first = click(octree);
			QCOMPARE(first.shownPath, ccOctree::DrawPath::Cached);
			QCOMPARE(first.pickingPath, ccOctree::DrawPath::Cached);
			QVERIFY(first.builds > 0);
			QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), pickingBytes + colorBytes);
			for (int i = 1; i < Clicks; ++i)
			{
				const Click next = click(octree);
				QCOMPARE(next.pickingPath, ccOctree::DrawPath::Cached);
				QCOMPARE(next.builds, first.builds);
			}
		}
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));

		// room for the buffers of a picking draw only: the shown paint is refused (the old path draws it)
		residency.budget().setLimit(residency.budget().inUse() + pickingBytes);
		ccOctree::Shared octree = makeOctree();
		QVERIFY(octree);
		const Click first = click(octree);
		QCOMPARE(first.shownPath, ccOctree::DrawPath::OldPath);
		// the refused shown paint holds no buffer
		QCOMPARE(first.bytesAfterShown, std::uint64_t(0));
		// the picking draw fits: it builds its buffers (the counter sees a build under this budget)
		QCOMPARE(first.pickingPath, ccOctree::DrawPath::Cached);
		QVERIFY(first.builds > 0);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), pickingBytes);
		const std::uint64_t inUse = residency.budget().inUse();
		for (int i = 1; i < Clicks; ++i)
		{
			const Click next = click(octree);
			QCOMPARE(next.shownPath, ccOctree::DrawPath::OldPath);
			QCOMPARE(next.pickingPath, ccOctree::DrawPath::Cached);
			// no build per click: the later clicks build nothing (#244)
			QCOMPARE(next.builds, first.builds);
			// the budget rules hold: the refused shown paint holds the buffers of the picking draw and no other, and
			// their bytes stay in the budget
			QCOMPARE(next.bytesAfterShown, pickingBytes);
			QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), pickingBytes);
			QCOMPARE(residency.budget().inUse(), inUse);
		}

		// the room for the colors comes: the shown paint is cached again, and builds the colors only
		residency.budget().setLimit(residency.budget().inUse() + colorBytes);
		ApplyLook(*cloud, h.context(), Look::Colors);
		const Shot fits = Draw(h, octree, true);
		QCOMPARE(fits.path, ccOctree::DrawPath::Cached);
		QCOMPARE(fits.stats.bytesBufferBuilds, colorBytes);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), pickingBytes + colorBytes);
	}

	void aRefusedDrawReleasesItsStaleBuffers()
	{
		// #244: a draw that the budget refuses keeps only fresh buffers. The buffers of the level shown before are
		// stale: they go, so the buffers of the new level fit at the next draw
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Plain);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		const std::uint64_t  inUse     = residency.budget().inUse();

		ccOctree::Shared octree = MakeOctree(*cloud, 3, ccOctree::WIRE);
		QVERIFY(octree);
		const auto wireBytes = [&](int level)
		{
			return std::uint64_t(octree->getCellNumber(static_cast<unsigned char>(level))) * 24 * 3 * sizeof(float);
		};
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes(3));

		// room for the buffer of level 4 alone, not beside the buffer of level 3 (the old copy lives until the new one is built)
		residency.budget().setLimit(inUse + wireBytes(4));
		octree->setDisplayedLevel(4);
		const Shot refused = Draw(h, octree, true);
		QCOMPARE(refused.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(refused.stats.bytesBufferBuilds, std::uint64_t(0));
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(residency.budget().inUse(), inUse);

		const Shot fits = Draw(h, octree, true);
		QCOMPARE(fits.path, ccOctree::DrawPath::Cached);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), wireBytes(4));
	}

	void aDrawWithNoCachedFormHoldsNoBuffer()
	{
		// the GPU copies stay on, and the shown draw loses its cached form (no instancing): the cache itself releases
		// the buffers of the earlier cached draw (#244: ccOctree::draw releases only when the GPU copies are off)
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		if (!ccGLInstancing::For(h.context().qGLContext))
		{
			QSKIP("This OpenGL context has no instancing: the cubes are drawn on the old path");
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		const std::uint64_t  live      = ccGLBufferSlot::LiveBufferCount();

		ccOctree::Shared octree = MakeOctree(*cloud, 4, ccOctree::MEAN_CUBES);
		QVERIFY(octree);
		// positive control: the cached draw holds buffers, and the observers see them
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		QVERIFY(residency.bytesOf(cloud->glResidencyKey()) > 0);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > live);

		ccGLInstancing::TestHooks::forceUnsupported = true;
		const Shot oldPath                          = Draw(h, octree, true);
		ccGLInstancing::TestHooks::forceUnsupported = false;
		QCOMPARE(oldPath.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live);
	}

	void pickingBesideACubeWithNoSFColorBuildsOnce_data()
	{
		QTest::addColumn<Look>("look");
		QTest::newRow("sf") << Look::SF;
		QTest::newRow("sf+normals") << Look::SFNormals;
	}
	void pickingBesideACubeWithNoSFColorBuildsOnce()
	{
		// #252: a cube with no SF color has no cached form, so the old path draws the shown octree, and the entity
		// picking draw is cached. Each click is, as in the window, a shown paint then a picking draw. The buffer
		// builds must not grow with the clicks.
		QFETCH(Look, look);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		if (!ccGLInstancing::For(h.context().qGLContext))
		{
			QSKIP("This OpenGL context has no instancing: the cubes are drawn on the old path");
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ccScalarField::Shared sf = cloud->getCurrentDisplayedScalarField();
		QVERIFY(sf);
		constexpr int        level     = 4;
		constexpr int        Clicks    = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		//! One click: the shown paint, then the picking draw
		struct Click
		{
			Shot               shown;
			ccOctree::DrawPath pickingPath;
			unsigned           builds; //!< buffer builds of the octree after the click
			std::uint64_t      bytes;  //!< bytes of the cloud in the budget after the click
		};
		const auto click = [&](const ccOctree::Shared& octree)
		{
			Click c;
			ApplyLook(*cloud, h.context(), look);
			c.shown                  = Draw(h, octree, true);
			h.context().drawingFlags = CC_DRAW_3D | CC_ENTITY_PICKING;
			c.pickingPath            = Draw(h, octree, true).path;
			c.builds                 = octree->glBufferBuildCount();
			c.bytes                  = residency.bytesOf(cloud->glResidencyKey());
			return c;
		};
		ApplyLook(*cloud, h.context(), look);

		{
			// positive control, every cell has an SF color: the shown paint and the picking draw are cached.
			// The sequence of clicks can end with no build per click, and the counter sees the builds of a draw
			ccOctree::Shared octree = MakeOctree(*cloud, level, ccOctree::MEAN_CUBES);
			QVERIFY(octree);
			const Click first = click(octree);
			QCOMPARE(first.shown.path, ccOctree::DrawPath::Cached);
			QCOMPARE(first.pickingPath, ccOctree::DrawPath::Cached);
			QVERIFY(first.builds > 0);
			for (int i = 1; i < Clicks; ++i)
			{
				const Click next = click(octree);
				QCOMPARE(next.pickingPath, ccOctree::DrawPath::Cached);
				QCOMPARE(next.builds, first.builds);
			}
		}

		// the values go from 0 to 999: the cells whose mean is below 500 have no color
		sf->showNaNValuesInGrey(false);
		sf->setMinDisplayed(500);
		ApplyLook(*cloud, h.context(), look);
		const Shot reference = DrawReference(h, *cloud, level, ccOctree::MEAN_CUBES);
		QVERIFY(!reference.image.isNull());

		ccOctree::Shared octree = MakeOctree(*cloud, level, ccOctree::MEAN_CUBES);
		QVERIFY(octree);
		const Click first = click(octree);
		// the picture of the old path, and a cached picking draw
		QCOMPARE(first.shown.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(DifferingPixels(first.shown.image, reference.image), 0);
		QCOMPARE(first.pickingPath, ccOctree::DrawPath::Cached);
		QVERIFY(first.builds > 0);
		const std::uint64_t inUse = residency.budget().inUse();
		for (int i = 1; i < Clicks; ++i)
		{
			const Click next = click(octree);
			QCOMPARE(next.shown.path, ccOctree::DrawPath::OldPath);
			QCOMPARE(DifferingPixels(next.shown.image, reference.image), 0);
			QCOMPARE(next.pickingPath, ccOctree::DrawPath::Cached);
			// no build per click: the later clicks build nothing (#252)
			QCOMPARE(next.builds, first.builds);
			QCOMPARE(next.bytes, first.bytes);
			QCOMPARE(residency.budget().inUse(), inUse);
		}

		// positive control, a change that must build does build: the colors of the cells change with the displayed
		// range (the cells whose mean is below 600 have no color). Once, not per click
		sf->setMinDisplayed(600);
		ApplyLook(*cloud, h.context(), look);
		const Shot  referenceAfter = DrawReference(h, *cloud, level, ccOctree::MEAN_CUBES);
		QVERIFY(!referenceAfter.image.isNull());
		const Click changed        = click(octree);
		QCOMPARE(changed.shown.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(DifferingPixels(changed.shown.image, referenceAfter.image), 0);
		QCOMPARE(changed.pickingPath, ccOctree::DrawPath::Cached);
		QVERIFY(changed.builds > first.builds);
		const Click after = click(octree);
		QCOMPARE(after.pickingPath, ccOctree::DrawPath::Cached);
		QCOMPARE(after.builds, changed.builds);
	}

	// --- the old path (the backup) ---

	void oldPathDrawsTheCloudAfterAChange_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS;
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES;
	}
	void oldPathDrawsTheCloudAfterAChange()
	{
		// #230: the display list of the old path is the picture of the current state of the cloud. The reference of
		// each state is a new octree (its list is compiled for that state).
		QFETCH(ccOctree::DisplayMode, mode);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		constexpr int level = 4;
		ApplyLook(*cloud, h.context(), Look::Colors);

		ccOctree::Shared octree = MakeOctree(*cloud, level, mode);
		QVERIFY(octree);
		Shot last = Draw(h, octree, false);
		QCOMPARE(last.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(octree->glListBuildCount(), 1u);

		const auto check = [&](const char* what)
		{
			const Shot reference = DrawReference(h, *cloud, level, mode);
			QVERIFY2(!reference.image.isNull(), what);
			// the observer is alive: the change gives another picture
			QVERIFY2(DifferingPixels(reference.image, last.image) > 0, what);
			const unsigned lists = octree->glListBuildCount();
			const Shot     shot  = Draw(h, octree, false);
			QVERIFY2(shot.path == ccOctree::DrawPath::OldPath, what);
			QVERIFY2(DifferingPixels(shot.image, reference.image) == 0, what);
			QVERIFY2(octree->glListBuildCount() == lists + 1, what);
			// no change: the list is not compiled again (a guard: true before #230 also)
			const Shot again = Draw(h, octree, false);
			QVERIFY2(DifferingPixels(again.image, reference.image) == 0, what);
			QVERIFY2(octree->glListBuildCount() == lists + 1, what);
			last = shot;
		};

		QVERIFY(cloud->setColor(ccColor::Rgb(250, 20, 20)));
		check("color change of the cloud");

		ApplyLook(*cloud, h.context(), Look::SF);
		check("color source change of the cloud (RGB to SF)");

		ApplyLook(*cloud, h.context(), Look::SFNormals);
		check("normals shown");

		ApplyLook(*cloud, h.context(), Look::Plain);
		check("no color and no normal shown");
	}

	void oldPathCubesFollowTheSFDisplayRange_data()
	{
		QTest::addColumn<Look>("look");
		QTest::newRow("sf") << Look::SF;
		QTest::newRow("sf+normals") << Look::SFNormals;
	}
	void oldPathCubesFollowTheSFDisplayRange()
	{
		// #254: the old-path picture of MEAN_CUBES with a shown SF changes when the display range of the SF changes
		// (the cells whose mean leaves the range lose their color). The reference of each range is a new octree.
		QFETCH(Look, look);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ccScalarField::Shared sf = cloud->getCurrentDisplayedScalarField();
		QVERIFY(sf);
		constexpr int level = 4;

		// the values go from 0 to 999: the cells whose mean is below the minimum have no color
		sf->showNaNValuesInGrey(false);
		sf->setMinDisplayed(500);
		ApplyLook(*cloud, h.context(), look);
		const Shot range500 = DrawReference(h, *cloud, level, ccOctree::MEAN_CUBES);
		QVERIFY(!range500.image.isNull());
		QCOMPARE(range500.path, ccOctree::DrawPath::OldPath);

		sf->setMinDisplayed(600);
		ApplyLook(*cloud, h.context(), look);
		const Shot range600 = DrawReference(h, *cloud, level, ccOctree::MEAN_CUBES);
		QVERIFY(!range600.image.isNull());
		QCOMPARE(range600.path, ccOctree::DrawPath::OldPath);

		QVERIFY(DifferingPixels(range500.image, range600.image) > 0);
	}

	void litCubesShowTheirColors_data()
	{
		QTest::addColumn<Look>("look");
		QTest::newRow("normals") << Look::Normals;
		QTest::newRow("colors+normals") << Look::ColorsNormals;
		QTest::newRow("sf+normals") << Look::SFNormals;
	}
	void litCubesShowTheirColors()
	{
		// #254: the view holds the whole cubes, so the camera is outside them and the light shows their faces.
		// (A view that cuts the cubes shows their inside: black, and the lit picture tests compare black with black.)
		QFETCH(Look, look);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), look);

		const Shot shot = DrawReference(h, *cloud, 4, ccOctree::MEAN_CUBES);
		QVERIFY(!shot.image.isNull());
		QCOMPARE(shot.path, ccOctree::DrawPath::OldPath);

		int drawn = 0;
		int lit   = 0;
		for (int y = 0; y < shot.image.height(); ++y)
		{
			for (int x = 0; x < shot.image.width(); ++x)
			{
				const QRgb pixel = shot.image.pixel(x, y);
				if (pixel == GLTestHarness::BlankImage().pixel(0, 0))
				{
					continue;
				}
				++drawn;
				if (qRed(pixel) != 0 || qGreen(pixel) != 0 || qBlue(pixel) != 0)
				{
					++lit;
				}
			}
		}
		QVERIFY(drawn > 0);
		// the light comes from the camera side (see GLTestHarness::render): a cube seen from outside is not black
		QVERIFY2(lit * 2 > drawn, qPrintable(QStringLiteral("%1 lit pixels of %2 drawn").arg(lit).arg(drawn)));
	}

	void pictureComparisonCanFail()
	{
		// positive control of the picture tests: two different displays give different pictures
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);
		for (ccOctree::DisplayMode mode : {ccOctree::WIRE, ccOctree::MEAN_POINTS, ccOctree::MEAN_CUBES})
		{
			const Shot level2 = DrawReference(h, *cloud, 2, mode);
			const Shot level4 = DrawReference(h, *cloud, 4, mode);
			QVERIFY(!level2.image.isNull() && !level4.image.isNull());
			QVERIFY2(DifferingPixels(level2.image, level4.image) > 0, ModeName(mode));
		}
	}

	void changesRebuildTheBuffers_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("mode");
		QTest::newRow("WIRE") << ccOctree::WIRE;
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS;
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES;
	}
	void changesRebuildTheBuffers()
	{
		QFETCH(ccOctree::DisplayMode, mode);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);

		ccOctree::Shared octree = MakeOctree(*cloud, 2, mode);
		QVERIFY(octree);
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		unsigned builds = octree->glBufferBuildCount();
		QVERIFY(builds > 0);

		// each change: the buffers are built again, and the picture is the one of the old path for the new state
		const auto check = [&](int level, ccOctree::DisplayMode shownMode, const char* what)
		{
			const Shot shot = Draw(h, octree, true);
			QVERIFY2(shot.path == ccOctree::DrawPath::Cached, what);
			QVERIFY2(octree->glBufferBuildCount() > builds, what);
			builds               = octree->glBufferBuildCount();
			const Shot reference = DrawReference(h, *cloud, level, shownMode);
			QVERIFY2(!reference.image.isNull(), what);
			QVERIFY2(DifferingPixels(shot.image, reference.image) == 0, what);
			// no change: nothing is built
			const Shot again = Draw(h, octree, true);
			QVERIFY2(octree->glBufferBuildCount() == builds, what);
			QVERIFY2(DifferingPixels(again.image, reference.image) == 0, what);
		};

		// the level
		octree->setDisplayedLevel(4);
		check(4, mode, "level change");

		// the display mode (to the next one, and back)
		const ccOctree::DisplayMode other = (mode == ccOctree::WIRE) ? ccOctree::MEAN_POINTS : ccOctree::WIRE;
		octree->setDisplayMode(other);
		check(4, other, "display mode change");
		octree->setDisplayMode(mode);
		check(4, mode, "display mode change (back)");

		if (mode != ccOctree::WIRE)
		{
			// the cloud: its colors (the color of each cell)
			QVERIFY(cloud->setColor(ccColor::Rgb(250, 20, 20)));
			check(4, mode, "color change of the cloud");

			// the cloud: its color source (from the RGB colors to the SF)
			ApplyLook(*cloud, h.context(), Look::SF);
			check(4, mode, "color source change of the cloud");
		}

		// the octree: built again
		QVERIFY(octree->build() > 0);
		check(4, mode, "octree build");
	}

	void buffersAreFreedWithTheOctree()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::ColorsNormals);
		const std::uint64_t before = ccGLBufferSlot::LiveBufferCount();
		for (ccOctree::DisplayMode mode : {ccOctree::WIRE, ccOctree::MEAN_POINTS, ccOctree::MEAN_CUBES})
		{
			ccOctree::Shared octree = MakeOctree(*cloud, 3, mode);
			QVERIFY(octree);
			QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
			// the observer is alive: the draw holds buffers
			QVERIFY(ccGLBufferSlot::LiveBufferCount() > before);
			// the old path takes over: no buffer stays
			QCOMPARE(Draw(h, octree, false).path, ccOctree::DrawPath::OldPath);
			QCOMPARE(ccGLBufferSlot::LiveBufferCount(), before);
			QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
			QVERIFY(ccGLBufferSlot::LiveBufferCount() > before);
			octree.reset();
			QCOMPARE(ccGLBufferSlot::LiveBufferCount(), before);
		}
	}
	// --- The display list of the old path goes when the cached path takes over (#272) ---

	void cachedDrawFreesTheDisplayListOfTheOldPath_data()
	{
		QTest::addColumn<ccOctree::DisplayMode>("listMode");
		QTest::addColumn<ccOctree::DisplayMode>("takeoverMode");
		QTest::newRow("MEAN_POINTS") << ccOctree::MEAN_POINTS << ccOctree::MEAN_POINTS;
		QTest::newRow("MEAN_CUBES") << ccOctree::MEAN_CUBES << ccOctree::MEAN_CUBES;
		// the old path keeps the list of the other modes while it draws WIRE; the cached path draws WIRE too
		QTest::newRow("MEAN_POINTS, then WIRE") << ccOctree::MEAN_POINTS << ccOctree::WIRE;
	}
	//! A shown draw of the cached path frees the display list that the old path compiled: GL holds the list no more
	/** The list is read from GL (glIsList), not from the octree.
	    Control (TestOctreeCachedDrawNoTakeoverControl): the second draw is on the old path too, which keeps its list. **/
	void cachedDrawFreesTheDisplayListOfTheOldPath()
	{
		QFETCH(ccOctree::DisplayMode, listMode);
		QFETCH(ccOctree::DisplayMode, takeoverMode);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);
		ccOctree::Shared octree = MakeOctree(*cloud, 4, listMode);
		QVERIFY(octree);

		h.makeCurrent();
		const std::vector<GLuint> before = LiveDisplayLists(h.gl());

		// the old path compiles its list
		const Shot old = Draw(h, octree, false);
		QCOMPARE(old.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(octree->glListBuildCount(), 1u);
		h.makeCurrent();
		const std::vector<GLuint> made = NewDisplayLists(before, LiveDisplayLists(h.gl()));
		// positive control: GL holds exactly one new list
		QCOMPARE(made.size(), std::size_t(1));
		const GLuint list = made.front();

		// the cached path takes over
		octree->setDisplayMode(takeoverMode);
		if (TestControl::Is("no-takeover"))
		{
			QCOMPARE(Draw(h, octree, false).path, ccOctree::DrawPath::OldPath);
		}
		else
		{
			QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		}
		h.makeCurrent();
		QVERIFY2(!h.gl()->glIsList(list), "the display list of the old path is still a GL list after the draw that followed it");
		QCOMPARE(LiveDisplayLists(h.gl()), before);

		// the old path again: it compiles a new list (no replay of the freed one), with the picture of before
		octree->setDisplayMode(listMode);
		const Shot oldAgain = Draw(h, octree, false);
		QCOMPARE(oldAgain.path, ccOctree::DrawPath::OldPath);
		QCOMPARE(octree->glListBuildCount(), 2u);
		QVERIFY(GLTestHarness::DrawnFraction(oldAgain.image) > 0.0);
		QCOMPARE(DifferingPixels(oldAgain.image, old.image), 0);
		h.makeCurrent();
		QCOMPARE(NewDisplayLists(before, LiveDisplayLists(h.gl())).size(), std::size_t(1));

		// and the cached path frees that one too
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		h.makeCurrent();
		QCOMPARE(LiveDisplayLists(h.gl()), before);
	}

	//! An entity picking draw of the cached path keeps the display list: the list is the picture of the shown draw,
	//! and the shown draw can be on the old path while the picking draw is cached (a budget that refuses, #244)
	/** Control (TestOctreeCachedDrawPickingIsShownControl): a shown cached draw in the place of the picking draw. **/
	void cachedPickingDrawKeepsTheDisplayList()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);
		ccOctree::Shared octree = MakeOctree(*cloud, 4, ccOctree::MEAN_POINTS);
		QVERIFY(octree);

		h.makeCurrent();
		const std::vector<GLuint> before = LiveDisplayLists(h.gl());
		const Shot                old    = Draw(h, octree, false);
		QCOMPARE(old.path, ccOctree::DrawPath::OldPath);
		h.makeCurrent();
		const std::vector<GLuint> made = NewDisplayLists(before, LiveDisplayLists(h.gl()));
		QCOMPARE(made.size(), std::size_t(1));
		const GLuint list = made.front();

		if (!TestControl::Is("picking-draw-is-shown"))
		{
			h.context().drawingFlags = CC_DRAW_3D | CC_ENTITY_PICKING;
		}
		QCOMPARE(Draw(h, octree, true).path, ccOctree::DrawPath::Cached);
		h.makeCurrent();
		QVERIFY2(h.gl()->glIsList(list), "the draw of the cached path freed the display list of the shown draw");

		// the shown draw of the old path replays its list: no new compilation
		ApplyLook(*cloud, h.context(), Look::Colors);
		const Shot oldAgain = Draw(h, octree, false);
		QCOMPARE(octree->glListBuildCount(), 1u);
		QCOMPARE(DifferingPixels(oldAgain.image, old.image), 0);
	}

	//! clear() frees the display list in the current context, as upstream
	/** Control (TestOctreeCachedDrawClearWithNoContextControl): clear() with no current context, which leaves the
	    list in GL (as upstream). **/
	void clearFreesTheDisplayListInItsContext()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::unique_ptr<ccPointCloud> cloud = MakeTestCloud();
		QVERIFY(cloud);
		ApplyLook(*cloud, h.context(), Look::Colors);
		ccOctree::Shared octree = MakeOctree(*cloud, 4, ccOctree::MEAN_POINTS);
		QVERIFY(octree);

		h.makeCurrent();
		const std::vector<GLuint> before = LiveDisplayLists(h.gl());
		QCOMPARE(Draw(h, octree, false).path, ccOctree::DrawPath::OldPath);
		h.makeCurrent();
		const std::vector<GLuint> made = NewDisplayLists(before, LiveDisplayLists(h.gl()));
		QCOMPARE(made.size(), std::size_t(1));

		if (TestControl::Is("clear-with-no-context"))
		{
			h.doneCurrent();
		}
		octree->clear();
		h.makeCurrent();
		QVERIFY2(!h.gl()->glIsList(made.front()), "the display list is still a GL list after clear()");
	}
};

QTEST_MAIN(TestOctreeCachedDraw)
#include "TestOctreeCachedDraw.moc"
