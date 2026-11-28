// qCC_db
#include <ccGLDrawContext.h>
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>

// Local
#include "GLTestHarness.h"
#include "ViewFitHelpers.h"

// Qt
#include <QObject>
#include <QTest>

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

	//! Draws the cloud with the view rule asserted. Returns a null image when the rule fails or GL fails.
	QImage RenderWithViewRule(GLTestHarness& h, ccPointCloud& cloud)
	{
		const QImage image = h.render(cloud);
		ccBBox       box   = cloud.getBB_recursive(false, true);
		const QString why  = CheckOrthoViewHoldsBox(h.lastView(), box);
		if (!why.isEmpty())
		{
			qWarning("view rule: %s", qPrintable(why));
			return {};
		}
		return image;
	}
} // namespace

class TestCloudDrawStats : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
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
		QCOMPARE(s.cloudDrawCalls, std::uint64_t(0));
		QCOMPARE(s.pointsSent, std::uint64_t(0));
		QCOMPARE(s.blocksDrawn, std::uint64_t(0));
		QCOMPARE(s.blocksTotal, std::uint64_t(0));
		QCOMPARE(s.bytesBufferBuilds, std::uint64_t(0));
		QCOMPARE(s.bytesStreamUploads, std::uint64_t(0));
		QCOMPARE(s.bytesIndexLists, std::uint64_t(0));
		QCOMPARE(s.buildsPosition, std::uint32_t(0));
		QCOMPARE(s.buildsColor, std::uint32_t(0));
		QCOMPARE(s.buildsSF, std::uint32_t(0));
		QCOMPARE(s.buildsNormal, std::uint32_t(0));
		QCOMPARE(s.pickRequestsStarted, std::uint32_t(0));
		QCOMPARE(s.pickReadsNotReady, std::uint32_t(0));
		QCOMPARE(s.pickReadsSynchronous, std::uint32_t(0));
		QCOMPARE(s.pickPollNs, std::int64_t(0));
		QCOMPARE(s.lodResetNs, std::int64_t(0));
		QCOMPARE(s.lodVisibilityNs, std::int64_t(0));
		QCOMPARE(s.lodIndexMapNs, std::int64_t(0));
		QCOMPARE(s.lodCopyNs, std::int64_t(0));
		QCOMPARE(s.lodUploadNs, std::int64_t(0));
		QCOMPARE(s.lodDrawNs, std::int64_t(0));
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
