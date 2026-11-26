// qCC_db
#include <ccChangeStamp.h>

// Local
#include "StampSequenceProbe.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <atomic>
#include <cstdint>
#include <thread>
#include <utility>
#include <vector>

class TestChangeStamp : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void twoNewStampsDiffer()
	{
		ccChangeStamp a, b;
		QVERIFY(a.current() != b.current());
	}

	void currentIsStableWithoutTouch()
	{
		ccChangeStamp a;
		QCOMPARE(a.current(), a.current());
	}

	void touchGivesANewLargerValue()
	{
		ccChangeStamp a;
		const auto v0 = a.current();
		a.touch();
		a.touch();
		const auto v1 = a.current();
		QVERIFY(v1 > v0);
		QCOMPARE(a.current(), v1);
	}

	void copyAndMoveGiveTheTargetANewValue()
	{
		ccChangeStamp a;
		const auto    va = a.current();
		ccChangeStamp b(a);
		QVERIFY(b.current() != va);
		ccChangeStamp c(std::move(a));
		QVERIFY(c.current() != va);
		ccChangeStamp d;
		const auto    vd = d.current();
		d                = b;
		const auto vd1   = d.current();
		QVERIFY(vd1 != vd && vd1 != b.current());
		d = std::move(c);
		QVERIFY(d.current() != vd1);
	}

	void sequenceNeverGivesZero()
	{
		QVERIFY(ccNextChangeStampValue() != 0);
		ccChangeStamp a;
		QVERIFY(a.current() != 0);
	}

	void sequenceIsSharedAcrossLibraries()
	{
		const auto a = ccNextChangeStampValue();
		const auto b = probeNextChangeStampValue(); // from the second library
		const auto c = ccNextChangeStampValue();
		QVERIFY(a < b && b < c);
	}

	void noTouchIsLostUnderContention()
	{
		static const int WriterCount     = 8;
		static const int TouchesByWriter = 100000;

		ccChangeStamp    stamp;
		std::atomic<int> writersLeft(WriterCount);

		// read before any writer starts: every touch of the run comes after this value
		const std::uint64_t first = stamp.current();

		std::vector<std::thread> writers;
		writers.reserve(WriterCount);
		for (int w = 0; w < WriterCount; ++w)
		{
			writers.emplace_back([&stamp, &writersLeft]()
			                     {
				                     for (int i = 0; i < TouchesByWriter; ++i)
				                     {
					                     stamp.touch();
				                     }
				                     writersLeft.fetch_sub(1); });
		}

		// the main thread is the single reader while the writers run
		bool          neverWentBack = true;
		std::uint64_t readCount     = 0;
		std::uint64_t previous      = first;
		while (writersLeft.load() > 0)
		{
			const std::uint64_t value = stamp.current();
			if (value < previous)
			{
				neverWentBack = false;
			}
			previous = value;
			++readCount;
		}

		for (std::thread& writer : writers)
		{
			writer.join();
		}

		const std::uint64_t v = stamp.current();

		// the touches of the run reached the reader
		QVERIFY(v > first);
		QVERIFY(v >= previous);
		QVERIFY(neverWentBack);
		// no touch is pending: the value is stable again
		QCOMPARE(stamp.current(), v);

		// one more touch, from a worker thread, is seen
		std::thread lastWriter([&stamp]()
		                       { stamp.touch(); });
		lastWriter.join();
		QVERIFY(stamp.current() > v);

		qInfo("reads during the run: %llu", static_cast<unsigned long long>(readCount));
	}
};

QTEST_MAIN(TestChangeStamp)
#include "TestChangeStamp.moc"
