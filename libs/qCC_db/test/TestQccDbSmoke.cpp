// qCC_db
#include <ccPointCloud.h>

// Qt
#include <QObject>
#include <QTest>

class TestQccDbSmoke : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void newCloudIsEmpty()
	{
		ccPointCloud cloud("smoke");
		QCOMPARE(cloud.size(), 0u);
	}
};

QTEST_MAIN(TestQccDbSmoke)
#include "TestQccDbSmoke.moc"
