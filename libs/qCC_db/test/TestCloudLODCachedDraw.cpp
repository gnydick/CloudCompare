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

// Level 0 of the LOD cycle of a cached cloud (#65): a stride-decimated draw of the GPU cache while the camera moves,
// today's LOD pass (an index map, the old path) when it is still.
// An LOD pass is a draw with lodPasses >= 1 (owner ruling 12, 2026-11-28: bytesIndexLists stays for the cached LOD pass, #100).
// Each image test asserts the view rule on each render (RenderWithViewRule).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLTestHarness.h"
#include "StubDisplay.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <memory>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CloudFixtures::BlockCount;
	using CloudFixtures::DecimatedPointCount;

	using DrawPath = ccPointCloud::DrawPath;
	using Kind     = ccCloudBufferKind;

	//! Cloud size of the tests (5 blocks: 4 full ones and one of 37,856 points)
	constexpr unsigned Count = 300000;
	//! LOD minimum of the tests: the cloud takes the LOD path
	constexpr unsigned MinLODPointCount = 100000;
	//! Longest wait for the LOD structure (ms)
	constexpr int WaitMs = 30000;

	//! A cloud of 'Count' points with its colors shown, in a display, with a ready LOD structure
	/** Destroy it before the harness (the destructor of the cloud frees its GPU buffers in the harness context).
	 **/
	struct LODCloud
	{
		StubDisplay                   display;
		std::unique_ptr<ccPointCloud> cloud;

		//! Builds the cloud and paints (camera still) until its LOD structure is ready
		/** As in the application, the draw starts the build (never initLOD: a second call starts the build again, #93).
		    \return empty when the cloud is ready, else the reason
		**/
		QString create(GLTestHarness& h, unsigned count = Count)
		{
			cloud = CloudFixtures::MakeCloud(count);
			if (!cloud)
			{
				return "allocation failed";
			}
			cloud->showColors(true);
			cloud->setDisplay(&display); // with a display, the old path builds the VBOs of the cloud (vboSet)

			CC_DRAW_CONTEXT& ctx      = h.context();
			ctx.display               = &display; // an entity draws only in its own display
			ctx.drawingFlags          = CC_DRAW_3D | CC_LOD_ACTIVATED;
			ctx.decimateCloudOnMove   = true;
			ctx.minLODPointCount      = MinLODPointCount;
			ctx.movingCloudPointCount = MinLODPointCount;
			ctx.currentLODLevel       = 0;
			ctx.stereoPassIndex       = 0;
			ctx.cameraMoving          = false;

			const bool ready = QTest::qWaitFor([&]()
			                                   {
				                                   const QImage image = h.render(*cloud);
				                                   return !image.isNull() && cloud->hasUsableLOD(); },
			                                   WaitMs);
			if (!ready)
			{
				return "the LOD structure is not ready";
			}
			// the draws of the wait built the cache (no index map yet: the decimated draw of the cache), and the
			// still LOD passes since then kept it: each test starts with no cache buffer
			cloud->releaseGLCache();
			return cloud->glCache().byteCount() == 0 ? QString() : QString("the cache buffers are not released");
		}

		~LODCloud()
		{
			if (cloud)
			{
				cloud->setDisplay(nullptr);
			}
		}
	};

	//! One level-0 frame: the camera moving or still, the cache switch on or off (the view rule asserted: null image when it fails)
	QImage Level0Frame(GLTestHarness& h, ccPointCloud& cloud, bool cameraMoving, bool cacheEnabled, ccGLDrawStats& stats)
	{
		CC_DRAW_CONTEXT& ctx = h.context();
		ccPointCloud::SetGLCacheEnabled(cacheEnabled);
		ctx.cameraMoving             = cameraMoving;
		ctx.currentLODLevel          = 0;
		ctx.moreLODPointsAvailable   = false;
		ctx.higherLODLevelsAvailable = false;
		stats                        = ccGLDrawStats{};
		ctx.drawStats                = &stats;
		const QImage image           = RenderWithViewRule(h, cloud);
		ctx.drawStats                = nullptr;
		return image;
	}

	//! The stride clamp of the decimated draws: the largest step whose position stride is within GL_MAX_VERTEX_ATTRIB_STRIDE
	unsigned StrideClamp(GLTestHarness& h)
	{
		GLint maxStride = 2048;
#ifdef GL_MAX_VERTEX_ATTRIB_STRIDE
		h.gl()->glGetIntegerv(GL_MAX_VERTEX_ATTRIB_STRIDE, &maxStride);
		h.gl()->glGetError(); // a GL 2.1 context may not know the value: the default stays
#endif
		return static_cast<unsigned>(maxStride) / (3 * sizeof(PointCoordinateType));
	}
} // namespace

