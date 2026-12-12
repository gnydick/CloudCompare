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

// Cloud residency through the GPU memory budget (#71): a cloud is resident with all its points or with none;
// a cloud that is not resident draws bounded frames (an LOD pass, or one decimated pass, or one stream pass for picking).
// Each image test asserts the view rule on each render (RenderWithViewRule).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLDecimStep.h>
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccGLObjectResidency.h>
#include <ccLog.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "OneWayFlagTestAccess.h"
#include "StubDisplay.h"
#include "TestControl.h"
#include "UnusedKindLookAlike.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QOpenGLContext>
#include <QStringList>
#include <QTest>

// System
#include <cstdint>
#include <limits>
#include <memory>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using DrawPath = ccPointCloud::DrawPath;

	//! Cloud size of most tests (above MinLODPointCount: the bounded rule applies)
	constexpr unsigned Count = 300000;
	//! LOD minimum of the tests
	constexpr unsigned MinLODPointCount = 100000;
	//! Longest wait for an LOD structure (ms)
	constexpr int WaitMs = 60000;
	//! Most points of one LOD pass (MAX_POINT_COUNT_PER_LOD_RENDER_PASS of a release build)
	constexpr std::uint64_t LODPassPoints = 1048576;

	//! Bytes that a cloud with its colors shown holds when resident: positions and RGBA colors
	std::uint64_t ResidentBytes(unsigned count)
	{
		return static_cast<std::uint64_t>(count) * (sizeof(CCVector3) + 4);
	}

	//! The process budget
	ccGLMemoryBudget& Budget()
	{
		return ccGLProcessMemoryResidency().budget();
	}

	//! Collects the texts of the residency log lines while it lives (it is the ccLog instance then)
	class ResidencyLog : public ccLog
	{
	  public:
		ResidencyLog()
		{
			ccLog::RegisterInstance(this);
		}
		~ResidencyLog() override
		{
			ccLog::RegisterInstance(nullptr);
		}
		void logMessage(const Message& message) override
		{
			if (message.text.contains(QStringLiteral("is not resident on the GPU")))
			{
				lines << message.text;
			}
		}
		QStringList lines;
	};

	//! A cloud with its colors shown, in a display (destroy it before the harness)
	struct TestCloud
	{
		StubDisplay                   display;
		std::unique_ptr<ccPointCloud> cloud;

		bool create(unsigned count)
		{
			cloud = CloudFixtures::MakeCloud(count);
			if (!cloud)
			{
				return false;
			}
			cloud->showColors(true);
			cloud->setDisplay(&display); // with a display, the old path may build the VBOs of the cloud (vboSet)
			return true;
		}

		~TestCloud()
		{
			if (cloud)
			{
				cloud->setDisplay(nullptr);
			}
		}
	};

	//! The draw context of the tests: 3D, no LOD flag (as in the frame-rate test), camera still
	void SetContext(GLTestHarness& h, StubDisplay& display, bool lodActivated, bool decimateOnMove)
	{
		CC_DRAW_CONTEXT& ctx         = h.context();
		ctx.display                  = &display; // an entity draws only in its own display
		ctx.drawingFlags             = CC_DRAW_3D | (lodActivated ? CC_LOD_ACTIVATED : 0);
		ctx.decimateCloudOnMove      = decimateOnMove;
		ctx.minLODPointCount         = MinLODPointCount;
		ctx.currentLODLevel          = 0;
		ctx.stereoPassIndex          = 0;
		ctx.cameraMoving             = false;
		ccOneWayFlagTestAccess::NewRound(ctx.moreLODPointsAvailable);
		ccOneWayFlagTestAccess::NewRound(ctx.higherLODLevelsAvailable);
	}

	//! One frame of one cloud, with its statistics (the view rule asserted: null image when it fails)
	QImage Frame(GLTestHarness& h, ccPointCloud& cloud, ccGLDrawStats& stats)
	{
		CC_DRAW_CONTEXT& ctx = h.context();
		stats                = ccGLDrawStats{};
		ctx.drawStats        = &stats;
		const QImage image   = RenderWithViewRule(h, cloud);
		ctx.drawStats        = nullptr;
		return image;
	}

	//! Whether the cloud holds its whole-cloud buffers (resident)
	bool IsResident(ccPointCloud& cloud)
	{
		return cloud.glCache().byteCount() > 0;
	}

	//! Starts a frame of the residency (the window does it per paint from Task 5 on)
	void NewFrame()
	{
		ccGLProcessMemoryResidency().beginFrame();
	}

	//! A lower limit, then the trim that names the targets (the window does it per paint from Task 5 on)
	void LowerLimit(std::uint64_t bytes)
	{
		Budget().setLimit(bytes);
		ccGLProcessMemoryResidency().trimToLimit();
	}

	//! Whether the residency asks a holder of the cloud (its cache or its old VBOs) to give back its bytes
	bool EvictRequested(const ccPointCloud& cloud)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
		{
			if (row.key == cloud.glResidencyKey() && row.evictRequested)
			{
				return true;
			}
		}
		return false;
	}

	//! Cloud size of the tests of the old VBOs: at or below MinLODPointCount (no bounded rule), over two chunks
	constexpr unsigned SmallCount = 70000;

	//! Bytes of the old VBOs (vboSet) of a cloud: per point, the position, the RGBA color and the normal index (a float)
	/** Written from the buffer layout, not from the code under test. **/
	std::uint64_t VBOBytes(unsigned count, bool withColors, bool withNormals)
	{
		return static_cast<std::uint64_t>(count) * (3 * sizeof(PointCoordinateType) + (withColors ? 4 : 0) + (withNormals ? sizeof(float) : 0));
	}

	//! Cloud size of the tests of a failed chunk of the old VBOs (#114): two full chunks and a part of a third one
	constexpr unsigned ThreeChunkCount = 2 * 65536 + 4000;

	//! Chunk VBO objects of all clouds that exist now (the tests compare it with its value at their start)
	int ChunkVBOsAlive()
	{
		return ccGLBufferTestHooks::cloudChunkVBOsAlive.load();
	}

	//! Pixels of the image that differ from its corner pixel (the background: the cloud is centered)
	int DrawnPixels(const QImage& image)
	{
		const QRgb background = image.pixel(0, 0);
		int        drawn      = 0;
		for (int y = 0; y < image.height(); ++y)
		{
			for (int x = 0; x < image.width(); ++x)
			{
				if (image.pixel(x, y) != background)
				{
					++drawn;
				}
			}
		}
		return drawn;
	}

	//! One frame of one cloud in its own display (the view rule asserted)
	bool Draw(GLTestHarness& h, TestCloud& c, ccGLDrawStats& stats)
	{
		SetContext(h, c.display, false, true);
		return !Frame(h, *c.cloud, stats).isNull();
	}
} // namespace

