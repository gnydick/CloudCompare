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

//! ccOrderedWorkers: tasks on worker threads, results in the order pushed (#188)

// qCC_db
#include <ccOrderedWorkers.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <atomic>
#include <chrono>
#include <memory>
#include <new>
#include <set>
#include <thread>
#include <vector>

namespace
{
	//! What a task tells: its number and the thread it ran on (move-only, as a parsed block is)
	struct Ran
	{
		int                  number = -1;
		std::thread::id      thread;
		std::unique_ptr<int> payload;
	};
} // namespace

class TestOrderedWorkers : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void resultsComeInPushOrder_data()
	{
		QTest::addColumn<unsigned>("threads");
		QTest::newRow("no thread") << 0u;
		QTest::newRow("1 thread") << 1u;
		QTest::newRow("8 threads") << 8u;
	}

	// the oldest tasks take the longest: a queue that gave the results as they finish would give another order
	void resultsComeInPushOrder()
	{
		QFETCH(unsigned, threads);
		const int taskCount = 64;
		const int window    = 12; // tasks pending at most, as a caller bounds its memory

		ccOrderedWorkers<Ran> workers(threads);
		QCOMPARE(workers.threadCount(), threads);

		std::vector<Ran> results;
		int              pushed = 0;
		while (true)
		{
			while (pushed < taskCount && workers.pending() < static_cast<std::size_t>(window))
			{
				const int number = pushed++;
				workers.push([number, payload = std::make_unique<int>(number * 3)]() mutable
				             {
					             // a task of the first half of a window is slower than one of the second half
					             std::this_thread::sleep_for(std::chrono::milliseconds((number % 12) < 6 ? 4 : 0));
					             Ran ran;
					             ran.number  = number;
					             ran.thread  = std::this_thread::get_id();
					             ran.payload = std::move(payload);
					             return ran;
				             });
			}
			std::optional<Ran> ran = workers.take();
			if (!ran)
			{
				break;
			}
			results.push_back(std::move(*ran));
		}

		QCOMPARE(static_cast<int>(results.size()), taskCount);
		std::set<std::thread::id> threadsSeen;
		for (int i = 0; i < taskCount; ++i)
		{
			QCOMPARE(results[i].number, i);
			QVERIFY(results[i].payload);
			QCOMPARE(*results[i].payload, i * 3);
			threadsSeen.insert(results[i].thread);
		}
		if (threads == 0)
		{
			// no worker: every task ran here
			QCOMPARE(threadsSeen.size(), std::size_t(1));
			QVERIFY(*threadsSeen.begin() == std::this_thread::get_id());
		}
		else
		{
			// with workers, no task runs here (positive control of the branch above: the thread of a task is seen)
			QVERIFY(threadsSeen.count(std::this_thread::get_id()) == 0);
			QVERIFY(!threadsSeen.empty());
			QVERIFY(threadsSeen.size() <= threads);
		}
	}

	void takeGivesNothingWhenNothingIsPending()
	{
		ccOrderedWorkers<int> workers(2);
		QVERIFY(!workers.take());
		workers.push([]()
		             { return 7; });
		QCOMPARE(workers.pending(), std::size_t(1));
		const std::optional<int> seven = workers.take();
		QVERIFY(seven);
		QCOMPARE(*seven, 7);
		QCOMPARE(workers.pending(), std::size_t(0));
		QVERIFY(!workers.take());
	}

	void exceptionOfATaskIsThrownByTake_data()
	{
		QTest::addColumn<unsigned>("threads");
		QTest::newRow("no thread") << 0u;
		QTest::newRow("3 threads") << 3u;
	}

	// the exception comes out at the place of its task in the order, with its type (a loader catches std::bad_alloc)
	void exceptionOfATaskIsThrownByTake()
	{
		QFETCH(unsigned, threads);
		ccOrderedWorkers<int> workers(threads);
		workers.push([]()
		             { return 1; });
		workers.push([]() -> int
		             { throw std::bad_alloc(); });
		workers.push([]()
		             { return 3; });

		QCOMPARE(workers.take().value_or(-1), 1);
		bool caught = false;
		try
		{
			workers.take();
		}
		catch (const std::bad_alloc&)
		{
			caught = true;
		}
		QVERIFY(caught);
		// the task is taken with its exception: the next one follows
		QCOMPARE(workers.take().value_or(-1), 3);
	}

	// the destructor does not wait for the tasks not started, and no task runs after it
	void destructorDropsTheTasksNotStarted()
	{
		std::atomic<int> started{0};
		std::atomic<int> finished{0};
		const int        taskCount = 200;
		{
			ccOrderedWorkers<int> workers(2);
			for (int i = 0; i < taskCount; ++i)
			{
				workers.push([&started, &finished]()
				             {
					             ++started;
					             std::this_thread::sleep_for(std::chrono::milliseconds(20));
					             ++finished;
					             return 0;
				             });
			}
			// one result is used, then the caller stops (as a load that is cancelled)
			QVERIFY(workers.take());
		}
		// a task that started has finished (the threads are joined); most tasks never ran (200 x 20 ms on 2 threads)
		QCOMPARE(finished.load(), started.load());
		QVERIFY(started.load() >= 1);
		QVERIFY2(started.load() < taskCount / 2, qPrintable(QString("%1 tasks ran").arg(started.load())));
		const int after = started.load();
		std::this_thread::sleep_for(std::chrono::milliseconds(60));
		QCOMPARE(started.load(), after);
	}
};

QTEST_MAIN(TestOrderedWorkers)
#include "TestOrderedWorkers.moc"
