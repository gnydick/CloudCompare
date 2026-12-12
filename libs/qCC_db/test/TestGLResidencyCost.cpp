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

// Per-frame cost of the residency (#112 final review I3, Ruling 17): the calls that a drawn cloud makes at each draw
// (its two holders follow its ID, ccGLRankOf, markDrawn on both, the eviction checks), for N objects, timed with
// QElapsedTimer (the clock of the draw statistics). The mesh variant adds the bytesOf of the family, as the cached
// mesh draw does once per draw (ccMeshVertexCache::reserveForDraw). It prints the median frame time; it asserts no time.
// No GL.
// The work of the calls for one object is counted, not timed (#116): the holders that a call goes through for one
// object are the holders of that object, whatever the number of other meshes. Each count is a value that the call
// returns: readBytesOf (the body of bytesOf), setRankOf, evictOwnerNow, trimToLimit, and targetsWorkFor (the targets
// of an ask). The expected counts are the shape of the fixture.
// The work of one ask for its room order is counted too (#29): askFor, askTogether and askOptional return the times
// the ask read the room order, and the holders that those reads sorted. An ask reads the order once, and it sorts only
// the holders that can give room to it: the ones with unused kinds, and the less important ones that hold bytes.

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccHObject.h>

// Local
#include "ResidencyTestKeys.h"
#include "TestControl.h"