class TestCloudBudget : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init();
	void cleanup();

	void belowSizeMarksAndLogsOnce();
	void notResidentLODSendsBoundedPoints();
	void notResidentNoLODSendsBoundedPoints();
	void notResidentPickingIsOneStreamPass();
	void secondCloudFitsAndMatches();
	void releaseLetsRefusedCloudBuild();
	void raisedLimitLetsRefusedCloudBuild();
	void lowerLimitReleasesCloud();
	void lowerLimitReleasesCloudOnStillLODPass();
	void reservationCoversBuildPeak();
	void cacheAllocationFailureIsBounded();
	void higherPriorityCloudEvictsLowerAtItsNextDraw();
	void evictionFrameBuildsNothing();
	void raisedLimitMakesRefusedCloudResident();
	void lowerLimitTrimsByRankNotByDrawOrder();
	void placedHigherCloudWinsWhateverDrawOrder();
	void growingHigherCloudTakesRoomOfLowerOnce();
	void smallRefusedCloudHoldsNoVBOs();
	void plannedVBOBytesMatchesBuild();
	void vboReservationFollowsRelease();
	void vboEvictedForHigherPriority();
	void vboEvictionAtEndOfPaintNeedsContext();
	void vboTargetOfAnotherShareGroupWaitsForItsDraw();
	void hiddenTargetReleasesAtOnce();
	void largeRefusedCloudWithoutCacheIsBounded();
	void changedUniqueIDKeepsRank();
	void colorOverrideDrawIsNoFastPath();
	void unusedColorsGiveRoomFirst_data();
	void unusedColorsGiveRoomFirst();
	void vboFirstChunkFailureDropsEveryChunk();
	void vboLaterChunkFailureOfFirstBuildKeepsEarlierChunks();
	void vboLaterChunkFailureOfUpdateDropsLaterChunks();
};

void TestCloudBudget::init()
{
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	Budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
}

void TestCloudBudget::cleanup()
{
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::onAllocate         = nullptr;
	ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure = -1;
	Budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	// every cloud of a test is gone: its reservation too
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
}

void TestCloudBudget::belowSizeMarksAndLogsOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));
	SetContext(h, a.display, false, true);

	const std::uint64_t limit = ResidentBytes(Count) - 1;
	Budget().setLimit(limit);
	ResidencyLog log;
	for (int frame = 0; frame < 2; ++frame)
	{
		ccGLDrawStats stats;
		QVERIFY2(!Frame(h, *a.cloud, stats).isNull(), "view rule or GL failed");
		QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
		QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
		QVERIFY(a.cloud->glCache().hasFailedMark());
		QCOMPARE(a.cloud->glCache().byteCount(), std::size_t(0));
		QCOMPARE(a.cloud->vboSize(), std::size_t(0)); // no whole-cloud VBOs either
	}
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	// one line over two frames: the cloud name, the bytes asked, the budget, the bytes in use
	QCOMPARE(log.lines.size(), 1);
	QVERIFY2(log.lines[0].contains(QString::number(ResidentBytes(Count))), qPrintable(log.lines[0]));
	QVERIFY2(log.lines[0].contains(QString::number(limit)), qPrintable(log.lines[0]));
	QVERIFY2(log.lines[0].contains(QStringLiteral("0 bytes in use")), qPrintable(log.lines[0]));

	// positive control: at the cloud size, the same frame builds the cloud
	Budget().setLimit(ResidentBytes(Count));
	ccGLDrawStats fits;
	QVERIFY(!Frame(h, *a.cloud, fits).isNull());
	QCOMPARE(fits.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(!a.cloud->glCache().hasFailedMark());
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	h.context().display = nullptr;
}

void TestCloudBudget::notResidentLODSendsBoundedPoints()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// above one LOD pass: a full draw would send more than LODPassPoints
	constexpr unsigned Large = 1200000;
	TestCloud          a;
	QVERIFY(a.create(Large));
	SetContext(h, a.display, true, true);
	// the draw starts the build of the LOD structure (never initLOD: #93)
	const bool ready = QTest::qWaitFor([&]()
	                                   {
		                                   const QImage image = h.render(*a.cloud);
		                                   return !image.isNull() && a.cloud->hasUsableLOD(); },
	                                   WaitMs);
	QVERIFY2(ready, "the LOD structure is not ready");

	// the waits drew the cloud resident: the lower limit names it, and its next draw releases it
	NewFrame();
	LowerLimit(1);
	// LOD on, "decimate cloud on move" on; "decimate cloud on move" off; no LOD flag (the frame-rate test)
	const bool cases[3][2] = {{true, true}, {true, false}, {false, false}};
	for (const auto& c : cases)
	{
		SetContext(h, a.display, c[0], c[1]);
		for (int frame = 0; frame < 3; ++frame)
		{
			ccGLDrawStats stats;
			QVERIFY2(!Frame(h, *a.cloud, stats).isNull(), "view rule or GL failed");
			QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
			QVERIFY(stats.lodPasses >= 1);
			QVERIFY2(stats.pointsSent <= LODPassPoints, qPrintable(QString::number(stats.pointsSent)));
			QVERIFY(stats.pointsSent > 0);
			QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
			QCOMPARE(a.cloud->vboSize(), std::size_t(0));
		}
	}

	// positive control: resident, "decimate cloud on move" off, the frame draws every point
	Budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	SetContext(h, a.display, true, false);
	ccGLDrawStats full;
	QVERIFY(!Frame(h, *a.cloud, full).isNull());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(full.pointsSent, std::uint64_t(Large));
	QVERIFY(full.pointsSent > LODPassPoints);
	h.context().display = nullptr;
}

void TestCloudBudget::notResidentNoLODSendsBoundedPoints()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	// above 4 x 1,048,576 points: d = ceil(5,000,000 / 4,194,304) = 2
	constexpr unsigned Large = 5000000;
	TestCloud          a;
	QVERIFY(a.create(Large));
	SetContext(h, a.display, false, true); // no LOD flag: no LOD structure is built

	Budget().setLimit(1);
	for (int frame = 0; frame < 2; ++frame)
	{
		ccGLDrawStats stats;
		QVERIFY2(!Frame(h, *a.cloud, stats).isNull(), "view rule or GL failed");
		QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
		QVERIFY(!a.cloud->hasUsableLOD());
		// every 2nd point, copied and uploaded alone
		QCOMPARE(stats.pointsSent, std::uint64_t((Large + 1) / 2));
		QVERIFY(stats.pointsSent <= std::uint64_t(ccGLNotResidentCloudPointCount));
		QCOMPARE(stats.bytesStreamUploads, std::uint64_t((Large + 1) / 2) * (sizeof(CCVector3) + 4));
		QCOMPARE(stats.lodPasses, std::uint64_t(0)); // not an LOD pass
		QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
		QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	}

	// positive control: resident, the frame draws every point
	Budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	ccGLDrawStats full;
	QVERIFY(!Frame(h, *a.cloud, full).isNull());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(full.pointsSent, std::uint64_t(Large));
	QVERIFY(full.pointsSent > std::uint64_t(ccGLNotResidentCloudPointCount));
	h.context().display = nullptr;
}

void TestCloudBudget::notResidentPickingIsOneStreamPass()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));
	SetContext(h, a.display, false, true);
	h.context().drawingFlags |= CC_ENTITY_PICKING;

	Budget().setLimit(1);
	ccGLDrawStats stats;
	QVERIFY2(!Frame(h, *a.cloud, stats).isNull(), "view rule or GL failed");
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(stats.pointsSent, std::uint64_t(Count)); // one full pass
	QVERIFY(stats.bytesStreamUploads >= std::uint64_t(Count) * sizeof(CCVector3));
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0)); // through the stream buffers, not the VBOs of the cloud

	// positive control: resident, picking draws from the cache (no stream upload)
	Budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	ccGLDrawStats cached;
	QVERIFY(!Frame(h, *a.cloud, cached).isNull());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(cached.bytesStreamUploads, std::uint64_t(0));
	h.context().display = nullptr;
}

