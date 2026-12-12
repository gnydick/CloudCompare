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
// The LOD cycle of a view with several clouds (#215): the flags of a frame are one-way (any cloud with more points holds
// the level), a cloud draws nothing above its highest level, and an LOD pass at a level above 0 needs the cells of the
// cloud flagged at level 0 of the same cycle.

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
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "OneWayFlagTestAccess.h"
#include "StubDisplay.h"
#include "ViewFitHelpers.h"

// CCCoreLib
#include <CCConst.h>

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <array>
#include <atomic>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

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
			return create(h, CloudFixtures::MakeCloud(count), MinLODPointCount);
		}

		//! The same with a cloud that the test made, and the setting "When moved, decimate clouds over" of its paints
		/** The setting stays in the context of the harness.
		    \return empty when the cloud is ready, else the reason
		**/
		QString create(GLTestHarness& h, std::unique_ptr<ccPointCloud> made, unsigned minLODPointCount)
		{
			cloud = std::move(made);
			if (!cloud)
			{
				return "allocation failed";
			}
			cloud->showColors(cloud->hasColors());
			cloud->setDisplay(&display); // with a display, the old path builds the VBOs of the cloud (vboSet)

			CC_DRAW_CONTEXT& ctx      = h.context();
			ctx.display               = &display; // an entity draws only in its own display
			ctx.drawingFlags          = CC_DRAW_3D | CC_LOD_ACTIVATED;
			ctx.decimateCloudOnMove   = true;
			ctx.minLODPointCount      = minLODPointCount;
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
	/** As the window: the LOD flags are reset once per frame, before the draw of the scene ('scene': a cloud, or a group),
	    and a level-0 frame starts a new LOD cycle (#215).
	**/
	QImage Level0Frame(GLTestHarness& h, ccHObject& scene, bool cameraMoving, bool cacheEnabled, ccGLDrawStats& stats)
	{
		CC_DRAW_CONTEXT& ctx = h.context();
		ccGLCacheTestAccess::SetCloudCacheEnabled(cacheEnabled);
		ctx.cameraMoving             = cameraMoving;
		ctx.currentLODLevel          = 0;
		ctx.lodCycle                 = ccLODCycle::Next();
		ccOneWayFlagTestAccess::NewRound(ctx.moreLODPointsAvailable);
		ccOneWayFlagTestAccess::NewRound(ctx.higherLODLevelsAvailable);
		stats                        = ccGLDrawStats{};
		ctx.drawStats                = &stats;
		const QImage image           = RenderWithViewRule(h, scene);
		ctx.drawStats                = nullptr;
		return image;
	}

	//! One frame at an LOD level above 0, with the camera still or moving (the view rule asserted: null image when it fails)
	/** In the LOD cycle of the context (the cycle of the last Level0Frame). The camera is still after it. **/
	QImage HigherLevelFrame(GLTestHarness& h, ccHObject& scene, unsigned char level, ccGLDrawStats& stats, bool cameraMoving = false)
	{
		CC_DRAW_CONTEXT& ctx         = h.context();
		ctx.cameraMoving             = cameraMoving;
		ctx.currentLODLevel          = level;
		ccOneWayFlagTestAccess::NewRound(ctx.moreLODPointsAvailable);
		ccOneWayFlagTestAccess::NewRound(ctx.higherLODLevelsAvailable);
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

	//! LOD clouds in one view, drawn in a chosen order (#215). The scene does not own the clouds
	/** Destroy it before the clouds. **/
	struct OneViewScene
	{
		ccHObject              scene{"scene"};
		std::vector<LODCloud*> members;

		//! Puts the clouds in the display of the first one; the scene draws them in the order given
		/** A second call changes the order.
		    \return false when the scene takes no child
		**/
		bool show(GLTestHarness& h, std::initializer_list<LODCloud*> inDrawOrder)
		{
			leave();
			members           = inDrawOrder;
			StubDisplay* view = &members.front()->display;
			for (LODCloud* member : members)
			{
				member->cloud->setDisplay(view);
				if (!scene.addChild(member->cloud.get(), ccHObject::DP_NONE))
				{
					return false;
				}
			}
			scene.setDisplay(view);
			h.context().display = view;
			return true;
		}

		~OneViewScene()
		{
			leave();
		}

	  private:
		//! Each cloud back in its own display
		void leave()
		{
			scene.detachAllChildren();
			for (LODCloud* member : members)
			{
				member->cloud->setDisplay(&member->display);
			}
			members.clear();
		}
	};

	//! The points of one LOD pass (MAX_POINT_COUNT_PER_LOD_RENDER_PASS of ccPointCloud.cpp, release build)
	constexpr unsigned LODPassPoints = 1u << 20;

	//! A test clock for the timers of the draw statistics (ccGLScopedNsTimer::TestClock): each read is one step after the
	//! read before it, so each timer scope adds exactly one step to its field. A time field then counts its scopes
	constexpr std::int64_t    ClockStepNs = 1000;
	std::atomic<std::int64_t> s_clockReads{0};

	std::int64_t SteppingClockNow()
	{
		return ++s_clockReads * ClockStepNs;
	}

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
	void cycleStaysWhileAnyCloudHasMore();
	void levelAboveHighestDrawsNothing();
	void structureBuiltAfterLevel0RunsNoPass();
	void shownAfterLevel0RunsNoPass();
	void buildingCloudLeavesCycleToOthers();
};

void TestCloudLODCachedDraw::cleanup()
{
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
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
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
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
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(cloud.glResidencyKey()), static_cast<std::uint64_t>(cloud.glCache().byteCount()));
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
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(cloud.glResidencyKey()), std::uint64_t(0));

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
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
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
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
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
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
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
//! of the same cycle, when another cloud of the view (off the cache) asks for it: no LOD pass, no old path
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
	// the flags of the frame (#215, one-way): 'cached' has more points (its stride draw holds the cycle at level 0 while
	// the camera moves) and 'refused' asks for level 1. Before #215 'refused', drawn last, cleared the first flag, and the
	// window took the cycle up to level 1 (the route of #207). The window now stays at level 0; the frames below draw
	// level 1 by hand: the rule of #207 holds for a level-1 frame on any route
	QVERIFY2(h.context().moreLODPointsAvailable && h.context().higherLODLevelsAvailable,
	         "the flags of the frame are not 'more points' (from 'cached') and 'higher level' (from 'refused')");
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
	// the flags of the frame (#215, one-way): 'more points' from 'cached', 'higher level' from 'refused'. The window stays
	// at level 0; paint 2 draws level 1 by hand (see movingCachedHigherLevelDrawsNothing)
	QVERIFY2(h.context().moreLODPointsAvailable && h.context().higherLODLevelsAvailable,
	         "the flags of the frame are not 'more points' (from 'cached') and 'higher level' (from 'refused')");
	const std::size_t cachedHeld = cached.glCache().byteCount();
	QVERIFY(cachedHeld > 0);
	QVERIFY(residency.shownOf(cached.glResidencyKey()));
	QVERIFY(residency.shownOf(refused.glResidencyKey()));

	// paint 2: level 1 of the same cycle: 'cached' draws nothing, 'refused' its LOD pass
	paints.begin();
	ccGLDrawStats level1;
	QVERIFY(!HigherLevelFrame(h, scene, 1, level1, true).isNull());
	const bool settleAfterLevel1 = paints.end();
	QCOMPARE(cached.lastDrawPath(), DrawPath::Cached);
	QVERIFY(level1.lodPasses >= 1);
	QVERIFY2(!settleAfterLevel1, "the paint asks for a settle paint: the residency took the cached cloud for hidden");
	QVERIFY2(residency.shownOf(cached.glResidencyKey()), "the cached cloud is hidden for the residency in a paint that shows it");
	QVERIFY(residency.shownOf(refused.glResidencyKey()));
	QCOMPARE(cached.glCache().byteCount(), cachedHeld);

	// positive control: a paint of the view that does not draw 'cached' (really hidden) while 'refused' draws without
	// room: the residency sees 'cached' hidden with its bytes, and the paint asks for a settle paint
	paints.begin();
	ccGLDrawStats alone;
	QVERIFY(!Level0Frame(h, refused, true, true, alone).isNull());
	const bool settleWhenHidden = paints.end();
	QVERIFY(!residency.shownOf(cached.glResidencyKey()));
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
	QVERIFY(residency.shownOf(cloud.glResidencyKey()));

	// paint 2: level 1: no point left, the cloud draws nothing
	paints.begin();
	ccGLDrawStats level1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, level1).isNull());
	paints.end();
	QCOMPARE(level1.pointsSent, std::uint64_t(0));
	QVERIFY2(residency.shownOf(cloud.glResidencyKey()), "the cloud is hidden for the residency in a paint that shows it");

	// positive control: a paint of the view with no draw of the cloud hides it
	paints.begin();
	paints.end();
	QVERIFY(!residency.shownOf(cloud.glResidencyKey()));
}

