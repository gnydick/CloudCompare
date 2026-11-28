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

// Point cloud draw from the whole-cloud GPU cache (#67): full draw, decimated draw and entity picking.
// Each image test compares the cached image with the image of the old path (the cache switch off),
// pixel by pixel (picture-equality rule), with the view rule asserted on each render (RenderWithViewRule).

// qCC_db
#include <ccChunk.h>
#include <ccGLBufferSlot.h>
#include <ccGLDrawStats.h>
#include <ccLog.h>
#include <ccMeshGLCacheRelease.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>
#include <ccScalarField.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLTestHarness.h"
#include "StubDisplay.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;

	using DrawPath = ccPointCloud::DrawPath;
	using Kind     = ccCloudBufferKind;

	//! Display modes of a cloud
	enum class CloudMode
	{
		NoColor,
		RGB,
		SF,
		SFHidden,      //!< the SF with hidden values (below the middle of the range, grey display off)
		NormalsLight,  //!< the normals, with the light on
		ColorOverride, //!< the RGB shown, with a temporary color
		Picking,       //!< entity picking (the RGB shown: the picking drops it)
		PointSize5,    //!< the RGB, points of 5 pixels
		ClipPlane,     //!< the RGB, one clip plane through the box centre
		GLTransform    //!< the RGB, a rotation of 30 degrees about Z through the box centre
	};

	const CloudMode AllModes[] = {CloudMode::NoColor,
	                              CloudMode::RGB,
	                              CloudMode::SF,
	                              CloudMode::SFHidden,
	                              CloudMode::NormalsLight,
	                              CloudMode::ColorOverride,
	                              CloudMode::Picking,
	                              CloudMode::PointSize5,
	                              CloudMode::ClipPlane,
	                              CloudMode::GLTransform};

	const char* ModeName(CloudMode mode)
	{
		switch (mode)
		{
		case CloudMode::NoColor:
			return "NoColor";
		case CloudMode::RGB:
			return "RGB";
		case CloudMode::SF:
			return "SF";
		case CloudMode::SFHidden:
			return "SFHidden";
		case CloudMode::NormalsLight:
			return "NormalsLight";
		case CloudMode::ColorOverride:
			return "ColorOverride";
		case CloudMode::Picking:
			return "Picking";
		case CloudMode::PointSize5:
			return "PointSize5";
		case CloudMode::ClipPlane:
			return "ClipPlane";
		case CloudMode::GLTransform:
			return "GLTransform";
		}
		return "Unknown";
	}

	//! A cloud with points, RGB colors, normals and one SF (displayed), nothing shown
	/** The points spread over a box of 10 x 10 x 1 (deterministic), so the points land all over the image.
	    No name: no PNG file.
	    \return null if an allocation fails
	**/
	std::unique_ptr<ccPointCloud> MakeCloud(unsigned count)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable() || !cloud->reserveTheNormsTable())
		{
			return nullptr;
		}
		std::uint32_t state = 12345u;
		auto          next  = [&state]()
		{
			state = state * 1664525u + 1013904223u;
			return static_cast<double>(state >> 8) / static_cast<double>(1u << 24);
		};
		for (unsigned i = 0; i < count; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(10.0 * next()),
			                          static_cast<PointCoordinateType>(10.0 * next()),
			                          static_cast<PointCoordinateType>(next())));
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), static_cast<ColorCompType>(i % 251), static_cast<ColorCompType>(255 - i % 200)));
			CCVector3 n(static_cast<PointCoordinateType>(next() - 0.5), static_cast<PointCoordinateType>(next() - 0.5), 1);
			n.normalize();
			cloud->addNorm(n);
		}
		const int index = cloud->addScalarField("sf");
		if (index < 0)
		{
			return nullptr;
		}
		ccScalarField::Shared sf = cloud->getCCScalarField(index);
		for (unsigned i = 0; i < count; ++i)
		{
			sf->setValue(i, static_cast<ScalarType>((i * 7919u) % 1000u));
		}
		sf->computeMinAndMax();
		cloud->setCurrentDisplayedScalarField(index);
		return cloud;
	}

	//! Sets the display state of the cloud and the flags of the context for one mode
	/** \return false when the mode cannot be set (the SF does not have hidden values)
	 **/
	bool ApplyMode(ccPointCloud& cloud, CC_DRAW_CONTEXT& ctx, CloudMode mode)
	{
		ctx.drawingFlags = CC_DRAW_3D;
		ctx.entityPicking.reset();

		const CCVector3 center = cloud.getOwnBB().getCenter();
		switch (mode)
		{
		case CloudMode::NoColor:
			return true;
		case CloudMode::RGB:
			cloud.showColors(true);
			return true;
		case CloudMode::SF:
			cloud.showSF(true);
			return !cloud.getCurrentDisplayedScalarField()->mayHaveHiddenValues();
		case CloudMode::SFHidden:
		{
			cloud.showSF(true);
			ccScalarField& sf = *cloud.getCurrentDisplayedScalarField();
			sf.showNaNValuesInGrey(false);
			sf.setMinDisplayed(sf.displayRange().min() + (sf.displayRange().max() - sf.displayRange().min()) / 2);
			return sf.mayHaveHiddenValues();
		}
		case CloudMode::NormalsLight:
			cloud.showNormals(true);
			ctx.drawingFlags |= CC_LIGHT_ENABLED;
			return true;
		case CloudMode::ColorOverride:
			cloud.showColors(true);
			cloud.setTempColor(ccColor::Rgba(255, 128, 0, 255), true);
			return true;
		case CloudMode::Picking:
			cloud.showColors(true);
			ctx.drawingFlags |= CC_ENTITY_PICKING;
			return true;
		case CloudMode::PointSize5:
			cloud.showColors(true);
			cloud.setPointSize(5);
			return true;
		case CloudMode::ClipPlane:
		{
			// keeps the half of the box where x + y is above the value at the center
			cloud.showColors(true);
			ccClipPlane plane;
			plane.equation = Tuple4Tpl<double>(1.0, 1.0, 0.0, -(static_cast<double>(center.x) + center.y));
			return cloud.addClipPlanes(plane);
		}
		case CloudMode::GLTransform:
		{
			cloud.showColors(true);
			ccGLMatrix rotation;
			rotation.initFromParameters(static_cast<float>(M_PI / 6.0), CCVector3(0, 0, 1), CCVector3(0, 0, 0));
			rotation.setTranslation(center - rotation * center);
			cloud.setGLTransformation(rotation);
			return true;
		}
		}
		return false;
	}

	//! Draws the cloud with the cache switch on or off (the view rule asserted: null image when it fails)
	/** The picking table is reset first, so the picking color is the same on each render. **/
	QImage Render(GLTestHarness& h, ccPointCloud& cloud, bool cacheEnabled)
	{
		ccPointCloud::SetGLCacheEnabled(cacheEnabled);
		h.context().entityPicking.reset();
		return RenderWithViewRule(h, cloud);
	}

	//! Number of enabled generic attribute arrays (the program uses 0 to 5)
	int EnabledAttributeArrays(GLTestHarness& h)
	{
		int enabled = 0;
		for (GLuint i = 0; i < 6; ++i)
		{
			GLint state = 0;
			h.gl()->glGetVertexAttribiv(i, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &state);
			enabled += (state != 0 ? 1 : 0);
		}
		return enabled;
	}

	//! Empty when the GL state after a cloud draw is clean (bindings 0, no attribute array, no GL error)
	QString GLStateAfterDraw(GLTestHarness& h)
	{
		if (h.arrayBufferBinding() != 0 || h.elementArrayBufferBinding() != 0)
		{
			return QString("bindings: array %1, element %2").arg(h.arrayBufferBinding()).arg(h.elementArrayBufferBinding());
		}
		const int arrays = EnabledAttributeArrays(h);
		if (arrays != 0)
		{
			return QString("%1 attribute arrays enabled").arg(arrays);
		}
		const GLenum error = h.gl()->glGetError();
		if (error != GL_NO_ERROR)
		{
			return QString("GL error 0x%1").arg(error, 0, 16);
		}
		return QString();
	}

	//! Number of points that a decimated draw sends: floor(block size / step) for each block of 65,536
	std::uint64_t DecimatedPointCount(unsigned count, unsigned decimStep)
	{
		std::uint64_t total = 0;
		for (unsigned start = 0; start < count; start += ccChunk::SIZE)
		{
			const unsigned block = std::min<unsigned>(ccChunk::SIZE, count - start);
			total += block / decimStep;
		}
		return total;
	}

	//! Number of blocks of 65,536 of a cloud
	std::uint64_t BlockCount(unsigned count)
	{
		return (static_cast<std::uint64_t>(count) + ccChunk::SIZE - 1) / ccChunk::SIZE;
	}

	//! Sets the context so that drawMeOnly draws one point in 'decimStep' (level 0 of an LOD pass, no index map)
	/** decimStep = ceil(count / minLODPointCount). The second stereo pass never asks for an index map,
	    so the step is the same whatever the state of the LOD structure (its build starts on the first draw).
	**/
	void SetDecimation(CC_DRAW_CONTEXT& ctx, unsigned count, unsigned decimStep)
	{
		ctx.drawingFlags |= CC_LOD_ACTIVATED;
		ctx.decimateCloudOnMove = true;
		ctx.currentLODLevel     = 0;
		ctx.stereoPassIndex     = 1;
		// the smallest value that gives the step: count / minLOD lands in (decimStep - 1, decimStep]
		ctx.minLODPointCount = (count + decimStep - 1) / decimStep;
		while (static_cast<unsigned>(std::ceil(static_cast<float>(count) / ctx.minLODPointCount)) > decimStep)
		{
			++ctx.minLODPointCount;
		}
	}

	//! Counts the warnings of the cloud GPU cache
	class WarningCounter : public ccLog
	{
	  public:
		WarningCounter()
		{
			ccLog::RegisterInstance(this);
		}
		~WarningCounter() override
		{
			ccLog::RegisterInstance(nullptr);
		}

		void logMessage(const Message& message) override
		{
			if ((message.level & 7) == LOG_WARNING && message.text.startsWith(QLatin1String("[Cloud GPU cache]")))
			{
				++cacheWarnings;
			}
		}

		int cacheWarnings = 0;
	};

	//! The release that a row of releaseThenRebuild makes
	enum class Release
	{
		SetDisplayOther,
		RemoveFromDisplay,
		ReleaseWalk
	};
} // namespace