void TestCloudBudget::secondCloudFitsAndMatches()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	constexpr unsigned CountB = 200000;
	TestCloud          a;
	TestCloud          b;
	QVERIFY(a.create(Count));
	QVERIFY(b.create(CountB));
	// A above B: the second cloud cannot evict the first one (#112), it only fits or is refused
	ccGLSetRankOrder({a.cloud.get(), b.cloud.get()}, ccGLProcessMemoryResidency());

	// the budget-off image of the second cloud
	SetContext(h, b.display, false, true);
	ccGLDrawStats off;
	const QImage  reference = Frame(h, *b.cloud, off);
	QVERIFY2(!reference.isNull(), "view rule or GL failed");
	QCOMPARE(b.cloud->lastDrawPath(), DrawPath::Cached);
	b.cloud->releaseGLCache();

	// the first cloud takes its part, the second one fits exactly in the rest
	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(CountB));
	SetContext(h, a.display, false, true);
	ccGLDrawStats first;
	QVERIFY(!Frame(h, *a.cloud, first).isNull());
	QVERIFY(IsResident(*a.cloud));
	SetContext(h, b.display, false, true);
	ccGLDrawStats second;
	const QImage  image = Frame(h, *b.cloud, second);
	QVERIFY(!image.isNull());
	QCOMPARE(b.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(IsResident(*b.cloud));
	QCOMPARE(Budget().inUse(), Budget().limit());
	QCOMPARE(DifferingPixels(image, reference), 0);

	// positive control: one byte less, and the second cloud is not resident
	b.cloud->releaseGLCache();
	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(CountB) - 1);
	ccGLDrawStats refused;
	QVERIFY(!Frame(h, *b.cloud, refused).isNull());
	QVERIFY(!IsResident(*b.cloud));
	QVERIFY(b.cloud->glCache().hasFailedMark());
	h.context().display = nullptr;
}

void TestCloudBudget::releaseLetsRefusedCloudBuild()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(Count));
	QVERIFY(b.create(Count));

	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2); // room for one cloud
	ccGLDrawStats stats;
	SetContext(h, a.display, false, true);
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QVERIFY(IsResident(*a.cloud));
	SetContext(h, b.display, false, true);
	QVERIFY(!Frame(h, *b.cloud, stats).isNull());
	QVERIFY(!IsResident(*b.cloud));
	QVERIFY(b.cloud->glCache().hasFailedMark());

	// positive control: while the first cloud holds its bytes, the refused one stays refused
	QVERIFY(!Frame(h, *b.cloud, stats).isNull());
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QVERIFY(!IsResident(*b.cloud));

	// the first cloud releases: the refused cloud builds on its next draw
	a.cloud->releaseGLCache();
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	QVERIFY(!Frame(h, *b.cloud, stats).isNull());
	QCOMPARE(stats.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(b.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(IsResident(*b.cloud));
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	h.context().display = nullptr;
}

void TestCloudBudget::raisedLimitLetsRefusedCloudBuild()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));
	SetContext(h, a.display, false, true);

	Budget().setLimit(ResidentBytes(Count) - 1);
	ccGLDrawStats stats;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QVERIFY(a.cloud->glCache().hasFailedMark());
	const std::uint64_t generation = Budget().generation();

	// positive control: the same limit set again changes nothing
	Budget().setLimit(ResidentBytes(Count) - 1);
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QVERIFY(!IsResident(*a.cloud));

	// a higher limit does not change the generation: the refused cloud sees the room
	Budget().setLimit(ResidentBytes(Count));
	QCOMPARE(Budget().generation(), generation);
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(stats.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(IsResident(*a.cloud));
	QVERIFY(!a.cloud->glCache().hasFailedMark());
	h.context().display = nullptr;
}

void TestCloudBudget::lowerLimitReleasesCloud()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(Count));
	QVERIFY(b.create(Count));
	// B above A: the less important cloud is the one drawn first (the draw order never decides)
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency());

	auto frame = [&](ccGLDrawStats& sa, ccGLDrawStats& sb)
	{
		NewFrame();
		SetContext(h, a.display, false, true);
		const bool okA = !Frame(h, *a.cloud, sa).isNull();
		SetContext(h, b.display, false, true);
		const bool okB = !Frame(h, *b.cloud, sb).isNull();
		return okA && okB;
	};

	ccGLDrawStats sa;
	ccGLDrawStats sb;
	QVERIFY(frame(sa, sb));
	QVERIFY(IsResident(*a.cloud) && IsResident(*b.cloud));
	QCOMPARE(Budget().inUse(), 2 * ResidentBytes(Count));

	// a lower limit that fits one cloud: the next frame has one resident cloud and one bounded cloud
	// (the trim at the start of that frame names the target)
	NewFrame();
	LowerLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2);
	SetContext(h, a.display, false, true);
	QVERIFY(!Frame(h, *a.cloud, sa).isNull());
	SetContext(h, b.display, false, true);
	QVERIFY(!Frame(h, *b.cloud, sb).isNull());
	QVERIFY(IsResident(*b.cloud)); // the cloud placed higher keeps its buffers
	QVERIFY(!IsResident(*a.cloud));
	QCOMPARE(sb.bytesBufferBuilds, std::uint64_t(0));
	QVERIFY(Budget().inUse() <= Budget().limit());
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	ccPointCloud&        bounded      = *a.cloud;
	const ccGLDrawStats& boundedStats = sa;
	QCOMPARE(bounded.lastDrawPath(), DrawPath::Old);
	QVERIFY(bounded.glCache().hasFailedMark());
	QVERIFY(boundedStats.pointsSent <= std::uint64_t(ccGLNotResidentCloudPointCount));
	QCOMPARE(bounded.vboSize(), std::size_t(0));

	// the frame after is stable: nothing builds, the same cloud stays resident
	QVERIFY(frame(sa, sb));
	QCOMPARE(sa.bytesBufferBuilds + sb.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	QVERIFY(IsResident(*b.cloud));
	h.context().display = nullptr;
}

void TestCloudBudget::lowerLimitReleasesCloudOnStillLODPass()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));
	SetContext(h, a.display, true, true);
	const bool ready = QTest::qWaitFor([&]()
	                                   {
		                                   const QImage image = h.render(*a.cloud);
		                                   return !image.isNull() && a.cloud->hasUsableLOD(); },
	                                   WaitMs);
	QVERIFY2(ready, "the LOD structure is not ready");

	// a moving frame builds the cache; a still level 0 draws every point from it (#112, owner 2026-11-29)
	ccGLDrawStats stats;
	h.context().cameraMoving = true;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	h.context().cameraMoving = false;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(stats.lodPasses, std::uint64_t(0));
	QVERIFY(IsResident(*a.cloud)); // positive control: the still frame keeps the buffers
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));

	// the limit falls below the cloud, the camera stays still: the next LOD pass releases the cloud
	NewFrame();
	LowerLimit(ResidentBytes(Count) - 1);
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QVERIFY(stats.lodPasses >= 1);
	QVERIFY(!IsResident(*a.cloud));
	QVERIFY(a.cloud->glCache().hasFailedMark());
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	h.context().display = nullptr;
}