//! #215 (owner 2026-12-06: "keep going while any cloud has more"): the LOD cycle stays at its level while any cloud of
//! the view has more points at that level, whatever the draw order. The window reads the flags of the frame: more points
//! at the level: the same level again; else a higher level: the next level (ccGLWindowInterface::draw3D)
void TestCloudLODCachedDraw::cycleStaysWhileAnyCloudHasMore()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// both clouds on the old path (the cache switch off), the camera still, both above two LOD passes.
	// 'unfinished': one octant holds 16 points only, so its cell of level 1 is a leaf (the build of the LOD structure
	// splits no cell of 16 points or fewer). Level 0 shows a share of each octant (one pass for 2,240,016 points: about
	// half of the 16), so level 1 finds the leaf with points left, and one pass cannot show the rest of the cloud:
	// the cloud has more points at level 1.
	// 'finished': 275,000 points in each octant: no leaf at level 1, so no more points at level 1; points are left after
	// the two passes, so it asks for level 2.
	constexpr unsigned SparseOctant = 16;
	constexpr unsigned DenseOctant  = 320000;
	constexpr unsigned EvenOctant   = 275000;
	static_assert(7 * DenseOctant + SparseOctant > 2 * LODPassPoints + LODPassPoints / 8, "'unfinished' is above two LOD passes");
	static_assert(8 * EvenOctant > 2 * LODPassPoints, "'finished' is above two LOD passes");
	static_assert(SparseOctant <= 16, "the sparse octant is one leaf cell");
	LODCloud unfinishedLod;
	{
		const std::array<unsigned, 8> points{DenseOctant, DenseOctant, DenseOctant, DenseOctant, DenseOctant, DenseOctant, DenseOctant, SparseOctant};
		const QString                 why = unfinishedLod.create(h, CloudFixtures::MakeOctantCloud(points, CCVector3(0, 0, 0), 10), MinLODPointCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	LODCloud finishedLod;
	{
		const std::array<unsigned, 8> points{EvenOctant, EvenOctant, EvenOctant, EvenOctant, EvenOctant, EvenOctant, EvenOctant, EvenOctant};
		const QString                 why = finishedLod.create(h, CloudFixtures::MakeOctantCloud(points, CCVector3(0, 0, 0), 10), MinLODPointCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&    unfinished = *unfinishedLod.cloud;
	ccPointCloud&    finished   = *finishedLod.cloud;
	CC_DRAW_CONTEXT& ctx        = h.context();
	ccGLDrawStats    stats;

	// both in one view (an entity draws only in its own display)
	OneViewScene view;
	QVERIFY(view.show(h, {&unfinishedLod, &finishedLod}));

	// the answer of each cloud at level 1, drawn alone (one cloud: no other answer to combine with)
	QVERIFY(!Level0Frame(h, unfinished, false, false, stats).isNull());
	QVERIFY(stats.lodPasses >= 1);
	QVERIFY(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable);
	QVERIFY(!HigherLevelFrame(h, unfinished, 1, stats).isNull());
	QVERIFY2(ctx.moreLODPointsAvailable, "'unfinished' alone has no more points at level 1: the fixture is wrong");

	QVERIFY(!Level0Frame(h, finished, false, false, stats).isNull());
	QVERIFY(stats.lodPasses >= 1);
	QVERIFY(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable);
	QVERIFY(!HigherLevelFrame(h, finished, 1, stats).isNull());
	QVERIFY2(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable,
	         "'finished' alone does not ask for level 2 after level 1: the fixture is wrong");

	// both drawn, in each draw order: a cycle of its own (level 0, then level 1)
	for (const bool unfinishedFirst : {true, false})
	{
		const char* order = unfinishedFirst ? "draw order: 'unfinished', then 'finished'" : "draw order: 'finished', then 'unfinished'";
		QVERIFY(unfinishedFirst ? view.show(h, {&unfinishedLod, &finishedLod}) : view.show(h, {&finishedLod, &unfinishedLod}));

		QVERIFY2(!Level0Frame(h, view.scene, false, false, stats).isNull(), order);
		QVERIFY2(stats.lodPasses >= 2, order);
		// level 0: no cloud has more points at it, both ask for level 1
		QVERIFY2(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable, order);

		QVERIFY2(!HigherLevelFrame(h, view.scene, 1, stats).isNull(), order);
		QVERIFY2(stats.lodPasses >= 2, order);
		// level 1: 'unfinished' has more points: the cycle stays at level 1 (the window reads this flag first)
		QVERIFY2(ctx.moreLODPointsAvailable, order);
		// and the higher level that both ask for is not lost
		QVERIFY2(ctx.higherLODLevelsAvailable, order);
	}
}

//! #215: at an LOD level above its highest level, a cloud draws nothing, sets no flag of the frame, and does not ask its
//! LOD structure for an index map (the structure has no such level). Another cloud of the view takes the cycle that far
void TestCloudLODCachedDraw::levelAboveHighestDrawsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// both clouds on the old path (the cache switch off), the camera still.
	// 'shallow': 200 points in each octant. The build of the LOD structure splits a cell above 256 points: the root is
	// split into its 8 octants, and no octant is split. Its highest level is 1.
	// 'deep': 275,000 points in each octant, above two LOD passes: level 0 and level 1 show one pass each, level 2 the rest.
	constexpr unsigned ShallowOctant = 200;
	constexpr unsigned DeepOctant    = 275000;
	constexpr unsigned SmallMinLOD   = 1000; // both clouds take the LOD path
	static_assert(ShallowOctant <= 256 && 8 * ShallowOctant > 256, "'shallow' has the levels 0 and 1 only");
	static_assert(8 * ShallowOctant > SmallMinLOD, "'shallow' takes the LOD path");
	static_assert(8 * DeepOctant > 2 * LODPassPoints && 8 * DeepOctant < 3 * LODPassPoints, "'deep' ends at level 2");
	LODCloud shallowLod;
	{
		const std::array<unsigned, 8> points{ShallowOctant, ShallowOctant, ShallowOctant, ShallowOctant, ShallowOctant, ShallowOctant, ShallowOctant, ShallowOctant};
		const QString                 why = shallowLod.create(h, CloudFixtures::MakeOctantCloud(points, CCVector3(4, 4, 4), 2), SmallMinLOD);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	LODCloud deepLod;
	{
		const std::array<unsigned, 8> points{DeepOctant, DeepOctant, DeepOctant, DeepOctant, DeepOctant, DeepOctant, DeepOctant, DeepOctant};
		const QString                 why = deepLod.create(h, CloudFixtures::MakeOctantCloud(points, CCVector3(0, 0, 0), 10), SmallMinLOD);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&    shallow = *shallowLod.cloud;
	CC_DRAW_CONTEXT& ctx     = h.context();
	OneViewScene     view;
	QVERIFY(view.show(h, {&shallowLod, &deepLod}));

	// lodIndexMapNs counts the asks for an index map: the timer wraps the ask alone, and each timer scope adds one step
	ccGLScopedNsTimer::TestClock testClock(&SteppingClockNow);

	// level 0: every point of 'shallow' (below one pass), one pass of 'deep', which asks for level 1
	ccGLDrawStats level0;
	QVERIFY2(!Level0Frame(h, view.scene, false, false, level0).isNull(), "view rule or GL failed");
	QCOMPARE(level0.pointsSent, std::uint64_t(8 * ShallowOctant + LODPassPoints));
	QCOMPARE(level0.lodIndexMapNs, 2 * ClockStepNs); // one ask per cloud
	QVERIFY(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable);

	// level 1, the highest level of 'shallow': one more pass of 'deep', which asks for level 2
	ccGLDrawStats level1;
	QVERIFY(!HigherLevelFrame(h, view.scene, 1, level1).isNull());
	QCOMPARE(level1.pointsSent, std::uint64_t(LODPassPoints));
	QCOMPARE(level1.lodIndexMapNs, 2 * ClockStepNs); // one ask per cloud: 'shallow' has this level (it has no point left)
	QVERIFY(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable);

	// positive control: 'shallow' alone at its highest level: the ask for an index map is seen
	ccGLDrawStats shallowLevel1;
	QVERIFY(!HigherLevelFrame(h, shallow, 1, shallowLevel1).isNull());
	QCOMPARE(shallowLevel1.lodIndexMapNs, ClockStepNs);
	QCOMPARE(shallowLevel1.pointsSent, std::uint64_t(0));

	// level 2, above the highest level of 'shallow': 'shallow' alone first: no ask, no point, no flag
	ccGLDrawStats shallowLevel2;
	QVERIFY(!HigherLevelFrame(h, shallow, 2, shallowLevel2).isNull());
	QCOMPARE(shallowLevel2.lodIndexMapNs, std::int64_t(0));
	QCOMPARE(shallowLevel2.lodPasses, std::uint64_t(0));
	QCOMPARE(shallowLevel2.pointsSent, std::uint64_t(0));
	QVERIFY(!ctx.moreLODPointsAvailable && !ctx.higherLODLevelsAvailable);

	// then the view at level 2: the one ask is the ask of 'deep', which draws its last points and ends the cycle
	ccGLDrawStats level2;
	QVERIFY(!HigherLevelFrame(h, view.scene, 2, level2).isNull());
	QCOMPARE(level2.lodIndexMapNs, ClockStepNs);
	QVERIFY(level2.lodPasses >= 1);
	QCOMPARE(level2.lodLevel, std::uint32_t(2));
	QCOMPARE(level2.pointsSent, std::uint64_t(8 * DeepOctant - 2 * LODPassPoints));
	QVERIFY(!ctx.moreLODPointsAvailable && !ctx.higherLODLevelsAvailable);
}

//! #215: a cloud whose LOD structure is built again during an LOD cycle (its level 0 of the cycle started the build and
//! flagged no cell) runs no LOD pass at a later level of that cycle. The route: an edit of the cloud clears the structure
//! (ccPointCloud::applyRigidTransformation), the next paint (level 0) starts the build, another cloud of the view takes the
//! cycle on (the building cloud writes no flag); the build ends, and the next paint is a frame of a level above 0
void TestCloudLODCachedDraw::structureBuiltAfterLevel0RunsNoPass()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// above one LOD pass: level 0 of an LOD pass does not show every point, level 1 shows the rest
	constexpr unsigned BigCount = 1200000;
	static_assert(BigCount > LODPassPoints && BigCount < 2 * LODPassPoints, "level 1 shows the rest");
	LODCloud lod;
	{
		const QString why = lod.create(h, BigCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud& cloud = *lod.cloud;

	// positive control: a cycle of the old path (the cache switch off). Level 0 flags the cells and shows one pass,
	// level 1 is an LOD pass that shows the rest: the statistics below see an LOD pass at level 1
	ccGLDrawStats flagged0;
	QVERIFY(!Level0Frame(h, cloud, false, false, flagged0).isNull());
	QVERIFY(flagged0.lodPasses >= 1);
	QVERIFY(flagged0.lodVisibilityNs > 0);
	QCOMPARE(flagged0.pointsSent, std::uint64_t(LODPassPoints));
	ccGLDrawStats flagged1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, flagged1).isNull());
	QVERIFY(flagged1.lodPasses >= 1);
	QCOMPARE(flagged1.pointsSent, std::uint64_t(BigCount - LODPassPoints));

	// a cycle that stops after its level 0 (the user moves the view): the structure keeps "one pass shown, points left"
	ccGLDrawStats stopped0;
	QVERIFY(!Level0Frame(h, cloud, false, false, stopped0).isNull());
	QCOMPARE(stopped0.pointsSent, std::uint64_t(LODPassPoints));

	// the edit (a transformation that moves no point): the LOD structure is cleared
	cloud.applyRigidTransformation(ccGLMatrix());
	QVERIFY(!cloud.hasUsableLOD());

	// a new cycle. Level 0: the draw starts the build and shows fewer points; no LOD pass, no cell flagged
	ccGLDrawStats building0;
	QVERIFY(!Level0Frame(h, cloud, false, false, building0).isNull());
	QCOMPARE(building0.lodPasses, std::uint64_t(0));
	QCOMPARE(building0.lodVisibilityNs, std::int64_t(0));
	QVERIFY(building0.pointsSent > 0);

	// the build ends with no paint at level 0 in between
	QVERIFY2(QTest::qWaitFor([&cloud]()
	                         { return cloud.hasUsableLOD(); },
	                         WaitMs),
	         "the LOD structure is not ready");

	// level 1 of the same cycle: no LOD pass, no ask for an index map, no point, no yes in the flags of the frame
	ccGLDrawStats built1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, built1).isNull());
	QCOMPARE(built1.pointsSent, std::uint64_t(0));
	QCOMPARE(built1.lodPasses, std::uint64_t(0));
	QCOMPARE(built1.lodIndexMapNs, std::int64_t(0));
	QVERIFY(!h.context().moreLODPointsAvailable && !h.context().higherLODLevelsAvailable);

	// the next cycle is whole again: level 0 flags the cells of the new structure, level 1 shows the rest
	ccGLDrawStats next0;
	QVERIFY(!Level0Frame(h, cloud, false, false, next0).isNull());
	QVERIFY(next0.lodVisibilityNs > 0);
	QCOMPARE(next0.pointsSent, std::uint64_t(LODPassPoints));
	ccGLDrawStats next1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, next1).isNull());
	QVERIFY(next1.lodPasses >= 1);
	QCOMPARE(next1.pointsSent, std::uint64_t(BigCount - LODPassPoints));
}

