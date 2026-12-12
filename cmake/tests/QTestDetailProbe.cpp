// A QTest program that fails on demand (#27). No other test reads it: the tests of each folder of the fork run it
// through ctest, as a test of that folder, and ctest must show the QTest text of its failure (cmake/QTestDetail.cmake).
// With CC_QTEST_DETAIL_PROBE=fail in the environment, the function fails. With no such value, it passes: the run of
// all the tests stays green.

// Qt
#include <QObject>
#include <QTest>

class QTestDetailProbe : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void failsOnDemand()
	{
		QVERIFY2(qgetenv("CC_QTEST_DETAIL_PROBE") != "fail", "the probe fails on purpose"); // the-failure-line
	}
};

QTEST_APPLESS_MAIN(QTestDetailProbe)
#include "QTestDetailProbe.moc"
