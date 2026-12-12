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
#include <ccGLMemoryResidency.h>
#include <ccLog.h>
#include <ccGLCacheList.h>
#include <ccPointCloud.h>
#include <ccColorScale.h>
#include <ccPointCloudGLCache.h>
#include <ccScalarField.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "ReleaseCommandLookAlike.h"
#include "StoresOfTests.h"
#include "StubDisplay.h"
#include "TestControl.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::ColouredFraction;
	using CachedDrawTestHelpers::DifferingPixels;
	using CloudFixtures::BlockCount;
	using CloudFixtures::DecimatedPointCount;
	using CloudFixtures::HideEveryThird;
	using CloudFixtures::MakeCloud;
	using CloudFixtures::VisibleSent;
	using CachedDrawTestHelpers::SetDecimation;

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
		ccGLCacheTestAccess::SetCloudCacheEnabled(cacheEnabled);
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

	//! The change of the displayed SF that a row of sfDisplayChangeBuildsNoBuffer makes (#227)
	enum class SFChange
	{
		MinDisplayed,
		MaxDisplayed,
		SaturationStart,
		SaturationStop,
		ColorRampSteps,
		ColorScale,
		SymmetricalScale,
		LogScale,
		HideValues, //!< grey display off, then the display start at the middle: points vanish
		AlwaysShowZero,
		ImportParameters,
		ValuesWithNotice //!< control: every value written, then the notice of a values change (computeMinAndMax)
	};

	//! Points of a cloud of the "Reset all VBOs" tests (#269)
	constexpr unsigned ResetCloudPoints = 70000;

	//! The bytes that a cloud of ResetCloudPoints points holds on the GPU in the RGB mode, on either path
	/** The positions and the colors, per point: the cache holds one buffer of each, the old path one pair per chunk. **/
	constexpr std::size_t ResetCloudBytes = std::size_t(ResetCloudPoints) * (3 * sizeof(PointCoordinateType) + 4);

	//! Adds a cloud of ResetCloudPoints points to 'parent' (which owns it), shown in 'display' with its colors
	/** \return the cloud (nullptr on a failure) **/
	ccPointCloud* AddResetCloud(ccHObject& parent, StubDisplay& display)
	{
		std::unique_ptr<ccPointCloud> made = MakeCloud(ResetCloudPoints);
		if (!made || !parent.addChild(made.get()))
		{
			return nullptr;
		}
		ccPointCloud* cloud = made.release(); // the tree owns it
		cloud->showColors(true);
		cloud->setDisplay(&display);
		return cloud;
	}

	//! Runs the "Reset all VBOs" release on 'root', then checks a cloud that held VBOs (the old path)
	/** \return empty when the VBOs of the cloud went, once, and the release reported their size; else the fault **/
	QString ResetOldPathFault(const ccHObject& root, const ccPointCloud& cloud)
	{
		const std::size_t held     = cloud.vboSize();
		const unsigned    releases = cloud.vboReleaseCount();
		const std::size_t reported = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes();
		if (cloud.vboSize() != 0)
		{
			return QString("the cloud still holds %1 VBO bytes (reported: %2)").arg(cloud.vboSize()).arg(reported);
		}
		if (reported != held)
		{
			return QString("reported %1 bytes, the cloud held %2").arg(reported).arg(held);
		}
		if (cloud.vboReleaseCount() != releases + 1)
		{
			return QString("%1 releases of the VBOs, not 1").arg(cloud.vboReleaseCount() - releases);
		}
		return QString();
	}

	//! The release that a row of releaseThenRebuild makes
	enum class Release
	{
		SetDisplayOther,
		RemoveFromDisplay,
		ReleaseList
	};
} // namespace

Q_DECLARE_METATYPE(CloudMode)
Q_DECLARE_METATYPE(SFChange)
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
	void resetAllVBOsFreesTheCacheOfATreeCloud();
	void resetAllVBOsReportsTheBytesFreed();
	void resetAllVBOsReachesTheTreeCloudsOnly();
	void resetAllVBOsFreesTheVBOsOfTheOldPath();
	void resetAllVBOsMessagesWhenNothingFreed();
	void resetAllVBOsMessagesOfFreedBytes();
	void resetAllVBOsReachesEachGPUStoreOfACloud();
	void resetAllVBOsEndsTheFailedStateOfTheVBOs();
	void refreshGPUCacheFreesTheVBOsOfTheOldPath();
	void contextEndFreesTheVBOsOfTheOldPath();
	void cacheAndVboSetNeverBothHold();
	void enteringDrawFreesVBOsBeforeBuild();
	void shortSourceDrawsWithoutIt();
	void allocationFailureBuildsVBOsOnce();
	void failureDrawsOldPath();
	void destructorFreesBuffers();
	void visibilityCachedEqualsOld_data();
	void visibilityCachedEqualsOld();
	void visibilityDecimatedEqualsOld_data();
	void visibilityDecimatedEqualsOld();
	void visibilityChangeBuildsOnlyIndexes();
	void visibilityAllHiddenDrawsNothing();
	void visibilityTableRemovedDrawsAll();
	void sfRangeChangeEqualsFreshRender();
	void sfDisplayChangeBuildsNoBuffer_data();
	void sfDisplayChangeBuildsNoBuffer();
	void shortTableDrawsAsHidden_data();
	void shortTableDrawsAsHidden();
	void shortNormalsWithLinesStaysCached();
};

