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
#include <utility>

// The list of the GPU caches of the process (ccGLCacheList, #33): an entry is in the list from its construction to its
// destruction, on any thread and in any order; ReleaseAll runs the release of each entry of the list once. No GL.

// qCC_db
#include <ccGLCacheList.h>

// Local
#include "TestControl.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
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

	//! Look-alike of ccGLCacheList with a fault: an entry that ends stays in the list (TestGLCacheListDeadEntryControl)
	/** ReleaseAll then runs the release of an entry that left. The list holds copies of the releases: a late call
	    touches no freed entry. **/
	class ListThatKeepsDeadEntries
	{
	  public:
		class Entry
		{
		  public:
			explicit Entry(std::function<void()> release)
			{
				const std::lock_guard<std::mutex> lock(Mutex());
				Releases().push_back(std::move(release));
			}
			// the fault: no destructor takes the release out of the list
		};

		static std::size_t ReleaseAll()
		{
			const std::lock_guard<std::mutex> lock(Mutex());
			for (const std::function<void()>& release : Releases())
			{
				release();
			}
			return Releases().size();
		}

		static std::size_t Count()
		{
			const std::lock_guard<std::mutex> lock(Mutex());
			return Releases().size();
		}

	  private:
		static std::mutex& Mutex()
		{
			static std::mutex mutex;
			return mutex;
		}
		static std::vector<std::function<void()>>& Releases()
		{
			static std::vector<std::function<void()>> releases;
			return releases;
		}
	};

	//! The life of one entry of the thread test, and the counts of the releases. Shared with the release of the entry:
	//! a release that runs after the entry left reads a live object
	struct EntryLife
	{
		std::atomic<bool> alive{true};
		std::atomic<int>& dead;
		std::atomic<int>& all;

		EntryLife(std::atomic<int>& deadCount, std::atomic<int>& allCount)
		    : dead(deadCount)
		    , all(allCount)
		{
		}
	};

	//! An entry of 'List' with a mark of its life: the mark falls only after the entry left the list
	template <class List>
	struct Marked
	{
		std::shared_ptr<EntryLife>         life;
		std::unique_ptr<typename List::Entry> entry;

		Marked(std::atomic<int>& deadCount, std::atomic<int>& allCount)
		    : life(std::make_shared<EntryLife>(deadCount, allCount))
		{
			const std::shared_ptr<EntryLife> shared = life;
			entry.reset(new typename List::Entry([shared]()
			                                     {
				                                     ++shared->all;
				                                     if (!shared->alive)
				                                     {
					                                     ++shared->dead;
				                                     } }));
		}

		~Marked()
		{
			entry.reset(); // leaves the list; a release in progress on the other thread ends first
			life->alive = false;
		}
	};

	//! The thread test of a list: entries of 'List' join and leave on four threads while this thread releases the list
	/** 'List' is ccGLCacheList, or a look-alike with the same three names (Entry, ReleaseAll, Count).
	    The counts of the releases outlive the threads and the list: they are of the caller. **/
	template <class List>
	void JoinAndLeaveOnOtherThreads()
	{
		constexpr int ThreadCount = 4;
		//! The releases of entries of the other threads that the test waits for (work done, not a time)
		constexpr int WantedReleases = 1000;
		//! The most calls of ReleaseAll (a list that releases nothing ends the test here)
		constexpr int MaxCalls = 1000000;

		const std::size_t before = List::Count();
		// static: a look-alike list keeps releases that read the counts after this function ends
		static std::atomic<int> releasesOfDeadEntries{0};
		static std::atomic<int> releases{0};
		releasesOfDeadEntries = 0;
		releases              = 0;
		std::atomic<bool> stop{false};

		std::vector<std::thread> threads;
		for (int t = 0; t < ThreadCount; ++t)
		{
			threads.emplace_back([&]()
			                     {
				                     while (!stop)
				                     {
					                     Marked<List> first(releasesOfDeadEntries, releases);
					                     Marked<List> second(releasesOfDeadEntries, releases);
				                     } });
		}
		for (int call = 0; call < MaxCalls && releases < WantedReleases; ++call)
		{
			List::ReleaseAll();
		}
		stop = true;
		for (std::thread& thread : threads)
		{
			thread.join();
		}

		// the work was done: the releases met entries of the other threads
		QVERIFY2(releases >= WantedReleases, qPrintable(QString("only %1 releases of entries of the other threads").arg(releases.load())));
		QVERIFY2(releasesOfDeadEntries.load() == 0, qPrintable(QString("a release ran for an entry that left the list (%1 times)").arg(releasesOfDeadEntries.load())));
		QCOMPARE(List::Count(), before);
	}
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
	/** Control (TestGLCacheListDeadEntryControl): the same check on a list that keeps the entries that left. **/
	void entriesJoinAndLeaveOnOtherThreads()
	{
		if (TestControl::Is("list-keeps-dead-entries"))
		{
			JoinAndLeaveOnOtherThreads<ListThatKeepsDeadEntries>();
		}
		else
		{
			JoinAndLeaveOnOtherThreads<ccGLCacheList>();
		}
	}
};

QTEST_APPLESS_MAIN(TestGLCacheList)
#include "TestGLCacheList.moc"
