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

// Holder list of the GPU memory budget (ccGLMemoryResidency, #112): eviction order by priority level,
// then least recently drawn. No GL: the holders only count bytes.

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
	void MakeResident(ccGLMemoryReservation& r, std::uint64_t bytes, ccGLPriority priority)
	{
		r.markDrawn(priority, false);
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
		a.markDrawn(ccGLPriority::Normal, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(60));
		QCOMPARE(a.bytes(), std::uint64_t(60));
	}

	void lowerLevelIsEvictedFirst()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation l(residency, 1);
		ccGLMemoryReservation n(residency, 2);
		ccGLMemoryReservation h(residency, 3);
		residency.beginFrame(); // frame 1
		MakeResident(l, 40, ccGLPriority::Low);
		MakeResident(n, 40, ccGLPriority::Normal);

		residency.beginFrame(); // frame 2
		h.markDrawn(ccGLPriority::High, false);
		QCOMPARE(h.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(l.evictRequested());
		QVERIFY(!n.evictRequested()); // the Low holder alone makes room
		QCOMPARE(residency.budget().inUse(), std::uint64_t(80)); // nothing taken
		QCOMPARE(h.bytes(), std::uint64_t(0));
	}

	void leastRecentlyDrawnFirstWithinLevel()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation older(residency, 1);
		ccGLMemoryReservation newer(residency, 2);
		ccGLMemoryReservation asker(residency, 3);
		residency.beginFrame(); // frame 1
		MakeResident(older, 40, ccGLPriority::Normal);
		residency.beginFrame(); // frame 2
		MakeResident(newer, 40, ccGLPriority::Normal);

		residency.beginFrame(); // frame 3
		asker.markDrawn(ccGLPriority::Normal, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(older.evictRequested());
		QVERIFY(!newer.evictRequested());
	}

	void highNeverEvictsMoreRecentHigh()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation resident(residency, 1);
		ccGLMemoryReservation asker(residency, 2);
		residency.beginFrame();
		MakeResident(resident, 80, ccGLPriority::High); // drawn in the current frame
		asker.markDrawn(ccGLPriority::High, false);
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
		MakeResident(low, 30, ccGLPriority::Low);
		residency.beginFrame();
		high.markDrawn(ccGLPriority::High, false);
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
		MakeResident(low, 30, ccGLPriority::Low);
		residency.beginFrame();
		high.markDrawn(ccGLPriority::High, false);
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
		MakeResident(low, 80, ccGLPriority::Low);
		residency.beginFrame();
		high.markDrawn(ccGLPriority::High, false);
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
		MakeResident(low, 80, ccGLPriority::Low);
		residency.beginFrame();
		high.markDrawn(ccGLPriority::High, false);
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
		MakeResident(low, 40, ccGLPriority::Low);
		MakeResident(high, 40, ccGLPriority::High);
		residency.beginFrame();
		residency.budget().setLimit(50);
		residency.trimToLimit();
		QVERIFY(low.evictRequested());
		QVERIFY(!high.evictRequested()); // 80 - 40 <= 50: the Low holder is enough
	}

	void reserveNeverTargetsHolderDrawnNow()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(low, 80, ccGLPriority::Low);

		residency.beginFrame();
		low.markDrawn(ccGLPriority::Low, false); // lower level, but drawn in the current frame
		high.markDrawn(ccGLPriority::High, false);
		QVERIFY(!high.canFit(50));
		QCOMPARE(high.reserveFor(50), ccGLReserveResult::Refused);
		QVERIFY(!low.evictRequested());
	}

	void trimNeverTargetsHolderDrawnNow()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, 1);
		ccGLMemoryReservation high(residency, 2);
		residency.beginFrame();
		MakeResident(low, 40, ccGLPriority::Low);
		MakeResident(high, 40, ccGLPriority::High);

		residency.beginFrame();
		low.markDrawn(ccGLPriority::Low, false); // lowest rank, but drawn in the current frame
		residency.budget().setLimit(50);
		residency.trimToLimit();
		QVERIFY(!low.evictRequested());
		QVERIFY(high.evictRequested()); // the only holder not drawn now
	}

	void priorityChangeLetsRefusedHolderEvict()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		residency.beginFrame();
		MakeResident(a, 60, ccGLPriority::Normal);
		b.markDrawn(ccGLPriority::Normal, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);

		residency.beginFrame();
		b.markDrawn(ccGLPriority::High, false);
		QVERIFY(b.canFit(60));
		QVERIFY(!a.evictRequested()); // canFit has no side effect
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(a.evictRequested());
	}

	void focusRaisesSelectedHolder()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation b(residency, 1);
		ccGLMemoryReservation a(residency, 2);
		residency.beginFrame();
		MakeResident(b, 80, ccGLPriority::High);

		residency.beginFrame();
		QVERIFY(!residency.focusSelection());
		a.markDrawn(ccGLPriority::Normal, true);
		QCOMPARE(a.reserveFor(50), ccGLReserveResult::Refused);
		QVERIFY(!b.evictRequested());

		residency.setFocusSelection(true);
		QVERIFY(residency.focusSelection());
		QCOMPARE(a.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(b.evictRequested()); // same level, drawn less recently
	}

	void noThrashBetweenTwoVisibleHolders()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		int                   evictions = 0;

		// a draw of the holder: release when asked, ask when the bytes can fit
		auto draw = [&](ccGLMemoryReservation& r)
		{
			r.markDrawn(ccGLPriority::Normal, false);
			if (r.evictRequested())
			{
				++evictions;
				r.clear();
				return;
			}
			if (r.bytes() == 0 && r.canFit(60))
			{
				(void)r.reserveFor(60);
			}
		};

		for (int frame = 0; frame < 10; ++frame)
		{
			residency.beginFrame();
			draw(a);
			draw(b);
		}
		QVERIFY2(evictions <= 1, qPrintable(QString("%1 evictions").arg(evictions)));
		QVERIFY(residency.budget().inUse() <= residency.budget().limit());
	}

	void destroyedTargetLeavesList()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		auto                  target = std::make_unique<ccGLMemoryReservation>(residency, 1);
		ccGLMemoryReservation asker(residency, 2);
		residency.beginFrame();
		MakeResident(*target, 80, ccGLPriority::Low);

		residency.beginFrame();
		asker.markDrawn(ccGLPriority::High, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(target->evictRequested());

		target.reset(); // deleted before its release
		QCOMPARE(residency.budget().inUse(), std::uint64_t(0));
		QVERIFY(!Find(residency.snapshot(), 1));
		residency.releaseUndrawn(); // no dangling holder

		residency.beginFrame();
		asker.markDrawn(ccGLPriority::High, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(50));
	}

	void releaseUndrawnCallsOnlyUndrawnTargets()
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
		MakeResident(t1, 40, ccGLPriority::Low);
		MakeResident(t2, 40, ccGLPriority::Low);

		residency.beginFrame();
		asker.markDrawn(ccGLPriority::High, false);
		QCOMPARE(asker.reserveFor(100), ccGLReserveResult::Evicting);
		QVERIFY(t1.evictRequested());
		QVERIFY(t2.evictRequested());

		t2.markDrawn(ccGLPriority::Low, false); // drawn this frame: it gives back at its own draw
		residency.releaseUndrawn();
		QCOMPARE(calls1, 1);
		QCOMPARE(calls2, 0);
		QVERIFY(!t1.evictRequested()); // clear drops the request
		QCOMPARE(t1.bytes(), std::uint64_t(0));
		QVERIFY(t2.evictRequested());
	}

	void snapshotListsOwnerIds()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, 7);
		ccGLMemoryReservation b(residency, 0x1'0000'0001ull);
		residency.setFocusSelection(true);
		residency.beginFrame();
		a.markDrawn(ccGLPriority::Low, true);
		QCOMPARE(a.reserveFor(30), ccGLReserveResult::Taken);
		b.markDrawn(ccGLPriority::Normal, false);
		QCOMPARE(b.reserveFor(20), ccGLReserveResult::Taken);

		const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
		QCOMPARE(rows.size(), std::size_t(2));
		const ccGLMemoryResidency::HolderInfo* ra = Find(rows, 7);
		const ccGLMemoryResidency::HolderInfo* rb = Find(rows, 0x1'0000'0001ull);
		QVERIFY(ra);
		QVERIFY(rb);
		QCOMPARE(ra->bytes, std::uint64_t(30));
		QCOMPARE(ra->priority, ccGLPriority::Low);
		QCOMPARE(ra->effective, ccGLPriority::High); // selected, focus on
		QVERIFY(!ra->evictRequested);
		QCOMPARE(rb->bytes, std::uint64_t(20));
		QCOMPARE(rb->priority, ccGLPriority::Normal);
		QCOMPARE(rb->effective, ccGLPriority::Normal);
	}

	void frameCounts()
	{
		ccGLMemoryResidency residency;
		const std::uint64_t first = residency.frame();
		residency.beginFrame();
		QCOMPARE(residency.frame(), first + 1);
	}
};

QTEST_MAIN(TestGLMemoryResidency)
#include "TestGLMemoryResidency.moc"