Q_DECLARE_METATYPE(CloudMode)
Q_DECLARE_METATYPE(Release)

class TestCloudCachedDraw : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void imageCompareCanFail();
	void cachedEqualsOld_data();
	void cachedEqualsOld();
	void fullDrawIssuesOneCall();
	void secondDrawUploadsNothing_data();
	void secondDrawUploadsNothing();
	void sfCloudBuildsNoColorBuffer();
	void decimatedEqualsOld_data();
	void decimatedEqualsOld();
	void releaseThenRebuild_data();
	void releaseThenRebuild();
	void cacheAndVboSetNeverBothHold();
	void enteringDrawFreesVBOsBeforeBuild();
	void shortSourceDrawsWithoutIt();
	void allocationFailureBuildsVBOsOnce();
	void failureDrawsOldPath();
	void destructorFreesBuffers();
	void visibilityTableUsesOldPath();
};

void TestCloudCachedDraw::cleanup()
{
	ccPointCloud::SetGLCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::onAllocate         = nullptr;
}

void TestCloudCachedDraw::imageCompareCanFail()
{
	// positive control of the image tests: two modes of one cloud give images that differ
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud(1000);
	QVERIFY(cloud);
	const QImage noColor = Render(h, *cloud, false);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	const QImage rgb = Render(h, *cloud, false);
	QVERIFY(!noColor.isNull() && !rgb.isNull());
	QVERIFY(DifferingPixels(noColor, rgb) > 0);
}