void TestCloudCachedDraw::cleanup()
{
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation          = false;
	ccGLBufferTestHooks::failNextCloudVBOTableResize = false;
	ccGLBufferTestHooks::onAllocate                  = nullptr;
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
	QTest::newRow("ccGLCacheList::ReleaseAll") << Release::ReleaseList;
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
	case Release::ReleaseList:
		ccGLCacheList::ReleaseAll(); // the "Refresh GPU cache" command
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

// "Reset all VBOs" (MainWindow::doActionResetAllVBOs calls ccPointCloud::ReleaseGPUMemoryOfCloudsUnder on the DB root, #269):
// the whole-cloud cache of a cloud of the tree goes, as its VBOs do, and the next draw builds it again.
void TestCloudCachedDraw::resetAllVBOsFreesTheCacheOfATreeCloud()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     root("root");
	ccPointCloud* cloud = AddResetCloud(root, display);
	QVERIFY(cloud);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display; // an entity draws only in its own display

	const QImage first = Render(h, *cloud, true);
	QVERIFY(!first.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	// positive control: the cache holds the positions and the colors, and the budget counts them
	QCOMPARE(cloud->glCache().byteCount(), ResetCloudBytes);
	QCOMPARE(cloud->glCache().reservedBytes(), std::uint64_t(ResetCloudBytes));
	QCOMPARE(cloud->vboSize(), std::size_t(0));

	QCOMPARE(ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes(), ResetCloudBytes);
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));
	QCOMPARE(cloud->glCache().reservedBytes(), std::uint64_t(0));
	QCOMPARE(cloud->vboSize(), std::size_t(0));

	// the next draw builds the buffers again: the same picture
	const QImage next = Render(h, *cloud, true);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(DifferingPixels(next, first), 0);
	QCOMPARE(cloud->glCache().rebuildCount(Kind::Position), 2u);
	QCOMPARE(cloud->glCache().rebuildCount(Kind::Color), 2u);
	QCOMPARE(cloud->glCache().byteCount(), ResetCloudBytes);

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

// The size that the command reports is the bytes that the release freed (#269): the bytes of the cache, by arithmetic.
void TestCloudCachedDraw::resetAllVBOsReportsTheBytesFreed()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     root("root");
	ccPointCloud* cloud = AddResetCloud(root, display);
	QVERIFY(cloud);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display;

	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cloud->glCache().byteCount(), ResetCloudBytes); // positive control

	QCOMPARE(ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes(), ResetCloudBytes);
	// nothing is left: a second command frees 0 bytes (its "No VBO allocated" line)
	QCOMPARE(ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes(), std::size_t(0));
	// one cloud alone reports its own bytes
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->releaseGPUMemory().bytes(), ResetCloudBytes);
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

// The scope of the command is the scope of upstream: the clouds of the tree, at any depth, on either path.
// A cloud outside the tree keeps its buffers (the "Refresh GPU cache" command reaches those).
void TestCloudCachedDraw::resetAllVBOsReachesTheTreeCloudsOnly()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay display;
	ccHObject   root("root");
	ccHObject*  group = new ccHObject("group");
	QVERIFY(root.addChild(group));
	ccHObject     outsideOwner("not in the tree");
	ccPointCloud* cached  = AddResetCloud(root, display);
	ccPointCloud* nested  = AddResetCloud(*group, display); // drawn on the old path: it holds VBOs
	ccPointCloud* outside = AddResetCloud(outsideOwner, display);
	QVERIFY(cached && nested && outside);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display;

	QVERIFY(!Render(h, *nested, false).isNull());
	QVERIFY(!Render(h, *cached, true).isNull());
	QVERIFY(!Render(h, *outside, true).isNull());
	// positive control: each cloud holds its bytes, on its path
	QCOMPARE(nested->lastDrawPath(), DrawPath::Old);
	QCOMPARE(nested->vboSize(), ResetCloudBytes);
	QCOMPARE(cached->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cached->glCache().byteCount(), ResetCloudBytes);
	QCOMPARE(outside->glCache().byteCount(), ResetCloudBytes);

	QCOMPARE(ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes(), 2 * ResetCloudBytes);
	QCOMPARE(nested->vboSize(), std::size_t(0));
	QCOMPARE(cached->glCache().byteCount(), std::size_t(0));
	QCOMPARE(outside->glCache().byteCount(), ResetCloudBytes);

	for (ccPointCloud* cloud : {cached, nested, outside})
	{
		cloud->setDisplay(nullptr);
	}
	h.context().display = nullptr;
}

// The behaviour of upstream stays: the VBOs of a cloud of the old path go, and their size is reported.
void TestCloudCachedDraw::resetAllVBOsFreesTheVBOsOfTheOldPath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     root("root");
	ccPointCloud* cloud = AddResetCloud(root, display);
	QVERIFY(cloud);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display;

	const QImage first = Render(h, *cloud, false);
	QVERIFY(!first.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(cloud->vboSize(), ResetCloudBytes); // positive control

	// control: the check can fail. A release that does not reach the cloud (a tree without it) leaves its VBO bytes,
	// and the check names them
	const ccHObject treeWithoutTheCloud("another tree");
	QCOMPARE(ResetOldPathFault(treeWithoutTheCloud, *cloud), QString("the cloud still holds 1120000 VBO bytes (reported: 0)"));
	QCOMPARE(cloud->vboSize(), ResetCloudBytes);

	QCOMPARE(ResetOldPathFault(root, *cloud), QString());
	// nothing is left: the check sees a second release that frees nothing as a fault of the count (control)
	QCOMPARE(ResetOldPathFault(root, *cloud), QString("0 releases of the VBOs, not 1"));

	QCOMPARE(DifferingPixels(Render(h, *cloud, false), first), 0);
	QCOMPARE(cloud->vboSize(), ResetCloudBytes);

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

// The messages of the command when no cloud holds GPU memory: "nothing allocated" only, with the "use VBOs" option
// on or off (the choice of upstream, 6147c051). No GL: an empty tree frees 0 bytes.
void TestCloudCachedDraw::resetAllVBOsMessagesWhenNothingFreed()
{
	using Message = ccPointCloud::FreedGPUBytes::ResetVBOsMessage;

	const ccHObject                   root("root");
	const ccPointCloud::FreedGPUBytes freed = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root);
	QCOMPARE(freed.bytes(), std::size_t(0));

	QCOMPARE(freed.resetAllVBOsMessages(false), std::vector<Message>{Message::NothingAllocated});
	QCOMPARE(freed.resetAllVBOsMessages(true), std::vector<Message>{Message::NothingAllocated});
}