void TestCloudBudget::reservationCoversBuildPeak()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));
	SetContext(h, a.display, false, true);

	ccGLDrawStats stats;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));

	// the points change: the stale position buffer stays alive until its new copy is built.
	// Each allocation sees the old copy and the new one reserved.
	a.cloud->pointsHaveChanged();
	const std::uint64_t createdBuffers  = ccGLBufferSlot::CreatedBufferCount();
	const std::uint64_t liveBuffers     = ccGLBufferSlot::LiveBufferCount();
	std::uint64_t       inUseAtAllocation = 0;
	ccGLBufferTestHooks::onAllocate = [&inUseAtAllocation]() { inUseAtAllocation = Budget().inUse(); };
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	ccGLBufferTestHooks::onAllocate = nullptr;
	QCOMPARE(stats.buildsPosition, 1u);
	QCOMPARE(inUseAtAllocation, ResidentBytes(Count) + std::uint64_t(Count) * sizeof(CCVector3));
	// after the build, the reservation is the bytes held
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	QCOMPARE(Budget().inUse(), std::uint64_t(a.cloud->glCache().byteCount()));
	// the build wrote a new GL buffer object and the old one is destroyed (#227): the bytes held are those of the new one
	QCOMPARE(ccGLBufferSlot::CreatedBufferCount(), createdBuffers + 1);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), liveBuffers);

	// a peak above the limit refuses the build: the cloud is resident with none of its points for this frame
	Budget().setLimit(ResidentBytes(Count)); // equal: no drop below the held bytes
	a.cloud->pointsHaveChanged();
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
	QVERIFY(!IsResident(*a.cloud));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	// the refused frame is a not-resident frame: no whole-cloud VBOs outside the budget, no full stream draw
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QVERIFY(stats.pointsSent <= std::uint64_t(ccGLNotResidentCloudPointCount));
	// with no old copy left, the build fits: the next frame builds the cloud again
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(stats.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	h.context().display = nullptr;
}

void TestCloudBudget::cacheAllocationFailureIsBounded()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));
	SetContext(h, a.display, false, true);

	// a GL allocation failure gives the same state as a refused reserve: not resident, bounded
	ccGLBufferTestHooks::failNextAllocation = true;
	ccGLDrawStats stats;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the hook was used
	QVERIFY(a.cloud->glCache().hasFailedMark());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));

	h.context().display = nullptr;
}

void TestCloudBudget::higherPriorityCloudEvictsLowerAtItsNextDraw()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(Count));
	QVERIFY(b.create(Count));
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency()); // B above A
	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2); // each fits alone, not both

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QVERIFY(IsResident(*a.cloud));

	// the higher cloud asks: the lower cloud is named; nothing is taken in this frame
	NewFrame();
	QVERIFY(Draw(h, b, stats));
	QVERIFY(!IsResident(*b.cloud));
	QCOMPARE(b.cloud->lastDrawPath(), DrawPath::Old);
	QVERIFY(EvictRequested(*a.cloud));
	QVERIFY(IsResident(*a.cloud)); // positive control: the target holds its buffers until its draw
	// the next draw of the target, in the frame of the request (Ruling 4), gives back all its buffers
	QVERIFY(Draw(h, a, stats));
	QVERIFY(!EvictRequested(*a.cloud));
	QCOMPARE(a.cloud->glCache().byteCount(), std::size_t(0));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Old);
	QVERIFY(stats.pointsSent <= std::uint64_t(ccGLNotResidentCloudPointCount));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));

	// the next frame: the higher cloud builds and is resident; the lower cloud stays out (it cannot evict it)
	NewFrame();
	QVERIFY(Draw(h, b, stats));
	QCOMPARE(stats.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(b.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(IsResident(*b.cloud));
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QVERIFY(!IsResident(*a.cloud));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	h.context().display = nullptr;
}

void TestCloudBudget::evictionFrameBuildsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(Count));
	QVERIFY(b.create(Count));
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency()); // B above A
	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2);

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QVERIFY(IsResident(*a.cloud));

	NewFrame();
	ResidencyLog log;
	QVERIFY(Draw(h, b, stats));
	QVERIFY(EvictRequested(*a.cloud)); // the frame of the Evicting result
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(stats.buildsPosition, 0u);
	QCOMPARE(stats.buildsColor, 0u);
	QCOMPARE(b.cloud->glCache().rebuildCount(ccCloudBufferKind::Position), 0u);
	QCOMPARE(b.cloud->glCache().rebuildCount(ccCloudBufferKind::Color), 0u);
	QCOMPARE(b.cloud->glCache().byteCount(), std::size_t(0));
	QCOMPARE(b.cloud->vboSize(), std::size_t(0)); // not resident: no whole-cloud VBOs either
	QVERIFY(stats.pointsSent <= std::uint64_t(ccGLNotResidentCloudPointCount));
	QCOMPARE(log.lines.size(), 0); // an Evicting result logs nothing
	h.context().display = nullptr;
}

void TestCloudBudget::raisedLimitMakesRefusedCloudResident()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(Count));

	Budget().setLimit(ResidentBytes(Count) - 1);
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QVERIFY(a.cloud->glCache().hasFailedMark());
	// positive control: a later frame with no change stays refused
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QVERIFY(!IsResident(*a.cloud));

	// the limit rises (as when it goes back to Automatic): the next draw is resident with no other change
	Budget().setLimit(ResidentBytes(Count));
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(stats.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(IsResident(*a.cloud));
	QVERIFY(!a.cloud->glCache().hasFailedMark());
	h.context().display = nullptr;
}

void TestCloudBudget::lowerLimitTrimsByRankNotByDrawOrder()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	for (const bool lowFirst : {true, false})
	{
		const char* order = lowFirst ? "lower drawn first" : "higher drawn first";
		TestCloud   low;
		TestCloud   high;
		QVERIFY(low.create(Count));
		QVERIFY(high.create(Count));
		ccGLSetRankOrder({high.cloud.get(), low.cloud.get()}, ccGLProcessMemoryResidency());
		Budget().setLimit(std::numeric_limits<std::uint64_t>::max());

		ccGLDrawStats sl;
		ccGLDrawStats sh;
		auto          frame = [&]()
		{
			const bool first  = lowFirst ? Draw(h, low, sl) : Draw(h, high, sh);
			const bool second = lowFirst ? Draw(h, high, sh) : Draw(h, low, sl);
			return first && second;
		};

		NewFrame();
		QVERIFY(frame());
		QVERIFY2(IsResident(*low.cloud) && IsResident(*high.cloud), order);

		// a limit that holds one cloud: after one frame the higher cloud stays resident, whatever the draw order
		NewFrame();
		LowerLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2);
		QVERIFY(frame());
		QVERIFY2(IsResident(*high.cloud), order);
		QVERIFY2(!IsResident(*low.cloud), order);
		QCOMPARE(low.cloud->vboSize(), std::size_t(0));
		QCOMPARE(sh.bytesBufferBuilds, std::uint64_t(0)); // the higher cloud kept its buffers
		QVERIFY(Budget().inUse() <= Budget().limit());

		// the frame after is stable
		NewFrame();
		QVERIFY(frame());
		QCOMPARE(sl.bytesBufferBuilds + sh.bytesBufferBuilds, std::uint64_t(0));
		QVERIFY2(IsResident(*high.cloud), order);
		QVERIFY2(!IsResident(*low.cloud), order);
		QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	}
	h.context().display = nullptr;
}

void TestCloudBudget::unusedColorsGiveRoomFirst_data()
{
	QTest::addColumn<bool>("askerNeedsRoom");  // false: a lower limit needs the room; true: a third cloud asks for it
	QTest::addColumn<bool>("moreImportant");   // the cloud with the unused colors is the more important one of the two
	QTest::newRow("limit-less-important") << false << false;
	QTest::newRow("limit-more-important") << false << true;
	QTest::newRow("asker-less-important") << true << false;
	QTest::newRow("asker-more-important") << true << true;
}