// Qt
#include <QElapsedTimer>
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace
{
	using ResidencyTestKeys::Key;

	using ResidencyTestKeys::Key;

	//! Frames of one measure (the median is printed)
	constexpr int Frames = 101;

	//! One drawn object: a cloud with its cache holder and its old-VBO holder
	struct DrawnObject
	{
		std::unique_ptr<ccHObject>             object;
		std::unique_ptr<ccGLMemoryReservation> cache;
		std::unique_ptr<ccGLMemoryReservation> vbos;
	};

	//! Look-alike of ccGLMemoryResidency::searchOf with a fault: it scans a list of the holders from its start
	//! (TestGLResidencyCostScanSearchControl). The compared entries of a search grow with the place of the holder
	ccGLMemoryResidency::HolderSearch ScanSearch(const std::vector<const ccGLMemoryReservation*>& list, const ccGLMemoryReservation& holder)
	{
		ccGLMemoryResidency::HolderSearch search;
		for (const ccGLMemoryReservation* entry : list)
		{
			++search.entriesCompared;
			if (entry == &holder)
			{
				search.found = true;
				break;
			}
		}
		return search;
	}

	//! Bytes that each object asks in the cases with a budget (MedianFrameMs 'fitting' above 0)
	constexpr std::uint64_t AskBytes = 1000;

	//! Median frame time (ms) of the per-draw residency calls of 'count' objects (with the bytesOf of a mesh family: 'mesh')
	/** 'fitting' above 0: the cache holder of each object asks AskBytes at each draw, and the budget holds 'fitting'
	    of them; the others are refused at each frame (no holder is a target: the residents rank above them).
	**/
	double MedianFrameMs(int count, bool mesh, int fitting = 0, int frames = Frames)
	{
		ccGLMemoryResidency      residency;
		if (fitting > 0)
		{
			residency.budget().setLimit(AskBytes * static_cast<std::uint64_t>(fitting));
		}
		std::vector<DrawnObject> objects;
		objects.reserve(count);
		for (int i = 0; i < count; ++i)
		{
			DrawnObject o;
			o.object.reset(new ccHObject("object"));
			o.cache.reset(new ccGLMemoryReservation(residency, o.object->glResidencyKey()));
			o.vbos.reset(new ccGLMemoryReservation(residency, o.object->glResidencyKey()));
			objects.push_back(std::move(o));
		}

		std::vector<double> frameMs;
		frameMs.reserve(frames);
		bool evicted = false;
		for (int f = 0; f < frames; ++f)
		{
			QElapsedTimer timer;
			timer.start();
			residency.beginFrame();
			for (DrawnObject& o : objects)
			{
				const ccGLResidencyKey::Id id = o.object->glResidencyKey(); // the holders have this key from their construction (#267)
				const std::int64_t rank = ccGLRankOf(*o.object, residency);
				o.cache->markDrawn(rank, false);
				evicted = evicted || o.cache->evictRequested();
				if (fitting > 0)
				{
					// Taken for the residents, Refused for the others: no target, so no eviction
					evicted = evicted || o.cache->reserveFor(AskBytes) == ccGLReserveResult::Evicting;
				}
				o.vbos->markDrawn(rank, false);
				evicted = evicted || o.vbos->evictRequested();
				if (mesh)
				{
					// no budget: no holder holds bytes. With a budget: a resident holds AskBytes, a refused one 0
					const std::uint64_t held = residency.bytesOf(id);
					evicted                  = evicted || (fitting > 0 ? (held != 0 && held != AskBytes) : held != 0);
				}
			}
			// the end of the paint, as ccGLWindowInterface::endResidencyFrame ends it
			residency.endFrame();
			residency.releaseRequested();
			frameMs.push_back(timer.nsecsElapsed() / 1.0e6);
		}
		if (evicted)
		{
			return -1.0;
		}
		std::sort(frameMs.begin(), frameMs.end());
		return frameMs[frameMs.size() / 2];
	}

	//! Holders of one mesh of MeshScene: its cache holder and its old-VBO holder (as DrawnObject)
	constexpr std::size_t HoldersPerMesh = 2;

	//! Bytes that the cache holder of each mesh of MeshScene holds
	constexpr std::uint64_t HeldBytes = 1000;

	//! 'count' meshes drawn once (#116): every holder is registered and ranked; each cache holder holds HeldBytes
	/** The per-draw calls are those of MedianFrameMs (mesh). The first mesh is the most important, the last one the least. **/
	struct MeshScene
	{
		ccGLMemoryResidency      residency; // first: every reservation is destroyed before it
		std::vector<DrawnObject> objects;
		bool                     ok = true; //!< every holder took its bytes, and none became an eviction target in a draw

		explicit MeshScene(int count)
		{
			objects.reserve(count);
			for (int i = 0; i < count; ++i)
			{
				DrawnObject o;
				o.object.reset(new ccHObject("object"));
				o.cache.reset(new ccGLMemoryReservation(residency, o.object->glResidencyKey()));
				o.vbos.reset(new ccGLMemoryReservation(residency, o.object->glResidencyKey()));
				objects.push_back(std::move(o));
			}
			residency.beginFrame();
			for (DrawnObject& o : objects)
			{
				draw(o);
				// the default limit holds them all (4000 * HeldBytes is far below ccGLMemoryBudget::FallbackLimit)
				ok = ok && o.cache->resize(HeldBytes);
			}
			residency.releaseRequested();
		}

		//! The per-draw residency calls of one mesh, without the read of its bytes. \return the name of its key
		ccGLResidencyKey::Id draw(DrawnObject& o)
		{
			const ccGLResidencyKey::Id id = o.object->glResidencyKey(); // the holders have this key from their construction (#267)
			const std::int64_t rank = ccGLRankOf(*o.object, residency);
			o.cache->markDrawn(rank, false);
			ok = ok && !o.cache->evictRequested();
			o.vbos->markDrawn(rank, false);
			ok = ok && !o.vbos->evictRequested();
			return id;
		}

		//! The mesh in the middle
		DrawnObject& middle()
		{
			return objects[objects.size() / 2];
		}

		//! The holders with an open eviction request
		int requested() const
		{
			int n = 0;
			for (const DrawnObject& o : objects)
			{
				n += (o.cache->evictRequested() ? 1 : 0) + (o.vbos->evictRequested() ? 1 : 0);
			}
			return n;
		}

		//! The bytes that all the holders hold
		std::uint64_t held() const
		{
			return HeldBytes * objects.size();
		}
	};

	//! The scene of the timed row "N meshes, F fit" after its first paint (#29): the budget holds the cache bytes of the
	//! first 'fitting' meshes (the most important ones); the ask of each other mesh was refused
	struct FitScene
	{
		ccGLMemoryResidency      residency; // first: every reservation is destroyed before it
		std::vector<DrawnObject> objects;
		int                      taken   = 0;    //!< the asks of the first paint that were taken
		int                      refused = 0;    //!< the asks of the first paint that were refused
		bool                     ok      = true; //!< the first 'fitting' asks were the ones taken; no holder became a target

		FitScene(int count, int fitting)
		{
			residency.budget().setLimit(AskBytes * static_cast<std::uint64_t>(fitting));
			objects.reserve(count);
			for (int i = 0; i < count; ++i)
			{
				DrawnObject o;
				o.object.reset(new ccHObject("object"));
				o.cache.reset(new ccGLMemoryReservation(residency, o.object->glResidencyKey()));
				o.vbos.reset(new ccGLMemoryReservation(residency, o.object->glResidencyKey()));
				objects.push_back(std::move(o));
			}
			residency.beginFrame();
			for (int i = 0; i < count; ++i)
			{
				draw(objects[i]);
				const ccGLReserveResult result = objects[i].cache->reserveFor(AskBytes);
				taken += (result == ccGLReserveResult::Taken) ? 1 : 0;
				refused += (result == ccGLReserveResult::Refused) ? 1 : 0;
				ok = ok && (result == (i < fitting ? ccGLReserveResult::Taken : ccGLReserveResult::Refused));
			}
			residency.endFrame();
			residency.releaseRequested();
			residency.beginFrame();
		}

		//! The per-draw residency calls of one mesh before its ask (as MedianFrameMs)
		void draw(DrawnObject& o)
		{
			const std::int64_t rank = ccGLRankOf(*o.object, residency);
			o.cache->markDrawn(rank, false);
			ok = ok && !o.cache->evictRequested();
			o.vbos->markDrawn(rank, false);
			ok = ok && !o.vbos->evictRequested();
		}

		//! The holders with an open eviction request
		int requested() const
		{
			int n = 0;
			for (const DrawnObject& o : objects)
			{
				n += (o.cache->evictRequested() ? 1 : 0) + (o.vbos->evictRequested() ? 1 : 0);
			}
			return n;
		}
	};

	//! The rows of the counting tests: the number of meshes
	void AddCountRows()
	{
		QTest::addColumn<int>("count");
		QTest::newRow("2 meshes") << 2;
		QTest::newRow("1000 meshes") << 1000;
		QTest::newRow("4000 meshes") << 4000;
	}
} // namespace

class TestGLResidencyCost : public QObject
{
	Q_OBJECT