// The messages of the command after a release that freed bytes: "released", then the advice to turn the "use VBOs"
// option off only when that option is on (the choice of upstream, 6147c051).
void TestCloudCachedDraw::resetAllVBOsMessagesOfFreedBytes()
{
	using Message = ccPointCloud::FreedGPUBytes::ResetVBOsMessage;

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     root("root");
	ccPointCloud* cloud = AddResetCloud(root, display);
	QVERIFY(cloud);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display;

	QVERIFY(!Render(h, *cloud, true).isNull());
	const ccPointCloud::FreedGPUBytes freed = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root);
	QCOMPARE(freed.bytes(), ResetCloudBytes); // positive control: bytes were freed

	QCOMPARE(freed.resetAllVBOsMessages(false), std::vector<Message>{Message::Released});
	QCOMPARE(freed.resetAllVBOsMessages(true), (std::vector<Message>{Message::Released, Message::SuggestDisableVBOs}));

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

// The release of a cloud reads the list of the GPU stores, not a list by hand (#273): a GPU store of the cloud that
// ccPointCloud does not name (a store class of a later change) is released and its bytes are reported. No GL.
// Control (TestCloudCachedDrawHandListControl): the release of #269, with its list by hand of two stores.
void TestCloudCachedDraw::resetAllVBOsReachesEachGPUStoreOfACloud()
{
	using TestStore = ccGLCacheList::Listed<StoresOfTests::StoreOfTests<ccGLCacheList::Seat>>;

	ccHObject                     root("root");
	std::unique_ptr<ccPointCloud> made = MakeCloud(10);
	QVERIFY(made && root.addChild(made.get()));
	ccPointCloud*                 cloud   = made.release(); // the tree owns it
	std::unique_ptr<ccPointCloud> outside = MakeCloud(10);  // in no tree
	QVERIFY(outside);

	// a store of the cloud of the tree, and one of the other cloud
	TestStore ofTheCloud(ccGLCacheList::Owner(cloud), 1000);
	TestStore ofTheOther(ccGLCacheList::Owner(outside.get()), 77);

	std::size_t reported = 0;
	if (TestControl::Is("release-by-hand-list"))
	{
		reported = ReleaseCommandLookAlike::ReleaseOfCloudByHandList(*cloud);
	}
	else
	{
		reported = ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes();
	}
	QVERIFY2(ofTheCloud.bytes == 0, qPrintable(QString("a GPU store of the cloud keeps %1 bytes after the release of the cloud").arg(ofTheCloud.bytes)));
	QCOMPARE(ofTheCloud.releases, 1);
	QCOMPARE(reported, std::size_t(1000));
	// the scope stays the clouds of the tree
	QCOMPARE(ofTheOther.releases, 0);
	QCOMPARE(ofTheOther.bytes, std::size_t(77));

	// one cloud alone: its stores, and their bytes
	QCOMPARE(outside->releaseGPUMemory().bytes(), std::size_t(77));
	QCOMPARE(ofTheOther.releases, 1);
	QCOMPARE(ofTheCloud.releases, 1);
}

// "Reset all VBOs" ends the failed state of the VBOs of a cloud that holds no VBO, as upstream (#273): releaseVBOs
// runs on each cloud of the tree, so the next draw tries the VBOs again. The failure here is the one of the table of
// the chunk VBOs (no memory): the cloud has built no VBO then.
// Control (TestCloudCachedDrawResetNotRunControl): the same checks with no "Reset all VBOs".
void TestCloudCachedDraw::resetAllVBOsEndsTheFailedStateOfTheVBOs()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     root("root");
	ccPointCloud* cloud = AddResetCloud(root, display);
	QVERIFY(cloud);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display;

	ccGLBufferTestHooks::failNextCloudVBOTableResize = true;
	QVERIFY(!Render(h, *cloud, false).isNull());
	// positive controls: the failure ran; the cloud holds no VBO; the failed state stays: the next draw does not try again
	QVERIFY(!ccGLBufferTestHooks::failNextCloudVBOTableResize);
	QCOMPARE(cloud->vboSize(), std::size_t(0));
	QVERIFY(!Render(h, *cloud, false).isNull());
	QCOMPARE(cloud->vboSize(), std::size_t(0));
	const unsigned releases = cloud->vboReleaseCount();

	if (!TestControl::Is("reset-not-run"))
	{
		// no byte to report: the command says "nothing allocated", as upstream
		QCOMPARE(ccPointCloud::ReleaseGPUMemoryOfCloudsUnder(root).bytes(), std::size_t(0));
	}

	QVERIFY(!Render(h, *cloud, false).isNull());
	QVERIFY2(cloud->vboSize() == ResetCloudBytes, qPrintable(QString("the failed state of the VBOs stays after \"Reset all VBOs\": the cloud holds %1 VBO bytes after the next draw").arg(cloud->vboSize())));
	QCOMPARE(cloud->vboReleaseCount(), releases + 1);

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