class TestCloudLODCachedDraw : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void movingLevel0IsStrideDraw();
	void stillLevel0IsIndexPass();
	void smallThresholdIsClamped();
	void notCachedCloudKeepsOldLevel0();
	void visibilityTableKeepsOldLevel0();
	void refusedCacheKeepsOldLevel0();
	void movingHigherLevelIsIndexPass();
};

void TestCloudLODCachedDraw::cleanup()
{
	ccPointCloud::SetGLCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::onAllocate         = nullptr;
}

void TestCloudLODCachedDraw::movingLevel0IsStrideDraw()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	ccGLDrawStats moving;
	const QImage  image = Level0Frame(h, cloud, true, true, moving);
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QVERIFY(GLTestHarness::DrawnFraction(image) > 0.0);
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	// step = ceil(300,000 / 100,000) = 3: floor(65,536 / 3) for each of the 4 full blocks, then floor(37,856 / 3)
	QCOMPARE(moving.pointsSent, std::uint64_t(4 * (65536 / 3) + 37856 / 3));
	QCOMPARE(moving.pointsSent, DecimatedPointCount(Count, 3));
	// the view rule holds every point in view: every block is drawn, one call per block
	QCOMPARE(moving.blocksTotal, BlockCount(Count));
	QCOMPARE(moving.blocksDrawn, BlockCount(Count));
	QCOMPARE(moving.cloudDrawCalls, BlockCount(Count));
	// no octree work and no LOD pass
	QCOMPARE(moving.lodPasses, std::uint64_t(0));
	QCOMPARE(moving.lodResetNs, std::int64_t(0));
	QCOMPARE(moving.lodVisibilityNs, std::int64_t(0));
	QCOMPARE(moving.lodIndexMapNs, std::int64_t(0));
	QCOMPARE(moving.lodCopyNs, std::int64_t(0));
	QCOMPARE(moving.bytesIndexLists, std::uint64_t(0));
	QCOMPARE(moving.bytesStreamUploads, std::uint64_t(0));
	// the cycle stays at level 0
	QVERIFY(h.context().moreLODPointsAvailable);
	QVERIFY(!h.context().higherLODLevelsAvailable);
	// the cache and the VBOs of the cloud never hold buffers at the same time
	QVERIFY(cloud.glCache().byteCount() > 0);
	QCOMPARE(cloud.vboSize(), std::size_t(0));

	// the same points as the decimated draw of the old path (the second stereo pass asks for no index map;
	// ceil(300,000 / minLODPointCount) is the same step 3)
	h.context().stereoPassIndex = 1;
	ccGLDrawStats oldStats;
	const QImage  oldDecimated  = Level0Frame(h, cloud, false, false, oldStats);
	h.context().stereoPassIndex = 0;
	QVERIFY(!oldDecimated.isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QCOMPARE(oldStats.pointsSent, moving.pointsSent);
	QCOMPARE(DifferingPixels(image, oldDecimated), 0);

	// positive control: the still frame of the same view is an LOD pass, so the checks above can fail
	ccGLDrawStats still;
	QVERIFY(!Level0Frame(h, cloud, false, true, still).isNull());
	QVERIFY(still.lodPasses >= 1);
	QVERIFY(still.lodVisibilityNs > 0);
}