// #271 (ruling D4): the colors of a cloud stay on the GPU after the draws stop using them, while the budget has room.
// That keep is bounded: when the budget needs room, those colors go first and alone. The positions of that cloud (a
// kind that its draws use) stay, and no other cloud gives way, whichever of the clouds is the more important one.
// Through the real draws of the clouds, with the frame steps of the window (ccGLWindowInterface: beginFrame, the limit,
// the draws, endFrame, releaseRequested). The bytes come from the buffer layout: 12 per position, 4 per RGBA color.
// Controls (TestCloudBudgetKeptColorsControl, TestCloudBudgetOtherCloudControl, TestCloudBudgetWholeCloudControl): the cache look-alike that gives the
// residency no unused kind (UnusedKindLookAlike.h) in the place of the cloud with the unused colors.
void TestCloudBudget::unusedColorsGiveRoomFirst()
{
	QFETCH(bool, askerNeedsRoom);
	QFETCH(bool, moreImportant);
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr std::uintptr_t View          = 1;
	const std::uint64_t      positionBytes = std::uint64_t(Count) * sizeof(CCVector3);
	const std::uint64_t      colorBytes    = std::uint64_t(Count) * 4;
	QCOMPARE(positionBytes + colorBytes, ResidentBytes(Count));
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
	const bool           lookAlike = TestControl::Is("cache-keeps-unused-kinds");

	// 'subject': the cloud whose colors become unused; 'other': a cloud whose draws use every buffer it holds;
	// 'asker': the most important cloud, not drawn before it asks (the asker rows only)
	TestCloud subject;
	TestCloud other;
	TestCloud asker;
	QVERIFY(subject.create(Count));
	QVERIFY(other.create(Count));
	QVERIFY(asker.create(Count));
	if (moreImportant)
	{
		ccGLSetRankOrder({asker.cloud.get(), subject.cloud.get(), other.cloud.get()}, residency);
	}
	else
	{
		ccGLSetRankOrder({asker.cloud.get(), other.cloud.get(), subject.cloud.get()}, residency);
	}
	// the control: the look-alike holds the bytes of the subject, with its key and its rank (that cloud never draws)
	std::unique_ptr<CloudCacheThatKeepsUnusedKinds> faulty;
	if (lookAlike)
	{
		faulty = std::make_unique<CloudCacheThatKeepsUnusedKinds>(residency, subject.cloud->glResidencyKey(), positionBytes, colorBytes);
	}
	bool                withColors = true;
	ccGLDrawStats       subjectStats;
	ccGLDrawStats       otherStats;
	ccGLDrawStats       askerStats;
	const auto          drawSubject = [&]() -> bool
	{
		if (faulty)
		{
			// a draw of a cloud is a frame, resident or not (Draw below): so is the draw of the look-alike
			faulty->draw(ccGLRankOf(*subject.cloud, residency), withColors);
			return true;
		}
		subject.cloud->showColors(withColors);
		return Draw(h, subject, subjectStats);
	};
	const auto subjectColorBytes = [&]() -> std::uint64_t
	{
		return faulty ? faulty->colorBytes() : std::uint64_t(subject.cloud->glCache().entryCount(ccCloudBufferKind::Color)) * 4;
	};
	const auto subjectPositionBytes = [&]() -> std::uint64_t
	{
		return faulty ? faulty->positionBytes() : std::uint64_t(subject.cloud->glCache().entryCount(ccCloudBufferKind::Position)) * sizeof(CCVector3);
	};
	const auto subjectPositionBuilds = [&]() -> unsigned
	{
		return faulty ? faulty->positionBuilds : subject.cloud->glCache().rebuildCount(ccCloudBufferKind::Position);
	};
	// one paint of the view, with the frame steps of the window; 'limit': the new limit of this paint (0: no change)
	const auto paint = [&](bool withAsker, std::uint64_t limit) -> bool
	{
		residency.beginFrame(View);
		if (limit != 0)
		{
			LowerLimit(limit);
		}
		// the subject first, the other cloud second: a target of the limit is served at its draw; the asker last, so
		// its targets are served at the end of the paint
		bool drawn = drawSubject();
		drawn      = Draw(h, other, otherStats) && drawn;
		if (withAsker)
		{
			drawn = Draw(h, asker, askerStats) && drawn;
		}
		residency.endFrame();
		residency.releaseRequested();
		return drawn;
	};

	// both clouds with their colors: resident, every buffer built once
	Budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	QVERIFY(paint(false, 0));
	QCOMPARE(subjectPositionBytes(), positionBytes);
	QCOMPARE(subjectColorBytes(), colorBytes);
	QCOMPARE(std::uint64_t(other.cloud->glCache().byteCount()), ResidentBytes(Count));
	QCOMPARE(Budget().inUse(), 2 * ResidentBytes(Count));

	// the colors of the subject are turned off. The budget has room: they stay, and nothing is built (D4: the keep)
	withColors = false;
	for (int i = 0; i < 3; ++i)
	{
		QVERIFY(paint(false, 0));
		QCOMPARE(subjectColorBytes(), colorBytes);
		QCOMPARE(subjectStats.bytesBufferBuilds + otherStats.bytesBufferBuilds, std::uint64_t(0));
		QCOMPARE(Budget().inUse(), 2 * ResidentBytes(Count));
	}

	// the budget needs the bytes of those colors, and no more:
	// - a lower limit with room for every buffer that a draw uses;
	// - or the first draw of the asker, under a limit with room for it but for those bytes
	const std::uint64_t usedBytes = positionBytes + ResidentBytes(Count); // the subject without its colors, and the other cloud
	if (askerNeedsRoom)
	{
		Budget().setLimit(usedBytes + ResidentBytes(Count));
		QVERIFY(paint(true, 0));
	}
	else
	{
		QVERIFY(paint(false, usedBytes));
	}
	// the three facts are read together, so that each one shows in the failure (a whole object that goes hides the others)
	QStringList faults;
	// the unused colors went in that paint
	if (subjectColorBytes() != 0)
	{
		faults << QString("the colors that no draw uses keep %1 bytes after the budget needed their room").arg(subjectColorBytes());
	}
	// alone: the positions that the draws of the cloud use stay
	if (subjectPositionBytes() != positionBytes)
	{
		faults << QString("the cloud with the unused colors keeps %1 bytes of positions, not %2 (a buffer that its draws use went)").arg(subjectPositionBytes()).arg(positionBytes);
	}
	// and no other cloud gave way
	if (std::uint64_t(other.cloud->glCache().byteCount()) != ResidentBytes(Count))
	{
		faults << QString("the other cloud keeps %1 bytes, not %2 (it gave way before the unused colors)").arg(other.cloud->glCache().byteCount()).arg(ResidentBytes(Count));
	}
	QVERIFY2(faults.isEmpty(), qPrintable(faults.join("; ")));
	// with no new build
	QCOMPARE(subjectPositionBuilds(), 1u);
	QCOMPARE(other.cloud->glCache().rebuildCount(ccCloudBufferKind::Position), 1u);
	QCOMPARE(other.cloud->glCache().rebuildCount(ccCloudBufferKind::Color), 1u);
	QVERIFY(!EvictRequested(*subject.cloud) && !EvictRequested(*other.cloud));
	QVERIFY(!other.cloud->glCache().hasFailedMark());
	QCOMPARE(other.cloud->lastDrawPath(), DrawPath::Cached);
	if (!faulty)
	{
		QVERIFY(!subject.cloud->glCache().hasFailedMark());
		QCOMPARE(subject.cloud->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(std::uint64_t(subject.cloud->glCache().reservedBytes()), positionBytes);
	}

	// the next paints are stable: the asker has the room, the two clouds build nothing
	for (int i = 0; i < 2; ++i)
	{
		QVERIFY(paint(askerNeedsRoom, 0));
		QCOMPARE(subjectStats.bytesBufferBuilds + otherStats.bytesBufferBuilds, std::uint64_t(0));
		QCOMPARE(subjectColorBytes(), std::uint64_t(0));
		QCOMPARE(subjectPositionBytes(), positionBytes);
		QCOMPARE(std::uint64_t(other.cloud->glCache().byteCount()), ResidentBytes(Count));
		if (askerNeedsRoom)
		{
			QCOMPARE(std::uint64_t(asker.cloud->glCache().byteCount()), ResidentBytes(Count));
			QCOMPARE(asker.cloud->lastDrawPath(), DrawPath::Cached);
		}
		QCOMPARE(Budget().inUse(), usedBytes + (askerNeedsRoom ? ResidentBytes(Count) : 0));
		QVERIFY(Budget().inUse() <= Budget().limit());
	}
	h.context().display = nullptr;
}

void TestCloudBudget::placedHigherCloudWinsWhateverDrawOrder()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	for (const bool lowerFirst : {true, false})
	{
		const char* order = lowerFirst ? "lower drawn first" : "higher drawn first";
		TestCloud   lower;
		TestCloud   higher;
		QVERIFY(lower.create(Count));
		QVERIFY(higher.create(Count));
		ccGLSetRankOrder({higher.cloud.get(), lower.cloud.get()}, ccGLProcessMemoryResidency());
		Budget().setLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2); // each fits alone, not both

		ccGLDrawStats sl;
		ccGLDrawStats sh;
		// one paint: the residency frame, both draws, then the release of the targets drawn earlier in the frame
		auto paint = [&]()
		{
			NewFrame();
			const bool first  = lowerFirst ? Draw(h, lower, sl) : Draw(h, higher, sh);
			const bool second = lowerFirst ? Draw(h, higher, sh) : Draw(h, lower, sl);
			ccGLProcessMemoryResidency().releaseRequested();
			return first && second;
		};

		// the first paint: one cloud at most settles in (the lower one drawn first is released at the end of the paint)
		QVERIFY(paint());
		QVERIFY2(!IsResident(*lower.cloud), order);
		QVERIFY(Budget().inUse() <= Budget().limit());

		// from the second paint on: the higher cloud is resident, the lower one is not, whatever the draw order
		for (int i = 0; i < 3; ++i)
		{
			QVERIFY(paint());
			QVERIFY2(IsResident(*higher.cloud), order);
			QVERIFY2(!IsResident(*lower.cloud), order);
			QCOMPARE(lower.cloud->vboSize(), std::size_t(0));
			QCOMPARE(Budget().inUse(), ResidentBytes(Count));
			if (i > 0)
			{
				QCOMPARE(sl.bytesBufferBuilds + sh.bytesBufferBuilds, std::uint64_t(0)); // stable
			}
		}
	}
	h.context().display = nullptr;
}