  private slots:
	void perFrameCost_data()
	{
		QTest::addColumn<int>("count");
		QTest::addColumn<bool>("mesh");
		QTest::addColumn<int>("fitting");
		QTest::newRow("1000 clouds") << 1000 << false << 0;
		QTest::newRow("4000 clouds") << 4000 << false << 0;
		QTest::newRow("1000 meshes") << 1000 << true << 0;
		QTest::newRow("4000 meshes") << 4000 << true << 0;
		QTest::newRow("4000 meshes, 1000 fit") << 4000 << true << 1000;
	}

	void perFrameCost()
	{
		QFETCH(int, count);
		QFETCH(bool, mesh);
		QFETCH(int, fitting);
		// the case with refused holders: each refused ask scans the list, so fewer frames
		const int    frames = (fitting > 0) ? 21 : Frames;
		const double ms     = MedianFrameMs(count, mesh, fitting, frames);
		QVERIFY(ms >= 0.0); // no eviction
		if (fitting > 0)
		{
			qInfo("TestGLResidencyCost: %d %s (%d holders), %d fit, %d refused per frame, median per-frame residency cost = %.4f ms over %d frames", count, mesh ? "meshes" : "clouds", 2 * count, fitting, count - fitting, ms, frames);
		}
		else
		{
			qInfo("TestGLResidencyCost: %d %s (%d holders), median per-frame residency cost = %.4f ms over %d frames", count, mesh ? "meshes" : "clouds", 2 * count, ms, frames);
		}
	}

	//! Positive control of the counts of one owner (#116): a call counts each holder of its owner, and none for an unknown owner
	/** So a count that stays at its start value, or a call that visits nothing, fails here. **/
	void ownerCallsCountTheHoldersTheyVisit()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryReservation a(residency, Key(7));
		ccGLMemoryReservation b(residency, Key(7));
		ccGLMemoryReservation c(residency, Key(7));
		ccGLMemoryReservation other(residency, Key(8));
		QVERIFY(a.resize(10));
		QVERIFY(b.resize(20));
		QVERIFY(c.resize(30));
		QVERIFY(other.resize(40));

		const ccGLMemoryResidency::OwnerBytesRead three = residency.readBytesOf(Key(7));
		QCOMPARE(three.holdersVisited, std::size_t(3));
		QCOMPARE(three.bytes, std::uint64_t(60));
		const ccGLMemoryResidency::OwnerBytesRead one = residency.readBytesOf(Key(8));
		QCOMPARE(one.holdersVisited, std::size_t(1));
		QCOMPARE(one.bytes, std::uint64_t(40));
		const ccGLMemoryResidency::OwnerBytesRead none = residency.readBytesOf(Key(9));
		QCOMPARE(none.holdersVisited, std::size_t(0));
		QCOMPARE(none.bytes, std::uint64_t(0));

		QCOMPARE(residency.setRankOf(Key(7), 5).holdersVisited, std::size_t(3));
		QCOMPARE(residency.setRankOf(Key(8), 6).holdersVisited, std::size_t(1));
		QCOMPARE(residency.setRankOf(Key(9), 7).holdersVisited, std::size_t(0));