// "Refresh GPU cache" (ccGLCacheList::ReleaseAll, #273): the VBOs of a cloud of the old path go, with no current context,
// the budget gets their bytes back, and the next draw builds them again.
// Control (TestCloudCachedDrawReleaseMissesTheVBOsControl): the release of the list of before #273.
void TestCloudCachedDraw::refreshGPUCacheFreesTheVBOsOfTheOldPath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     owner("not the DB tree");
	ccPointCloud* cloud = AddResetCloud(owner, display);
	QVERIFY(cloud);
	h.context().drawingFlags = CC_DRAW_3D;
	h.context().display      = &display;
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

	const QImage first = Render(h, *cloud, false);
	QVERIFY(!first.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	// positive control: the cloud holds its VBOs, and the budget counts them
	QCOMPARE(cloud->vboSize(), ResetCloudBytes);
	QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(ResetCloudBytes));
	const unsigned releases = cloud->vboReleaseCount();

	h.doneCurrent();
	if (TestControl::Is("release-misses-the-vbos"))
	{
		ReleaseCommandLookAlike::ReleaseOfBefore273(*cloud);
	}
	else
	{
		ccGLCacheList::ReleaseAll();
	}
	QVERIFY2(cloud->vboSize() == 0, qPrintable(QString("the cloud keeps %1 VBO bytes after the release").arg(cloud->vboSize())));
	QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(cloud->vboReleaseCount(), releases + 1);

	// the next draw builds the VBOs again: the same picture, the same sizes
	QCOMPARE(DifferingPixels(Render(h, *cloud, false), first), 0);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(cloud->vboSize(), ResetCloudBytes);
	QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(ResetCloudBytes));

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

//! The end of a share group frees the chunk VBOs of a cloud of the old path, with no call of any release (#262)
/** The VBOs are buffers of a store of the list (ccGLListedBuffer): the end of the last context of their group
    releases the store. The harness ends with its checks off, and the cloud is alive.
    Control (TestCloudCachedDrawContextLivesControl): the context does not end, so the cloud keeps its VBOs.
**/
void TestCloudCachedDraw::contextEndFreesTheVBOsOfTheOldPath()
{
	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
		CC_GL_SKIP();

	StubDisplay   display;
	ccHObject     owner("not the DB tree");
	ccPointCloud* cloud = AddResetCloud(owner, display);
	QVERIFY(cloud);
	h->context().drawingFlags = CC_DRAW_3D;
	h->context().display      = &display;
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

	QVERIFY(!Render(*h, *cloud, false).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	// positive control: the cloud holds its VBOs, and the budget counts them
	QCOMPARE(cloud->vboSize(), ResetCloudBytes);
	QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(ResetCloudBytes));

	h->context().display = nullptr;
	if (!TestControl::Is("context-does-not-end"))
	{
		// the subject: the context ends before the cloud
		GLTestHarness::DestroyContextBeforeTestObjects(h);
	}
	QVERIFY2(cloud->vboSize() == 0, qPrintable(QString("the cloud keeps %1 VBO bytes after the end of its share group").arg(cloud->vboSize())));
	QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));

	cloud->setDisplay(nullptr);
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

void TestCloudCachedDraw::visibilityCachedEqualsOld_data()
{
	QTest::addColumn<CloudMode>("mode");
	QTest::addColumn<unsigned>("count");
	QTest::addColumn<quint64>("visible");
	// the points i % 3 == 0 hidden: ceil(count / 3) of them
	// 1000: 334 hidden, 666 visible. 65537: 21846 hidden, 43691 visible. 300000: 100000 hidden, 200000 visible
	const std::pair<unsigned, quint64> counts[] = {{1000u, 666u}, {65537u, 43691u}, {300000u, 200000u}};
	for (CloudMode mode : {CloudMode::NoColor, CloudMode::RGB, CloudMode::SF, CloudMode::SFHidden, CloudMode::NormalsLight, CloudMode::Picking, CloudMode::PointSize5})
	{
		for (const auto& c : counts)
		{
			QTest::newRow(QString("%1/%2").arg(ModeName(mode)).arg(c.first).toLatin1().constData()) << mode << c.first << c.second;
		}
	}
}

namespace
{
	//! Look-alike of a shared scale with the fault of #245: a scale that keeps the GL texture of an ended context
	/** A scale of the test (blue to red), drawn once in a harness of its own that ends before the scale. Its texture
	    is no texture in the context of the next harness.
	    \param first a created harness: the one of the draw. The function ends it (null on return)
	    \return null when the draw fails
	**/
	ccColorScale::Shared ScaleWithAStaleTexture(std::unique_ptr<GLTestHarness>& first)
	{
		ccColorScale::Shared scale = ccColorScale::Create("stale texture");
		scale->insert(ccColorScaleElement(0.0, Qt::blue), false);
		scale->insert(ccColorScaleElement(1.0, Qt::red), true);

		std::unique_ptr<ccPointCloud> cloud = MakeCloud(1000);
		if (!cloud || !ApplyMode(*cloud, first->context(), CloudMode::SF))
		{
			first.reset();
			return {};
		}
		cloud->getCurrentDisplayedScalarField()->setColorScale(scale);
		const QImage image = RenderWithViewRule(*first, *cloud);
		first->makeCurrent();
		cloud.reset();
		// the subject of the look-alike: the context ends before the scale
		GLTestHarness::DestroyContextBeforeTestObjects(first);
		return image.isNull() ? ccColorScale::Shared() : scale;
	}
} // namespace