void TestCloudCachedDraw::cachedEqualsOld_data()
{
	QTest::addColumn<CloudMode>("mode");
	QTest::addColumn<unsigned>("count");
	for (CloudMode mode : AllModes)
	{
		for (unsigned count : {1u, 65536u, 65537u, 300000u})
		{
			QTest::newRow(QString("%1/%2").arg(ModeName(mode)).arg(count).toLatin1().constData()) << mode << count;
		}
	}
}

void TestCloudCachedDraw::cachedEqualsOld()
{
	QFETCH(CloudMode, mode);
	QFETCH(unsigned, count);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud(count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), mode));

	const QImage old = Render(h, *cloud, false);
	QVERIFY2(!old.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	if (count > 1)
	{
		QVERIFY(GLTestHarness::DrawnFraction(old) > 0.0);
	}

	const QImage cached = Render(h, *cloud, true);
	QVERIFY2(!cached.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(GLStateAfterDraw(h), QString());
	QCOMPARE(DifferingPixels(cached, old), 0);
}

void TestCloudCachedDraw::fullDrawIssuesOneCall()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 300000;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));

	ccGLDrawStats oldStats;
	h.context().drawStats = &oldStats;
	QVERIFY(!Render(h, *cloud, false).isNull());
	ccGLDrawStats cachedStats;
	h.context().drawStats = &cachedStats;
	QVERIFY(!Render(h, *cloud, true).isNull());
	h.context().drawStats = nullptr;

	QCOMPARE(oldStats.cloudDrawCalls, std::uint64_t(5));
	QCOMPARE(cachedStats.cloudDrawCalls, std::uint64_t(1));
	QCOMPARE(cachedStats.pointsSent, std::uint64_t(Count));
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
}

