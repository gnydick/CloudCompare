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

// Holder list of the GPU memory budget (ccGLMemoryResidency, #112): one ordered list, eviction from the largest rank;
// the draw order never decides. No GL: the holders only count bytes.

// qCC_db
#include <ccGLMemoryResidency.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <memory>

namespace
{
	//! The row of 'ownerId' in the snapshot (nullptr when it is not listed)
	const ccGLMemoryResidency::HolderInfo* Find(const std::vector<ccGLMemoryResidency::HolderInfo>& rows, std::uint64_t ownerId)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : rows)
		{
			if (row.ownerId == ownerId)
			{
				return &row;
			}
		}
		return nullptr;
	}

	//! Resident holder of 'bytes' (the budget must have room)
	void MakeResident(ccGLMemoryReservation& r, std::uint64_t bytes, std::int64_t rank)
	{
		r.markDrawn(rank, false);
		QCOMPARE(r.reserveFor(bytes), ccGLReserveResult::Taken);
	}
} // namespace

class TestGLMemoryResidency : public QObject
{
	Q_OBJECT

  private slots:
	void takenWhenItFits()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		residency.beginFrame();
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(60));
		QCOMPARE(a.bytes(), std::uint64_t(60));
	}

	void largestRankIsEvictedFirst()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation r2(residency, 1);
		ccGLMemoryReservation r3(residency, 2);
		ccGLMemoryReservation asker(residency, 3);
		residency.beginFrame();
		MakeResident(r3, 40, 3); // registered and drawn after r2 would be: the rank decides, not the order
		MakeResident(r2, 40, 2);

		residency.beginFrame();
		asker.markDrawn(1, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(r3.evictRequested());
		QVERIFY(!r2.evictRequested()); // the largest rank alone makes room
		QCOMPARE(residency.budget().inUse(), std::uint64_t(80)); // nothing taken
		QCOMPARE(asker.bytes(), std::uint64_t(0));
	}

	void askerNeverEvictsSmallerRank()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation resident(residency, 1);
		ccGLMemoryReservation asker(residency, 2);
		residency.beginFrame();
		MakeResident(resident, 80, 1);
		residency.beginFrame();
		asker.markDrawn(2, false);
		QVERIFY(!asker.canFit(50));
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Refused);
		QVERIFY(!resident.evictRequested());
		QCOMPARE(residency.budget().inUse(), std::uint64_t(80));
	}

	void noTargetsWhenEvictionCannotMakeItFit()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(low, 30, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QVERIFY(!high.canFit(150));
		QCOMPARE(high.reserveFor(150), ccGLReserveResult::Refused);
		QVERIFY(!low.evictRequested()); // no eviction for nothing
		QCOMPARE(residency.budget().inUse(), std::uint64_t(30));
	}

	void refusedRecordsWantedBytes()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(low, 30, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(150), ccGLReserveResult::Refused);
		const ccGLMemoryResidency::HolderInfo* row = Find(residency.snapshot(), 2);
		QVERIFY(row);
		QCOMPARE(row->refusedBytes, std::uint64_t(150));
		QCOMPARE(row->bytes, std::uint64_t(0));

		residency.budget().setLimit(200);
		QCOMPARE(high.reserveFor(150), ccGLReserveResult::Taken);
		const std::vector<ccGLMemoryResidency::HolderInfo> after = residency.snapshot();
		row                                                      = Find(after, 2);
		QVERIFY(row);
		QCOMPARE(row->refusedBytes, std::uint64_t(0));
		QCOMPARE(row->bytes, std::uint64_t(150));
	}

	void evictingRecordsWantedBytes()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(low, 80, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(50), ccGLReserveResult::Evicting);
		// not resident in this frame: the panel shows it as drawn from RAM
		const ccGLMemoryResidency::HolderInfo* row = Find(residency.snapshot(), 2);
		QVERIFY(row);
		QCOMPARE(row->refusedBytes, std::uint64_t(50));
		QCOMPARE(row->bytes, std::uint64_t(0));
	}

	void beginFrameDropsRequests()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(low, 80, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(low.evictRequested()); // positive control: named in this frame
		QVERIFY(Find(residency.snapshot(), 1)->evictRequested);

		residency.beginFrame();
		QVERIFY(!low.evictRequested()); // a stale request never makes a target release for nothing
		QVERIFY(!Find(residency.snapshot(), 1)->evictRequested);
		QCOMPARE(low.bytes(), std::uint64_t(80)); // the bytes stay held
	}

	void lowerLimitTrimsByRank()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(high, 40, 1);
		MakeResident(low, 40, 2);
		residency.beginFrame();
		low.markDrawn(2, false); // drawn in the current frame: still a target
		residency.budget().setLimit(50);
		residency.trimToLimit();
		QVERIFY(low.evictRequested());
		QVERIFY(!high.evictRequested()); // 80 - 40 <= 50: the largest rank is enough
	}

	void reorderLetsRefusedHolderEvict()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		residency.beginFrame();
		MakeResident(a, 60, 1);
		b.markDrawn(2, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);

		residency.beginFrame();
		b.markDrawn(0, false); // moved above a
		QVERIFY(b.canFit(60));
		QVERIFY(!a.evictRequested()); // canFit has no side effect
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(a.evictRequested());
	}

	void focusRaisesSelectedAboveAll()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation b(residency, 1);
		ccGLMemoryReservation a(residency, 2);
		residency.beginFrame();
		MakeResident(b, 80, 1);

		residency.beginFrame();
		QVERIFY(!residency.focusSelection());
		a.markDrawn(5, true);
		QCOMPARE(a.reserveFor(50), ccGLReserveResult::Refused);
		QVERIFY(!b.evictRequested());

		residency.setFocusSelection(true);
		QVERIFY(residency.focusSelection());
		QCOMPARE(a.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(b.evictRequested()); // a selected rank 5 ranks above an unselected rank 1
	}

	void drawOrderDoesNotPickWinner()
	{
		for (const bool aFirst : {true, false})
		{
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation a(residency, 1);
			ccGLMemoryReservation b(residency, 2);

			// a draw of the holder: release when asked, ask when the bytes can fit
			auto draw = [&](ccGLMemoryReservation& r, std::int64_t rank)
			{
				r.markDrawn(rank, false);
				if (r.evictRequested())
				{
					r.clear();
					return;
				}
				if (r.bytes() == 0 && r.canFit(60))
				{
					(void)r.reserveFor(60);
				}
			};

			for (int frame = 0; frame < 5; ++frame)
			{
				residency.beginFrame();
				if (aFirst)
				{
					draw(a, 1);
					draw(b, 2);
				}
				else
				{
					draw(b, 2);
					draw(a, 1);
				}
				// the end of the paint: the targets drawn earlier in the frame give back
				for (ccGLMemoryReservation* r : {&a, &b})
				{
					if (r->evictRequested())
					{
						r->clear();
					}
				}
			}
			const char* order = aFirst ? "A drawn first" : "B drawn first";
			QVERIFY2(a.bytes() == 60, order);
			QVERIFY2(b.bytes() == 0, order);
			QVERIFY(residency.budget().inUse() <= residency.budget().limit());
		}
	}

	void claimHoldsThroughNextFrameOnly()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		residency.beginFrame();
		MakeResident(b, 60, 2);
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Evicting);
		b.clear(); // the target gives back

		// the next frame: the room is claimed by A, B cannot take it back
		residency.beginFrame();
		b.markDrawn(2, false);
		QVERIFY(!b.canFit(60));
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);
		QVERIFY(b.canFit(40)); // the room beyond the claim is free

		// A is no longer drawn (hidden): the claim ends after that frame
		residency.beginFrame();
		b.markDrawn(2, false);
		QVERIFY(b.canFit(60));
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Taken);
	}

	void claimCoversFullBytesWhenAskerReleases()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		residency.beginFrame();
		MakeResident(a, 40, 1);
		MakeResident(b, 50, 2);

		// A grows from 40 to 70: B is the target; A then gives back all it holds (all or none)
		residency.beginFrame();
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(70), ccGLReserveResult::Evicting);
		QVERIFY(b.evictRequested());
		a.clear();
		b.clear();

		// the next frame, B draws first: the claim is the 70 bytes A needs now, not the 30 of its growth
		residency.beginFrame();
		b.markDrawn(2, false);
		QVERIFY(!b.canFit(50));
		QCOMPARE(b.reserveFor(50), ccGLReserveResult::Refused);
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(70), ccGLReserveResult::Taken);
	}

	void claimCountsBytesAskerStillHolds()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		ccGLMemoryReservation c(residency, 3);
		residency.beginFrame();
		MakeResident(a, 40, 1);
		MakeResident(b, 50, 2);

		// A grows from 40 to 70 and keeps its 40: the claim left open is the 30 it still needs
		residency.beginFrame();
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(70), ccGLReserveResult::Evicting);
		b.clear();
		c.markDrawn(3, false);
		QVERIFY(c.canFit(30)); // 100 - 40 held - 30 claimed
		QVERIFY(!c.canFit(31));
	}

	void targetDrawnEarlierInFrameIsStillTarget()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		int                   calls = 0;
		b.setOnEvict([&]() { ++calls; b.clear(); });
		residency.beginFrame();
		MakeResident(b, 60, 2);

		residency.beginFrame();
		b.markDrawn(2, false); // drawn first in the frame
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(b.evictRequested());
		residency.releaseRequested();
		QCOMPARE(calls, 1);
		QCOMPARE(b.bytes(), std::uint64_t(0));

		residency.beginFrame();
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Taken);
	}

	void releaseRequestedCallsOpenRequestsOnly()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation t1(residency, 1);
		ccGLMemoryReservation t2(residency, 2);
		ccGLMemoryReservation asker(residency, 3);
		int                   calls1 = 0;
		int                   calls2 = 0;
		t1.setOnEvict([&]() { ++calls1; t1.clear(); });
		t2.setOnEvict([&]() { ++calls2; t2.clear(); });
		residency.beginFrame();
		MakeResident(t1, 40, 4);
		MakeResident(t2, 40, 5);

		residency.beginFrame();
		asker.markDrawn(1, false);
		QCOMPARE(asker.reserveFor(100), ccGLReserveResult::Evicting);
		QVERIFY(t1.evictRequested());
		QVERIFY(t2.evictRequested());

		t2.clear(); // served at its own draw: the request is closed
		residency.releaseRequested();
		QCOMPARE(calls1, 1);
		QCOMPARE(calls2, 0);
		QVERIFY(!t1.evictRequested()); // clear drops the request
		QCOMPARE(t1.bytes(), std::uint64_t(0));
	}

	void destroyedTargetLeavesList()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		auto                  target = std::make_unique<ccGLMemoryReservation>(residency, 1);
		ccGLMemoryReservation asker(residency, 2);
		residency.beginFrame();
		MakeResident(*target, 80, 5);

		residency.beginFrame();
		asker.markDrawn(1, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(target->evictRequested());

		target.reset(); // deleted before its release
		QCOMPARE(residency.budget().inUse(), std::uint64_t(0));
		QVERIFY(!Find(residency.snapshot(), 1));
		residency.releaseRequested(); // no dangling holder

		residency.beginFrame();
		asker.markDrawn(1, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(50));
	}

	void bottomAndTopFollowSeenRanks()
	{
		ccGLMemoryResidency residency;
		QCOMPARE(residency.bottomRank(), std::int64_t(1));
		QCOMPARE(residency.topRank(), std::int64_t(0));
		ccGLMemoryReservation r(residency, 1);
		r.markDrawn(7, false);
		QCOMPARE(residency.bottomRank(), std::int64_t(8));
		QCOMPARE(residency.topRank(), std::int64_t(6));
		residency.noteRank(-3);
		residency.noteRank(20);
		QCOMPARE(residency.bottomRank(), std::int64_t(21));
		QCOMPARE(residency.topRank(), std::int64_t(-4));
	}

	void rankTakenOnlyBySmallerOwner()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryReservation small(residency, 10);
		ccGLMemoryReservation large(residency, 20);
		QVERIFY(!residency.rankTakenByOther(3, 20)); // no holder has a rank before its first draw
		small.markDrawn(3, false);
		large.markDrawn(3, false);
		QVERIFY(residency.rankTakenByOther(3, 20));
		QVERIFY(!residency.rankTakenByOther(3, 10)); // the smaller owner keeps it
		QVERIFY(!residency.rankTakenByOther(4, 20));
	}

	void snapshotListsOwnerIds()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 7);
		ccGLMemoryReservation b(residency, 0x1'0000'0001ull);
		residency.setFocusSelection(true);
		residency.beginFrame();
		a.markDrawn(3, true);
		QCOMPARE(a.reserveFor(30), ccGLReserveResult::Taken);
		b.markDrawn(1, false);
		QCOMPARE(b.reserveFor(20), ccGLReserveResult::Taken);

		const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
		QCOMPARE(rows.size(), std::size_t(2));
		const ccGLMemoryResidency::HolderInfo* ra = Find(rows, 7);
		const ccGLMemoryResidency::HolderInfo* rb = Find(rows, 0x1'0000'0001ull);
		QVERIFY(ra);
		QVERIFY(rb);
		QCOMPARE(ra->bytes, std::uint64_t(30));
		QCOMPARE(ra->rank, std::int64_t(3));
		QVERIFY(ra->focused); // selected, focus on
		QVERIFY(!ra->evictRequested);
		QCOMPARE(rb->bytes, std::uint64_t(20));
		QCOMPARE(rb->rank, std::int64_t(1));
		QVERIFY(!rb->focused);
	}

	void frameCounts()
	{
		ccGLMemoryResidency residency;
		const std::uint64_t first = residency.frame();
		residency.beginFrame();
		QCOMPARE(residency.frame(), first + 1);
	}

	void targetIsWholeObject()
	{
		// a cloud's two holders (its cache and its old VBOs): one owner ID
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation cache(residency, 1);
		ccGLMemoryReservation vbos(residency, 1);
		ccGLMemoryReservation other(residency, 2);
		ccGLMemoryReservation asker(residency, 3);
		residency.beginFrame();
		MakeResident(cache, 30, 5);
		MakeResident(vbos, 30, 5);
		MakeResident(other, 30, 4);

		// 10 bytes are missing: one holder of owner 1 covers them, but the target is the whole object
		residency.beginFrame();
		asker.markDrawn(1, false);
		QCOMPARE(asker.reserveFor(20), ccGLReserveResult::Evicting);
		QVERIFY(cache.evictRequested());
		QVERIFY(vbos.evictRequested());
		QVERIFY(!other.evictRequested()); // the whole largest-rank object covers the growth
	}

	void trimNamesWholeObject()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation cache(residency, 1);
		ccGLMemoryReservation vbos(residency, 1);
		ccGLMemoryReservation other(residency, 2);
		residency.beginFrame();
		MakeResident(cache, 30, 5);
		MakeResident(vbos, 30, 5);
		MakeResident(other, 30, 1);

		residency.budget().setLimit(80); // 10 bytes over
		residency.trimToLimit();
		QVERIFY(cache.evictRequested());
		QVERIFY(vbos.evictRequested());
		QVERIFY(!other.evictRequested());
	}

	void evictOwnerNowReleasesEveryHolder()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 1);
		ccGLMemoryReservation other(residency, 2);
		int                   calls = 0;
		a.setOnEvict([&]() { ++calls; a.clear(); });
		b.setOnEvict([&]() { ++calls; b.clear(); });
		other.setOnEvict([&]() { ++calls; other.clear(); });
		residency.beginFrame();
		MakeResident(a, 20, 3);
		MakeResident(b, 20, 3);
		MakeResident(other, 20, 2);
		QCOMPARE(residency.bytesOf(1), std::uint64_t(40));

		residency.evictOwnerNow(1);
		QCOMPARE(calls, 2);
		QCOMPARE(residency.bytesOf(1), std::uint64_t(0));
		QCOMPARE(other.bytes(), std::uint64_t(20));
		QVERIFY(!other.evictRequested());
		QCOMPARE(residency.budget().inUse(), std::uint64_t(20));
	}

	void reserveTogetherTakesOnceForAll()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation v(residency, 1);
		ccGLMemoryReservation i(residency, 1);
		residency.beginFrame();
		v.markDrawn(2, false);
		i.markDrawn(2, false);
		QCOMPARE(ccGLMemoryReservation::reserveTogether({{&v, 60}, {&i, 30}}), ccGLReserveResult::Taken);
		QCOMPARE(v.bytes(), std::uint64_t(60));
		QCOMPARE(i.bytes(), std::uint64_t(30));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));
		// a growth of one and a shrink of the other
		QCOMPARE(ccGLMemoryReservation::reserveTogether({{&v, 50}, {&i, 40}}), ccGLReserveResult::Taken);
		QCOMPARE(v.bytes(), std::uint64_t(50));
		QCOMPARE(i.bytes(), std::uint64_t(40));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));
	}

	void reserveTogetherRefusedTakesNothing()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation high(residency, 2);
		ccGLMemoryReservation v(residency, 1);
		ccGLMemoryReservation i(residency, 1);
		residency.beginFrame();
		MakeResident(high, 50, 1);
		v.markDrawn(5, false);
		i.markDrawn(5, false);
		// each part fits the room (50) alone; the object does not
		QCOMPARE(ccGLMemoryReservation::reserveTogether({{&v, 40}, {&i, 20}}), ccGLReserveResult::Refused);
		QCOMPARE(v.bytes(), std::uint64_t(0));
		QCOMPARE(i.bytes(), std::uint64_t(0));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(50));
		QVERIFY(!high.evictRequested());
		QCOMPARE(Find(residency.snapshot(), 1)->refusedBytes, std::uint64_t(60)); // the first holder records the object
	}

	void reserveTogetherEvictingClaimsTotal()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 3);
		ccGLMemoryReservation v(residency, 1);
		ccGLMemoryReservation i(residency, 1);
		ccGLMemoryReservation middle(residency, 4);
		residency.beginFrame();
		MakeResident(low, 60, 9);
		MakeResident(i, 10, 2); // the object already holds a part
		residency.beginFrame();
		v.markDrawn(2, false);
		i.markDrawn(2, false);
		QCOMPARE(ccGLMemoryReservation::reserveTogether({{&v, 40}, {&i, 30}}), ccGLReserveResult::Evicting);
		QVERIFY(low.evictRequested());
		QCOMPARE(v.bytes(), std::uint64_t(0));
		QCOMPARE(i.bytes(), std::uint64_t(10)); // nothing changed
		// all or none: the object releases every buffer, and the target its own
		i.clear();
		low.clear();
		// the claim is the whole object (70), not the growth (60): a less important asker gets the other 30 only
		middle.markDrawn(4, false);
		QVERIFY(!middle.fitsNow(31));
		QVERIFY(middle.fitsNow(30));
	}
};

QTEST_MAIN(TestGLMemoryResidency)
#include "TestGLMemoryResidency.moc"
