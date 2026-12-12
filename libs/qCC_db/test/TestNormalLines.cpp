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

// Normals drawn as lines (#63).
// Step 1: the lines on the vertices of a mesh that draws from its GPU caches; the mesh stays on the cached path.
// Step 2 (technique 7): the lines of a cloud on its cached path draw from the GPU buffers of the cloud (Position and
// NormalVector). Each picture test names the branch that drew (the draw statistics count the lines of each branch),
// so an equal picture from the same branch on both sides cannot pass for a GPU draw.

// qCC_db
#include <ccBBox.h>
#include <ccGLDrawStats.h>
#include <ccGLMemoryBudget.h>
#include <ccGLMemoryResidency.h>
#include <ccGenericMesh.h>
#include <ccLog.h>
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QObject>
#include <QString>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::FixedFrame;
	using CachedDrawTestHelpers::LogRecorder;
	using CachedDrawTestHelpers::WarningCounter;

	using DrawPath      = ccGenericMesh::DrawPath;
	using CloudDrawPath = ccPointCloud::DrawPath;
	using Kind          = ccCloudBufferKind;

	//! 1024 quads in 4 rows of 256 (MeshFixtures::GridWidth): 5 rows of 257 vertices, 1285 vertices; each lands in the image
	constexpr unsigned TriangleCount = 2048;

	//! Length of the normal lines (grid units; the vertices are 1 unit apart)
	constexpr float LineLength = 0.5f;

	//! Points of the cloud scene (a box of 10 x 10 x 1, CloudFixtures::MakeCloud)
	constexpr unsigned CloudCount = 4000;

	//! Normal of every vertex: up the Y axis and toward the viewer (+Z), so a line rises above the flat grid
	const CCVector3 LineNormal(0, static_cast<PointCoordinateType>(0.6), static_cast<PointCoordinateType>(0.8));

	//! Start of the warnings of the display shader programs of the mesh and cloud draws (ccGLSL::BuildDisplayProgram)
	/** Not the DrawNormals program: its load failure goes to ccLog::Error (see normalLinesBranchIsRecorded). **/
	const char* DisplayProgramWarningStart = "[BuildDisplayProgram]";

	//! The message of CreateProgramDrawNormals when the context has no geometry shader
	const char* NoGeometryShaderStart = "[ccPointCloud] This system doesn't support geometry shaders";

	//! Normal of the vertices whose line is left out of a half-lines image: straight at the viewer (+Z)
	/** The line is seen end-on: it covers at most its start pixel. **/
	const CCVector3 EndOnNormal(0, 0, 1);

	//! Which vertices get LineNormal; the others get EndOnNormal
	enum class Lines
	{
		All,        //!< every vertex
		EverySecond //!< the even vertices only: every second line is left out
	};

	//! How much more the full lines change the image than the half lines do (linesAreDrawn)
	/** Rule: differing(all lines, lines off) >= LineShareRatio * differing(every second line, lines off).
	    Every line covers about the same pixels, but an end-on line still covers its start pixel:
	    all lines give about 1.8 times the half-lines count (measured: 15936 / 8837 = 1.80).
	    An image that misses half its lines gives about 1 time the half-lines count.
	    1.5 sits between the two.
	    The ratio is blind to a bug that drops lines in both scenes: MinFullLinePixels covers it.
	**/
	constexpr double LineShareRatio = 1.5;

	//! Minimum number of pixels that all lines change (linesAreDrawn), whatever the half-lines count
	/** Estimate: 5 rows * 231 columns * ~13 px = 15015 (a line spans 0.3 unit in Y = 14 px at 46.5 px per unit,
	    less the start pixel, which ties the depth of the grid).
	    Measured at this scene and image size: all lines 15936 pixels, every second line 8837 pixels.
	    With only the first half of the vertices drawing lines: all lines 8048, every second line 4458 (measured): below the floor.
	**/
	constexpr int MinFullLinePixels = 12000;

	//! The branch of ccPointCloud::drawNormalsAsLines that drew the lines of a frame
	enum class Branch
	{
		Cache,      //!< the DrawNormals program, from the GPU cache of the cloud (Position and NormalVector)
		RamProgram, //!< the DrawNormals program, from the RAM arrays of the cloud
		CpuLoop     //!< no DrawNormals program: lines built on the CPU
	};

	const char* BranchName(Branch branch)
	{
		switch (branch)
		{
		case Branch::Cache:
			return "Cache";
		case Branch::RamProgram:
			return "RamProgram";
		case Branch::CpuLoop:
			return "CpuLoop";
		}
		return "Unknown";
	}

	//! Why the counts of a frame do not show 'lines' lines drawn by 'branch' alone (empty: they do)
	QString BranchMismatch(const ccGLDrawStats& stats, Branch branch, std::uint64_t lines)
	{
		const std::uint64_t fromCache = branch == Branch::Cache ? lines : 0;
		const std::uint64_t cpuLoop   = branch == Branch::CpuLoop ? lines : 0;
		if (stats.normalLinesSent == lines && stats.normalLinesFromCache == fromCache && stats.normalLinesCpuLoop == cpuLoop)
		{
			return {};
		}
		return QString("expected %1 lines of the %2 branch; counted: sent %3, from the cache %4, CPU loop %5")
		    .arg(lines)
		    .arg(BranchName(branch))
		    .arg(stats.normalLinesSent)
		    .arg(stats.normalLinesFromCache)
		    .arg(stats.normalLinesCpuLoop);
	}

	//! Number of GL vertex attributes that read from the RAM array of the points of 'cloud' (no GPU buffer bound)
	/** GL keeps the pointer and the buffer binding of each vertex attribute after a draw (no vertex array object in a
	    2.1 context). The DrawNormals program reads the positions through one attribute: from RAM (the address of the
	    first point, no buffer bound: 1) or from a GPU buffer (0).
	    It reads GL only, no count of the product: the same check runs on a tree that has no branch count (#63, red check).
	    The context of 'h' must be current.
	**/
	int AttributesReadingPointsFromRam(GLTestHarness& h, const ccPointCloud& cloud)
	{
		QOpenGLFunctions_2_1* gl = h.gl();
		GLint                 n  = 0;
		gl->glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &n);
		const void* ram   = cloud.getPoint(0)->u;
		int         count = 0;
		for (GLint i = 0; i < n; ++i)
		{
			GLvoid* pointer = nullptr;
			GLint   buffer  = 0;
			gl->glGetVertexAttribPointerv(static_cast<GLuint>(i), GL_VERTEX_ATTRIB_ARRAY_POINTER, &pointer);
			gl->glGetVertexAttribiv(static_cast<GLuint>(i), GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &buffer);
			if (buffer == 0 && pointer == ram)
			{
				++count;
			}
		}
		return count;
	}

	//! One frame: its image (null when the view rule or GL fails) and its counts
	struct Frame
	{
		QImage        image;
		ccGLDrawStats stats;
	};

	//! Draws 'frame' with the mesh GPU caches on, and the cloud GPU caches on or off ('cloudCache'), the view rule asserted
	/** The cloud cache off is the RAM reference of the lines: the same program, from the RAM arrays.
	    Each frame is a paint of view 1 of the process residency (B-3 reads the asks per paint).
	**/
	Frame Draw(GLTestHarness& h, ccHObject& frame, bool cloudCache)
	{
		constexpr std::uintptr_t View      = 1;
		ccGLMemoryResidency&     residency = ccGLProcessMemoryResidency();
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		ccGLCacheTestAccess::SetCloudCacheEnabled(cloudCache);
		Frame f;
		h.context().drawStats = &f.stats;
		residency.beginFrame(View);
		f.image = RenderWithViewRule(h, frame);
		residency.endFrame();
		residency.releaseRequested();
		h.context().drawStats = nullptr;
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		return f;
	}

	//! A flat grid mesh shown with its colors, its vertices cloud enabled and visible, the normals of the cloud as lines or not
	/** The grid is flattened to Z = 0, so no line hides under the grid. With Lines::All every vertex gets LineNormal;
	    with Lines::EverySecond (the half-lines scene) the odd vertices get EndOnNormal.
	    The frame holds the grid box grown by LineLength: the whole of every line is in the view.
	    No entity has a name: no PNG file. Members are destroyed in reverse order: the frame before the grid.
	**/
	struct Scene
	{
		MeshFixtures::Grid          grid;
		std::unique_ptr<FixedFrame> frame;
	};

	bool MakeScene(GLTestHarness& h, Scene& scene, bool lines, Lines lineSet = Lines::All)
	{
		MeshFixtures::Grid& grid = scene.grid;
		if (!MeshFixtures::MakeGrid(TriangleCount, grid) || !applyMode(*grid.mesh, h.context(), Mode::RGB))
		{
			return false;
		}
		grid.cloud->scale(1, 1, 0);
		for (unsigned i = 0; i < grid.cloud->size(); ++i)
		{
			grid.cloud->setPointNormal(i, (lineSet == Lines::All || i % 2 == 0) ? LineNormal : EndOnNormal);
		}
		grid.cloud->setNormalLength(LineLength);
		grid.mesh->setName(QString());
		grid.cloud->setName(QString());
		// applyMode disables the vertices cloud: the lines need it drawn
		grid.cloud->setEnabled(true);
		grid.cloud->setVisible(true);
		grid.cloud->showNormalsAsLines(lines);

		const ccBBox    box = grid.mesh->getOwnBB();
		const CCVector3 grow(LineLength, LineLength, LineLength);
		scene.frame         = std::make_unique<FixedFrame>(*grid.mesh, ccBBox(box.minCorner() - grow, box.maxCorner() + grow, true));
		return box.isValid() && box.getDiagVec().z == 0 && grid.cloud->hasNormals() && grid.cloud->normalsAreDrawn() == lines;
	}

	//! Draws the scene with the mesh GPU caches on, the view rule asserted on the frame (null image when it fails)
	QImage DrawCached(GLTestHarness& h, Scene& scene)
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		return RenderWithViewRule(h, *scene.frame);
	}

	//! A cloud of CloudCount points with its RGB colors shown and tilted normals, the normals as lines or not
	/** Normal i: (cos a, sin a, 1) normalized, a = 0.37 i radians: each line leans out of the view axis, in its own direction.
	    The frame holds the cloud box grown by LineLength. Members are destroyed in reverse order: the frame before the cloud.
	**/
	struct CloudScene
	{
		std::unique_ptr<ccPointCloud> cloud;
		std::unique_ptr<FixedFrame>   frame;
	};

	bool MakeCloudScene(CloudScene& scene, bool lines)
	{
		scene.cloud = CloudFixtures::MakeCloud(CloudCount);
		if (!scene.cloud)
		{
			return false;
		}
		ccPointCloud& cloud = *scene.cloud;
		for (unsigned i = 0; i < cloud.size(); ++i)
		{
			const double a = 0.37 * i;
			CCVector3    n(static_cast<PointCoordinateType>(std::cos(a)), static_cast<PointCoordinateType>(std::sin(a)), 1);
			n.normalize();
			cloud.setPointNormal(i, n);
		}
		cloud.showColors(true);
		cloud.setNormalLength(LineLength);
		cloud.showNormalsAsLines(lines);

		const ccBBox    box = cloud.getOwnBB();
		const CCVector3 grow(LineLength, LineLength, LineLength);
		scene.frame         = std::make_unique<FixedFrame>(cloud, ccBBox(box.minCorner() - grow, box.maxCorner() + grow, true));
		return box.isValid() && cloud.hasNormals() && cloud.normalsAreDrawn() == lines;
	}

	//! Sets the shader folder of qCC_db for its life, then gives back the folder of the harness (GLTestHarness::ShaderDir)
	/** The DrawNormals program and its failure flag are released at both ends: each end builds the program again. **/
	class ShaderFolder
	{
	  public:
		explicit ShaderFolder(const QString& folder)
		{
			ccPointCloud::ReleaseShaders();
			ccPointCloud::SetShaderPath(folder);
		}
		~ShaderFolder()
		{
			ccPointCloud::ReleaseShaders();
			ccPointCloud::SetShaderPath(GLTestHarness::ShaderDir());
		}
		ShaderFolder(const ShaderFolder&)            = delete;
		ShaderFolder& operator=(const ShaderFolder&) = delete;
	};

	//! Sets the limit of the process budget for its life, then puts the old limit back
	class BudgetLimit
	{
	  public:
		explicit BudgetLimit(std::uint64_t limit)
		    : m_old(ccGLProcessMemoryResidency().budget().limit())
		{
			ccGLProcessMemoryResidency().budget().setLimit(limit);
		}
		~BudgetLimit()
		{
			ccGLProcessMemoryResidency().budget().setLimit(m_old);
		}
		BudgetLimit(const BudgetLimit&)            = delete;
		BudgetLimit& operator=(const BudgetLimit&) = delete;

	  private:
		std::uint64_t m_old;
	};
} // namespace