//! #202: a cloud with a visibility table draws from the cache, the visible points only, with the picture of the old path
/** The rows with the scalar field also show colours of its scale (#245, #274): a later row has a new GL context,
    and a scale with no texture in it draws near-black points, in both pictures.
    Control (TestCloudCachedDrawStaleScaleControl): the scale of the cloud is one that keeps the texture of an ended context.
**/
void TestCloudCachedDraw::visibilityCachedEqualsOld()
{
	QFETCH(CloudMode, mode);
	QFETCH(unsigned, count);
	QFETCH(quint64, visible);

	// before the harness of the test: one harness lives at a time. The scale outlives both
	ccColorScale::Shared staleScale;
	if (TestControl::Is("scale-with-a-stale-texture"))
	{
		// with no GL context the control skips, as the test does
		auto first = std::make_unique<GLTestHarness>();
		if (!first->create())
			CC_GL_SKIP();
		staleScale = ScaleWithAStaleTexture(first);
		QVERIFY2(staleScale, "the control could not make its scale");
	}

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud(count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), mode));
	if (staleScale)
	{
		cloud->getCurrentDisplayedScalarField()->setColorScale(staleScale);
	}
	QVERIFY(HideEveryThird(*cloud, 0));
	QCOMPARE(VisibleSent(count, 0, 1), std::uint64_t(visible)); // the row's arithmetic

	// the cached draw first: the old path leaves the visibility attribute array enabled (#75)
	ccGLDrawStats cachedStats;
	h.context().drawStats = &cachedStats;
	const QImage cached   = Render(h, *cloud, true);
	h.context().drawStats = nullptr;
	QVERIFY2(!cached.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(GLStateAfterDraw(h), QString());
	QCOMPARE(cachedStats.pointsSent, std::uint64_t(visible));
	QCOMPARE(cachedStats.cloudDrawCalls, std::uint64_t(1));
	QCOMPARE(cachedStats.bytesStreamUploads, std::uint64_t(0));

	ccGLDrawStats oldStats;
	h.context().drawStats = &oldStats;
	const QImage old      = Render(h, *cloud, false);
	h.context().drawStats = nullptr;
	QVERIFY2(!old.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	// positive control: the old path sends every point (its program drops the hidden ones), and it draws some
	QCOMPARE(oldStats.pointsSent, std::uint64_t(count));
	QVERIFY(GLTestHarness::DrawnFraction(old) > 0.0);
	if (mode == CloudMode::SF)
	{
		// every colour of the scale of the fixture (blue, green, yellow, red and between) has a channel at 255 and one at 0
		QVERIFY2(ColouredFraction(cached) > 0.9 && ColouredFraction(old) > 0.9,
		         qPrintable(QString("the scalar-field picture shows no colour of its scale: %1 of the drawn pixels of the cached picture have a colour, %2 of the old one")
		                        .arg(ColouredFraction(cached))
		                        .arg(ColouredFraction(old))));
	}

	QCOMPARE(DifferingPixels(cached, old), 0);
}

void TestCloudCachedDraw::visibilityDecimatedEqualsOld_data()
{
	QTest::addColumn<unsigned>("decimStep");
	QTest::addColumn<CloudMode>("mode");
	for (unsigned step : {2u, 3u, 170u})
	{
		for (CloudMode mode : {CloudMode::RGB, CloudMode::SF})
		{
			QTest::newRow(QString("%1/%2").arg(step).arg(ModeName(mode)).toLatin1().constData()) << step << mode;
		}
	}
}

//! #202: a decimated draw of a cloud with a visibility table shows the visible points of the old path's stride draw
void TestCloudCachedDraw::visibilityDecimatedEqualsOld()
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
	QVERIFY(HideEveryThird(*cloud, 0));
	SetDecimation(h.context(), Count, decimStep);

	ccGLDrawStats cachedStats;
	h.context().drawStats = &cachedStats;
	const QImage cached   = Render(h, *cloud, true);
	h.context().drawStats = nullptr;
	QVERIFY2(!cached.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(GLStateAfterDraw(h), QString());

	ccGLDrawStats oldStats;
	h.context().drawStats = &oldStats;
	const QImage old      = Render(h, *cloud, false);
	h.context().drawStats = nullptr;
	QVERIFY2(!old.isNull(), "view rule or GL failed");
	QVERIFY(GLTestHarness::DrawnFraction(old) > 0.0);

	// the old path sends one point in 'decimStep' of each block, hidden or not; the cache sends the visible ones of these
	QCOMPARE(oldStats.pointsSent, DecimatedPointCount(Count, decimStep));
	QCOMPARE(cachedStats.pointsSent, VisibleSent(Count, 0, decimStep));
	QVERIFY(cachedStats.pointsSent < oldStats.pointsSent); // positive control of the count: some points are hidden
	QCOMPARE(cachedStats.cloudDrawCalls, std::uint64_t(1));
	QCOMPARE(cachedStats.bytesStreamUploads, std::uint64_t(0));
	QCOMPARE(DifferingPixels(cached, old), 0);
}

//! #202: a new visibility table (the segment tool hides other points) builds the visible indexes only, not the
//! positions or the colors; a draw with no change builds nothing and does not touch the visibility stamp
void TestCloudCachedDraw::visibilityChangeBuildsOnlyIndexes()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 70000; // two blocks
	// i % 3 == 1 hidden: 1, 4, ..., 69997 (23333 points); 70000 - 23333 visible
	constexpr std::uint64_t VisibleRest1 = 46667;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	QVERIFY(HideEveryThird(*cloud, 0));

	ccGLDrawStats first;
	h.context().drawStats = &first;
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	// positive control of the build counts: the first draw builds the positions and the colors
	QVERIFY(first.bytesBufferBuilds >= std::uint64_t(Count) * (sizeof(CCVector3) + sizeof(ccColor::Rgba)));
	const unsigned positionBuilds = cloud->glCache().rebuildCount(Kind::Position);
	const unsigned colorBuilds    = cloud->glCache().rebuildCount(Kind::Color);

	// no change: nothing is built, and the draw reads the table through its const access
	const std::uint64_t stamp = cloud->visibilityStamp().current();
	ccGLDrawStats       same;
	h.context().drawStats = &same;
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(same.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(cloud->visibilityStamp().current(), stamp);

	// the table changes: only the visible indexes are built, one GLuint per visible point
	QVERIFY(HideEveryThird(*cloud, 1));
	QVERIFY(cloud->visibilityStamp().current() != stamp);
	ccGLDrawStats changed;
	h.context().drawStats = &changed;
	const QImage cached   = Render(h, *cloud, true);
	h.context().drawStats = nullptr;
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(changed.bytesBufferBuilds, VisibleRest1 * sizeof(GLuint));
	QCOMPARE(changed.pointsSent, VisibleRest1);
	QCOMPARE(cloud->glCache().rebuildCount(Kind::Position), positionBuilds);
	QCOMPARE(cloud->glCache().rebuildCount(Kind::Color), colorBuilds);

	const QImage old = Render(h, *cloud, false);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(DifferingPixels(cached, old), 0);
}

//! #202: every point hidden: the cached path draws nothing (no draw call), as the old path shows nothing, with no warning
void TestCloudCachedDraw::visibilityAllHiddenDrawsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 70000;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	// positive control of the picture: the cloud with every point visible draws
	const QImage shown = Render(h, *cloud, true);
	QVERIFY(GLTestHarness::DrawnFraction(shown) > 0.0);

	QVERIFY(cloud->resetVisibilityArray());
	ccGenericPointCloud::VisibilityTableType& visibility = cloud->getTheVisibilityArray();
	std::fill(visibility.begin(), visibility.end(), CCCoreLib::POINT_HIDDEN);

	WarningCounter warnings;
	ccGLDrawStats  stats;
	h.context().drawStats = &stats;
	const QImage cached   = Render(h, *cloud, true);
	h.context().drawStats = nullptr;
	QVERIFY(!cached.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(GLStateAfterDraw(h), QString());
	QCOMPARE(stats.pointsSent, std::uint64_t(0));
	QCOMPARE(stats.cloudDrawCalls, std::uint64_t(0));
	QCOMPARE(GLTestHarness::DrawnFraction(cached), 0.0);
	QCOMPARE(warnings.cacheWarnings, 0);

	const QImage old = Render(h, *cloud, false);
	QCOMPARE(DifferingPixels(cached, old), 0);
}

//! #202: the visibility table goes (the segment tool ends): the cached path draws every point again
void TestCloudCachedDraw::visibilityTableRemovedDrawsAll()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 70000;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::RGB));
	const QImage all = Render(h, *cloud, true);
	QVERIFY(HideEveryThird(*cloud, 0));
	const QImage cut = Render(h, *cloud, true);
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(DifferingPixels(cut, all) > 0); // positive control: the cut shows

	cloud->unallocateVisibilityArray();
	QVERIFY(!cloud->isVisibilityTableInstantiated());
	ccGLDrawStats stats;
	h.context().drawStats = &stats;
	const QImage again    = Render(h, *cloud, true);
	h.context().drawStats = nullptr;
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(stats.pointsSent, std::uint64_t(Count));
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(DifferingPixels(again, all), 0);
}