void TestCloudBudget::growingHigherCloudTakesRoomOfLowerOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	constexpr unsigned  CountLower    = 200000;
	const std::uint64_t higherPoints  = std::uint64_t(Count) * sizeof(CCVector3); // positions only
	const std::uint64_t higherFull    = ResidentBytes(Count);                     // positions and colors
	const std::uint64_t lowerFull     = ResidentBytes(CountLower);
	const std::uint64_t limit         = higherPoints + lowerFull + (higherFull - higherPoints) / 2;
	QVERIFY(higherPoints + lowerFull <= limit); // both fit before the growth
	QVERIFY(higherFull + lowerFull > limit);    // not after it
	QVERIFY(lowerFull <= limit - (higherFull - higherPoints)); // the room left beside the growth alone fits the lower cloud

	for (const bool lowerFirst : {true, false})
	{
		const char* order = lowerFirst ? "lower drawn first" : "higher drawn first";
		TestCloud   lower;
		TestCloud   higher;
		QVERIFY(lower.create(CountLower));
		QVERIFY(higher.create(Count));
		higher.cloud->showColors(false);
		ccGLSetRankOrder({higher.cloud.get(), lower.cloud.get()}, ccGLProcessMemoryResidency());
		Budget().setLimit(limit);

		ccGLDrawStats sl;
		ccGLDrawStats sh;
		auto          paint = [&]()
		{
			NewFrame();
			const bool first  = lowerFirst ? Draw(h, lower, sl) : Draw(h, higher, sh);
			const bool second = lowerFirst ? Draw(h, higher, sh) : Draw(h, lower, sl);
			ccGLProcessMemoryResidency().releaseRequested();
			return first && second;
		};

		QVERIFY(paint());
		QVERIFY2(IsResident(*lower.cloud) && IsResident(*higher.cloud), order);
		QCOMPARE(std::uint64_t(higher.cloud->glCache().byteCount()), higherPoints);

		// the higher cloud grows (its colors are shown): the paint of the growth evicts the lower cloud, builds nothing
		higher.cloud->showColors(true);
		QVERIFY(paint());
		QVERIFY2(!IsResident(*lower.cloud), order);
		QCOMPARE(sh.bytesBufferBuilds, std::uint64_t(0));

		// from the next paint on: the higher cloud is resident with its new size; the lower cloud never builds again
		for (int i = 0; i < 4; ++i)
		{
			QVERIFY(paint());
			QVERIFY2(IsResident(*higher.cloud), qPrintable(QString("%1, paint %2").arg(order).arg(i)));
			QCOMPARE(std::uint64_t(higher.cloud->glCache().byteCount()), higherFull);
			QVERIFY2(!IsResident(*lower.cloud), qPrintable(QString("%1, paint %2").arg(order).arg(i)));
			QCOMPARE(sl.bytesBufferBuilds, std::uint64_t(0));
			if (i > 0)
			{
				QCOMPARE(sh.bytesBufferBuilds, std::uint64_t(0)); // stable
			}
			QVERIFY(Budget().inUse() <= Budget().limit());
		}
	}
	h.context().display = nullptr;
}

void TestCloudBudget::smallRefusedCloudHoldsNoVBOs()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	TestCloud a;
	QVERIFY(a.create(SmallCount));
	const std::uint64_t full = VBOBytes(SmallCount, true, false);

	// below its VBO bytes: no VBO (no video memory outside the budget), and the cloud draws from RAM
	Budget().setLimit(full - 1);
	for (int frame = 0; frame < 2; ++frame)
	{
		ccGLDrawStats stats;
		NewFrame();
		SetContext(h, a.display, false, true);
		const QImage image = Frame(h, *a.cloud, stats);
		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QCOMPARE(a.cloud->vboSize(), std::size_t(0));
		QVERIFY(Budget().inUse() <= Budget().limit());
		QCOMPARE(Budget().inUse(), std::uint64_t(0));
		QVERIFY(DrawnPixels(image) > 0);                       // it never disappears
		QCOMPARE(stats.pointsSent, std::uint64_t(SmallCount)); // all its points, from RAM
	}

	// positive control: at its VBO bytes, the next draw builds them (no FAILED state was entered)
	Budget().setLimit(full);
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	QCOMPARE(Budget().inUse(), full);
	h.context().display = nullptr;
}

void TestCloudBudget::plannedVBOBytesMatchesBuild()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	for (const bool colors : {true, false})
	{
		for (const bool normals : {true, false})
		{
			const QString what = QString("colors %1, normals %2").arg(colors).arg(normals);
			TestCloud     a;
			QVERIFY(a.create(SmallCount));
			a.cloud->showColors(colors);
			a.cloud->showNormals(normals);
			const std::uint64_t expected = VBOBytes(SmallCount, colors, normals);
			// a limit of exactly the bytes of the build: a planned size above them is refused,
			// a build above the planned size cannot settle
			Budget().setLimit(expected);
			ccGLDrawStats stats;
			NewFrame();
			SetContext(h, a.display, false, true);
			if (normals)
			{
				h.context().drawingFlags |= CC_LIGHT_ENABLED; // no normals without light
			}
			QVERIFY(!Frame(h, *a.cloud, stats).isNull());
			QVERIFY2(std::uint64_t(a.cloud->vboSize()) == expected, qPrintable(what));
			QVERIFY2(Budget().inUse() == expected, qPrintable(what)); // the reservation holds vboSize()
		}
	}
	h.context().display = nullptr;
}