class TestNormalLines : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init()
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		// the DrawNormals program and its failure flag are process statics: each test tries to build it again
		// (the harness of the test before released them with its context current; this release finds them null)
		ccPointCloud::ReleaseShaders();
	}

	void cleanup()
	{
		ccLog::RegisterInstance(nullptr);
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	}

	//! The lines on a cached mesh: no GL error, no display program warning, one line per vertex
	void linesOnCachedMeshNoGLError()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));

		// the errors of the setup are not the draw's
		while (h.gl()->glGetError() != GL_NO_ERROR)
		{
		}

		WarningCounter displayProgramWarnings{QString::fromLatin1(DisplayProgramWarningStart)};
		ccGLDrawStats  stats;
		h.context().drawStats = &stats;
		const QImage image    = DrawCached(h, scene);
		h.context().drawStats = nullptr;
		QVERIFY2(!image.isNull(), "view rule or GL failed");

		QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
		QCOMPARE(displayProgramWarnings.count, 0);
		QCOMPARE(stats.normalLinesSent, static_cast<std::uint64_t>(scene.grid.cloud->size()));
	}

	//! Which branch drew the lines: the DrawNormals program from the GPU cache of the cloud, with no load error
	/** The harness gives the shader folder of the source tree (GLTestHarness::ShaderDir), so the program builds.
	    The CPU branch logs one message (an error, or the no-geometry-shader message) when CreateProgramDrawNormals fails.
	**/
	void normalLinesBranchIsRecorded()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));

		bool  cpuBranch = false;
		Frame frame;
		{
			LogRecorder log;
			frame = Draw(h, *scene.frame, true);
			QVERIFY2(!frame.image.isNull(), "view rule or GL failed");
			cpuBranch = log.countLevel(ccLog::LOG_ERROR) > 0 || log.countPrefix(QString::fromLatin1(NoGeometryShaderStart)) > 0;
		}
		qInfo("normal lines: %s branch: sent %llu, from the cache %llu, CPU loop %llu",
		      cpuBranch ? "CPU" : "GPU",
		      static_cast<unsigned long long>(frame.stats.normalLinesSent),
		      static_cast<unsigned long long>(frame.stats.normalLinesFromCache),
		      static_cast<unsigned long long>(frame.stats.normalLinesCpuLoop));
		QVERIFY2(!cpuBranch, "the CPU branch drew the normal lines");
		const QString why = BranchMismatch(frame.stats, Branch::Cache, scene.grid.cloud->size());
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! The lines on the vertices do not send the mesh off the cached path (first draw builds, second reuses)
	void meshStaysCached()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));

		QVERIFY2(!DrawCached(h, scene).isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY2(!DrawCached(h, scene).isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
	}

	//! The lines show: at least MinFullLinePixels pixels, and clearly more than every second line changes (LineShareRatio)
	/** The half-lines reference is a second scene in which every odd vertex has EndOnNormal. **/
	void linesAreDrawn()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}

		// pixels that the lines of a scene change: lines off, then lines on, both on the cached path
		const auto LinePixels = [&h](Lines lineSet, int& differing)
		{
			differing = -1;
			Scene scene;
			QVERIFY(MakeScene(h, scene, false, lineSet));
			const QImage imageOff = DrawCached(h, scene);
			QVERIFY2(!imageOff.isNull(), "view rule or GL failed");
			QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);

			scene.grid.cloud->showNormalsAsLines(true);
			QVERIFY(scene.grid.cloud->normalsAreDrawn());
			const QImage imageOn = DrawCached(h, scene);
			QVERIFY2(!imageOn.isNull(), "view rule or GL failed");
			QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);

			differing = DifferingPixels(imageOn, imageOff);
		};

		int full = -1;
		LinePixels(Lines::All, full);
		if (QTest::currentTestFailed())
		{
			return;
		}
		int half = -1;
		LinePixels(Lines::EverySecond, half);
		if (QTest::currentTestFailed())
		{
			return;
		}

		qInfo("linesAreDrawn: all lines %d pixels, every second line %d pixels (ratio %.2f, rule >= %.2f)",
		      full,
		      half,
		      half > 0 ? static_cast<double>(full) / half : 0.0,
		      LineShareRatio);
		QVERIFY2(half > 0, "the half-lines reference draws no line");
		QVERIFY2(full >= MinFullLinePixels, qPrintable(QString("all lines %1 pixels, floor %2").arg(full).arg(MinFullLinePixels)));
		QVERIFY2(full >= LineShareRatio * half, qPrintable(QString("all lines %1 pixels, every second line %2 pixels").arg(full).arg(half)));
	}

	//! T3 on a cloud: the GPU lines, the RAM lines, and the GPU lines after a release and a rebuild: 0 differing pixels
	/** Positive control: the lines change the picture (lines off differs), so an equal picture is not an empty one. **/
	void gpuLinesEqualRamLinesCloud()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		const Frame gpu = Draw(h, *scene.frame, true);
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QString why = BranchMismatch(gpu.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(cloud.glCache().entryCount(Kind::NormalVector), static_cast<std::size_t>(CloudCount));

		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Old);
		why = BranchMismatch(ram.stats, Branch::RamProgram, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		cloud.releaseGLCache();
		const Frame rebuilt = Draw(h, *scene.frame, true);
		QVERIFY2(!rebuilt.image.isNull(), "view rule or GL failed");
		why = BranchMismatch(rebuilt.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		QCOMPARE(DifferingPixels(gpu.image, ram.image), 0);
		QCOMPARE(DifferingPixels(rebuilt.image, gpu.image), 0);

		// positive control
		cloud.showNormalsAsLines(false);
		const Frame off = Draw(h, *scene.frame, true);
		QVERIFY2(!off.image.isNull(), "view rule or GL failed");
		const int linePixels = DifferingPixels(gpu.image, off.image);
		qInfo("gpuLinesEqualRamLinesCloud: the lines change %d pixels", linePixels);
		QVERIFY(linePixels > 1000);
	}

	//! T3 on the vertices of a cached mesh: the GPU lines, the RAM lines, the GPU lines after a rebuild: 0 differing pixels
	void gpuLinesEqualRamLinesMeshVertices()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));
		ccPointCloud&  cloud = *scene.grid.cloud;
		const unsigned n     = cloud.size();

		const Frame gpu = Draw(h, *scene.frame, true);
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QString why = BranchMismatch(gpu.stats, Branch::Cache, n);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
		why = BranchMismatch(ram.stats, Branch::RamProgram, n);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		cloud.releaseGLCache();
		const Frame rebuilt = Draw(h, *scene.frame, true);
		QVERIFY2(!rebuilt.image.isNull(), "view rule or GL failed");
		why = BranchMismatch(rebuilt.stats, Branch::Cache, n);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		QCOMPARE(DifferingPixels(gpu.image, ram.image), 0);
		QCOMPARE(DifferingPixels(rebuilt.image, gpu.image), 0);

		// positive control
		cloud.showNormalsAsLines(false);
		const Frame off = Draw(h, *scene.frame, true);
		QVERIFY2(!off.image.isNull(), "view rule or GL failed");
		QVERIFY(DifferingPixels(gpu.image, off.image) >= MinFullLinePixels);
	}

	// ---- #63, tests seen failing on the code before the fix (ab78cd3a) ----
	// They read only what that code also has: the vertex attribute state of GL after a draw, byteCount() of the cloud
	// GPU cache, normalLinesSent, lastDrawPath and the log. No branch count, no Kind::NormalVector.

	//! Control of AttributesReadingPointsFromRam: with the cloud cache off, the DrawNormals program reads the points from RAM
	/** It shows that the check sees a RAM draw, and that the program builds (no log error: the CPU loop did not draw). **/
	void ramLinesReadThePointsFromRam()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		// before any draw: no attribute points at the RAM array
		QCOMPARE(AttributesReadingPointsFromRam(h, cloud), 0);

		Frame ram;
		int   errors = 0;
		{
			LogRecorder log;
			ram    = Draw(h, *scene.frame, false);
			errors = log.countLevel(ccLog::LOG_ERROR) + log.countPrefix(QString::fromLatin1(NoGeometryShaderStart));
		}
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");
		QCOMPARE(errors, 0);
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Old);
		QCOMPARE(ram.stats.normalLinesSent, std::uint64_t(CloudCount));
		QCOMPARE(AttributesReadingPointsFromRam(h, cloud), 1);
	}

	//! The lines of a cloud on its cached path read no RAM array, and the picture equals the RAM picture
	void cachedCloudLinesReadNoRamArray()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		Frame gpu;
		int   errors = 0;
		{
			LogRecorder log;
			gpu    = Draw(h, *scene.frame, true);
			errors = log.countLevel(ccLog::LOG_ERROR) + log.countPrefix(QString::fromLatin1(NoGeometryShaderStart));
		}
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		QCOMPARE(errors, 0); // the DrawNormals program built: the CPU loop (no vertex attribute at all) did not draw
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QCOMPARE(gpu.stats.normalLinesSent, std::uint64_t(CloudCount));
		const int ramReads = AttributesReadingPointsFromRam(h, cloud);
		QVERIFY2(ramReads == 0,
		         qPrintable(QString("the normal lines of a cloud on its cached path read the points from RAM (%1 vertex attribute points at the RAM array)").arg(ramReads)));

		// positive control in this scene: the RAM lines are seen, and they give the same picture
		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Old);
		QCOMPARE(ram.stats.normalLinesSent, std::uint64_t(CloudCount));
		QCOMPARE(AttributesReadingPointsFromRam(h, cloud), 1);
		QCOMPARE(DifferingPixels(gpu.image, ram.image), 0);

		// positive control: the lines change the picture
		cloud.showNormalsAsLines(false);
		const Frame off = Draw(h, *scene.frame, true);
		QVERIFY2(!off.image.isNull(), "view rule or GL failed");
		QVERIFY(DifferingPixels(gpu.image, off.image) > 1000);
	}

	//! The lines on the vertices of a cached mesh read no RAM array (the scene of the ticket)
	void cachedMeshVertexLinesReadNoRamArray()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));
		ccPointCloud&  cloud = *scene.grid.cloud;
		const unsigned n     = cloud.size();

		Frame gpu;
		int   errors = 0;
		{
			LogRecorder log;
			gpu    = Draw(h, *scene.frame, true);
			errors = log.countLevel(ccLog::LOG_ERROR) + log.countPrefix(QString::fromLatin1(NoGeometryShaderStart));
		}
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		QCOMPARE(errors, 0);
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QCOMPARE(gpu.stats.normalLinesSent, std::uint64_t(n));
		const int ramReads = AttributesReadingPointsFromRam(h, cloud);
		QVERIFY2(ramReads == 0,
		         qPrintable(QString("the normal lines on the vertices of a cached mesh read the points from RAM (%1 vertex attribute points at the RAM array)").arg(ramReads)));

		// positive control in this scene: the RAM lines are seen (the draw of the mesh does not hide them), same picture
		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(ram.stats.normalLinesSent, std::uint64_t(n));
		QCOMPARE(AttributesReadingPointsFromRam(h, cloud), 1);
		QCOMPARE(DifferingPixels(gpu.image, ram.image), 0);

		// positive control: the lines change the picture
		cloud.showNormalsAsLines(false);
		const Frame off = Draw(h, *scene.frame, true);
		QVERIFY2(!off.image.isNull(), "view rule or GL failed");
		QVERIFY(DifferingPixels(gpu.image, off.image) >= MinFullLinePixels);
	}

	//! With the lines shown, the GPU cache of the cloud holds 3 more coordinates per point (the normal vectors)
	/** Expected bytes from the scene: CloudCount points, 3 coordinates and 4 colour bytes each; then 3 coordinates more. **/
	void normalVectorsAreInTheGpuCache()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, false));
		ccPointCloud&        cloud = *scene.cloud;
		ccPointCloudGLCache& cache = cloud.glCache();

		// lines off: positions and colours
		const Frame off = Draw(h, *scene.frame, true);
		QVERIFY2(!off.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QCOMPARE(off.stats.normalLinesSent, std::uint64_t(0));
		QCOMPARE(cache.byteCount(), static_cast<std::size_t>(CloudCount) * (sizeof(CCVector3) + 4));

		// lines on: the bytes of 3 coordinates per point more
		cloud.showNormalsAsLines(true);
		const Frame on = Draw(h, *scene.frame, true);
		QVERIFY2(!on.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QCOMPARE(on.stats.normalLinesSent, std::uint64_t(CloudCount));
		QCOMPARE(cache.byteCount(), static_cast<std::size_t>(CloudCount) * (sizeof(CCVector3) + 4 + sizeof(CCVector3)));
	}

	//! T4: one normal changes (through normalsHaveChanged): the next GPU frame shows it, and equals the RAM lines
	void changeOneNormalNextFrame()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		const Frame before = Draw(h, *scene.frame, true);
		QVERIFY2(!before.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.glCache().rebuildCount(Kind::NormalVector), 1u);

		// point 0 gets the opposite direction in X and Y: its line moves to the other side of the point
		const CCVector3 old = cloud.getPointNormal(0);
		CCVector3       turned(-old.x, -old.y, old.z);
		cloud.setPointNormal(0, turned);
		cloud.normalsHaveChanged();

		const Frame after = Draw(h, *scene.frame, true);
		QVERIFY2(!after.image.isNull(), "view rule or GL failed");
		const QString why = BranchMismatch(after.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(cloud.glCache().rebuildCount(Kind::NormalVector), 2u);
		QCOMPARE(cloud.glCache().rebuildCount(Kind::Position), 1u);

		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");

		QVERIFY2(DifferingPixels(after.image, before.image) > 0, "the change does not show");
		QCOMPARE(DifferingPixels(after.image, ram.image), 0);
	}

	//! T4: the line length changes: the next GPU frame shows it, and equals the RAM lines
	void changeLengthNextFrame()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		const Frame before = Draw(h, *scene.frame, true);
		QVERIFY2(!before.image.isNull(), "view rule or GL failed");

		cloud.setNormalLength(LineLength / 2);
		const Frame after = Draw(h, *scene.frame, true);
		QVERIFY2(!after.image.isNull(), "view rule or GL failed");
		const QString why = BranchMismatch(after.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		// a uniform: no buffer is built again
		QCOMPARE(cloud.glCache().rebuildCount(Kind::NormalVector), 1u);

		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");

		QVERIFY2(DifferingPixels(after.image, before.image) > 0, "the change does not show");
		QCOMPARE(DifferingPixels(after.image, ram.image), 0);
	}

	//! T4: the line colour changes: the next GPU frame shows it, and equals the RAM lines
	void changeColourNextFrame()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;
		cloud.setNormalLineColor(ccPointCloud::YELLOW);

		const Frame before = Draw(h, *scene.frame, true);
		QVERIFY2(!before.image.isNull(), "view rule or GL failed");

		cloud.setNormalLineColor(ccPointCloud::BLUE);
		const Frame after = Draw(h, *scene.frame, true);
		QVERIFY2(!after.image.isNull(), "view rule or GL failed");
		const QString why = BranchMismatch(after.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const Frame ram = Draw(h, *scene.frame, false);
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");

		QVERIFY2(DifferingPixels(after.image, before.image) > 0, "the change does not show");
		QCOMPARE(DifferingPixels(after.image, ram.image), 0);
	}

	//! A cloud that the budget refuses draws its lines from RAM (the program), and the picture equals the GPU picture
	void refusedCloudDrawsLinesFromRam()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		const Frame gpu = Draw(h, *scene.frame, true);
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		QString why = BranchMismatch(gpu.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		Frame refused;
		bool  marked = false;
		{
			cloud.releaseGLCache();
			const BudgetLimit limit(1);
			refused = Draw(h, *scene.frame, true);
			// read under the low limit: room clears a mark of the budget
			marked = cloud.glCache().hasFailedMark();
		}
		QVERIFY2(!refused.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Old);
		QVERIFY(marked);
		QCOMPARE(cloud.glCache().byteCount(), std::size_t(0));
		why = BranchMismatch(refused.stats, Branch::RamProgram, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		QCOMPARE(DifferingPixels(refused.image, gpu.image), 0);
		cloud.releaseGLCache();
	}

	//! No DrawNormals program (a shader folder with no shader): the CPU loop draws every line; the picture equals the GPU
	//! picture, and the cloud asks for no NormalVector buffer ("Only when needed")
	void programRefusedUsesCpuLoop()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		Frame cpu;
		int   errors = 0;
		{
			const ShaderFolder noShaders(GLTestHarness::ShaderDir() + "/no-such-folder");
			LogRecorder        log;
			cpu    = Draw(h, *scene.frame, true);
			errors = log.countLevel(ccLog::LOG_ERROR);
		}
		QVERIFY2(!cpu.image.isNull(), "view rule or GL failed");
		QVERIFY2(errors > 0, "the program built with no shader file");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QString why = BranchMismatch(cpu.stats, Branch::CpuLoop, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(cloud.glCache().entryCount(Kind::NormalVector), std::size_t(0));
		QCOMPARE(cloud.glCache().rebuildCount(Kind::NormalVector), 0u);

		// the shader folder back: the GPU lines (the positive control of the branch counts)
		const Frame gpu = Draw(h, *scene.frame, true);
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		why = BranchMismatch(gpu.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const int differing = DifferingPixels(cpu.image, gpu.image);
		qInfo("programRefusedUsesCpuLoop: CPU loop against GPU lines: %d differing pixels", differing);
		QCOMPARE(differing, 0);
	}

	//! B-3 and "Only when needed": the NormalVector buffer is built only while the lines are shown; with the lines hidden it
	//! stays while the budget has room, and it goes alone (before the positions) when another holder needs the room
	void normalVectorKindBuiltOnlyWithLines()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, false));
		ccPointCloud&        cloud = *scene.cloud;
		ccPointCloudGLCache& cache = cloud.glCache();

		// lines off: no NormalVector buffer
		const Frame off = Draw(h, *scene.frame, true);
		QVERIFY2(!off.image.isNull(), "view rule or GL failed");
		QCOMPARE(cloud.lastDrawPath(), CloudDrawPath::Cached);
		QCOMPARE(cache.entryCount(Kind::Position), static_cast<std::size_t>(CloudCount));
		QCOMPARE(cache.entryCount(Kind::NormalVector), std::size_t(0));
		QCOMPARE(cache.rebuildCount(Kind::NormalVector), 0u);
		QCOMPARE(off.stats.normalLinesSent, std::uint64_t(0));

		// lines on: built once, with the bytes of 3 coordinates per point
		cloud.showNormalsAsLines(true);
		const Frame on = Draw(h, *scene.frame, true);
		QVERIFY2(!on.image.isNull(), "view rule or GL failed");
		QCOMPARE(cache.entryCount(Kind::NormalVector), static_cast<std::size_t>(CloudCount));
		QCOMPARE(cache.rebuildCount(Kind::NormalVector), 1u);
		QCOMPARE(cache.byteCount(), static_cast<std::size_t>(CloudCount) * (sizeof(CCVector3) + 4 + sizeof(CCVector3)));

		// lines off again: the buffer stays while the budget has room (no timed release)
		cloud.showNormalsAsLines(false);
		for (int i = 0; i < 3; ++i)
		{
			QVERIFY(!Draw(h, *scene.frame, true).image.isNull());
			QCOMPARE(cache.entryCount(Kind::NormalVector), static_cast<std::size_t>(CloudCount));
		}

		// a less important holder asks for the bytes of the normal vectors with no room: they go, the rest stays
		constexpr std::uintptr_t View        = 1;
		ccGLMemoryResidency&     residency   = ccGLProcessMemoryResidency();
		const std::uint64_t      vectorBytes = static_cast<std::uint64_t>(CloudCount) * sizeof(CCVector3);
		ccGLMemoryReservation    other(residency); // another object: a key of its own
		ccGLReserveResult        asked = ccGLReserveResult::Refused;
		{
			const BudgetLimit limit(residency.budget().inUse());
			residency.beginFrame(View);
			other.markDrawn(9, false);
			asked = other.reserveFor(vectorBytes);
			residency.endFrame();
			residency.releaseRequested();
		}
		QCOMPARE(asked, ccGLReserveResult::Evicting);
		QCOMPARE(cache.entryCount(Kind::NormalVector), std::size_t(0));
		QCOMPARE(cache.entryCount(Kind::Position), static_cast<std::size_t>(CloudCount));
		QCOMPARE(cache.rebuildCount(Kind::Position), 1u);
		QVERIFY(!cache.hasFailedMark());
		other.clear();
	}

	//! #182 (owner rule of #209): a normals table shorter than the cloud. Turning the lines on and normalsHaveChanged
	//! do not throw and read no missing entry (no GL). The lines stay on: a full table shows them again.
	/** Release and debug builds run it: the path reads no entry of the short table (getPointNormal asserts in debug). **/
	void shortNormalsTableDoesNotThrow()
	{
		ccPointCloud cloud{QString()};
		QVERIFY(cloud.reserve(10) && cloud.reserveTheNormsTable());
		for (unsigned i = 0; i < 6; ++i)
		{
			cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(i), 0, 0));
			cloud.addNorm(LineNormal);
		}
		for (unsigned i = 6; i < 10; ++i)
		{
			cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(i), 0, 0));
		}
		QVERIFY(cloud.hasNormals());
		QCOMPARE(cloud.normals()->size(), std::size_t(6));
		QVERIFY_THROWS_NO_EXCEPTION(cloud.showNormalsAsLines(true));
		QVERIFY(cloud.normalsAreDrawn());
		QVERIFY_THROWS_NO_EXCEPTION(cloud.normalsHaveChanged());
		QVERIFY(cloud.normalsAreDrawn());

		// a table that covers the points
		for (unsigned i = 6; i < 10; ++i)
		{
			cloud.addNorm(LineNormal);
		}
		QVERIFY_THROWS_NO_EXCEPTION(cloud.normalsHaveChanged());
		QVERIFY(cloud.normalsAreDrawn());
	}

	void shortNormalsTableDrawsNoLines_data()
	{
		QTest::addColumn<int>("branchValue");
		QTest::newRow("GPU cache") << static_cast<int>(Branch::Cache);
		QTest::newRow("RAM program") << static_cast<int>(Branch::RamProgram);
		QTest::newRow("CPU loop") << static_cast<int>(Branch::CpuLoop);
	}

	//! #182 (owner rule of #209): with a normals table one entry short, each branch draws the cloud as if its lines were
	//! hidden: no line, no exception, one warning, and the cloud stays on its draw path. A full table shows the lines again.
	/** The expectation is independent of the short table: the image of the same cloud with the lines off. **/
	void shortNormalsTableDrawsNoLines()
	{
		QFETCH(int, branchValue);
		const Branch branch = static_cast<Branch>(branchValue);
		const bool   cache  = branch != Branch::RamProgram;

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		std::unique_ptr<ShaderFolder> noShaders;
		if (branch == Branch::CpuLoop)
		{
			noShaders = std::make_unique<ShaderFolder>(GLTestHarness::ShaderDir() + "/no-such-folder");
		}
		const CloudDrawPath path = cache ? CloudDrawPath::Cached : CloudDrawPath::Old;

		// positive control: with the full table the branch draws every line
		const Frame full = Draw(h, *scene.frame, cache);
		QVERIFY2(!full.image.isNull(), "view rule or GL failed");
		QString why = BranchMismatch(full.stats, branch, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(cloud.lastDrawPath(), path);

		// the reference: the short table with the lines off
		cloud.normals()->resize(CloudCount - 1);
		cloud.showNormalsAsLines(false);
		const Frame hidden = Draw(h, *scene.frame, cache);
		QVERIFY2(!hidden.image.isNull(), "view rule or GL failed");
		QVERIFY(DifferingPixels(full.image, hidden.image) > 1000); // positive control: the lines are visible

		LogRecorder log;
		const auto  lineWarnings = [&log]()
		{
			return static_cast<int>(std::count_if(log.entries.begin(), log.entries.end(), [](const LogRecorder::Entry& e)
			                                      { return e.text.contains("is drawn without its normal lines"); }));
		};
		QVERIFY_THROWS_NO_EXCEPTION(cloud.showNormalsAsLines(true));
		QVERIFY(cloud.normalsAreDrawn());
		QVERIFY_THROWS_NO_EXCEPTION(cloud.normalsHaveChanged());
		for (int frame = 0; frame < 3; ++frame)
		{
			Frame f;
			QVERIFY_THROWS_NO_EXCEPTION(f = Draw(h, *scene.frame, cache));
			QVERIFY2(!f.image.isNull(), "view rule or GL failed");
			QCOMPARE(f.stats.normalLinesSent, std::uint64_t(0));
			QCOMPARE(cloud.lastDrawPath(), path);
			QCOMPARE(DifferingPixels(f.image, hidden.image), 0);
		}
		QCOMPARE(lineWarnings(), 1);
		QCOMPARE(log.countPrefix(QStringLiteral("[Cloud GPU cache]")), 0);

		// a full table again: the branch draws every line, with no new warning
		QVERIFY(cloud.resizeTheNormsTable());
		const Frame repaired = Draw(h, *scene.frame, cache);
		QVERIFY2(!repaired.image.isNull(), "view rule or GL failed");
		why = BranchMismatch(repaired.stats, branch, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QCOMPARE(lineWarnings(), 1);
	}

	//! Flow (#182): the lines are on, the normals are cleared (Edit > Normals > Clear), then a cloud with normals is
	//! merged in. The merge allocates the table while the cloud has points and no normal: no exception (no GL).
	void flowClearNormalsThenMerge()
	{
		std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(100);
		std::unique_ptr<ccPointCloud> added = CloudFixtures::MakeCloud(50);
		QVERIFY(cloud && added);
		cloud->showNormalsAsLines(true);
		QVERIFY(cloud->normalsAreDrawn());
		cloud->unallocateNorms();
		QVERIFY(!cloud->hasNormals());

		QVERIFY_THROWS_NO_EXCEPTION(*cloud += added.get());
		QCOMPARE(cloud->size(), 150u);
		QVERIFY(cloud->hasNormals());
		QCOMPARE(cloud->normals()->currentSize(), 150u);
		QVERIFY(cloud->normalsAreDrawn());
	}

	//! Flow (#182): the lines are on, then the normals are cleared: the next frames draw no line (the RAM copy of the
	//! cleared normals is not drawn), with no warning of the normals (no table is not a short table), and the cloud stays cached
	void flowClearNormalsDrawsNoLines()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		// positive control: the lines draw
		const Frame withLines = Draw(h, *scene.frame, true);
		QVERIFY2(!withLines.image.isNull(), "view rule or GL failed");
		const QString why = BranchMismatch(withLines.stats, Branch::Cache, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		cloud.unallocateNorms();

		LogRecorder log;
		for (const bool cache : {true, false})
		{
			Frame f;
			QVERIFY_THROWS_NO_EXCEPTION(f = Draw(h, *scene.frame, cache));
			QVERIFY2(!f.image.isNull(), "view rule or GL failed");
			QCOMPARE(f.stats.normalLinesSent, std::uint64_t(0));
			QCOMPARE(cloud.lastDrawPath(), cache ? CloudDrawPath::Cached : CloudDrawPath::Old);
		}
		// the old path of the harness warns of its VBOs (no display): not counted
		QString warnings;
		for (const LogRecorder::Entry& e : log.entries)
		{
			if (e.text.startsWith("[Cloud GPU cache]") || e.text.contains("normal"))
			{
				warnings += e.text + " | ";
			}
		}
		QVERIFY2(warnings.isEmpty(), qPrintable(warnings));
	}

	//! Flow (#182): a mesh with per-vertex and per-triangle normals is subdivided (Mesh > Subdivide). The new vertices
	//! get no normal: the vertices of the result can have less normals than points. Turning their lines on does not throw (no GL).
	/** ccMesh::subdivide ends with ccPointCloud::shrinkToFit, which gives every table one entry per point only when
	    the cloud has more capacity than points. This mesh ends the subdivision with as many points as capacity:
	    49 vertices, capacity 49 + 50 at the first new vertex, then 15 triangles with 3 new vertices each, one with 2
	    (it shares an edge with the triangle before it) and one with 3: 50 new vertices.
	**/
	void flowSubdivideMeshVertices()
	{
		constexpr unsigned VertexCount = 49;
		ccPointCloud*      cloud       = new ccPointCloud(QString());
		ccMesh             mesh(cloud);
		mesh.addChild(cloud);
		QVERIFY(cloud->reserve(VertexCount) && cloud->reserveTheNormsTable() && mesh.reserve(17));
		const auto addVertex = [cloud](unsigned x, unsigned y)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(x), static_cast<PointCoordinateType>(y), 0));
			cloud->addNorm(LineNormal);
			return cloud->size() - 1;
		};
		// triangles of area 0.5; triangle 15 shares the edge (b, c) of triangle 14
		unsigned lastB = 0;
		unsigned lastC = 0;
		for (unsigned k = 0; k < 17; ++k)
		{
			if (k == 15)
			{
				mesh.addTriangle(lastB, addVertex(3 * 14 + 1, 1), lastC);
				continue;
			}
			const unsigned a = addVertex(3 * k, 0);
			lastB            = addVertex(3 * k + 1, 0);
			lastC            = addVertex(3 * k, 1);
			mesh.addTriangle(a, lastB, lastC);
		}
		QCOMPARE(cloud->size(), VertexCount);
		QVERIFY(mesh.computePerTriangleNormals());
		QVERIFY(cloud->hasNormals() && mesh.hasTriNormals());

		// one level: each triangle gives 4 triangles of area 0.125
		std::unique_ptr<ccMesh> result(mesh.subdivide(static_cast<PointCoordinateType>(0.2)));
		QVERIFY(result);
		QVERIFY(result->getAssociatedCloud() && result->getAssociatedCloud()->isA(CC_TYPES::POINT_CLOUD));
		ccPointCloud& vertices = *static_cast<ccPointCloud*>(result->getAssociatedCloud());
		QCOMPARE(vertices.size(), VertexCount + 50);
		QVERIFY(vertices.hasNormals());
		// the flow: the table is short. When the flow keeps the table full (a follow-up of #182), this line goes
		QCOMPARE(vertices.normals()->currentSize(), VertexCount);

		QVERIFY_THROWS_NO_EXCEPTION(vertices.showNormalsAsLines(true));
		QVERIFY(vertices.normalsAreDrawn());
		QVERIFY_THROWS_NO_EXCEPTION(vertices.normalsHaveChanged());
	}

	//! Flow (#182): a cloud is merged into a cloud whose lines are on. The RAM copy of the normals had one entry per
	//! point of before the merge: the RAM lines draw one line per point after it, and equal the GPU lines
	/** Last of the #182 tests: before the fix the RAM program read past the end of the copy. **/
	void flowMergeWithLinesOn()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		CloudScene scene;
		QVERIFY(MakeCloudScene(scene, true));
		ccPointCloud& cloud = *scene.cloud;

		const Frame alone = Draw(h, *scene.frame, false);
		QVERIFY2(!alone.image.isNull(), "view rule or GL failed");
		QString why = BranchMismatch(alone.stats, Branch::RamProgram, CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		// the added cloud: the same points, with the normals of the fixture (other directions)
		std::unique_ptr<ccPointCloud> added = CloudFixtures::MakeCloud(CloudCount);
		QVERIFY(added);
		cloud += added.get();
		QCOMPARE(cloud.size(), 2 * CloudCount);
		QCOMPARE(cloud.normals()->currentSize(), 2 * CloudCount);

		Frame ram;
		QVERIFY_THROWS_NO_EXCEPTION(ram = Draw(h, *scene.frame, false));
		QVERIFY2(!ram.image.isNull(), "view rule or GL failed");
		why = BranchMismatch(ram.stats, Branch::RamProgram, 2 * CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const Frame gpu = Draw(h, *scene.frame, true);
		QVERIFY2(!gpu.image.isNull(), "view rule or GL failed");
		why = BranchMismatch(gpu.stats, Branch::Cache, 2 * CloudCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		QCOMPARE(DifferingPixels(ram.image, gpu.image), 0);
		QVERIFY(DifferingPixels(ram.image, alone.image) > 0); // positive control: the lines of the added points show
	}
};

QTEST_MAIN(TestNormalLines)
#include "TestNormalLines.moc"
