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

// A store of the list (ccGLCacheList::Listed, #273): it is in the list from the end of its construction to the start of
// its end; the list releases it, sums its bytes, and releases the stores of given owners only.

// qCC_db
#include <ccGLCacheList.h>
#include <ccGenericPointCloud.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// Local
#include "ChildProbe.h"
#include "StoresOfTests.h"
#include "TestControl.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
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

	using StoresOfTests::ListSeenByStore;
	using StoresOfTests::StoreOfTests;

	using Store = ccGLCacheList::Listed<StoreOfTests<ccGLCacheList::Seat>>;

	//! Look-alike of ccGLCacheList::Listed with a fault: the entry is built before the store, and ends after it
	//! (TestGLCacheListStoreJoinsFirstControl). The list can then run the release of a store that is not whole
	struct SeatOfLookAlike
	{
	};
	class ListedThatJoinsFirst
	{
	  public:
		ListedThatJoinsFirst(ccGLCacheList::Owner owner, std::size_t heldBytes, std::size_t keptBytes, ListSeenByStore* seen)
		    : m_entry(
		          owner,
		          [this]()
		          { m_store.releaseListed(); },
		          [this]()
		          { return m_store.listedBytes(); })
		    , m_store(SeatOfLookAlike(), owner, heldBytes, keptBytes, seen)
		{
		}

	  private:
		// the fault: the entry is the first member
		ccGLCacheList::Entry          m_entry;
		StoreOfTests<SeatOfLookAlike> m_store;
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

	//! A store is in the list from the end of its construction to the start of its end: the list never sees a store
	//! with a member that is not built, or that is gone
	/** Control (TestGLCacheListStoreJoinsFirstControl): the same check on a look-alike whose entry is its first member. **/
	void storeIsInTheListOnlyWhileItIsWhole()
	{
		const std::size_t before = ccGLCacheList::Count();
		ListSeenByStore   seen;
		seen.countInConstructor = seen.countInDestructor = before + 100; // not the expected value: the store writes both
		if (TestControl::Is("store-joins-first"))
		{
			ListedThatJoinsFirst store(ccGLCacheList::Owner(), 10, 0, &seen);
			QCOMPARE(ccGLCacheList::Count(), before + 1);
		}
		else
		{
			Store store(ccGLCacheList::Owner(), 10, 0, &seen);
			QCOMPARE(ccGLCacheList::Count(), before + 1);
		}
		QCOMPARE(ccGLCacheList::Count(), before);
		QVERIFY2(seen.countInConstructor == before, "the store was in the list before the end of its construction");
		QVERIFY2(seen.countInDestructor == before, "the store was in the list after the start of its end");
	}

	//! ReleaseAll releases a store, and BytesHeld is the sum of the bytes of the stores
	void listReleasesAndMeasuresItsStores()
	{
		QCOMPARE(ccGLCacheList::ReleaseAll(), ccGLCacheList::Count()); // every older store of this program is empty now
		const std::size_t before = ccGLCacheList::BytesHeld();
		QCOMPARE(before, std::size_t(0));
		Store a(ccGLCacheList::Owner(), 100);
		Store b(ccGLCacheList::Owner(), 28, 3); // a release leaves 3 bytes
		QCOMPARE(ccGLCacheList::BytesHeld(), std::size_t(128));

		ccGLCacheList::ReleaseAll();
		QCOMPARE(a.releases, 1);
		QCOMPARE(b.releases, 1);
		QCOMPARE(a.bytes, std::size_t(0));
		QCOMPARE(ccGLCacheList::BytesHeld(), std::size_t(3));
	}

	//! ReleaseOwnedBy releases the stores of the given owners and no other, and gives the bytes that the releases freed
	void releaseOwnedByReachesTheStoresOfTheOwnersOnly()
	{
		const int                  objects[3] = {0, 0, 0};
		const ccHObject            shows("shows the objects");
		const ccGLCacheList::Owner ownerA = ccGLCacheList::Owner::OfObject(&objects[0], shows);
		const ccGLCacheList::Owner ownerB = ccGLCacheList::Owner::OfObject(&objects[1], shows);
		const ccGLCacheList::Owner ownerC = ccGLCacheList::Owner::OfObject(&objects[2], shows);

		Store   a1(ownerA, 100);
		Store   a2(ownerA, 20, 5); // a release leaves 5 bytes: it frees 15
		Store   b(ownerB, 40);
		Store   c(ownerC, 7);
		Store   noOwner(ccGLCacheList::Owner(), 9);
		Counted plainEntry;

		// no owner asked: nothing; "no object" is no owner: a store with no owner is not reached
		QCOMPARE(ccGLCacheList::ReleaseOwnedBy({}), std::size_t(0));
		QCOMPARE(ccGLCacheList::ReleaseOwnedBy({ccGLCacheList::Owner()}), std::size_t(0));
		QCOMPARE(a1.releases + a2.releases + b.releases + c.releases + noOwner.releases + plainEntry.releases, 0);

		QCOMPARE(ccGLCacheList::ReleaseOwnedBy({ownerA, ownerC}), std::size_t(100 + 15 + 7));
		QCOMPARE(a1.releases, 1);
		QCOMPARE(a2.releases, 1);
		QCOMPARE(c.releases, 1);
		QCOMPARE(a2.bytes, std::size_t(5));
		// the others keep their bytes
		QCOMPARE(b.releases, 0);
		QCOMPARE(b.bytes, std::size_t(40));
		QCOMPARE(noOwner.releases, 0);
		QCOMPARE(plainEntry.releases, 0);

		// nothing is left to free for A but the 5 bytes that stay
		QCOMPARE(ccGLCacheList::ReleaseOwnedBy({ownerA}), std::size_t(0));
		QCOMPARE(a1.releases, 2);
	}

	//! The release of what an entity shows (the close of its view, #284) reaches the stores that the entity owns and
	//! the stores of the objects that it shows, and no other
	/** Control (TestGLCacheListShownByIsOwnedByControl): the release of the owners with the entity alone. **/
	void releaseShownByReachesTheStoresThatTheEntityShows()
	{
		const ccHObject            shows("shows");
		const ccHObject            other("other");
		const int                  object      = 0;
		const int                  otherObject = 0;
		const ccGLCacheList::Owner ofOther(&other);

		Store   ofEntity(ccGLCacheList::Owner(&shows), 100);
		Store   ofEntityKeeps(ccGLCacheList::Owner(&shows), 20, 5); // a release leaves 5 bytes: it frees 15
		Store   ofObject(ccGLCacheList::Owner::OfObject(&object, shows), 30);
		Store   ofOtherEntity(ofOther, 40);
		Store   ofOtherObject(ccGLCacheList::Owner::OfObject(&otherObject, other), 7);
		Store   noOwner(ccGLCacheList::Owner(), 9);
		Counted plainEntry;

		// control (TestGLCacheListShownByIsOwnedByControl): the release of the owner alone, which misses the object
		const std::size_t freed = TestControl::Is("shown-by-is-owned-by") ? ccGLCacheList::ReleaseOwnedBy({ccGLCacheList::Owner(&shows)})
		                                                                  : ccGLCacheList::ReleaseShownBy(shows);
		QVERIFY2(freed == 100 + 15 + 30, qPrintable(QString("the release of what an entity shows freed %1 bytes of 145").arg(freed)));
		QCOMPARE(ofEntity.releases, 1);
		QCOMPARE(ofEntityKeeps.releases, 1);
		QCOMPARE(ofObject.releases, 1);
		QCOMPARE(ofObject.bytes, std::size_t(0));
		// the others keep their bytes
		QCOMPARE(ofOtherEntity.releases, 0);
		QCOMPARE(ofOtherObject.releases, 0);
		QCOMPARE(ofOtherObject.bytes, std::size_t(7));
		QCOMPARE(noOwner.releases, 0);
		QCOMPARE(plainEntry.releases, 0);

		// the release of the owners keeps its scope ("Reset all VBOs"): an entity does not own the objects that it shows
		QCOMPARE(ccGLCacheList::ReleaseOwnedBy({ofOther}), std::size_t(40));
		QCOMPARE(ofOtherObject.releases, 0);
		QCOMPARE(ofOtherObject.bytes, std::size_t(7));
	}

	//! The owner of an entity is the same value from each of its classes (its ccHObject part)
	void ownerOfAnEntityIsTheSameFromEachOfItsClasses()
	{
		ccPointCloud               cloud{QString()};
		ccPointCloud               other{QString()};
		const ccGenericPointCloud* asGeneric = &cloud;
		const ccHObject*           asObject  = &cloud;
		QVERIFY(ccGLCacheList::Owner(&cloud) == ccGLCacheList::Owner(asGeneric));
		QVERIFY(ccGLCacheList::Owner(&cloud) == ccGLCacheList::Owner(asObject));
		QVERIFY(ccGLCacheList::Owner(&cloud) != ccGLCacheList::Owner(&other));
		QVERIFY(ccGLCacheList::Owner(&cloud) != ccGLCacheList::Owner());

		// a mesh: the address of the entity as a mesh is not the address of its ccHObject part (positive control: an
		// owner made of the plain address, as for an object that is no ccHObject, differs from class to class)
		ccMesh                mesh(nullptr);
		const ccGenericMesh*  meshAsGeneric = &mesh;
		const ccHObject*      meshAsObject  = &mesh;
		QVERIFY(ccGLCacheList::Owner::OfObject(&mesh, mesh) != ccGLCacheList::Owner::OfObject(meshAsObject, mesh));
		QVERIFY(ccGLCacheList::Owner(&mesh) == ccGLCacheList::Owner(meshAsGeneric));
		QVERIFY(ccGLCacheList::Owner(&mesh) == ccGLCacheList::Owner(meshAsObject));
	}

	//! An entity made at the address of one that is gone is another owner (#262: the residency key, not the address)
	/** The two entities are built in the same storage, so the address is the same by construction.
	    Control (TestGLCacheListOwnerOfSameObjectControl): the second owner is taken of the first entity again. **/
	void ownerOfAnEntityAtTheAddressOfAGoneOneIsNew()
	{
		alignas(ccHObject) static unsigned char storage[sizeof(ccHObject)];

		ccHObject*                 first = new (storage) ccHObject(QStringLiteral("first"));
		const ccGLCacheList::Owner ofFirst(first);
		// positive control: the owner of one entity is one value
		QVERIFY(ofFirst == ccGLCacheList::Owner(first));

		const bool sameObject = TestControl::Is("owner-of-the-same-object");
		if (!sameObject)
		{
			first->~ccHObject();
		}
		ccHObject* second = sameObject ? first : new (storage) ccHObject(QStringLiteral("second"));
		QCOMPARE(static_cast<void*>(second), static_cast<void*>(first));
		const bool isNew = (ccGLCacheList::Owner(second) != ofFirst);
		second->~ccHObject();
		QVERIFY2(isNew, "an entity made at the address of a gone one has the owner of the gone one");
	}

	void callbackThatTouchesTheListStopsTheProgram_data()
	{
		QTest::addColumn<QByteArray>("mode");
		QTest::addColumn<QByteArray>("what");
		QTest::newRow("builds an entry") << QByteArray("builds-an-entry") << QByteArray("an entry is built");
		QTest::newRow("ends an entry") << QByteArray("ends-an-entry") << QByteArray("an entry is ended");
		QTest::newRow("calls the list") << QByteArray("calls-the-list") << QByteArray("ReleaseAll is called");
		QTest::newRow("counts the list") << QByteArray("counts-the-list") << QByteArray("Count is called");
	}

	//! A callback of the list that touches the list stops the program, with a text that names the fault (#33, #273)
	/** The callbacks run with the mutex of the list held: a callback that builds or ends an entry, or calls a
	    function of the list, would wait for itself, and the GUI would hang. GLCacheListReentryProbe is a program with
	    such a callback (a child process: the stop is a qFatal). A child that hangs is killed at the time limit: the
	    test then fails on "did not end".
	    Control (TestGLCacheListReentryControl): the checks of the stop on the run whose callbacks leave the list alone.
	**/
	void callbackThatTouchesTheListStopsTheProgram()
	{
		QFETCH(QByteArray, mode);
		QFETCH(QByteArray, what);
		constexpr int LimitMs = 20000;

		const ChildProbe::Run clean = ChildProbe::RunProgram("GLCacheListReentryProbe", "leaves-the-list-alone", LimitMs);
		QVERIFY2(clean.ran && clean.endedWithZero && clean.out.contains("the list ended its calls (1 release, 0 bytes)"), qPrintable("positive control: " + clean.text()));

		const ChildProbe::Run faulty = ChildProbe::RunProgram("GLCacheListReentryProbe", TestControl::Is("probe-leaves-the-list-alone") ? "leaves-the-list-alone" : mode.constData(), LimitMs);
		QVERIFY2(faulty.ran, "the program did not end: a callback that touches the list hangs");
		QVERIFY2(!faulty.endedWithZero && !faulty.out.contains("the list ended its calls"), qPrintable("the program did not stop at the callback that touches the list: " + faulty.text()));
		QVERIFY2(faulty.exitCode != 0, qPrintable(faulty.text()));
		QVERIFY2(faulty.err.contains(QByteArray("ccGLCacheList: ").append(what).append(" inside a callback of ")), qPrintable(faulty.text()));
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

QTEST_GUILESS_MAIN(TestGLCacheList)
#include "TestGLCacheList.moc"
