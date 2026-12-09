// qCC_db
#include <ccGLDrawContext.h>
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>

// Local
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "StubDisplay.h"
#include "ViewFitHelpers.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <atomic>

namespace
{
	//! Deterministic cloud of 'count' points with colors, shown with its RGB
	/** The points spread over a box of 10 x 10 x 1, so every point lands in the image. **/
	void BuildColoredCloud(ccPointCloud& cloud, unsigned count)
	{
		QVERIFY(cloud.reserve(count));
		QVERIFY(cloud.reserveTheRGBTable());
		std::uint32_t state = 12345u;
		auto          next  = [&state]() {
            state = state * 1664525u + 1013904223u;
            return static_cast<double>(state >> 8) / static_cast<double>(1u << 24);
		};
		for (unsigned i = 0; i < count; ++i)
		{
			cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(10.0 * next()),
			                         static_cast<PointCoordinateType>(10.0 * next()),
			                         static_cast<PointCoordinateType>(next())));
			cloud.addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), 200, static_cast<ColorCompType>(255 - i % 200)));
		}
		cloud.showColors(true);
	}

	//! Test clock (#229): each read is FakeClockStepNs after the read before it, so a timer scope adds this step
	constexpr std::int64_t    FakeClockStepNs = 1000;
	std::atomic<std::int64_t> s_fakeClockReads{0};

	std::int64_t FakeClockNow()
	{
		return ++s_fakeClockReads * FakeClockStepNs;
	}
} // namespace

