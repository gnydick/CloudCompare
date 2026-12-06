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

// Level 0 of the LOD cycle of a cached cloud (#65): a stride-decimated draw of the GPU cache while the camera moves;
// with the camera still, every point of the cache when the budget gives it room (#112, owner 2026-11-29), else
// today's LOD pass (an index map, the old path).
// An LOD pass is a draw with lodPasses >= 1 (owner ruling 12, 2026-11-28: bytesIndexLists stays for the cached LOD pass, #100).
// Each image test asserts the view rule on each render (RenderWithViewRule).
// The stride limit is the setting "When moved, decimate clouds over" (minLODPointCount): a moving frame sends at most
// that number of points (#198, owner 2026-12-04).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLDecimStep.h>
#include <ccGLDrawStats.h>
#include <ccGLMemoryBudget.h>
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccHObject.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLTestHarness.h"
#include "StubDisplay.h"
#include "ViewFitHelpers.h"

// CCCoreLib
#include <CCConst.h>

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
	//! The setting "When moved, decimate clouds over" of the tests: the cloud takes the LOD path, and a moving cached
	//! frame sends at most this number of points: step ceil(300,000 / 100,000) = 3
	constexpr unsigned MinLODPointCount = 100000;
	static_assert((Count + MinLODPointCount - 1) / MinLODPointCount == 3, "the stride of the tests");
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
			// the draws of the wait built the cache (no index map yet: the decimated draw of the cache; then, with the
			// LOD structure ready, the still level 0 draws every point from it): each test starts with no cache buffer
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
	/** As the window: the LOD flags are reset once per frame, before the draw of the scene ('scene': a cloud, or a group).
	**/
	QImage Level0Frame(GLTestHarness& h, ccHObject& scene, bool cameraMoving, bool cacheEnabled, ccGLDrawStats& stats)
	{
		CC_DRAW_CONTEXT& ctx = h.context();
		ccPointCloud::SetGLCacheEnabled(cacheEnabled);
		ctx.cameraMoving             = cameraMoving;
		ctx.currentLODLevel          = 0;
		ctx.moreLODPointsAvailable   = false;
		ctx.higherLODLevelsAvailable = false;
		stats                        = ccGLDrawStats{};
		ctx.drawStats                = &stats;
		const QImage image           = RenderWithViewRule(h, scene);
		ctx.drawStats                = nullptr;
		return image;
	}

	//! One frame at an LOD level above 0, with the camera still or moving (the view rule asserted: null image when it fails)
	/** The camera is still after it. **/
	QImage HigherLevelFrame(GLTestHarness& h, ccHObject& scene, unsigned char level, ccGLDrawStats& stats, bool cameraMoving = false)
	{
		CC_DRAW_CONTEXT& ctx         = h.context();
		ctx.cameraMoving             = cameraMoving;
		ctx.currentLODLevel          = level;
		ctx.moreLODPointsAvailable   = false;
		ctx.higherLODLevelsAvailable = false;
		stats                        = ccGLDrawStats{};
		ctx.drawStats                = &stats;
		const QImage image           = RenderWithViewRule(h, scene);
		ctx.drawStats                = nullptr;
		ctx.currentLODLevel          = 0;
		ctx.cameraMoving             = false;
		return image;
	}

	//! The process budget
	ccGLMemoryBudget& Budget()
	{
		return ccGLProcessMemoryResidency().budget();
	}

	//! Two LOD clouds in one view (#207): 'cached' draws first and fits the budget, 'refused' stays off the cache (#112)
	/** Both above one LOD pass (1,048,576 points): the level 1 of each has points (an LOD pass of 'cached' at level 1
	    would draw some). Destroy it before the harness.
	**/
	struct CachedAndRefusedScene
	{
		static constexpr unsigned PointCount = 1200000;

		LODCloud  refusedLod;
		LODCloud  cachedLod;
		ccHObject scene{"scene"};

		ccPointCloud& cached()
		{
			return *cachedLod.cloud;
		}
		ccPointCloud& refused()
		{
			return *refusedLod.cloud;
		}

		//! \return empty when the scene is ready, else the reason
		QString create(GLTestHarness& h)
		{
			QString why = refusedLod.create(h, PointCount);
			if (why.isEmpty())
			{
				why = cachedLod.create(h, PointCount);
			}
			if (!why.isEmpty())
			{
				return why;
			}
			// one view: both clouds in the display of 'refused'; the scene draws 'cached' first, then 'refused'
			// (the LOD flags of the frame are the ones that 'refused' sets last)
			cached().setDisplay(&refusedLod.display);
			h.context().display = &refusedLod.display;
			if (!scene.addChild(&cached(), ccHObject::DP_NONE) || !scene.addChild(&refused(), ccHObject::DP_NONE))
			{
				return "the scene takes no child";
			}
			scene.setDisplay(&refusedLod.display);

			// 'cached' above 'refused'; the budget holds 'cached' and half of 'refused'
			ccGLSetRankOrder({&cached(), &refused()}, ccGLProcessMemoryResidency());
			const std::uint64_t cloudBytes = static_cast<std::uint64_t>(PointCount) * (sizeof(CCVector3) + 4);
			Budget().setLimit(cloudBytes + cloudBytes / 2);
			return {};
		}

		~CachedAndRefusedScene()
		{
			scene.detachAllChildren();
			if (cachedLod.cloud)
			{
				cachedLod.cloud->setDisplay(&cachedLod.display);
			}
		}
	};

	//! The paints of one view in the process residency, as the window makes them (beginFrame, the draws, endFrame)
	/** The tests of this file draw in the frame that is open from the start of the process. The destructor opens a frame
	    again, so a test after this one still draws in an open frame.
	**/
	struct ResidencyPaints
	{
		void begin()
		{
			ccGLProcessMemoryResidency().beginFrame();
		}
		//! \return ccGLMemoryResidency::endFrame: the window asks for one more paint (a settle paint)
		bool end()
		{
			return ccGLProcessMemoryResidency().endFrame();
		}
		~ResidencyPaints()
		{
			ccGLProcessMemoryResidency().beginFrame();
		}
	};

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
	void movingLodOffDrawsEveryPoint();
	void stillLevel0DrawsWholeCache();
	void stillLevel0RefusedIsIndexPass();
	void stillWholeCacheEndsCycle();
	void stillLevel0AfterMovingKeepsCache();
	void wholeCacheKeepsOtherCloudCycle();
	void smallThresholdIsClamped();
	void notCachedCloudKeepsOldLevel0();
	void visibilityTableLevel0FromCache();
	void refusedCacheKeepsOldLevel0();
	void movingHigherLevelIsIndexPass();
	void movingCachedHigherLevelDrawsNothing();
	void movingCachedHigherLevelStaysShown();
	void higherLevelWithoutPointsStaysShown();
};