void TestCloudBudget::vboReservationFollowsRelease()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	TestCloud a;
	QVERIFY(a.create(SmallCount));
	const std::uint64_t full = VBOBytes(SmallCount, true, false);

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	QCOMPARE(Budget().inUse(), full);

	// the release gives the bytes back: the budget holds what it holds with no VBO (no cache either)
	a.cloud->releaseVBOs();
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));

	// the next draw builds again and holds the bytes again
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	QCOMPARE(Budget().inUse(), full);
	h.context().display = nullptr;
}

void TestCloudBudget::vboEvictedForHigherPriority()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(SmallCount));
	QVERIFY(b.create(SmallCount));
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency()); // B above A
	const std::uint64_t full = VBOBytes(SmallCount, true, false);
	Budget().setLimit(full + full / 2); // each fits alone, not both

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);

	// the higher cloud asks: the lower cloud is named; nothing is taken in this frame
	NewFrame();
	SetContext(h, b.display, false, true);
	const QImage asking = Frame(h, *b.cloud, stats);
	QVERIFY(!asking.isNull());
	QVERIFY(DrawnPixels(asking) > 0); // from RAM
	QCOMPARE(b.cloud->vboSize(), std::size_t(0));
	QVERIFY(EvictRequested(*a.cloud));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full); // positive control: the target holds its VBOs until its draw
	// the next draw of the target, in the frame of the request, gives back all its VBOs and builds nothing
	SetContext(h, a.display, false, true);
	const QImage evicted = Frame(h, *a.cloud, stats);
	QVERIFY(!evicted.isNull());
	QVERIFY(DrawnPixels(evicted) > 0); // from RAM: it never disappears
	QVERIFY(!EvictRequested(*a.cloud));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));

	// the next frame: the higher cloud builds; the lower cloud stays out (it cannot evict it)
	NewFrame();
	QVERIFY(Draw(h, b, stats));
	QCOMPARE(std::uint64_t(b.cloud->vboSize()), full);
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QVERIFY(!EvictRequested(*b.cloud));
	QCOMPARE(Budget().inUse(), full);
	h.context().display = nullptr;
}

void TestCloudBudget::vboEvictionAtEndOfPaintNeedsContext()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(SmallCount));
	QVERIFY(b.create(SmallCount));
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency()); // B above A
	const std::uint64_t full = VBOBytes(SmallCount, true, false);
	Budget().setLimit(full + full / 2);

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	NewFrame();
	QVERIFY(Draw(h, b, stats)); // the lower cloud, drawn earlier, is now a target
	QVERIFY(EvictRequested(*a.cloud));

	// the end of the paint with no current context: the VBOs need the context of the cloud, the request stays open
	h.doneCurrent();
	ccGLProcessMemoryResidency().releaseRequested();
	h.makeCurrent();
	QVERIFY(EvictRequested(*a.cloud));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);

	// with the context current: the VBOs go
	ccGLProcessMemoryResidency().releaseRequested();
	QVERIFY(!EvictRequested(*a.cloud));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));

	// the next paint: the higher cloud builds
	NewFrame();
	QVERIFY(Draw(h, b, stats));
	QCOMPARE(std::uint64_t(b.cloud->vboSize()), full);
	h.context().display = nullptr;
}

void TestCloudBudget::vboTargetOfAnotherShareGroupWaitsForItsDraw()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(SmallCount));
	QVERIFY(b.create(SmallCount));
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency()); // B above A
	const std::uint64_t full = VBOBytes(SmallCount, true, false);
	Budget().setLimit(full + full / 2);

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(*pair.first, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	NewFrame();
	QVERIFY(Draw(*pair.first, b, stats)); // the lower cloud, drawn earlier, is now a target
	QVERIFY(EvictRequested(*a.cloud));
	pair.first->context().display = nullptr;

	// the paint of another window whose context does not share with the cloud's: no context switch, no release there
	// (the statics of the first group go first: 'createSecond' releases them; nothing draws in the second harness)
	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	QVERIFY(QOpenGLContext::currentContext()->shareGroup() != pair.first->context().qGLContext->shareGroup());
	ccGLProcessMemoryResidency().releaseRequested();
	QVERIFY(EvictRequested(*a.cloud)); // the request stays open for the next draw of the cloud
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);

	// positive control: the end of a paint with the cloud's context current releases the VBOs
	pair.first->makeCurrent();
	ccGLProcessMemoryResidency().releaseRequested();
	QVERIFY(!EvictRequested(*a.cloud));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
}

void TestCloudBudget::hiddenTargetReleasesAtOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	TestCloud b;
	QVERIFY(a.create(Count));
	QVERIFY(b.create(Count));
	ccGLSetRankOrder({b.cloud.get(), a.cloud.get()}, ccGLProcessMemoryResidency()); // B above A
	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2); // each fits alone, not both

	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QVERIFY(IsResident(*a.cloud));

	// A is hidden: it has no next draw
	a.cloud->setVisible(false);
	NewFrame();
	QVERIFY(Draw(h, b, stats));
	QVERIFY(!IsResident(*b.cloud));
	QVERIFY(EvictRequested(*a.cloud));
	QVERIFY(IsResident(*a.cloud)); // positive control: nothing released before the end of the paint

	// the end of the paint (the window calls it with its context current): A gives back every byte at once
	ccGLProcessMemoryResidency().releaseRequested();
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(a.cloud->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(a.cloud->glCache().byteCount(), std::size_t(0));
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QVERIFY(!EvictRequested(*a.cloud));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));

	// the next frame: B builds and is resident
	NewFrame();
	QVERIFY(Draw(h, b, stats));
	QCOMPARE(stats.bytesBufferBuilds, ResidentBytes(Count));
	QCOMPARE(b.cloud->lastDrawPath(), DrawPath::Cached);
	QVERIFY(IsResident(*b.cloud));
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	h.context().display = nullptr;
}

void TestCloudBudget::largeRefusedCloudWithoutCacheIsBounded()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	// above 4 x 1,048,576 points: the bounded pass (no LOD structure) sends every 2nd point
	constexpr unsigned Large = 5000000;
	TestCloud          a;
	QVERIFY(a.create(Large));
	const std::uint64_t full = VBOBytes(Large, true, false);
	Budget().setLimit(full - 1);

	// above the LOD minimum, a refusal of its VBOs makes the cloud not resident from its first draw: bounded, no VBO
	for (int frame = 0; frame < 2; ++frame)
	{
		ccGLDrawStats stats;
		NewFrame();
		SetContext(h, a.display, false, true); // no LOD flag: no LOD structure is built
		const QImage image = Frame(h, *a.cloud, stats);
		QVERIFY(!image.isNull());
		QVERIFY(DrawnPixels(image) > 0);
		QCOMPARE(a.cloud->vboSize(), std::size_t(0));
		QCOMPARE(Budget().inUse(), std::uint64_t(0));
		QCOMPARE(stats.pointsSent, std::uint64_t((Large + 1) / 2));
		QCOMPARE(stats.bytesStreamUploads, std::uint64_t((Large + 1) / 2) * (sizeof(CCVector3) + 4));
	}

	// positive control: at its VBO bytes, it is resident with all its points
	Budget().setLimit(full);
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	QCOMPARE(stats.pointsSent, std::uint64_t(Large));
	h.context().display = nullptr;
}