namespace
{
	//! Moves the start of the display range of the displayed SF to the middle of its range ('narrow'), or back to its minimum
	/** The values below the range show in grey (uMinVal): no point is hidden. **/
	void SetDisplayStart(ccPointCloud& cloud, bool narrow)
	{
		ccScalarField& sf = *cloud.getCurrentDisplayedScalarField();
		sf.setMinDisplayed(narrow ? (sf.getMin() + sf.getMax()) / 2 : sf.getMin());
	}

	//! The picture of the SF cloud in a fresh context, cache on: fresh display programs, so each uniform is written at its first bind
	QImage FreshSFImage(bool narrow)
	{
		GLTestHarness h;
		if (!h.create())
		{
			return {};
		}
		std::unique_ptr<ccPointCloud> cloud = MakeCloud(1000);
		if (!cloud || !ApplyMode(*cloud, h.context(), CloudMode::SF))
		{
			return {};
		}
		SetDisplayStart(*cloud, narrow);
		const QImage image = Render(h, *cloud, true);
		if (cloud->lastDrawPath() != DrawPath::Cached)
		{
			return {};
		}
		h.makeCurrent();
		cloud.reset();
		return image;
	}
} // namespace

//! #59 (review I-2): an SF uniform of the same display program changes between frames (display start: min, middle, min),
//! cache on. Each picture equals the picture of a fresh context in the same state: a table that kept a stale value would differ.
void TestCloudCachedDraw::sfRangeChangeEqualsFreshRender()
{
	{
		GLTestHarness probe;
		if (!probe.create())
			CC_GL_SKIP();
	}

	const QImage freshWide   = FreshSFImage(false);
	const QImage freshNarrow = FreshSFImage(true);
	QVERIFY(!freshWide.isNull());
	QVERIFY(!freshNarrow.isNull());
	// the display range changes the picture: a stale SF uniform is visible
	QVERIFY(DifferingPixels(freshWide, freshNarrow) > 0);

	GLTestHarness h;
	QVERIFY(h.create());
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(1000);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::SF));
	for (const bool narrow : {false, true, false})
	{
		SetDisplayStart(*cloud, narrow);
		const QImage image = Render(h, *cloud, true);
		QVERIFY(!image.isNull());
		QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(DifferingPixels(image, narrow ? freshNarrow : freshWide), 0);
	}
	h.makeCurrent();
	cloud.reset();
}