//! #215: a cloud that level 0 of an LOD cycle did not draw runs no LOD pass at a later level of that cycle: its cells
//! are flagged for the camera of an earlier cycle. The route: the cloud is hidden at level 0 and shown again while the
//! cycle goes on, with a redraw that keeps the cycle (ccGLWindowInterface::redraw(false, false); the qCompass plugin
//! shows the objects that its tool hid in this way)
void TestCloudLODCachedDraw::shownAfterLevel0RunsNoPass()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// above one LOD pass: level 0 of an LOD pass does not show every point, level 1 shows the rest
	constexpr unsigned BigCount = 1200000;
	static_assert(BigCount > LODPassPoints && BigCount < 2 * LODPassPoints, "level 1 shows the rest");
	LODCloud lod;
	{
		const QString why = lod.create(h, BigCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&    cloud = *lod.cloud;
	CC_DRAW_CONTEXT& ctx   = h.context();

	// positive control: level 1 in the cycle of the level 0 that flagged the cells is an LOD pass that shows the rest
	ccGLDrawStats same0;
	QVERIFY(!Level0Frame(h, cloud, false, false, same0).isNull());
	QCOMPARE(same0.pointsSent, std::uint64_t(LODPassPoints));
	ccGLDrawStats same1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, same1).isNull());
	QVERIFY(same1.lodPasses >= 1);
	QCOMPARE(same1.pointsSent, std::uint64_t(BigCount - LODPassPoints));

	// an earlier cycle that stops after its level 0 (the user moves the view): the cells are flagged, points are left
	ccGLDrawStats earlier0;
	QVERIFY(!Level0Frame(h, cloud, false, false, earlier0).isNull());
	QCOMPARE(earlier0.pointsSent, std::uint64_t(LODPassPoints));

	// a new cycle of the view. The cloud is hidden at its level 0: the frame does not draw it
	ctx.lodCycle = ccLODCycle::Next();

	// the cloud is shown at level 1 of that cycle: no LOD pass, no ask for an index map, no point, no yes in the flags
	ccGLDrawStats shown1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, shown1).isNull());
	QCOMPARE(shown1.pointsSent, std::uint64_t(0));
	QCOMPARE(shown1.lodPasses, std::uint64_t(0));
	QCOMPARE(shown1.lodIndexMapNs, std::int64_t(0));
	QVERIFY(!ctx.moreLODPointsAvailable && !ctx.higherLODLevelsAvailable);

	// the next cycle draws the cloud at level 0: whole again
	ccGLDrawStats next0;
	QVERIFY(!Level0Frame(h, cloud, false, false, next0).isNull());
	QCOMPARE(next0.pointsSent, std::uint64_t(LODPassPoints));
	ccGLDrawStats next1;
	QVERIFY(!HigherLevelFrame(h, cloud, 1, next1).isNull());
	QVERIFY(next1.lodPasses >= 1);
	QCOMPARE(next1.pointsSent, std::uint64_t(BigCount - LODPassPoints));
}

