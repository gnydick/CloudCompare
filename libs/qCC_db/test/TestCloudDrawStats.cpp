// qCC_db
#include <ccGLDrawContext.h>
#include <ccGLDrawStats.h>

// Qt
#include <QObject>
#include <QTest>

class TestCloudDrawStats : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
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

QTEST_GUILESS_MAIN(TestCloudDrawStats)
#include "TestCloudDrawStats.moc"