namespace
{
	//! A color scale of the test alone, of three colors
	/** Not a default scale of ccColorScalesManager: those are shared by every test of the process, and these tests
	    need scales with colors of their own (a change of scale that shows in the picture).
	    The stale texture is no reason any more: the GLTestHarness releases the texture of each default scale when the
	    last context of its share group ends (#245), so a default scale draws its colors in every harness.
	**/
	ccColorScale::Shared MakeScale(const QColor& low, const QColor& middle, const QColor& high)
	{
		ccColorScale::Shared scale = ccColorScale::Create("test");
		scale->insert(ccColorScaleElement(0.0, low), false);
		scale->insert(ccColorScaleElement(0.5, middle), false);
		scale->insert(ccColorScaleElement(1.0, high), true);
		return scale;
	}

	//! Makes one change of the displayed SF of the cloud
	void ApplySFChange(ccPointCloud& cloud, SFChange change)
	{
		ccScalarField&   sf     = *cloud.getCurrentDisplayedScalarField();
		const ScalarType middle = (sf.getMin() + sf.getMax()) / 2;
		switch (change)
		{
		case SFChange::MinDisplayed:
			sf.setMinDisplayed(middle);
			return;
		case SFChange::MaxDisplayed:
			sf.setMaxDisplayed(middle);
			return;
		case SFChange::SaturationStart:
			sf.setSaturationStart(middle);
			return;
		case SFChange::SaturationStop:
			sf.setSaturationStop(middle);
			return;
		case SFChange::ColorRampSteps:
			sf.setColorRampSteps(16);
			return;
		case SFChange::ColorScale:
			sf.setColorScale(MakeScale(Qt::black, Qt::gray, Qt::white));
			return;
		case SFChange::SymmetricalScale:
			sf.setSymmetricalScale(true);
			return;
		case SFChange::LogScale:
			sf.setLogScale(true);
			return;
		case SFChange::HideValues:
			sf.showNaNValuesInGrey(false);
			sf.setMinDisplayed(middle);
			return;
		case SFChange::AlwaysShowZero:
			sf.alwaysShowZero(true);
			return;
		case SFChange::ImportParameters:
		{
			ccScalarField other(sf);
			other.setColorScale(MakeScale(Qt::black, Qt::gray, Qt::white));
			other.setMaxDisplayed(middle);
			sf.importParametersFrom(other);
			return;
		}
		case SFChange::ValuesWithNotice:
			for (unsigned i = 0; i < sf.currentSize(); ++i)
			{
				sf.setValue(i, sf.getMin() + sf.getMax() - sf.getValue(i));
			}
			sf.computeMinAndMax();
			return;
		}
	}
} // namespace

void TestCloudCachedDraw::sfDisplayChangeBuildsNoBuffer_data()
{
	QTest::addColumn<SFChange>("change");
	QTest::addColumn<bool>("valuesChange");
	QTest::addColumn<bool>("pictureMustDiffer");

	QTest::newRow("setMinDisplayed") << SFChange::MinDisplayed << false << true;
	QTest::newRow("setMaxDisplayed") << SFChange::MaxDisplayed << false << true;
	QTest::newRow("setSaturationStart") << SFChange::SaturationStart << false << true;
	QTest::newRow("setSaturationStop") << SFChange::SaturationStop << false << true;
	QTest::newRow("setColorRampSteps") << SFChange::ColorRampSteps << false << false;
	QTest::newRow("setColorScale") << SFChange::ColorScale << false << true;
	QTest::newRow("setSymmetricalScale") << SFChange::SymmetricalScale << false << true;
	QTest::newRow("setLogScale") << SFChange::LogScale << false << true;
	QTest::newRow("hide values below the middle") << SFChange::HideValues << false << true;
	QTest::newRow("alwaysShowZero") << SFChange::AlwaysShowZero << false << false;
	QTest::newRow("importParametersFrom") << SFChange::ImportParameters << false << true;
	// control: the test can see a build of the SF buffer
	QTest::newRow("control: values written, with their notice") << SFChange::ValuesWithNotice << true << true;
}