void TestCloudLODCachedDraw::stillLevel0IsIndexPass()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	// the old-path level 0: the cache switch off
	ccGLDrawStats oldStats;
	const QImage  old = Level0Frame(h, cloud, false, false, oldStats);
	QVERIFY2(!old.isNull(), "view rule or GL failed");
	QVERIFY(GLTestHarness::DrawnFraction(old) > 0.0);
	QVERIFY(oldStats.lodPasses >= 1);

	// a moving frame builds the cache
	const unsigned builds = cloud.glCache().rebuildCount(Kind::Position);
	ccGLDrawStats first;
	QVERIFY(!Level0Frame(h, cloud, true, true, first).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(first.buildsPosition, 1u);
	QCOMPARE(cloud.glCache().rebuildCount(Kind::Position), builds + 1);

	// the camera stops: today's LOD pass, the same image as the cache switch off
	ccGLDrawStats still;
	const QImage  stillImage = Level0Frame(h, cloud, false, true, still);
	QVERIFY(!stillImage.isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QVERIFY(still.lodPasses >= 1);
	QCOMPARE(still.lodLevel, std::uint32_t(0));
	QVERIFY(still.lodVisibilityNs > 0);
	QCOMPARE(DifferingPixels(stillImage, old), 0);
	// an LOD pass keeps the cache buffers (ruling 10) and builds no VBO: never both
	QVERIFY(cloud.glCache().byteCount() > 0);
	QCOMPARE(cloud.vboSize(), std::size_t(0));

	// the next moving frame draws from the kept cache: no build
	ccGLDrawStats next;
	QVERIFY(!Level0Frame(h, cloud, true, true, next).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(next.buildsPosition, 0u);
	QCOMPARE(next.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(cloud.glCache().rebuildCount(Kind::Position), builds + 1);

	// positive control: a draw that leaves the cached path otherwise (LOD off: a full draw of the old path)
	// still frees the cache, so the next moving frame builds again
	ccPointCloud::SetGLCacheEnabled(false);
	h.context().drawingFlags &= ~CC_LOD_ACTIVATED;
	QVERIFY(!RenderWithViewRule(h, cloud).isNull());
	h.context().drawingFlags |= CC_LOD_ACTIVATED;
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QCOMPARE(cloud.glCache().byteCount(), std::size_t(0));
	QVERIFY(cloud.vboSize() > 0);
	ccGLDrawStats rebuilt;
	QVERIFY(!Level0Frame(h, cloud, true, true, rebuilt).isNull());
	QCOMPARE(rebuilt.buildsPosition, 1u);
	QCOMPARE(cloud.vboSize(), std::size_t(0));
}

void TestCloudLODCachedDraw::smallThresholdIsClamped()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	const unsigned clamp = StrideClamp(h);
	QVERIFY(clamp > 1);
	QVERIFY(clamp < Count); // the unclamped step (300,000) is above the clamp

	h.context().movingCloudPointCount = 1;
	ccGLDrawStats moving;
	const QImage  image               = Level0Frame(h, cloud, true, true, moving);
	h.context().movingCloudPointCount = MinLODPointCount;
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(moving.pointsSent, DecimatedPointCount(Count, clamp));
	QVERIFY(moving.pointsSent > 0);
	QCOMPARE(moving.lodPasses, std::uint64_t(0));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// a value of 0 is the same as 1 (the smallest picture), not a division by zero
	h.context().movingCloudPointCount = 0;
	ccGLDrawStats zero;
	QVERIFY(!Level0Frame(h, cloud, true, true, zero).isNull());
	h.context().movingCloudPointCount = MinLODPointCount;
	QCOMPARE(zero.pointsSent, moving.pointsSent);
}

void TestCloudLODCachedDraw::notCachedCloudKeepsOldLevel0()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	ccGLDrawStats stillStats;
	const QImage  still = Level0Frame(h, cloud, false, false, stillStats);
	ccGLDrawStats movingStats;
	const QImage  moving = Level0Frame(h, cloud, true, false, movingStats);
	QVERIFY2(!still.isNull() && !moving.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QVERIFY(movingStats.lodPasses >= 1);
	QVERIFY(movingStats.lodVisibilityNs > 0);
	QCOMPARE(movingStats.pointsSent, stillStats.pointsSent);
	QCOMPARE(DifferingPixels(moving, still), 0);

	// positive control: with the cache on, the moving image is the stride draw, another picture
	ccGLDrawStats strideStats;
	const QImage  stride = Level0Frame(h, cloud, true, true, strideStats);
	QVERIFY(!stride.isNull());
	QCOMPARE(strideStats.lodPasses, std::uint64_t(0));
	QVERIFY(DifferingPixels(stride, still) > 0);
}

void TestCloudLODCachedDraw::visibilityTableKeepsOldLevel0()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;
	QVERIFY(cloud.resetVisibilityArray()); // every point visible: a cloud that never draws from the cache

	ccGLDrawStats moving;
	QVERIFY(!Level0Frame(h, cloud, true, true, moving).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QVERIFY(moving.lodPasses >= 1);
	QVERIFY(moving.lodVisibilityNs > 0);
	QCOMPARE(cloud.glCache().byteCount(), std::size_t(0));
}

void TestCloudLODCachedDraw::refusedCacheKeepsOldLevel0()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	ccGLDrawStats stillStats;
	const QImage  still = Level0Frame(h, cloud, false, true, stillStats);
	QVERIFY(!still.isNull());
	const bool stillMore   = h.context().moreLODPointsAvailable;
	const bool stillHigher = h.context().higherLODLevelsAvailable;

	// the build of the cache fails: the moving frame is today's LOD pass (the octree work is done after the refusal)
	ccGLBufferTestHooks::failNextAllocation = true;
	ccGLDrawStats moving;
	const QImage  image                     = Level0Frame(h, cloud, true, true, moving);
	ccGLBufferTestHooks::failNextAllocation = false;
	QVERIFY(!image.isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QVERIFY(moving.lodPasses >= 1);
	QVERIFY(moving.lodVisibilityNs > 0);
	// the cycle goes on as after today's pass
	QCOMPARE(h.context().moreLODPointsAvailable, stillMore);
	QCOMPARE(h.context().higherLODLevelsAvailable, stillHigher);
	QCOMPARE(DifferingPixels(image, still), 0);
	QCOMPARE(cloud.vboSize(), std::size_t(0));
}

void TestCloudLODCachedDraw::movingHigherLevelIsIndexPass()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// above one LOD pass (1,048,576 points): level 0 does not show every point, so level 1 has points
	LODCloud lod;
	{
		const QString why = lod.create(h, 1200000);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	// level 0 still (flags the visibility), then level 1 with the camera moving: the rule is for level 0 only
	ccGLDrawStats level0;
	QVERIFY(!Level0Frame(h, cloud, false, true, level0).isNull());
	QVERIFY(h.context().moreLODPointsAvailable || h.context().higherLODLevelsAvailable);
	CC_DRAW_CONTEXT& ctx = h.context();
	ctx.cameraMoving     = true;
	ctx.currentLODLevel  = 1;
	ccGLDrawStats level1;
	ctx.drawStats       = &level1;
	const QImage image  = RenderWithViewRule(h, cloud);
	ctx.drawStats       = nullptr;
	ctx.currentLODLevel = 0;
	ctx.cameraMoving    = false;
	QVERIFY(!image.isNull());
	QVERIFY(level1.lodPasses >= 1);
	QCOMPARE(level1.lodLevel, std::uint32_t(1));
}

QTEST_MAIN(TestCloudLODCachedDraw)
#include "TestCloudLODCachedDraw.moc"