void TestCloudBudget::changedUniqueIDKeepsRank()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	TestCloud a;
	QVERIFY(a.create(SmallCount));
	const QString rankKey = QStringLiteral("gpuRank");

	// a draw on the cached path: the cloud has both holders (its cache and its old VBOs), both drawn with its rank
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	const QVariant rank = a.cloud->getMetaData(rankKey);
	QVERIFY(rank.isValid());
	int holders = 0;
	for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
	{
		if (row.key == a.cloud->glResidencyKey())
		{
			QCOMPARE(row.rank, std::int64_t(rank.toLongLong()));
			++holders;
		}
	}
	QCOMPARE(holders, 2);

	// a new unique ID (as ccTracePolylineTool gives its exported vertex cloud): the holders follow it,
	// so the cloud keeps its place and is not moved to the bottom
	a.cloud->setUniqueID(ccObject::GetNextUniqueID());
	for (int frame = 0; frame < 2; ++frame)
	{
		NewFrame();
		QVERIFY(Draw(h, a, stats));
		QCOMPARE(a.cloud->getMetaData(rankKey).toLongLong(), rank.toLongLong());
	}
	holders = 0;
	for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
	{
		if (row.key == a.cloud->glResidencyKey())
		{
			++holders;
		}
	}
	QCOMPARE(holders, 2); // no holder keeps the old ID
	h.context().display = nullptr;
}

//! A cloud drawn with a colour override uses no GPU buffer (the old VBOs skip it; the whole-cloud cache is off): its
//! reason is "No fast path" (#112 Task 8 fix round 1, test of round 2), not a budget or GL reason
void TestCloudBudget::colorOverrideDrawIsNoFastPath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	const auto StateOf = [](ccPointCloud& cloud)
	{
		const std::map<ccGLResidencyKey::Id, ccGLMemoryResidency::OwnerInfo> owners = ccGLProcessMemoryResidency().owners();
		const auto                                                    it     = owners.find(cloud.glResidencyKey());
		return ccGLResidencyStateOf(cloud, it != owners.end() ? &it->second : nullptr, true);
	};

	// positive control: the same cloud with no override draws from its VBOs
	TestCloud plain;
	QVERIFY(plain.create(SmallCount));
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, plain, stats));
	QVERIFY(plain.cloud->vboSize() > 0);
	QCOMPARE(StateOf(*plain.cloud), ccGLResidencyState::Vram);

	// the budget refuses it first (an older reason), then it draws with a colour override
	TestCloud overridden;
	QVERIFY(overridden.create(SmallCount));
	const std::uint64_t limit = Budget().limit();
	Budget().setLimit(Budget().inUse());
	NewFrame();
	QVERIFY(Draw(h, overridden, stats));
	QCOMPARE(overridden.cloud->vboSize(), std::size_t(0));
	QCOMPARE(StateOf(*overridden.cloud), ccGLResidencyState::RamOverBudget); // positive control
	Budget().setLimit(limit);
	overridden.cloud->setTempColor(ccColor::Rgba(255, 0, 0, 255));
	QVERIFY(overridden.cloud->isColorOverridden());
	NewFrame();
	QVERIFY(Draw(h, overridden, stats));
	QCOMPARE(overridden.cloud->vboSize(), std::size_t(0));
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(overridden.cloud->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(StateOf(*overridden.cloud), ccGLResidencyState::RamNoFastPath);
	h.context().display = nullptr;
}

void TestCloudBudget::vboFirstChunkFailureDropsEveryChunk()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	const int aliveAtStart = ChunkVBOsAlive();
	TestCloud a;
	QVERIFY(a.create(SmallCount)); // two chunks
	const std::uint64_t full = VBOBytes(SmallCount, true, false);

	// positive control: the cloud holds one VBO per chunk
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	QCOMPARE(Budget().inUse(), full);
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart + 2);

	// an update of the VBOs fails on chunk 0: the VBO of chunk 1 goes too, and no byte stays in the budget (#114)
	a.cloud->colorsHaveChanged();
	ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure = 0;
	NewFrame();
	SetContext(h, a.display, false, true);
	const QImage image = Frame(h, *a.cloud, stats);
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure, -1); // the hook was used
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart);                            // no VBO object stays
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	QVERIFY(DrawnPixels(image) > 0); // the cloud draws from RAM

	// the release frees nothing a second time
	a.cloud->releaseVBOs();
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart);
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	h.context().display = nullptr;
}

void TestCloudBudget::vboLaterChunkFailureOfFirstBuildKeepsEarlierChunks()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	const int aliveAtStart = ChunkVBOsAlive();
	TestCloud a;
	QVERIFY(a.create(ThreeChunkCount));
	const std::uint64_t twoChunks = VBOBytes(2 * 65536, true, false);

	// the first build fails on chunk 2: chunks 0 and 1 stay in VRAM, as upstream
	ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure = 2;
	ccGLDrawStats stats;
	NewFrame();
	SetContext(h, a.display, false, true);
	QImage image = Frame(h, *a.cloud, stats);
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure, -1); // the hook was used
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart + 2);
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), twoChunks);
	QCOMPARE(Budget().inUse(), twoChunks); // the reservation holds the bytes of the VBOs still held
	QVERIFY(DrawnPixels(image) > 0);

	// the next frame draws the same picture: two chunks from their VBOs, the last one from RAM
	NewFrame();
	const QImage next = Frame(h, *a.cloud, stats);
	QVERIFY2(!next.isNull(), "view rule or GL failed");
	QCOMPARE(next, image);
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart + 2);
	QCOMPARE(Budget().inUse(), twoChunks);

	// the release destroys each VBO once: a second destruction of the VBO of chunk 2 gives a count below the start
	a.cloud->releaseVBOs();
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart);
	QCOMPARE(a.cloud->vboSize(), std::size_t(0));
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	h.context().display = nullptr;
}

void TestCloudBudget::vboLaterChunkFailureOfUpdateDropsLaterChunks()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	const int aliveAtStart = ChunkVBOsAlive();
	TestCloud a;
	QVERIFY(a.create(ThreeChunkCount));
	const std::uint64_t full     = VBOBytes(ThreeChunkCount, true, false);
	const std::uint64_t oneChunk = VBOBytes(65536, true, false);

	// positive control: the cloud holds one VBO per chunk
	ccGLDrawStats stats;
	NewFrame();
	QVERIFY(Draw(h, a, stats));
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), full);
	QCOMPARE(Budget().inUse(), full);
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart + 3);

	// an update fails on chunk 1: only chunk 0 stays (chunk 2 holds the old colors, it goes too),
	// and the reservation holds the bytes of chunk 0 only (#114)
	a.cloud->colorsHaveChanged();
	ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure = 1;
	NewFrame();
	SetContext(h, a.display, false, true);
	const QImage image = Frame(h, *a.cloud, stats);
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure, -1); // the hook was used
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart + 1);
	QCOMPARE(std::uint64_t(a.cloud->vboSize()), oneChunk);
	QCOMPARE(Budget().inUse(), oneChunk);
	QVERIFY(DrawnPixels(image) > 0);

	a.cloud->releaseVBOs();
	QCOMPARE(ChunkVBOsAlive(), aliveAtStart);
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
	h.context().display = nullptr;
}

QTEST_MAIN(TestCloudBudget)
#include "TestCloudBudget.moc"