//! #215 (owner 2026-12-07: "A for the building cloud"): a cloud whose LOD structure is being built writes no LOD flag of
//! the frame: the cycle of the view goes on as the other clouds ask, in both draw orders. The building cloud is drawn
//! again at the next redraw
void TestCloudLODCachedDraw::buildingCloudLeavesCycleToOthers()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// both clouds on the old path (the cache switch off), the camera still, 275,000 points in each octant.
	// 'ready': above one LOD pass, and its root cell is no leaf: after level 0 it has no more points at level 0 and
	// asks for level 1
	constexpr unsigned            Octant = 275000;
	const std::array<unsigned, 8> points{Octant, Octant, Octant, Octant, Octant, Octant, Octant, Octant};
	static_assert(8 * Octant > LODPassPoints, "'ready' asks for level 1 after level 0");
	LODCloud readyLod;
	{
		const QString why = readyLod.create(h, CloudFixtures::MakeOctantCloud(points, CCVector3(0, 0, 0), 10), MinLODPointCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	LODCloud                           buildingLod;
	CloudFixtures::LODBuildProbeCloud* building = nullptr;
	{
		auto made         = CloudFixtures::MakeOctantCloud<CloudFixtures::LODBuildProbeCloud>(points, CCVector3(0, 0, 0), 10);
		building          = made.get();
		const QString why = buildingLod.create(h, std::move(made), MinLODPointCount);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
	ccPointCloud&    ready = *readyLod.cloud;
	CC_DRAW_CONTEXT& ctx   = h.context();
	ccGLDrawStats    stats;
	OneViewScene     view;
	QVERIFY(view.show(h, {&readyLod, &buildingLod}));

	// the answer of 'ready' alone at level 0: the cycle goes to level 1
	QVERIFY(!Level0Frame(h, ready, false, false, stats).isNull());
	QVERIFY(stats.lodPasses >= 1);
	QVERIFY(!ctx.moreLODPointsAvailable && ctx.higherLODLevelsAvailable);

	for (const bool buildingFirst : {true, false})
	{
		const char* order = buildingFirst ? "draw order: 'building', then 'ready'" : "draw order: 'ready', then 'building'";
		QVERIFY(buildingFirst ? view.show(h, {&buildingLod, &readyLod}) : view.show(h, {&readyLod, &buildingLod}));

		// a level-0 frame of the view while 'building' builds its LOD structure. The build is short: when it ends before
		// the end of the frame, the frame proves nothing, and the test starts another build
		bool more          = false;
		bool higher        = false;
		bool whileBuilding = false;
		for (int attempt = 0; attempt < 10 && !whileBuilding; ++attempt)
		{
			// an edit clears the structure (a transformation that moves no point); the next draw starts the build
			building->applyRigidTransformation(ccGLMatrix());
			QVERIFY2(!Level0Frame(h, *building, false, false, stats).isNull(), order);
			QVERIFY2(QTest::qWaitFor([building]()
			                         { return building->lodUnderConstruction() || building->hasUsableLOD(); },
			                         WaitMs),
			         order);
			if (building->lodUnderConstruction())
			{
				QVERIFY2(!Level0Frame(h, view.scene, false, false, stats).isNull(), order);
				more          = ctx.moreLODPointsAvailable;
				higher        = ctx.higherLODLevelsAvailable;
				whileBuilding = building->lodUnderConstruction();
			}
			QVERIFY2(QTest::qWaitFor([building]()
			                         { return building->hasUsableLOD(); },
			                         WaitMs),
			         order);
		}
		QVERIFY2(whileBuilding, "no frame was drawn while the LOD structure was being built");
		// the flags of the frame are the answer of 'ready' alone
		QVERIFY2(!more, order);
		QVERIFY2(higher, order);
	}
}

QTEST_MAIN(TestCloudLODCachedDraw)
#include "TestCloudLODCachedDraw.moc"
