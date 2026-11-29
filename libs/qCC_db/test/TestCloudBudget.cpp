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
#include <ccLog.h>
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
		ctx.movingCloudPointCount    = ccGLDefaultMovingCloudPointCount;
		ctx.currentLODLevel          = 0;
		ctx.stereoPassIndex          = 0;
		ctx.cameraMoving             = false;
		ctx.moreLODPointsAvailable   = false;
		ctx.higherLODLevelsAvailable = false;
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
};

void TestCloudBudget::init()
{
	ccPointCloud::SetGLCacheEnabled(true);
	Budget().setLimit(std::numeric_limits<std::uint64_t>::max());
	QCOMPARE(Budget().inUse(), std::uint64_t(0));
}

void TestCloudBudget::cleanup()
{
	ccPointCloud::SetGLCacheEnabled(true);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::onAllocate         = nullptr;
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

	Budget().setLimit(1);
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

	auto frame = [&](ccGLDrawStats& sa, ccGLDrawStats& sb)
	{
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
	Budget().setLimit(ResidentBytes(Count) + ResidentBytes(Count) / 2);
	QVERIFY(frame(sa, sb));
	QCOMPARE(int(IsResident(*a.cloud)) + int(IsResident(*b.cloud)), 1);
	QVERIFY(Budget().inUse() <= Budget().limit());
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	ccPointCloud&        bounded      = IsResident(*a.cloud) ? *b.cloud : *a.cloud;
	const ccGLDrawStats& boundedStats = IsResident(*a.cloud) ? sb : sa;
	QCOMPARE(bounded.lastDrawPath(), DrawPath::Old);
	QVERIFY(bounded.glCache().hasFailedMark());
	QVERIFY(boundedStats.pointsSent <= std::uint64_t(ccGLNotResidentCloudPointCount));
	QCOMPARE(bounded.vboSize(), std::size_t(0));

	// the frame after is stable: nothing builds
	QVERIFY(frame(sa, sb));
	QCOMPARE(sa.bytesBufferBuilds + sb.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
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

	// a moving frame builds the cache; the still LOD passes keep it (they never call prepare)
	ccGLDrawStats stats;
	h.context().cameraMoving = true;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QCOMPARE(a.cloud->lastDrawPath(), DrawPath::Cached);
	h.context().cameraMoving = false;
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	QVERIFY(stats.lodPasses >= 1);
	QVERIFY(IsResident(*a.cloud)); // positive control: a still LOD pass keeps the buffers
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));

	// the limit falls below the cloud, the camera stays still: the next LOD pass releases the cloud
	Budget().setLimit(ResidentBytes(Count) - 1);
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
	std::uint64_t inUseAtAllocation = 0;
	ccGLBufferTestHooks::onAllocate = [&inUseAtAllocation]() { inUseAtAllocation = Budget().inUse(); };
	QVERIFY(!Frame(h, *a.cloud, stats).isNull());
	ccGLBufferTestHooks::onAllocate = nullptr;
	QCOMPARE(stats.buildsPosition, 1u);
	QCOMPARE(inUseAtAllocation, ResidentBytes(Count) + std::uint64_t(Count) * sizeof(CCVector3));
	// after the build, the reservation is the bytes held
	QCOMPARE(Budget().inUse(), ResidentBytes(Count));
	QCOMPARE(Budget().inUse(), std::uint64_t(a.cloud->glCache().byteCount()));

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

QTEST_MAIN(TestCloudBudget)
#include "TestCloudBudget.moc"
