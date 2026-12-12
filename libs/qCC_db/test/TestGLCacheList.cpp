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

// The list of the GPU caches of the process (ccGLCacheList, #33): an entry is in the list from its construction to its
// destruction, on any thread and in any order; ReleaseAll runs the release of each entry of the list once. No GL.

// qCC_db
#include <ccGLCacheList.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <atomic>
#include <cstddef>
#include <memory>
#include <thread>
#include <vector>

namespace
{
	using Entry = ccGLCacheList::Entry;

	//! An entry that counts its releases
	struct Counted
	{
		int   releases = 0;
		Entry entry{[this]()
		            { ++releases; }};
	};

	//! An entry of a file-scope static object: it leaves the list after 'main' returns (as the helper meshes of qCC_db)
	/** The program must end with no fault. The list is never destroyed: this object leaves a whole list. **/
	Counted s_processStatic;
} // namespace

class TestGLCacheList : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! An entry is in the list from its construction to its destruction
	void entryJoinsAtConstructionAndLeavesAtDestruction()
	{
		const std::size_t before = ccGLCacheList::Count();
		QVERIFY(before >= 1); // the file-scope static entry of this program
		{
			Counted a;
			QCOMPARE(ccGLCacheList::Count(), before + 1);
			{
				Counted b;
				QCOMPARE(ccGLCacheList::Count(), before + 2);
			}
			QCOMPARE(ccGLCacheList::Count(), before + 1);
		}
		QCOMPARE(ccGLCacheList::Count(), before);
	}

	//! ReleaseAll runs the release of each entry once, the file-scope static one too, and gives the count of the list
	void releaseAllRunsEachEntryOnce()
	{
		const std::size_t before        = ccGLCacheList::Count();
		const int         staticBefore  = s_processStatic.releases;
		Counted           a;
		Counted           b;
		QCOMPARE(ccGLCacheList::ReleaseAll(), before + 2);
		QCOMPARE(a.releases, 1);
		QCOMPARE(b.releases, 1);
		QCOMPARE(s_processStatic.releases, staticBefore + 1);
		QCOMPARE(ccGLCacheList::ReleaseAll(), before + 2);
		QCOMPARE(a.releases, 2);
		QCOMPARE(b.releases, 2);
	}

	//! The entries leave in any order: an entry that left is not released, the others are
	void entriesLeaveInAnyOrder()
	{
		const std::size_t        before = ccGLCacheList::Count();
		std::unique_ptr<Counted> a(new Counted);
		std::unique_ptr<Counted> b(new Counted);
		std::unique_ptr<Counted> c(new Counted);

		// the middle one first
		b.reset();
		QCOMPARE(ccGLCacheList::ReleaseAll(), before + 2);
		QCOMPARE(a->releases, 1);
		QCOMPARE(c->releases, 1);

		// then the oldest one
		a.reset();
		QCOMPARE(ccGLCacheList::ReleaseAll(), before + 1);
		QCOMPARE(c->releases, 2);

		c.reset();
		QCOMPARE(ccGLCacheList::ReleaseAll(), before);
	}

	//! Entries join and leave on other threads while this thread releases the list: the list stays whole,
	//! and no release runs for an entry that left
	void entriesJoinAndLeaveOnOtherThreads()
	{
		constexpr int ThreadCount = 4;
		//! The releases of entries of the other threads that the test waits for (work done, not a time)
		constexpr int WantedReleases = 1000;
		//! The most calls of ReleaseAll (a list that releases nothing ends the test here)
		constexpr int MaxCalls = 1000000;

		const std::size_t before = ccGLCacheList::Count();
		std::atomic<int>  releasesOfDeadEntries{0};
		std::atomic<int>  releases{0};
		std::atomic<bool> stop{false};

		//! An entry with a mark of its life: the mark falls only after the entry left the list
		struct Marked
		{
			std::atomic<bool>  alive{true};
			std::atomic<int>&  dead;
			std::atomic<int>&  all;
			std::unique_ptr<Entry> entry;

			Marked(std::atomic<int>& deadCount, std::atomic<int>& allCount)
			    : dead(deadCount)
			    , all(allCount)
			{
				entry.reset(new Entry([this]()
				                      {
					                      ++all;
					                      if (!alive)
					                      {
						                      ++dead;
					                      } }));
			}

			~Marked()
			{
				entry.reset(); // leaves the list; a release in progress on the other thread ends first
				alive = false;
			}
		};

		std::vector<std::thread> threads;
		for (int t = 0; t < ThreadCount; ++t)
		{
			threads.emplace_back([&]()
			                     {
				                     while (!stop)
				                     {
					                     Marked first(releasesOfDeadEntries, releases);
					                     Marked second(releasesOfDeadEntries, releases);
				                     } });
		}
		for (int call = 0; call < MaxCalls && releases < WantedReleases; ++call)
		{
			ccGLCacheList::ReleaseAll();
		}
		stop = true;
		for (std::thread& thread : threads)
		{
			thread.join();
		}

		// the work was done: the releases met entries of the other threads
		QVERIFY2(releases >= WantedReleases, qPrintable(QString("only %1 releases of entries of the other threads").arg(releases.load())));
		QCOMPARE(releasesOfDeadEntries.load(), 0);
		QCOMPARE(ccGLCacheList::Count(), before);
	}
};

QTEST_APPLESS_MAIN(TestGLCacheList)
#include "TestGLCacheList.moc"