		QCOMPARE(residency.evictOwnerNow(Key(9)).holdersVisited, std::size_t(0));
		QVERIFY(!a.evictRequested() && !b.evictRequested() && !c.evictRequested() && !other.evictRequested());
		QCOMPARE(residency.evictOwnerNow(Key(7)).holdersVisited, std::size_t(3));
		// no release callback: the three requests stay open
		QVERIFY(a.evictRequested() && b.evictRequested() && c.evictRequested() && !other.evictRequested());
	}

	//! Positive control of the count of the named objects (#116): the limit and an ask count each holder of each
	//! object that they name, and none when they name no object
	void namingCountsTheHoldersOfTheNamedObjects()
	{
		ccGLMemoryResidency   residency;
		// three objects: 1 (rank 1, the most important, 100 bytes), 3 (rank 2, 40 bytes), 2 (rank 3, three holders, 60 bytes)
		ccGLMemoryReservation top(residency, Key(1));
		ccGLMemoryReservation a(residency, Key(2));
		ccGLMemoryReservation b(residency, Key(2));
		ccGLMemoryReservation c(residency, Key(2));
		ccGLMemoryReservation mid(residency, Key(3));
		residency.beginFrame();
		top.markDrawn(1, false);
		a.markDrawn(3, false);
		b.markDrawn(3, false);
		c.markDrawn(3, false);
		mid.markDrawn(2, false);
		QVERIFY(top.resize(100));
		QVERIFY(a.resize(10));
		QVERIFY(b.resize(20));
		QVERIFY(c.resize(30));
		QVERIFY(mid.resize(40));
		residency.budget().setLimit(200); // full

		// an ask: no object when the room fits; the least important object (three holders); then the next one too (one holder)
		QCOMPARE(residency.targetsWorkFor(top, 0).holdersVisited, std::size_t(0));
		QCOMPARE(residency.targetsWorkFor(top, 50).holdersVisited, std::size_t(3));
		QCOMPARE(residency.targetsWorkFor(top, 90).holdersVisited, std::size_t(4));
		// a read only: no request
		QVERIFY(!a.evictRequested() && !b.evictRequested() && !c.evictRequested() && !mid.evictRequested());

		// the limit: no object at the limit; one byte above it, the least important object
		QCOMPARE(residency.trimToLimit().holdersVisited, std::size_t(0));
		QVERIFY(!a.evictRequested() && !b.evictRequested() && !c.evictRequested() && !mid.evictRequested());
		residency.budget().setLimit(199);
		QCOMPARE(residency.trimToLimit().holdersVisited, std::size_t(3));
		QVERIFY(a.evictRequested() && b.evictRequested() && c.evictRequested());
		QVERIFY(!mid.evictRequested() && !top.evictRequested());
	}

	void ownerReadVisitsOnlyItsOwnHolders_data()
	{
		AddCountRows();
	}

	//! The per-draw cost of one mesh does not grow with the number of meshes (#116): the read of its bytes visits its
	//! own holders only. The expected count is the shape of the fixture (HoldersPerMesh); no time is read
	void ownerReadVisitsOnlyItsOwnHolders()
	{
		QFETCH(int, count);
		MeshScene scene(count);
		// the second draw of the mesh in the middle, then the read of the bytes of its family
		scene.residency.beginFrame();
		const ccGLResidencyKey::Id                id   = scene.draw(scene.middle());
		const ccGLMemoryResidency::OwnerBytesRead read = scene.residency.readBytesOf(id);
		QVERIFY2(scene.ok, "a holder did not take its bytes, or became an eviction target");
		qInfo("TestGLResidencyCost: %d meshes (%d holders): the read of the bytes of one mesh visited %d holders", count, static_cast<int>(HoldersPerMesh) * count, static_cast<int>(read.holdersVisited));
		// the read reached the holders of the mesh: only its cache holder holds bytes
		QCOMPARE(read.bytes, HeldBytes);
		QCOMPARE(scene.residency.bytesOf(id), HeldBytes);
		QCOMPARE(read.holdersVisited, HoldersPerMesh);
	}

	void rankWriteVisitsOnlyItsOwnHolders_data()
	{
		AddCountRows();
	}

	//! The write of the rank of one mesh visits its own holders only (#116)
	void rankWriteVisitsOnlyItsOwnHolders()
	{
		QFETCH(int, count);
		MeshScene scene(count);
		QVERIFY2(scene.ok, "a holder did not take its bytes, or became an eviction target");
		const ccGLResidencyKey::Id id = scene.middle().object->glResidencyKey();
		const std::int64_t  rank = scene.residency.bottomRank(); // a rank that no holder has
		const ccGLMemoryResidency::OwnerLoopWork work = scene.residency.setRankOf(id, rank);
		qInfo("TestGLResidencyCost: %d meshes (%d holders): the write of the rank of one mesh visited %d holders", count, static_cast<int>(HoldersPerMesh) * count, static_cast<int>(work.holdersVisited));
		// the write reached the holders of the mesh: they have the rank, and no other holder has it
		std::size_t ranked = 0;
		for (const ccGLMemoryResidency::HolderInfo& row : scene.residency.snapshot())
		{
			QCOMPARE(row.rank == rank, row.key == id);
			ranked += (row.rank == rank) ? 1 : 0;
		}
		QCOMPARE(ranked, HoldersPerMesh);
		QCOMPARE(work.holdersVisited, HoldersPerMesh);
	}

	void ownerEvictionVisitsOnlyItsOwnHolders_data()
	{
		AddCountRows();
	}

	//! The eviction of one mesh (evictOwnerNow) looks for its holders among its own holders only (#116)
	void ownerEvictionVisitsOnlyItsOwnHolders()
	{
		QFETCH(int, count);
		MeshScene scene(count);
		QVERIFY2(scene.ok, "a holder did not take its bytes, or became an eviction target");
		DrawnObject&                             mesh = scene.middle();
		const ccGLMemoryResidency::OwnerLoopWork work = scene.residency.evictOwnerNow(mesh.object->glResidencyKey());
		qInfo("TestGLResidencyCost: %d meshes (%d holders): the eviction of one mesh visited %d holders", count, static_cast<int>(HoldersPerMesh) * count, static_cast<int>(work.holdersVisited));
		// the eviction reached the mesh: its holder with bytes is the one target (no callback: the request stays open)
		QVERIFY(mesh.cache->evictRequested());
		QCOMPARE(scene.requested(), 1);
		QCOMPARE(work.holdersVisited, HoldersPerMesh);
	}

	void limitNamingVisitsOnlyTheHoldersOfItsTargets_data()
	{
		AddCountRows();
	}

	//! A limit one byte below the bytes held names one whole object: the naming visits the holders of that object only (#116)
	void limitNamingVisitsOnlyTheHoldersOfItsTargets()
	{
		QFETCH(int, count);
		MeshScene scene(count);
		QVERIFY2(scene.ok, "a holder did not take its bytes, or became an eviction target");
		scene.residency.budget().setLimit(scene.held() - 1);
		const ccGLMemoryResidency::OwnerLoopWork work = scene.residency.trimToLimit();
		qInfo("TestGLResidencyCost: %d meshes (%d holders): the limit named one mesh and visited %d of its holders", count, static_cast<int>(HoldersPerMesh) * count, static_cast<int>(work.holdersVisited));
		// one object is named, the least important: its holder with bytes is the one target
		QVERIFY(scene.objects.back().cache->evictRequested());
		QCOMPARE(scene.requested(), 1);
		QCOMPARE(work.holdersVisited, HoldersPerMesh);
	}

	void askNamingVisitsOnlyTheHoldersOfItsTargets_data()
	{
		AddCountRows();
	}

	//! An ask that needs the room of one object names it whole: the naming visits the holders of that object only (#116)
	void askNamingVisitsOnlyTheHoldersOfItsTargets()
	{
		QFETCH(int, count);
		MeshScene scene(count);
		QVERIFY2(scene.ok, "a holder did not take its bytes, or became an eviction target");
		scene.residency.budget().setLimit(scene.held()); // full
		// the most important mesh asks half the bytes of one object more
		ccGLMemoryReservation&                   asker = *scene.objects.front().cache;
		const ccGLMemoryResidency::OwnerLoopWork work  = scene.residency.targetsWorkFor(asker, HeldBytes / 2);
		qInfo("TestGLResidencyCost: %d meshes (%d holders): an ask named one mesh and visited %d of its holders", count, static_cast<int>(HoldersPerMesh) * count, static_cast<int>(work.holdersVisited));
		// a read only: it names nothing. The ask itself then names the same object: the least important one
		QCOMPARE(scene.requested(), 0);
		QCOMPARE(asker.reserveFor(HeldBytes + HeldBytes / 2), ccGLReserveResult::Evicting);
		QVERIFY(scene.objects.back().cache->evictRequested());
		QCOMPARE(scene.requested(), 1);
		QCOMPARE(work.holdersVisited, HoldersPerMesh);
	}

	//! Positive control of the counts of an ask (#29): an ask that fits reads no room order; an ask that does not fit
	//! reads it once and sorts the holders that can give room to it (here: the less important ones that hold bytes)
	void askCountsItsPlansAndTheHoldersItOrders()
	{
		ccGLMemoryResidency   residency;
		// three objects: 1 (rank 1, 100 bytes), 3 (rank 2, 40 bytes), 2 (rank 3, three holders, 60 bytes)
		ccGLMemoryReservation top(residency, Key(1));
		ccGLMemoryReservation a(residency, Key(2));
		ccGLMemoryReservation b(residency, Key(2));
		ccGLMemoryReservation c(residency, Key(2));
		ccGLMemoryReservation mid(residency, Key(3));
		residency.beginFrame();
		top.markDrawn(1, false);
		a.markDrawn(3, false);
		b.markDrawn(3, false);
		c.markDrawn(3, false);
		mid.markDrawn(2, false);
		QVERIFY(top.resize(100));
		QVERIFY(a.resize(10));
		QVERIFY(b.resize(20));
		QVERIFY(c.resize(30));
		QVERIFY(mid.resize(40));
		residency.budget().setLimit(210); // room: 10 bytes

		// a growth within the room: taken, with no read of the room order
		const ccGLAskOutcome fits = mid.askFor(45);
		QCOMPARE(fits.result, ccGLReserveResult::Taken);
		QCOMPARE(fits.work.plans, std::size_t(0));
		QCOMPARE(fits.work.holdersOrdered, std::size_t(0));

		// the least important object asks more than the room (5 bytes): no holder can give room to it
		// (the two other objects are more important, and no holder has an unused kind)
		const ccGLAskOutcome none = c.askFor(40);
		QCOMPARE(none.result, ccGLReserveResult::Refused);
		QCOMPARE(none.work.plans, std::size_t(1));
		QCOMPARE(none.work.holdersOrdered, std::size_t(0));
		QVERIFY(!top.evictRequested() && !mid.evictRequested() && !a.evictRequested() && !b.evictRequested());

		// the middle object asks 50 more: the three holders of the least important object can give room (60 bytes)
		const ccGLAskOutcome three = mid.askFor(95);
		QCOMPARE(three.result, ccGLReserveResult::Evicting);
		QVERIFY(a.evictRequested() && b.evictRequested() && c.evictRequested() && !top.evictRequested());
		QCOMPARE(three.work.plans, std::size_t(1));
		QCOMPARE(three.work.holdersOrdered, std::size_t(3));
	}

	//! Positive control (#29): the holders with unused kinds enter the room order whatever their key, the asker's own
	//! too; an optional ask counts no holder without an unused kind (it never names a whole object).
	//! The walk over the unused kinds stops at the holder that covers the ask: the holders after it are not asked
	void askOrdersTheHoldersWithUnusedKinds()
	{
		ccGLMemoryResidency   residency;
		// three objects: 1 (rank 1, 100 bytes, 30 of an unused kind), 2 (rank 2, 100 bytes, 40 of an unused kind), 3 (rank 3, 50 bytes)
		ccGLMemoryReservation top(residency, Key(1));
		ccGLMemoryReservation mid(residency, Key(2));
		ccGLMemoryReservation low(residency, Key(3));
		std::uint64_t         topUnused = 30;
		std::uint64_t         midUnused = 40;
		top.setUnused([&](bool) { return topUnused; }, [&](bool) {
			const bool shrunk = top.resize(top.bytes() - topUnused);
			topUnused         = shrunk ? 0 : topUnused;
		});
		mid.setUnused([&](bool) { return midUnused; }, [&](bool) {
			const bool shrunk = mid.resize(mid.bytes() - midUnused);
			midUnused         = shrunk ? 0 : midUnused;
		});
		residency.beginFrame();
		top.markDrawn(1, false);
		mid.markDrawn(2, false);
		low.markDrawn(3, false);
		QVERIFY(top.resize(100));
		QVERIFY(mid.resize(100));
		QVERIFY(low.resize(50));
		residency.budget().setLimit(250); // full

		// an optional ask of the least important object, 20 more (room 0): of the two holders with an unused kind, the
		// least important (object 2, 40 bytes) covers it and is named for its unused kind only. The walk stops there:
		// one holder asked, one counted
		const ccGLOptionalOutcome optional = low.askOptional(70);
		QVERIFY(!optional.held);
		QVERIFY(mid.trimRequested() && !top.trimRequested());
		QVERIFY(!mid.evictRequested() && !top.evictRequested());
		QCOMPARE(optional.work.plans, std::size_t(1));
		QCOMPARE(optional.work.holdersOrdered, std::size_t(1));
		QCOMPARE(optional.work.holdersVisited, std::size_t(1));

		// object 2 asks 20 more (its 100 bytes stay in the ask; room 0): its own unused kind (40 bytes) is the first of
		// the walk and alone covers it, and goes now. One read of the room order, which stops at that one holder (the
		// other holder with an unused kind and the less important object 3 are not read), then the ask fits
		const ccGLAskOutcome own = mid.askFor(120);
		QCOMPARE(own.result, ccGLReserveResult::Taken);
		QCOMPARE(mid.bytes(), std::uint64_t(80));
		QCOMPARE(own.work.plans, std::size_t(1));
		QCOMPARE(own.work.holdersOrdered, std::size_t(1));
		QCOMPARE(own.work.holdersVisited, std::size_t(1));

		// an optional ask of the least important object, 50 more than the room (20 bytes): the one holder with an unused
		// kind left (object 1, 30 bytes) cannot cover it; the holders without one are not counted. Control of the stop:
		// nothing covers, so the walk asks both holders with an unused-bytes callback (objects 2 and 1), to the end
		const ccGLOptionalOutcome refused = low.askOptional(120);
		QVERIFY(!refused.held);
		QCOMPARE(refused.work.plans, std::size_t(1));
		QCOMPARE(refused.work.holdersOrdered, std::size_t(1));
		QCOMPARE(refused.work.holdersVisited, std::size_t(2));
		QVERIFY(!top.trimRequested() && !top.evictRequested() && !mid.evictRequested());
	}

	//! One reserve for two holders of one object reads the room order once (#29), as the reserve of one holder
	void togetherAskReadsTheRoomOrderOnce()
	{
		ccGLMemoryResidency   residency;
		// three objects: 1 (rank 1, 100 bytes), 2 (rank 2, two holders, 30 bytes), 3 (rank 3, 70 bytes)
		ccGLMemoryReservation top(residency, Key(1));
		ccGLMemoryReservation a(residency, Key(2));
		ccGLMemoryReservation b(residency, Key(2));
		ccGLMemoryReservation low(residency, Key(3));
		residency.beginFrame();
		top.markDrawn(1, false);
		a.markDrawn(2, false);
		b.markDrawn(2, false);
		low.markDrawn(3, false);
		QVERIFY(top.resize(100));
		QVERIFY(a.resize(10));
		QVERIFY(b.resize(20));
		QVERIFY(low.resize(70));
		residency.budget().setLimit(200); // full

		// 60 more for object 2: the one holder of the less important object can give room
		const ccGLAskOutcome both = ccGLMemoryReservation::askTogether({{&a, 40}, {&b, 50}});
		QCOMPARE(both.result, ccGLReserveResult::Evicting);
		QVERIFY(low.evictRequested() && !top.evictRequested());
		QCOMPARE(both.work.plans, std::size_t(1));
		QCOMPARE(both.work.holdersOrdered, std::size_t(1));
	}

	void refusedAskOrdersOnlyTheHoldersThatCanGiveRoom_data()
	{
		QTest::addColumn<int>("count");
		QTest::addColumn<int>("fitting");
		QTest::newRow("4 meshes, 2 fit") << 4 << 2;
		QTest::newRow("1000 meshes, 250 fit") << 1000 << 250;
		QTest::newRow("4000 meshes, 1000 fit") << 4000 << 1000; // the timed row
	}

	//! The work of an ask that finds no room does not grow with the meshes that hold bytes (#29): a refused mesh reads
	//! the room order once and sorts no holder, because no holder can give room to it (every resident is more important
	//! and has no unused kind). The expected counts are the shape of the fixture; no time is read.
	//! Positive control in the same scene: the ask of the most important mesh sorts every other resident
	void refusedAskOrdersOnlyTheHoldersThatCanGiveRoom()
	{
		QFETCH(int, count);
		QFETCH(int, fitting);
		FitScene scene(count, fitting);
		QCOMPARE(scene.taken, fitting);
		QCOMPARE(scene.refused, count - fitting);
		QVERIFY2(scene.ok, "the first paint did not take the most important meshes only, or a holder became a target");

		// the second paint: the least important mesh asks again
		DrawnObject& last = scene.objects.back();
		scene.draw(last);
		const ccGLAskOutcome refused = last.cache->askFor(AskBytes);
		qInfo("TestGLResidencyCost: %d meshes, %d fit: a refused ask read the room order %d times and sorted %d holders", count, fitting, static_cast<int>(refused.work.plans), static_cast<int>(refused.work.holdersOrdered));
		QCOMPARE(refused.result, ccGLReserveResult::Refused);
		QCOMPARE(scene.requested(), 0);
		QCOMPARE(refused.work.plans, std::size_t(1));
		QCOMPARE(refused.work.holdersOrdered, std::size_t(0));

		// the control: the most important mesh asks the bytes of one more mesh; each other resident can give room
		DrawnObject& first = scene.objects.front();
		scene.draw(first);
		const ccGLAskOutcome evicting = first.cache->askFor(2 * AskBytes);
		QCOMPARE(evicting.result, ccGLReserveResult::Evicting);
		QVERIFY(scene.objects[fitting - 1].cache->evictRequested());
		QCOMPARE(scene.requested(), 1);
		QCOMPARE(evicting.work.plans, std::size_t(1));
		QCOMPARE(evicting.work.holdersOrdered, static_cast<std::size_t>(fitting - 1));
	}
	//! Positive control of the holders that an ask visits (#260 follow-up, the list in importance order): an ask that fits
	//! visits none; an ask that does not fit steps on the holders that hold bytes, from the least important one, up to
	//! the one that covers it, and on each holder with an unused-bytes callback. The counts are the shape of the fixture
	void askCountsTheHoldersItVisits()
	{
		{
			ccGLMemoryResidency   residency;
			// three objects: 1 (rank 1, 100 bytes), 3 (rank 2, 40 bytes), 2 (rank 3, three holders, 60 bytes)
			ccGLMemoryReservation top(residency, Key(1));
			ccGLMemoryReservation a(residency, Key(2));
			ccGLMemoryReservation b(residency, Key(2));
			ccGLMemoryReservation c(residency, Key(2));
			ccGLMemoryReservation mid(residency, Key(3));
			residency.beginFrame();
			top.markDrawn(1, false);
			a.markDrawn(3, false);
			b.markDrawn(3, false);
			c.markDrawn(3, false);
			mid.markDrawn(2, false);
			QVERIFY(top.resize(100));
			QVERIFY(a.resize(10));
			QVERIFY(b.resize(20));
			QVERIFY(c.resize(30));
			QVERIFY(mid.resize(40));
			residency.budget().setLimit(200); // full

			// an ask that fits (no growth): no read of the room order, no holder visited
			const ccGLAskOutcome fits = top.askFor(100);
			QCOMPARE(fits.result, ccGLReserveResult::Taken);
			QCOMPARE(fits.work.holdersVisited, std::size_t(0));

			// the least important object asks 10 more: no holder is less important, none has an unused-bytes callback
			const ccGLAskOutcome none = c.askFor(40);
			QCOMPARE(none.result, ccGLReserveResult::Refused);
			QCOMPARE(none.work.plans, std::size_t(1));
			QCOMPARE(none.work.holdersVisited, std::size_t(0));

			// the most important object asks 50 more: the first holder of the least important object names its object
			// (60 bytes), which covers the ask
			const ccGLAskOutcome one = top.askFor(150);
			QCOMPARE(one.result, ccGLReserveResult::Evicting);
			QVERIFY(a.evictRequested() && b.evictRequested() && c.evictRequested() && !mid.evictRequested());
			QCOMPARE(one.work.plans, std::size_t(1));
			QCOMPARE(one.work.holdersVisited, std::size_t(1));

			// 90 more: the three holders of the least important object (60 bytes), then the next object (40 bytes)
			const ccGLAskOutcome four = top.askFor(190);
			QCOMPARE(four.result, ccGLReserveResult::Evicting);
			QVERIFY(mid.evictRequested());
			QCOMPARE(four.work.plans, std::size_t(1));
			QCOMPARE(four.work.holdersVisited, std::size_t(4));
		}
		{
			ccGLMemoryResidency   residency;
			// three objects: 1 (rank 1, 100 bytes, a callback that reports no unused byte), 2 (rank 2, 50 bytes),
			// 3 (rank 3, 50 bytes)
			ccGLMemoryReservation top(residency, Key(1));
			ccGLMemoryReservation mid(residency, Key(2));
			ccGLMemoryReservation low(residency, Key(3));
			top.setUnused([](bool) { return std::uint64_t(0); }, [](bool) {});
			residency.beginFrame();
			top.markDrawn(1, false);
			mid.markDrawn(2, false);
			low.markDrawn(3, false);
			QVERIFY(top.resize(100));
			QVERIFY(mid.resize(50));
			QVERIFY(low.resize(50));
			residency.budget().setLimit(200); // full

			// the least important object asks 10 more: the one holder with a callback is asked for its unused bytes;
			// no holder is less important
			const ccGLAskOutcome refused = low.askFor(60);
			QCOMPARE(refused.result, ccGLReserveResult::Refused);
			QCOMPARE(refused.work.plans, std::size_t(1));
			QCOMPARE(refused.work.holdersVisited, std::size_t(1));
		}
	}

	void askVisitsDoNotGrowWithTheHolders_data()
	{
		QTest::addColumn<int>("count");
		QTest::addColumn<int>("fitting");
		QTest::newRow("8 meshes, 5 fit") << 8 << 5;
		QTest::newRow("1000 meshes, 250 fit") << 1000 << 250;
		QTest::newRow("4000 meshes, 1000 fit") << 4000 << 1000; // the timed row
	}

	//! The holders that an ask visits do not grow with the number of holders (the list in importance order): a refused
	//! mesh visits none (no holder can give room to it); an ask that needs the room of three meshes visits the three
	//! holders that give it, the least important residents. The expected counts are the shape of the fixture; no time
	//! is read. The positive control is askCountsTheHoldersItVisits
	void askVisitsDoNotGrowWithTheHolders()
	{
		QFETCH(int, count);
		QFETCH(int, fitting);
		FitScene scene(count, fitting);
		QCOMPARE(scene.taken, fitting);
		QCOMPARE(scene.refused, count - fitting);
		QVERIFY2(scene.ok, "the first paint did not take the most important meshes only, or a holder became a target");

		// the second paint: the least important mesh asks again
		DrawnObject& last = scene.objects.back();
		scene.draw(last);
		const ccGLAskOutcome refused = last.cache->askFor(AskBytes);
		QCOMPARE(refused.result, ccGLReserveResult::Refused);
		QCOMPARE(scene.requested(), 0);

		// the most important mesh asks the bytes of three more meshes: the three least important residents give them
		constexpr int Named = 3;
		DrawnObject&  first = scene.objects.front();
		scene.draw(first);
		const ccGLAskOutcome evicting = first.cache->askFor((1 + Named) * AskBytes);
		qInfo("TestGLResidencyCost: %d meshes, %d fit: a refused ask visited %d holders, an ask that named %d meshes visited %d holders", count, fitting, static_cast<int>(refused.work.holdersVisited), Named, static_cast<int>(evicting.work.holdersVisited));
		QCOMPARE(evicting.result, ccGLReserveResult::Evicting);
		for (int i = 1; i <= Named; ++i)
		{
			QVERIFY(scene.objects[fitting - i].cache->evictRequested());
		}
		QCOMPARE(scene.requested(), Named);

		QCOMPARE(refused.work.plans, std::size_t(1));
		QCOMPARE(refused.work.holdersVisited, std::size_t(0));
		QCOMPARE(evicting.work.plans, std::size_t(1));
		QCOMPARE(evicting.work.holdersVisited, static_cast<std::size_t>(Named));
	}

	void holderSearchDoesNotGrowWithTheHolders_data()
	{
		AddCountRows();
	}

	//! The search of a holder in the list (the one of its removal, #260) does not grow with the number of holders: the
	//! searches of all the holders compare a bounded number of entries per holder. No time is read.
	//! Positive control: each search finds its holder and compares one entry at least; a holder that left the list
	//! (pinned), and one that never entered it, are not found
	void holderSearchDoesNotGrowWithTheHolders()
	{
		QFETCH(int, count);
		MeshScene scene(count);
		QVERIFY2(scene.ok, "a holder did not take its bytes, or became an eviction target");
		const std::size_t holders = HoldersPerMesh * scene.objects.size();
		QCOMPARE(scene.residency.snapshot().size(), holders);

		// control (TestGLResidencyCostScanSearchControl): the searches are those of a scan of a list of the holders
		const bool                                scans = TestControl::Is("search-scans-the-list");
		std::vector<const ccGLMemoryReservation*> scanned;
		if (scans)
		{
			for (const DrawnObject& o : scene.objects)
			{
				scanned.push_back(o.cache.get());
				scanned.push_back(o.vbos.get());
			}
		}

		std::size_t compared = 0;
		for (const DrawnObject& o : scene.objects)
		{
			for (const ccGLMemoryReservation* h : {o.cache.get(), o.vbos.get()})
			{
				const ccGLMemoryResidency::HolderSearch search = scans ? ScanSearch(scanned, *h) : scene.residency.searchOf(*h);
				QVERIFY(search.found);
				QVERIFY(search.entriesCompared >= 1);
				compared += search.entriesCompared;
			}
		}
		qInfo("TestGLResidencyCost: %d meshes (%d holders): the searches of all the holders compared %d entries", count, static_cast<int>(holders), static_cast<int>(compared));
		// a bound of the design, not of a run: a search by the holder (a hash) compares the entries of one bucket, and the
		// list keeps one entry per bucket on average at most. 4 per holder leaves room for uneven buckets; a scan of the
		// list compares (holders + 1) / 2 per holder
		constexpr std::size_t ComparedPerHolderAtMost = 4;
		QVERIFY2(compared <= ComparedPerHolderAtMost * holders,
		         qPrintable(QString("the search of a holder grows with the number of holders: %1 entries compared for %2 holders").arg(compared).arg(holders)));

		// the removal: a pinned holder leaves the list. It is not found any more; the other holder of its mesh still is
		DrawnObject& mesh = scene.middle();
		mesh.cache->setPinned(true);
		QVERIFY(!scene.residency.searchOf(*mesh.cache).found);
		QVERIFY(scene.residency.searchOf(*mesh.vbos).found);
		QCOMPARE(scene.residency.snapshot().size(), holders - 1);
		// a holder that never entered the list
		ccGLMemoryReservation unused(scene.residency);
		QVERIFY(!scene.residency.searchOf(unused).found);
	}
};

QTEST_MAIN(TestGLResidencyCost)
#include "TestGLResidencyCost.moc"