class TestCloudDrawStats : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	// these tests count the old draw path: the whole-cloud GPU cache is off (#67)
	void init()
	{
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	}

	void cleanup()
	{
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	}

	void oldPathFullDrawCounts_data()
	{
		QTest::addColumn<unsigned>("points");
		QTest::addColumn<unsigned>("calls");
		QTest::newRow("1") << 1u << 1u;
		QTest::newRow("65536") << 65536u << 1u;
		QTest::newRow("65537") << 65537u << 2u;
		QTest::newRow("300000") << 300000u << 5u;
	}

	void oldPathFullDrawCounts()
	{
		QFETCH(unsigned, points);
		QFETCH(unsigned, calls);

		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		ccPointCloud cloud("cloud");
		BuildColoredCloud(cloud, points);

		ccGLDrawStats stats;
		h.context().drawStats = &stats;
		const QImage image    = RenderWithViewRule(h, cloud);
		h.context().drawStats = nullptr;

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QVERIFY(GLTestHarness::DrawnFraction(image) > 0.0);
		QCOMPARE(stats.cloudDrawCalls, std::uint64_t(calls));
		QCOMPARE(stats.pointsSent, std::uint64_t(points));
		QVERIFY(stats.bytesStreamUploads > 0);
	}

	void streamBytesFollowTheUploads()
	{
		// positive control: the byte counter is not a constant; it grows with the cloud
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		std::uint64_t bytes[2] = {0, 0};
		const unsigned sizes[2] = {1000u, 2000u};
		for (int i = 0; i < 2; ++i)
		{
			ccPointCloud cloud("cloud");
			BuildColoredCloud(cloud, sizes[i]);
			ccGLDrawStats stats;
			h.context().drawStats = &stats;
			const QImage image    = RenderWithViewRule(h, cloud);
			h.context().drawStats = nullptr;
			QVERIFY(!image.isNull());
			bytes[i] = stats.bytesStreamUploads;
		}
		QVERIFY(bytes[0] > 0);
		QCOMPARE(bytes[1], bytes[0] * 2);
	}

	void nullStatsPointerIsSafe()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		ccPointCloud cloud("cloud");
		BuildColoredCloud(cloud, 70000);

		h.context().drawStats = nullptr;
		const QImage without  = RenderWithViewRule(h, cloud);

		ccGLDrawStats stats;
		h.context().drawStats = &stats;
		const QImage with     = RenderWithViewRule(h, cloud);
		h.context().drawStats = nullptr;

		QVERIFY(!without.isNull());
		QVERIFY(!with.isNull());
		QVERIFY(GLTestHarness::DrawnFraction(without) > 0.0);
		QVERIFY(without == with);
		QCOMPARE(stats.cloudDrawCalls, std::uint64_t(2));
	}

	//! The timer reads the test clock for the life of a TestClock only (#229); needs no GL
	void scopedTimerReadsTheTestClock()
	{
		ccGLDrawStats stats;
		s_fakeClockReads = 0;
		{
			ccGLScopedNsTimer::TestClock testClock(&FakeClockNow);
			{
				ccGLScopedNsTimer timer(&stats, &ccGLDrawStats::lodDrawNs);
			}
			QCOMPARE(s_fakeClockReads.load(), std::int64_t(2)); // the start and the end
			QCOMPARE(stats.lodDrawNs, FakeClockStepNs);
			{
				ccGLScopedNsTimer timer(&stats, &ccGLDrawStats::lodDrawNs); // a field adds up its scopes
			}
			QCOMPARE(stats.lodDrawNs, 2 * FakeClockStepNs);
			QCOMPARE(stats.lodCopyNs, std::int64_t(0)); // only the named field
			{
				ccGLScopedNsTimer timer(nullptr, &ccGLDrawStats::lodDrawNs); // no record: no clock is read
			}
			QCOMPARE(s_fakeClockReads.load(), std::int64_t(4));
		}
		// positive control: after the TestClock the timer is back on the real clock (the test clock is not read)
		{
			ccGLScopedNsTimer timer(&stats, &ccGLDrawStats::lodDrawNs);
		}
		QCOMPARE(s_fakeClockReads.load(), std::int64_t(4));
		QVERIFY(stats.lodDrawNs >= 2 * FakeClockStepNs);
	}

	//! The LOD pass timers (#65): set by an LOD pass, zero in a full draw
	void lodPassTimersAreSet()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		StubDisplay  display;
		ccPointCloud cloud("lodCloud");
		BuildColoredCloud(cloud, 1200000); // above one LOD pass (1,048,576 points): level 1 has points left
		cloud.setDisplay(&display);

		CC_DRAW_CONTEXT& context  = h.context();
		context.display           = &display;
		context.minLODPointCount  = 1000;
		context.drawingFlags     |= CC_LOD_ACTIVATED;
		context.currentLODLevel   = 0;

		// the draw starts the LOD build (as in the application); paint until the structure is ready
		// (never initLOD here: a second call on a built structure starts the build again, #93)
		QVERIFY2(QTest::qWaitFor([&]()
		                         {
			                         const QImage image = h.render(cloud);
			                         return !image.isNull() && cloud.hasUsableLOD(); },
		                         30000),
		         "the LOD structure is not ready");

		// the timers read the test clock from here (#229): each timer scope adds exactly FakeClockStepNs.
		// The real clock steps by 100 ns and a glDrawArrays call can take less, so its real time can be 0.
		ccGLScopedNsTimer::TestClock testClock(&FakeClockNow);

		// level 0: the visibility is flagged and the first index map is built
		ccGLDrawStats level0;
		context.drawStats = &level0;
		const QImage image0 = RenderWithViewRule(h, cloud);
		context.drawStats = nullptr;
		QVERIFY2(!image0.isNull(), "view rule or GL failed");
		QVERIFY(GLTestHarness::DrawnFraction(image0) > 0.0);
		QVERIFY2(level0.lodPasses >= 1, "the draw took no LOD pass");
		QCOMPARE(level0.lodLevel, std::uint32_t(0));
		QVERIFY(level0.lodResetNs > 0);
		QVERIFY(level0.lodVisibilityNs > 0);
		QVERIFY(level0.lodIndexMapNs > 0);
		QVERIFY(level0.lodCopyNs > 0);
		QVERIFY(level0.lodUploadNs > 0);
		QVERIFY(level0.lodDrawNs > 0);
		// exact: one timer scope per draw call, and nothing but the draw call is in it
		QVERIFY(level0.cloudDrawCalls > 0);
		QCOMPARE(level0.lodDrawNs, FakeClockStepNs * static_cast<std::int64_t>(level0.cloudDrawCalls));

		// level 1: the visibility flags of level 0 are kept, so no reset and no visibility test
		context.currentLODLevel = 1;
		ccGLDrawStats level1;
		context.drawStats = &level1;
		const QImage image1 = RenderWithViewRule(h, cloud);
		context.drawStats = nullptr;
		QVERIFY(!image1.isNull());
		QVERIFY2(level1.lodPasses >= 1, "the draw took no LOD pass at level 1");
		QCOMPARE(level1.lodResetNs, std::int64_t(0));
		QCOMPARE(level1.lodVisibilityNs, std::int64_t(0));
		QVERIFY(level1.lodIndexMapNs > 0);
		QVERIFY(level1.lodCopyNs > 0);

		// positive control: with LOD off the same cloud takes a full draw, and every LOD field is 0
		context.currentLODLevel = 0;
		context.drawingFlags   &= ~CC_LOD_ACTIVATED;
		ccGLDrawStats full;
		context.drawStats = &full;
		const QImage imageFull = RenderWithViewRule(h, cloud);
		context.drawStats = nullptr;
		QVERIFY(!imageFull.isNull());
		QVERIFY(full.cloudDrawCalls > 0);
		QCOMPARE(full.lodPasses, std::uint64_t(0));
		QCOMPARE(full.lodResetNs, std::int64_t(0));
		QCOMPARE(full.lodVisibilityNs, std::int64_t(0));
		QCOMPARE(full.lodIndexMapNs, std::int64_t(0));
		QCOMPARE(full.lodCopyNs, std::int64_t(0));
		QCOMPARE(full.lodUploadNs, std::int64_t(0));
		QCOMPARE(full.lodDrawNs, std::int64_t(0));

		context.display = nullptr;
		cloud.setDisplay(nullptr);
	}

	//! The normals drawn as lines: one line per point; none with the lines off (positive control)
	void normalLinesAreCounted()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		constexpr unsigned count = 5000;
		ccPointCloud       cloud("cloud");
		BuildColoredCloud(cloud, count);
		QVERIFY(cloud.reserveTheNormsTable());
		for (unsigned i = 0; i < count; ++i)
		{
			cloud.addNorm(CCVector3(0, 0, 1));
		}
		cloud.showNormals(false);

		ccGLDrawStats off;
		h.context().drawStats = &off;
		const QImage imageOff = RenderWithViewRule(h, cloud);
		h.context().drawStats = nullptr;
		QVERIFY2(!imageOff.isNull(), "view rule or GL failed");
		QCOMPARE(off.normalLinesSent, std::uint64_t(0));

		cloud.showNormalsAsLines(true);
		ccGLDrawStats on;
		h.context().drawStats = &on;
		const QImage imageOn = RenderWithViewRule(h, cloud);
		h.context().drawStats = nullptr;
		QVERIFY2(!imageOn.isNull(), "view rule or GL failed");
		QCOMPARE(on.normalLinesSent, std::uint64_t(count));
		QCOMPARE(on.pointsSent, std::uint64_t(count)); // the points draw too
	}

	void viewRuleCheckCanFail()
	{
		// red-check of the helper: a volume that misses the box, or is off its centre, is refused
		ccBBox box;
		box.add(CCVector3(0, 0, 0));
		box.add(CCVector3(10, 10, 10));
		OrthoViewVolume view;
		view.valid     = true;
		view.minCorner = CCVector3d(-1, -1, -1);
		view.maxCorner = CCVector3d(11, 11, 11);
		QVERIFY(CheckOrthoViewHoldsBox(view, box).isEmpty());
		view.maxCorner = CCVector3d(9, 11, 11);
		QVERIFY(!CheckOrthoViewHoldsBox(view, box).isEmpty());
		view.minCorner = CCVector3d(-1, -1, -1);
		view.maxCorner = CCVector3d(21, 11, 11);
		QVERIFY(!CheckOrthoViewHoldsBox(view, box).isEmpty());
		view.valid = false;
		QVERIFY(!CheckOrthoViewHoldsBox(view, box).isEmpty());
	}

	void defaultRecordIsZero()
	{
		const ccGLDrawStats s{};
#define CC_CHECK_ZERO(type, name) QCOMPARE(s.name, type(0));
		CC_GL_DRAW_STATS_FIELDS(CC_CHECK_ZERO)
#undef CC_CHECK_ZERO
		// the fields of the LOD frame-rate test (#65) are in the list
		QCOMPARE(s.lodPasses, std::uint64_t(0));
		QCOMPARE(s.lodLevel, std::uint32_t(0));
	}

	//! One name=value per field of the list, and nothing else
	void toLogLineHasEveryField()
	{
		const QString line = ccGLDrawStats{}.toLogLine();
		int           fields = 0;
#define CC_CHECK_IN_LINE(type, name) \
	++fields; \
	QVERIFY2(line.contains(QStringLiteral(" " #name "=0")), #name);
		CC_GL_DRAW_STATS_FIELDS(CC_CHECK_IN_LINE)
#undef CC_CHECK_IN_LINE
		QCOMPARE(line.count('='), fields);
		QVERIFY(line.contains(" lodPasses=0"));
		QVERIFY(line.contains(" lodLevel=0"));
	}

	void toLogLinePrintsZeros()
	{
		const QString line = ccGLDrawStats{}.toLogLine();
		QVERIFY(line.startsWith("[DrawStats]"));
		QVERIFY(line.contains("pickReadsNotReady=0"));
		QVERIFY(line.contains("lodDrawNs=0"));
	}

	void toLogLinePrintsValues()
	{
		// positive control: the line follows the fields, it is not a constant
		ccGLDrawStats s;
		s.pointsSent = 12345;
		s.lodDrawNs  = -7;
		const QString line = s.toLogLine();
		QVERIFY(line.contains("pointsSent=12345"));
		QVERIFY(line.contains("lodDrawNs=-7"));
		QVERIFY(!line.contains("pointsSent=0"));
	}

	void drawContextHasNoStatsByDefault()
	{
		const ccGLDrawContext context;
		QVERIFY(context.drawStats == nullptr);
	}

	void switchDefaultsOff()
	{
		QVERIFY(!ccGLDrawStats::IsEnabled());
		ccGLDrawStats::SetEnabled(true);
		QVERIFY(ccGLDrawStats::IsEnabled());
		ccGLDrawStats::SetEnabled(false);
		QVERIFY(!ccGLDrawStats::IsEnabled());
	}
};

QTEST_MAIN(TestCloudDrawStats)
#include "TestCloudDrawStats.moc"