//! #227: a change of a display parameter of the shown SF builds no buffer of the cloud cache (the SF buffer holds the raw
//! values: the display program reads every display parameter at the draw), and the picture is the picture of the old path
//! in the new state. A change of the values, with its notice, builds the SF buffer again, and only that one.
void TestCloudCachedDraw::sfDisplayChangeBuildsNoBuffer()
{
	QFETCH(SFChange, change);
	QFETCH(bool, valuesChange);
	QFETCH(bool, pictureMustDiffer);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned Count = 70000; // two blocks
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::SF));
	cloud->getCurrentDisplayedScalarField()->setColorScale(MakeScale(Qt::blue, Qt::green, Qt::red));

	ccGLDrawStats first;
	h.context().drawStats = &first;
	const QImage before   = Render(h, *cloud, true);
	QVERIFY(!before.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	// positive control: the first draw builds the SF buffer
	QCOMPARE(first.buildsSF, 1u);

	ApplySFChange(*cloud, change);

	ccGLDrawStats second;
	h.context().drawStats = &second;
	const QImage after    = Render(h, *cloud, true);
	h.context().drawStats = nullptr;
	QVERIFY(!after.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(second.buildsSF, valuesChange ? 1u : 0u);
	QCOMPARE(second.bytesBufferBuilds, valuesChange ? std::uint64_t(Count) * sizeof(float) : std::uint64_t(0));
	QCOMPARE(second.bytesStreamUploads, std::uint64_t(0));
	if (pictureMustDiffer)
	{
		// the new state is on the picture: a draw that kept the old parameters would fail here
		QVERIFY(DifferingPixels(before, after) > 0);
	}

	// the old path (the upstream draw: the same program, the raw values sent per frame) in the same state
	const QImage old = Render(h, *cloud, false);
	QVERIFY(!old.isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(DifferingPixels(after, old), 0);

	h.makeCurrent();
	cloud.reset();
}

//! Characterization test (#209): it pins what the draw does TODAY with a color, normal or SF table one entry shorter
//! than the cloud. It is not a statement of the wanted behaviour (an owner decision, #209).
/** getDrawingParameters drops a table with less entries than points on both paths: the cloud draws as if that table
    were hidden. The cached path is never asked for the dropped kind, so it stays Cached, with no warning.
    The expectation is independent of the short table: the image of the same cloud with the table hidden.
**/
void TestCloudCachedDraw::shortTableDrawsAsHidden_data()
{
	QTest::addColumn<CloudMode>("mode");
	QTest::addColumn<bool>("cacheEnabled");
	for (const CloudMode mode : {CloudMode::RGB, CloudMode::SF, CloudMode::NormalsLight})
	{
		QTest::addRow("%s, cache off", ModeName(mode)) << mode << false;
		QTest::addRow("%s, cache on", ModeName(mode)) << mode << true;
	}
}

void TestCloudCachedDraw::shortTableDrawsAsHidden()
{
	QFETCH(CloudMode, mode);
	QFETCH(bool, cacheEnabled);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned            Count = 70000;
	StubDisplay                   display;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), mode));
	cloud->setDisplay(&display);
	h.context().display = &display;

	auto show = [&](bool state)
	{
		switch (mode)
		{
		case CloudMode::RGB:
			cloud->showColors(state);
			break;
		case CloudMode::SF:
			cloud->showSF(state);
			break;
		default:
			cloud->showNormals(state);
			break;
		}
	};
	const DrawPath path = cacheEnabled ? DrawPath::Cached : DrawPath::Old;

	const QImage full = Render(h, *cloud, cacheEnabled);
	QCOMPARE(cloud->lastDrawPath(), path);
	show(false);
	const QImage hidden = Render(h, *cloud, cacheEnabled);
	QCOMPARE(cloud->lastDrawPath(), path);
	show(true);
	QVERIFY(!full.isNull() && !hidden.isNull());
	QVERIFY(DifferingPixels(full, hidden) > 0); // positive control: the table is visible when it is full

	switch (mode)
	{
	case CloudMode::RGB:
		cloud->rgbaColors()->resize(Count - 1);
		break;
	case CloudMode::SF:
		QVERIFY(cloud->getCurrentDisplayedScalarField()->resizeSafe(Count - 1));
		break;
	default:
		cloud->normals()->resize(Count - 1);
		break;
	}

	WarningCounter warnings;
	for (int frame = 0; frame < 2; ++frame)
	{
		const QImage image = Render(h, *cloud, cacheEnabled);
		QCOMPARE(cloud->lastDrawPath(), path);
		QCOMPARE(DifferingPixels(image, hidden), 0);
	}
	QCOMPARE(warnings.cacheWarnings, 0);

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

//! #182 (owner rule of #209): the normals table gets shorter than the cloud while the normal lines are shown.
//! The lines are dropped as the normals of the point draw are: the cloud stays on the cached path, the cache warns nothing.
/** The lines ask the cache for no NormalVector kind in such a draw, so the check of the cache refuses nothing.
    TestNormalLines::shortNormalsTableDrawsNoLines pins the picture and the warning of the cloud.
**/
void TestCloudCachedDraw::shortNormalsWithLinesStaysCached()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned            Count = 70000;
	StubDisplay                   display;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(ApplyMode(*cloud, h.context(), CloudMode::NoColor));
	cloud->setDisplay(&display);
	h.context().display = &display;
	cloud->showNormalsAsLines(true);
	QVERIFY(cloud->normalsAreDrawn());

	// positive control: with the full table the lines draw from the cache
	QVERIFY(!Render(h, *cloud, true).isNull());
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cloud->glCache().entryCount(Kind::NormalVector), std::size_t(Count));

	cloud->normals()->resize(Count - 1);

	WarningCounter warnings;
	ccGLDrawStats  stats;
	h.context().drawStats = &stats;
	for (int frame = 0; frame < 2; ++frame)
	{
		QVERIFY(!Render(h, *cloud, true).isNull());
		QCOMPARE(cloud->lastDrawPath(), DrawPath::Cached);
	}
	QVERIFY(!Render(h, *cloud, false).isNull());
	h.context().drawStats = nullptr;
	QCOMPARE(cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(warnings.cacheWarnings, 0);
	QCOMPARE(stats.normalLinesSent, std::uint64_t(0));

	cloud->setDisplay(nullptr);
	h.context().display = nullptr;
}

QTEST_MAIN(TestCloudCachedDraw)
#include "TestCloudCachedDraw.moc"