void TestCloudCachedDraw::secondDrawUploadsNothing_data()
{
	QTest::addColumn<CloudMode>("mode");
	for (CloudMode mode : AllModes)
	{
		QTest::newRow(ModeName(mode)) << mode;
	}
}

void TestCloudCachedDraw::secondDrawUploadsNothing()
{
	QFETCH(CloudMode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 70000; // two blocks
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), mode));

	ccGLDrawStats first;
	h.context().drawStats = &first;
	QVERIFY(!Render(h, *cloud, true).isNull());
	ccGLDrawStats second;
	h.context().drawStats = &second;
	QVERIFY(!Render(h, *cloud, true).isNull());
	h.context().drawStats = nullptr;

	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	// positive control: the first draw builds the positions at least
	QVERIFY(first.bytesBufferBuilds >= std::uint64_t(Count) * sizeof(CCVector3));
	QCOMPARE(first.bytesStreamUploads, std::uint64_t(0));
	QCOMPARE(second.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(second.bytesStreamUploads, std::uint64_t(0));
	QCOMPARE(second.cloudDrawCalls, std::uint64_t(1));
}

void TestCloudCachedDraw::sfCloudBuildsNoColorBuffer()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 70000;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::SF));
	cloud->showColors(true); // RGB and SF on: the SF is shown
	QVERIFY(cloud->hasColors());

	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	const ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.entryCount(Kind::Position), std::size_t(Count));
	QCOMPARE(cache.entryCount(Kind::SF), std::size_t(Count));
	QCOMPARE(cache.entryCount(Kind::Color), std::size_t(0));
	QCOMPARE(cache.entryCount(Kind::NormalIndex), std::size_t(0));
}

void TestCloudCachedDraw::decimatedEqualsOld_data()
{
	QTest::addColumn<unsigned>("decimStep");
	QTest::addColumn<CloudMode>("mode");
	for (unsigned step : {2u, 3u, 170u})
	{
		for (CloudMode mode : {CloudMode::RGB, CloudMode::SF, CloudMode::NormalsLight})
		{
			QTest::newRow(QString("%1/%2").arg(step).arg(ModeName(mode)).toLatin1().constData()) << step << mode;
		}
	}
}

void TestCloudCachedDraw::decimatedEqualsOld()
{
	QFETCH(unsigned, decimStep);
	QFETCH(CloudMode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 300000;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), mode));
	SetDecimation(h.context(), Count, decimStep);

	ccGLDrawStats oldStats;
	h.context().drawStats = &oldStats;
	const QImage old = Render(h, *cloud, false);
	ccGLDrawStats cachedStats;
	h.context().drawStats = &cachedStats;
	const QImage cached = Render(h, *cloud, true);
	h.context().drawStats = nullptr;

	QVERIFY2(!old.isNull() && !cached.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(old) > 0.0);
	// both paths draw one point in 'decimStep' of each block, one call per block
	QCOMPARE(oldStats.pointsSent, DecimatedPointCount(Count, decimStep));
	QCOMPARE(cachedStats.pointsSent, DecimatedPointCount(Count, decimStep));
	QCOMPARE(oldStats.cloudDrawCalls, BlockCount(Count));
	QCOMPARE(cachedStats.cloudDrawCalls, BlockCount(Count));
	QCOMPARE(cachedStats.bytesStreamUploads, std::uint64_t(0));
	QCOMPARE(GLStateAfterDraw(h), QString());
	QCOMPARE(DifferingPixels(cached, old), 0);
}