void TestCloudLODCachedDraw::cleanup()
{
	ccPointCloud::SetGLCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::onAllocate         = nullptr;
	Budget().setLimit(ccGLMemoryBudget::FallbackLimit);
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
	// step = ceil(300,000 / MinLODPointCount) = 3: floor(65,536 / 3) for each of the 4 full blocks, then floor(37,856 / 3):
	// 4 x 21,845 + 12,618 = 99,998 points, at most the setting (100,000) and more than half of it
	QCOMPARE(moving.pointsSent, std::uint64_t(4 * (65536 / 3) + 37856 / 3));
	QCOMPARE(moving.pointsSent, DecimatedPointCount(Count, 3));
	QCOMPARE(moving.pointsSent, std::uint64_t(99998));
	QVERIFY(moving.pointsSent <= MinLODPointCount);
	QVERIFY(2 * moving.pointsSent > MinLODPointCount);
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
	// its step is ceil(300,000 / minLODPointCount), the same step 3)
	h.context().stereoPassIndex = 1;
	ccGLDrawStats oldStats;
	const QImage  oldDecimated  = Level0Frame(h, cloud, false, false, oldStats);
	h.context().stereoPassIndex = 0;
	QVERIFY(!oldDecimated.isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QCOMPARE(oldStats.pointsSent, moving.pointsSent);
	QCOMPARE(DifferingPixels(image, oldDecimated), 0);

	// positive control: the still frame of the same view with the cache switch off is an LOD pass, so the checks above can fail
	ccGLDrawStats still;
	QVERIFY(!Level0Frame(h, cloud, false, false, still).isNull());
	QVERIFY(still.lodPasses >= 1);
	QVERIFY(still.lodVisibilityNs > 0);
}

//! #200, the cloud side: with the L.O.D. of the window off (no CC_LOD_ACTIVATED flag), a moving frame of a cached cloud
//! draws every point. Every expected count comes from the setup (Count, MinLODPointCount), none from a run.
void TestCloudLODCachedDraw::movingLodOffDrawsEveryPoint()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&    cloud = *lod.cloud;
	CC_DRAW_CONTEXT& ctx   = h.context();

	// the cloud is over the setting and "decimate clouds on move" is on: only the L.O.D. flag differs between the
	// two moving frames below
	QVERIFY(Count > MinLODPointCount);
	QVERIFY(ctx.decimateCloudOnMove);
	QCOMPARE(ctx.minLODPointCount, MinLODPointCount);

	// the reference picture: the still frame of the cache, every point (the cache is built here)
	ccGLDrawStats still;
	const QImage  stillImage = Level0Frame(h, cloud, false, true, still);
	QVERIFY2(!stillImage.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(still.pointsSent, std::uint64_t(Count));

	// the L.O.D. off, the camera moving: every point of the cache, the picture of the still frame, no build
	ctx.drawingFlags &= ~CC_LOD_ACTIVATED;
	ccGLDrawStats lodOff;
	const QImage  lodOffImage = Level0Frame(h, cloud, true, true, lodOff);
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY2(!lodOffImage.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(lodOff.pointsSent, std::uint64_t(Count));
	QCOMPARE(lodOff.blocksDrawn, BlockCount(Count));
	QCOMPARE(lodOff.lodPasses, std::uint64_t(0));
	QCOMPARE(lodOff.buildsPosition, 0u);
	QCOMPARE(DifferingPixels(lodOffImage, stillImage), 0);

	// positive control: the L.O.D. on, the same moving frame of the same cache is thinned (step 3, as
	// movingLevel0IsStrideDraw), and its picture is another one: both observers above see a thinned cloud
	ccGLDrawStats lodOn;
	const QImage  lodOnImage = Level0Frame(h, cloud, true, true, lodOn);
	QVERIFY2(!lodOnImage.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(lodOn.pointsSent, DecimatedPointCount(Count, 3));
	QVERIFY(lodOn.pointsSent < std::uint64_t(Count));
	QVERIFY(DifferingPixels(lodOnImage, stillImage) > 0);
}

void TestCloudLODCachedDraw::stillLevel0DrawsWholeCache()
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

	// the reference: a full draw of the old path (LOD off, the cache switch off)
	ccPointCloud::SetGLCacheEnabled(false);
	h.context().drawingFlags &= ~CC_LOD_ACTIVATED;
	ccGLDrawStats fullStats;
	h.context().drawStats = &fullStats;
	const QImage full     = RenderWithViewRule(h, cloud);
	h.context().drawStats = nullptr;
	h.context().drawingFlags |= CC_LOD_ACTIVATED;
	QVERIFY2(!full.isNull(), "view rule or GL failed");
	QCOMPARE(fullStats.pointsSent, std::uint64_t(Count));
	cloud.releaseVBOs();
	QCOMPARE(cloud.vboSize(), std::size_t(0));

	// the camera is still and the budget has room: the cache is built in this frame and every point is drawn from it
	ccGLDrawStats still;
	const QImage  image = Level0Frame(h, cloud, false, true, still);
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(still.buildsPosition, 1u);
	QCOMPARE(still.pointsSent, std::uint64_t(Count));
	QCOMPARE(still.blocksDrawn, BlockCount(Count));
	// no octree work and no LOD pass
	QCOMPARE(still.lodPasses, std::uint64_t(0));
	QCOMPARE(still.lodVisibilityNs, std::int64_t(0));
	QCOMPARE(still.lodIndexMapNs, std::int64_t(0));
	QCOMPARE(still.bytesIndexLists, std::uint64_t(0));
	QCOMPARE(still.bytesStreamUploads, std::uint64_t(0));
	// the cycle ends: no more LOD pass for this cloud
	QVERIFY(!h.context().moreLODPointsAvailable);
	QVERIFY(!h.context().higherLODLevelsAvailable);
	// the cache holds the bytes; the cache and the VBOs never both hold buffers
	QVERIFY(cloud.glCache().byteCount() > 0);
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(cloud.getUniqueID()), static_cast<std::uint64_t>(cloud.glCache().byteCount()));
	QCOMPARE(cloud.vboSize(), std::size_t(0));
	// the same picture as the full draw of the old path
	QCOMPARE(DifferingPixels(image, full), 0);

	// the next still frame draws from the kept cache: no build
	ccGLDrawStats next;
	QVERIFY(!Level0Frame(h, cloud, false, true, next).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(next.buildsPosition, 0u);
	QCOMPARE(next.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(next.pointsSent, std::uint64_t(Count));
}

void TestCloudLODCachedDraw::stillLevel0RefusedIsIndexPass()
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

	// the budget is too small for the cache: the still frame is today's LOD pass (an index map), with no GPU bytes
	Budget().setLimit(1);
	ccGLDrawStats refused;
	const QImage  image = Level0Frame(h, cloud, false, true, refused);
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QVERIFY(GLTestHarness::DrawnFraction(image) > 0.0);
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QVERIFY(refused.lodPasses >= 1);
	QCOMPARE(refused.lodLevel, std::uint32_t(0));
	QVERIFY(refused.lodVisibilityNs > 0);
	QCOMPARE(refused.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(cloud.glCache().byteCount(), std::size_t(0));
	QCOMPARE(cloud.vboSize(), std::size_t(0));
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(cloud.getUniqueID()), std::uint64_t(0));

	// the same picture as today's still LOD pass (the cache switch off)
	ccGLDrawStats old;
	const QImage  oldImage = Level0Frame(h, cloud, false, false, old);
	QVERIFY(!oldImage.isNull());
	QCOMPARE(refused.pointsSent, old.pointsSent);
	QCOMPARE(DifferingPixels(image, oldImage), 0);

	// positive control: with room in the budget, the same frame draws from the cache
	// (the refused mark may hold the cloud back for a frame: a few frames at most)
	Budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	ccGLDrawStats fits;
	bool          cached = false;
	for (int frame = 0; frame < 3 && !cached; ++frame)
	{
		QVERIFY(!Level0Frame(h, cloud, false, true, fits).isNull());
		cached = (cloud.lastDrawPath() == DrawPath::Cached);
	}
	QVERIFY(cached);
	QCOMPARE(fits.lodPasses, std::uint64_t(0));
	QVERIFY(cloud.glCache().byteCount() > 0);
}

void TestCloudLODCachedDraw::stillWholeCacheEndsCycle()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// above one LOD pass (1,048,576 points): level 0 of an LOD pass does not show every point, so level 1 has points
	constexpr unsigned BigCount = 1200000;
	LODCloud           lod;
	{
		const QString why = lod.create(h, BigCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	// positive control: with the cache switch off, the still level 0 is an LOD pass and level 1 draws more points
	ccGLDrawStats oldLevel0;
	QVERIFY(!Level0Frame(h, cloud, false, false, oldLevel0).isNull());
	QVERIFY(oldLevel0.lodPasses >= 1);
	QVERIFY(h.context().moreLODPointsAvailable || h.context().higherLODLevelsAvailable);
	ccGLDrawStats oldLevel1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, oldLevel1).isNull());
	QVERIFY(oldLevel1.lodPasses >= 1);
	QVERIFY(oldLevel1.pointsSent > 0);

	// the cache switch on: level 0 draws every point from the cache and ends the cycle
	ccPointCloud::SetGLCacheEnabled(true);
	ccGLDrawStats level0;
	QVERIFY(!Level0Frame(h, cloud, false, true, level0).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(level0.pointsSent, std::uint64_t(BigCount));
	QCOMPARE(level0.lodPasses, std::uint64_t(0));
	QVERIFY(!h.context().moreLODPointsAvailable);
	QVERIFY(!h.context().higherLODLevelsAvailable);
	const std::size_t bytes = cloud.glCache().byteCount();
	QVERIFY(bytes > 0);

	// a later level of the same cycle (another cloud of the view goes on) draws nothing more, and keeps the cache
	ccGLDrawStats level1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, level1).isNull());
	QCOMPARE(level1.pointsSent, std::uint64_t(0));
	QCOMPARE(level1.lodPasses, std::uint64_t(0));
	QCOMPARE(level1.lodIndexMapNs, std::int64_t(0));
	QCOMPARE(cloud.glCache().byteCount(), bytes);
	QCOMPARE(cloud.vboSize(), std::size_t(0));

	// the next cycle starts again at level 0: every point from the kept cache
	ccGLDrawStats nextLevel0;
	QVERIFY(!Level0Frame(h, cloud, false, true, nextLevel0).isNull());
	QCOMPARE(nextLevel0.pointsSent, std::uint64_t(BigCount));
	QCOMPARE(nextLevel0.bytesBufferBuilds, std::uint64_t(0));
}

