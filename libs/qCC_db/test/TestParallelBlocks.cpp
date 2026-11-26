// qCC_db
#include <ccParallelBlocks.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

class TestParallelBlocks : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void everyIndexIsVisitedOnce_data()
	{
		QTest::addColumn<quint64>("count");
		QTest::newRow("zero") << quint64(0);
		QTest::newRow("one") << quint64(1);
		QTest::newRow("one block") << quint64(65536);
		QTest::newRow("ragged") << quint64(65536 * 3 + 17);
	}

	void everyIndexIsVisitedOnce()
	{
		QFETCH(quint64, count);
		for (auto mode : {ccParallel::Mode::Parallel, ccParallel::Mode::Serial})
		{
			std::vector<unsigned char> hits(count, 0);
			// workers run on OpenMP threads: they record a bad block, the test thread asserts
			std::atomic<bool> emptyBlock{false};
			ccParallel::ForBlocks(
			    count,
			    ccParallel::DefaultBlockSize,
			    [&](std::size_t b, std::size_t e)
			    {
				    if (!(b < e))
				    {
					    emptyBlock = true;
				    }
				    for (auto i = b; i < e; ++i)
				    {
					    ++hits[i];
				    }
			    },
			    mode);
			QVERIFY(!emptyBlock);
			QVERIFY(std::all_of(hits.begin(), hits.end(), [](unsigned char h)
			                    { return h == 1; }));
		}
	}
};

QTEST_MAIN(TestParallelBlocks)
#include "TestParallelBlocks.moc"