void TestCloudCachedDraw::releaseThenRebuild_data()
{
	QTest::addColumn<Release>("release");
	QTest::newRow("setDisplay(other)") << Release::SetDisplayOther;
	QTest::newRow("removeFromDisplay") << Release::RemoveFromDisplay;
	QTest::newRow("ccReleaseMeshGLCaches(root)") << Release::ReleaseWalk;
}

void TestCloudCachedDraw::releaseThenRebuild()
{
	QFETCH(Release, release);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay display;
	StubDisplay other;
	ccHObject   root("root");
	{
		std::unique_ptr<ccPointCloud> made = MakeCloud(70000);
		QVERIFY(made);
		QVERIFY(root.addChild(made.get()));
		made.release(); // the tree owns it
	}
	ccPointCloud* cloud = static_cast<ccPointCloud*>(root.getChild(0));
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::NormalsLight));
	cloud->showColors(true); // three kinds: positions, colors, normals
	cloud->setDisplay(&display);
	h.context().display = cloud->getDisplay(); // an entity draws only in its own display

	const QImage first = Render(h, *cloud, true);
	QVERIFY(!first.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	const Kind kinds[] = {Kind::Position, Kind::Color, Kind::NormalIndex};
	for (Kind kind : kinds)
	{
		QCOMPARE(cloud->glCache().rebuildCount(kind), 1u);
	}
	// positive control: a draw with no release builds nothing
	QVERIFY(Render(h, *cloud, true) == first);
	for (Kind kind : kinds)
	{
		QCOMPARE(cloud->glCache().rebuildCount(kind), 1u);
	}

	switch (release)
	{
	case Release::SetDisplayOther:
		cloud->setDisplay(&other);
		break;
	case Release::RemoveFromDisplay:
		cloud->removeFromDisplay(&display);
		break;
	case Release::ReleaseWalk:
		QCOMPARE(ccReleaseMeshGLCaches(&root), 0u); // no mesh in the tree
		break;
	}
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));

	h.context().display = cloud->getDisplay();
	const QImage next   = Render(h, *cloud, true);
	h.context().display = nullptr;
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(DifferingPixels(next, first), 0);
	for (Kind kind : kinds)
	{
		QCOMPARE(cloud->glCache().rebuildCount(kind), 2u);
	}
	QCOMPARE(cloud->glCache().rebuildCount(Kind::SF), 0u);
}

void TestCloudCachedDraw::cacheAndVboSetNeverBothHold()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// with a display, the old path builds the VBOs of the cloud (vboSet)
	StubDisplay                   display;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(70000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	cloud->setDisplay(&display);
	h.context().display = &display; // an entity draws only in its own display

	const QImage old = Render(h, *cloud, false);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QVERIFY(cloud->vboSize() > 0); // positive control: the old path holds VBOs
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));

	// entering the cached path releases the VBOs
	const QImage cached = Render(h, *cloud, true);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cloud->vboSize(), std::size_t(0));
	QVERIFY(cloud->glCache().byteCount() > 0);
	QCOMPARE(DifferingPixels(cached, old), 0);

	// leaving it releases the cache
	QVERIFY(Render(h, *cloud, false) == old);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));
	QVERIFY(cloud->vboSize() > 0);
	QCOMPARE(GLStateAfterDraw(h), QString());

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