void TestCloudLODCachedDraw::stillLevel0AfterMovingKeepsCache()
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

	// a moving frame builds the cache
	const unsigned builds = cloud.glCache().rebuildCount(Kind::Position);
	ccGLDrawStats first;
	QVERIFY(!Level0Frame(h, cloud, true, true, first).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(first.buildsPosition, 1u);
	QCOMPARE(cloud.glCache().rebuildCount(Kind::Position), builds + 1);

	// the camera stops: every point from the kept cache, no build
	ccGLDrawStats still;
	QVERIFY(!Level0Frame(h, cloud, false, true, still).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(still.pointsSent, std::uint64_t(Count));
	QCOMPARE(still.lodPasses, std::uint64_t(0));
	QCOMPARE(still.buildsPosition, 0u);
	QCOMPARE(still.bytesBufferBuilds, std::uint64_t(0));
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

void TestCloudLODCachedDraw::wholeCacheKeepsOtherCloudCycle()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// 'refused': above one LOD pass (1,048,576 points), so its level 1 has points; 'cached': the cloud of the tests
	constexpr unsigned RefusedCount = 1200000;
	LODCloud           refusedLod;
	{
		const QString why = refusedLod.create(h, RefusedCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	LODCloud cachedLod;
	{
		const QString why = cachedLod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& refused = *refusedLod.cloud;
	ccPointCloud& cached  = *cachedLod.cloud;

	// one view: both clouds in the display of 'refused'; the scene draws 'refused' first, then 'cached'
	cached.setDisplay(&refusedLod.display);
	h.context().display = &refusedLod.display;
	ccHObject scene("scene");
	QVERIFY(scene.addChild(&refused, ccHObject::DP_NONE));
	QVERIFY(scene.addChild(&cached, ccHObject::DP_NONE));
	scene.setDisplay(&refusedLod.display);

	// 'cached' above 'refused'; the budget holds 'cached' and half of 'refused': 'refused' cannot evict it
	ccGLSetRankOrder({&cached, &refused}, ccGLProcessMemoryResidency());
	const std::uint64_t cachedBytes  = static_cast<std::uint64_t>(Count) * (sizeof(CCVector3) + 4);
	const std::uint64_t refusedBytes = static_cast<std::uint64_t>(RefusedCount) * (sizeof(CCVector3) + 4);
	Budget().setLimit(cachedBytes + refusedBytes / 2);

	// level 0, the camera still: 'refused' is an LOD pass, 'cached' draws every point from its cache
	ccGLDrawStats level0;
	QVERIFY2(!Level0Frame(h, scene, false, true, level0).isNull(), "view rule or GL failed");
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QVERIFY(cached.glCache().byteCount() > 0);
	QCOMPARE(refused.lastDrawPath(), DrawPath::Old);
	QCOMPARE(refused.glCache().byteCount(), std::size_t(0));
	QVERIFY(level0.lodPasses >= 1);
	// the cycle goes on for 'refused', although 'cached' drew last
	QVERIFY2(h.context().moreLODPointsAvailable || h.context().higherLODLevelsAvailable,
	         "the whole draw of 'cached' ended the LOD cycle of 'refused'");

	// level 1: 'refused' draws more points; 'cached' draws nothing more and keeps its cache
	const std::size_t cachedHeld = cached.glCache().byteCount();
	ccGLDrawStats     level1;
	QVERIFY(!HigherLevelFrame(h, scene, 1, level1).isNull());
	QVERIFY(level1.lodPasses >= 1);
	QCOMPARE(level1.lodLevel, std::uint32_t(1));
	QVERIFY(level1.pointsSent > 0);
	QCOMPARE(cached.glCache().byteCount(), cachedHeld);

	// positive control: 'cached' alone ends the cycle (the window resets the flags; no cloud sets them)
	ccGLDrawStats alone;
	QVERIFY(!Level0Frame(h, cached, false, true, alone).isNull());
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QVERIFY(!h.context().moreLODPointsAvailable);
	QVERIFY(!h.context().higherLODLevelsAvailable);

	scene.detachAllChildren();
	cached.setDisplay(&cachedLod.display);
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

	// the setting 1: the unclamped step, ceil(300,000 / 1), is above the clamp. The clamped stride sends more points than
	// the setting: the stride clamp is the one exception of "at most the setting" (#238)
	h.context().minLODPointCount = 1;
	ccGLDrawStats moving;
	const QImage  image          = Level0Frame(h, cloud, true, true, moving);
	h.context().minLODPointCount = MinLODPointCount;
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(moving.pointsSent, DecimatedPointCount(Count, clamp));
	QVERIFY(moving.pointsSent > 0);
	QCOMPARE(moving.lodPasses, std::uint64_t(0));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// a value of 0 is the same as 1 (the smallest picture), not a division by zero
	h.context().minLODPointCount = 0;
	ccGLDrawStats zero;
	QVERIFY(!Level0Frame(h, cloud, true, true, zero).isNull());
	h.context().minLODPointCount = MinLODPointCount;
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

//! #202: a cloud with a visibility table draws level 0 from the cache: the stride draw of its visible points while the camera
//! moves, every visible point with the camera still; no LOD pass
void TestCloudLODCachedDraw::visibilityTableLevel0FromCache()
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
	// the even points hidden (a write through the non-const getter, as the segment tool)
	QVERIFY(cloud.resetVisibilityArray());
	ccGenericPointCloud::VisibilityTableType& visibility = cloud.getTheVisibilityArray();
	for (unsigned i = 0; i < Count; ++i)
	{
		visibility[i] = (i % 2 == 0) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
	}

	// the moving frame: step 3 (MinLODPointCount). Per block of 65,536 points (an even start s), the points s + 3k for
	// k < floor(size / 3); s + 3k is odd (visible) when k is odd. 4 full blocks: 21845 points, 10922 visible each;
	// the last block (37856 points): 12618 points, 6309 visible. 4 x 10922 + 6309 = 49997
	ccGLDrawStats moving;
	QVERIFY(!Level0Frame(h, cloud, true, true, moving).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(moving.lodPasses, std::uint64_t(0));
	QCOMPARE(moving.pointsSent, std::uint64_t(49997));
	QVERIFY(moving.pointsSent < DecimatedPointCount(Count, 3)); // positive control: the stride holds hidden points

	// the still frame: every visible point (the odd ones), Count / 2
	ccGLDrawStats still;
	QVERIFY(!Level0Frame(h, cloud, false, true, still).isNull());
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(still.lodPasses, std::uint64_t(0));
	QCOMPARE(still.pointsSent, std::uint64_t(Count / 2));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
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

	// the reference: today's still LOD pass (the cache switch off; with it on, the still frame would build the cache)
	ccGLDrawStats stillStats;
	const QImage  still = Level0Frame(h, cloud, false, false, stillStats);
	QVERIFY(!still.isNull());
	QCOMPARE(cloud.glCache().byteCount(), std::size_t(0));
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

	// level 0 still as an LOD pass (the cache switch off: it flags the visibility), then level 1 with the camera moving
	// and the cache switch on: the rule is for level 0 only
	ccGLDrawStats level0;
	QVERIFY(!Level0Frame(h, cloud, false, false, level0).isNull());
	ccPointCloud::SetGLCacheEnabled(true);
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

//! #207: a cloud that drew level 0 from the cache while the camera moves (the stride draw) draws nothing at a later level
//! of the same cycle, when another cloud of the view (off the cache) takes the cycle up: no LOD pass, no old path
void TestCloudLODCachedDraw::movingCachedHigherLevelDrawsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	CachedAndRefusedScene both;
	{
		const QString why = both.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& refused = both.refused();
	ccPointCloud& cached  = both.cached();
	ccHObject&    scene   = both.scene;

	// an earlier cycle of the old path (the cache switch off): both LOD structures flag their visible cells, so a later
	// LOD pass of 'cached' would find points (with no flagged cell, it would find none and hide the old pass)
	ccGLDrawStats earlier;
	QVERIFY(!Level0Frame(h, scene, false, false, earlier).isNull());
	QVERIFY(earlier.lodPasses >= 2);

	// level 0, the camera moving: 'cached' is the stride draw of its cache, 'refused' an LOD pass
	ccGLDrawStats level0;
	QVERIFY2(!Level0Frame(h, scene, true, true, level0).isNull(), "view rule or GL failed");
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(refused.lastDrawPath(), DrawPath::Old);
	QVERIFY(level0.lodPasses >= 1);
	// the window takes the cycle up to level 1 (no more points at level 0, a higher level available)
	QVERIFY2(!h.context().moreLODPointsAvailable && h.context().higherLODLevelsAvailable,
	         "the frame does not take the LOD cycle up: the case of #207 is not reached");
	const std::size_t cachedHeld = cached.glCache().byteCount();
	QVERIFY(cachedHeld > 0);

	// level 1 of the same cycle, the camera still moving: 'cached' alone first (its own stats). It is the first draw of
	// 'cached' at this level: an old LOD pass here would take the points of level 1 (a later draw at the same level
	// could find none left and show zero stats for another reason)
	ccGLDrawStats cachedLevel1;
	QVERIFY(!HigherLevelFrame(h, cached, 1, cachedLevel1, true).isNull());
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cachedLevel1.lodPasses, std::uint64_t(0));
	QCOMPARE(cachedLevel1.lodIndexMapNs, std::int64_t(0));
	QCOMPARE(cachedLevel1.pointsSent, std::uint64_t(0));
	QCOMPARE(cachedLevel1.bytesIndexLists, std::uint64_t(0));
	QCOMPARE(cached.glCache().byteCount(), cachedHeld);
	QCOMPARE(cached.vboSize(), std::size_t(0));

	// then the scene at level 1: 'refused' draws its LOD pass with points, 'cached' still draws nothing of the old path
	ccGLDrawStats sceneLevel1;
	QVERIFY(!HigherLevelFrame(h, scene, 1, sceneLevel1, true).isNull());
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QVERIFY(sceneLevel1.lodPasses >= 1);
	QCOMPARE(sceneLevel1.lodLevel, std::uint32_t(1));
	QVERIFY(sceneLevel1.pointsSent > 0);
	QCOMPARE(cached.glCache().byteCount(), cachedHeld);

	// positive control: the same cycle with the cache switch off. Level 0 of 'cached' is an LOD pass, and its level 1,
	// drawn alone, is an LOD pass that sends points: the stats above would see an old LOD pass of 'cached' at level 1
	ccGLDrawStats oldLevel0;
	QVERIFY(!Level0Frame(h, scene, true, false, oldLevel0).isNull());
	QCOMPARE(cached.lastDrawPath(), DrawPath::Old);
	ccGLDrawStats oldCachedLevel1;
	QVERIFY(!HigherLevelFrame(h, cached, 1, oldCachedLevel1, true).isNull());
	QCOMPARE(cached.lastDrawPath(), DrawPath::Old);
	QVERIFY(oldCachedLevel1.lodPasses >= 1);
	QCOMPARE(oldCachedLevel1.lodLevel, std::uint32_t(1));
	QVERIFY(oldCachedLevel1.pointsSent > 0);
}

//! #207 review: a cloud that drew level 0 from the cache and draws nothing at a later level is still shown in that paint.
//! The residency sees its draw, so the paint asks for no settle paint for a refused cloud of the same view
void TestCloudLODCachedDraw::movingCachedHigherLevelStaysShown()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	CachedAndRefusedScene both;
	{
		const QString why = both.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&        refused   = both.refused();
	ccPointCloud&        cached    = both.cached();
	ccHObject&           scene     = both.scene;
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
	ResidencyPaints      paints;

	// paint 1: level 0, the camera moving: 'cached' is the stride draw of its cache, 'refused' an LOD pass
	paints.begin();
	ccGLDrawStats level0;
	QVERIFY2(!Level0Frame(h, scene, true, true, level0).isNull(), "view rule or GL failed");
	paints.end();
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(refused.lastDrawPath(), DrawPath::Old);
	QVERIFY2(!h.context().moreLODPointsAvailable && h.context().higherLODLevelsAvailable,
	         "the frame does not take the LOD cycle up: the case of #207 is not reached");
	const std::size_t cachedHeld = cached.glCache().byteCount();
	QVERIFY(cachedHeld > 0);
	QVERIFY(residency.shownOf(cached.getUniqueID()));
	QVERIFY(residency.shownOf(refused.getUniqueID()));

	// paint 2: level 1 of the same cycle: 'cached' draws nothing, 'refused' its LOD pass
	paints.begin();
	ccGLDrawStats level1;
	QVERIFY(!HigherLevelFrame(h, scene, 1, level1, true).isNull());
	const bool settleAfterLevel1 = paints.end();
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QVERIFY(level1.lodPasses >= 1);
	QVERIFY2(!settleAfterLevel1, "the paint asks for a settle paint: the residency took the cached cloud for hidden");
	QVERIFY2(residency.shownOf(cached.getUniqueID()), "the cached cloud is hidden for the residency in a paint that shows it");
	QVERIFY(residency.shownOf(refused.getUniqueID()));
	QCOMPARE(cached.glCache().byteCount(), cachedHeld);

	// positive control: a paint of the view that does not draw 'cached' (really hidden) while 'refused' draws without
	// room: the residency sees 'cached' hidden with its bytes, and the paint asks for a settle paint
	paints.begin();
	ccGLDrawStats alone;
	QVERIFY(!Level0Frame(h, refused, true, true, alone).isNull());
	const bool settleWhenHidden = paints.end();
	QVERIFY(!residency.shownOf(cached.getUniqueID()));
	QVERIFY(settleWhenHidden);
}

//! #207 review: a cloud of the old path whose LOD pass finds no point at a level above 0 draws nothing in that paint,
//! and is still shown for the residency
void TestCloudLODCachedDraw::higherLevelWithoutPointsStaysShown()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// below one LOD pass (1,048,576 points): the still level 0 shows every point, level 1 has none
	LODCloud lod;
	{
		const QString why = lod.create(h);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&        cloud     = *lod.cloud;
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
	ResidencyPaints      paints;

	// paint 1: level 0 of the old path (the cache switch off): an LOD pass
	paints.begin();
	ccGLDrawStats level0;
	QVERIFY(!Level0Frame(h, cloud, false, false, level0).isNull());
	paints.end();
	QCOMPARE(cloud.lastDrawPath(), DrawPath::Old);
	QVERIFY(level0.lodPasses >= 1);
	QVERIFY(level0.pointsSent > 0);
	QVERIFY(residency.shownOf(cloud.getUniqueID()));

	// paint 2: level 1: no point left, the cloud draws nothing
	paints.begin();
	ccGLDrawStats level1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, level1).isNull());
	paints.end();
	QCOMPARE(level1.pointsSent, std::uint64_t(0));
	QVERIFY2(residency.shownOf(cloud.getUniqueID()), "the cloud is hidden for the residency in a paint that shows it");

	// positive control: a paint of the view with no draw of the cloud hides it
	paints.begin();
	paints.end();
	QVERIFY(!residency.shownOf(cloud.getUniqueID()));
}

QTEST_MAIN(TestCloudLODCachedDraw)
#include "TestCloudLODCachedDraw.moc"