void TestCloudCachedDraw::enteringDrawFreesVBOsBeforeBuild()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay                   display;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(70000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	cloud->setDisplay(&display);
	h.context().display = &display;

	QVERIFY(!Render(h, *cloud, false).isNull());
	QVERIFY(cloud->vboSize() > 0); // positive control: the old path holds VBOs

	// the size of the VBOs at the start of each buffer allocation of the cache
	std::vector<std::size_t> vboSizeAtAllocation;
	ccPointCloud*            observed   = cloud.get();
	ccGLBufferTestHooks::onAllocate     = [&vboSizeAtAllocation, observed]() { vboSizeAtAllocation.push_back(observed->vboSize()); };
	const QImage             cached     = Render(h, *cloud, true);
	ccGLBufferTestHooks::onAllocate     = nullptr;

	QVERIFY(!cached.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(vboSizeAtAllocation.size(), std::size_t(2)); // positions and colors
	for (std::size_t size : vboSizeAtAllocation)
	{
		QCOMPARE(size, std::size_t(0));
	}

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

void TestCloudCachedDraw::shortSourceDrawsWithoutIt()
{
	// getDrawingParameters drops a source with less entries than points: the draw never asks the cache for it,
	// so the cloud stays on the cached path without that attribute, with no warning (the cache test
	// TestCloudGLCache::shortSourceWarnsOnceOverFrames covers the refusal itself)
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned            Count = 70000;
	StubDisplay                   display;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::SF));
	cloud->setDisplay(&display);
	h.context().display = &display;

	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cloud->glCache().entryCount(Kind::SF), std::size_t(Count)); // positive control: the SF is shown

	QVERIFY(cloud->getCurrentDisplayedScalarField()->resizeSafe(Count - 1));
	WarningCounter warnings;
	const QImage   old = Render(h, *cloud, false);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	for (int frame = 0; frame < 3; ++frame)
	{
		const QImage cached = Render(h, *cloud, true);
		QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(DifferingPixels(cached, old), 0);
	}
	QCOMPARE(warnings.cacheWarnings, 0);

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

void TestCloudCachedDraw::allocationFailureBuildsVBOsOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay                   display;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(70000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	cloud->setDisplay(&display);
	h.context().display = &display;

	QVERIFY(!Render(h, *cloud, false).isNull());
	QVERIFY(cloud->vboSize() > 0);
	const unsigned releases = cloud->vboReleaseCount();

	// the entering draw frees the VBOs, then the build fails: the old path builds them again, once
	WarningCounter warnings;
	ccGLBufferTestHooks::failNextAllocation = true;
	QVERIFY(!Render(h, *cloud, true).isNull());
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(cloud->vboReleaseCount(), releases + 1);
	QVERIFY(cloud->vboSize() > 0);
	const unsigned positionBuilds = cloud->glCache().rebuildCount(Kind::Position);

	// the failed mark stops every later try: no prepare build, no VBO release
	int allocations                 = 0;
	ccGLBufferTestHooks::onAllocate = [&allocations]() { ++allocations; };
	for (int frame = 0; frame < 3; ++frame)
	{
		ccGLDrawStats stats;
		h.context().drawStats = &stats;
		QVERIFY(!Render(h, *cloud, true).isNull());
		h.context().drawStats = nullptr;
		QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
		QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	}
	ccGLBufferTestHooks::onAllocate = nullptr;

	QCOMPARE(allocations, 0);
	QCOMPARE(cloud->glCache().rebuildCount(Kind::Position), positionBuilds);
	QCOMPARE(cloud->vboReleaseCount(), releases + 1);
	QVERIFY(cloud->vboSize() > 0);
	QCOMPARE(warnings.cacheWarnings, 1);

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

void TestCloudCachedDraw::failureDrawsOldPath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud(70000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	const QImage old = Render(h, *cloud, false);
	QVERIFY(!old.isNull());

	WarningCounter warnings;
	ccGLBufferTestHooks::failNextAllocation = true;
	const QImage failed = Render(h, *cloud, true);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the hook was used
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(DifferingPixels(failed, old), 0);
	QCOMPARE(warnings.cacheWarnings, 1);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// the failed mark holds: no new try, no new warning
	const QImage again = Render(h, *cloud, true);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(DifferingPixels(again, old), 0);
	QCOMPARE(warnings.cacheWarnings, 1);
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));
}

void TestCloudCachedDraw::destructorFreesBuffers()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud(1000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);

	GLuint id = 0;
	QVERIFY(cloud->glCache().bind(Kind::Position));
	id = static_cast<GLuint>(h.arrayBufferBinding());
	h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
	QVERIFY(id != 0);
	QVERIFY(h.gl()->glIsBuffer(id)); // positive control

	cloud.reset();
	QVERIFY(!h.gl()->glIsBuffer(id));
}

void TestCloudCachedDraw::visibilityTableUsesOldPath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud(1000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached); // positive control

	QVERIFY(cloud->resetVisibilityArray());
	QVERIFY(cloud->isVisibilityTableInstantiated());
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));
	// the old path leaves the visibility attribute array enabled (#75): no attribute check here
}

QTEST_MAIN(TestCloudCachedDraw)
#include "TestCloudCachedDraw.moc"
