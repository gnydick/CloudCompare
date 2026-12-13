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
#include <ccHObject.h>

// Local
#include "ResidencyTestKeys.h"
#include "TestControl.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cstdint>
#include <memory>
#include <random>
#include <set>
#include <vector>

namespace
{
	using ResidencyTestKeys::Key;

	//! The row of the object of 'key' in the snapshot (nullptr when it is not listed)
	const ccGLMemoryResidency::HolderInfo* Find(const std::vector<ccGLMemoryResidency::HolderInfo>& rows, ccGLResidencyKey::Id key)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : rows)
		{
			if (row.key == key)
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

	//! The no-GL model of a GPU cache with buffer kinds (B-3): kind k (bit 1 << k) holds kindBytes[k] when built
	/** A draw does what a cache draw does: markDrawn (a trim request is served there), an eviction request is served, the
	    kinds of the draw are noted as asked (ccGLKindUse), one reserve of the peak (the built kinds that it does not ask
	    for stay), then the missing kinds are built; not Taken: every kind goes (all or none).
	**/
	class KindCache
	{
	  public:
		KindCache(ccGLMemoryResidency& residency, const ccGLResidencyKey& key, std::vector<std::uint64_t> kindBytes)
		    : m_use(residency)
		    , m_reservation(residency, key)
		    , m_kindBytes(std::move(kindBytes))
		    , m_built(m_kindBytes.size(), false)
		{
			m_reservation.setOnEvict([this]() { releaseAll(); });
			m_reservation.setUnused(
			    [this](bool ownAsk)
			    {
				    std::uint64_t bytes = 0;
				    for (unsigned k = 0; k < m_built.size(); ++k)
				    {
					    bytes += (m_built[k] && !(m_use.usedKinds(ownAsk) & (1u << k))) ? m_kindBytes[k] : 0;
				    }
				    return bytes;
			    },
			    [this](bool ownAsk) { trim(ownAsk); });
		}

		//! What the trim callback does for a trim target (a look-alike of a control calls it)
		void trimUnusedKinds()
		{
			trim(false);
		}

		//! One draw that asks for 'kinds' (and draws no kind of 'notThisPaint' in this paint)
		ccGLReserveResult draw(std::int64_t rank, unsigned kinds, unsigned notThisPaint = 0)
		{
			m_reservation.markDrawn(rank, false);
			if (m_reservation.evictRequested())
			{
				releaseAll();
				return ccGLReserveResult::Evicting;
			}
			m_use.noteAsk(kinds, notThisPaint);
			std::uint64_t peak = 0;
			for (unsigned k = 0; k < m_built.size(); ++k)
			{
				peak += (m_built[k] || (kinds & (1u << k))) ? m_kindBytes[k] : 0;
			}
			const ccGLReserveResult result = m_reservation.reserveFor(peak);
			if (result != ccGLReserveResult::Taken)
			{
				releaseAll();
				return result;
			}
			for (unsigned k = 0; k < m_built.size(); ++k)
			{
				if ((kinds & (1u << k)) && !m_built[k])
				{
					m_built[k] = true;
					++builds;
				}
			}
			return result;
		}

		bool built(unsigned kind) const
		{
			return m_built[kind];
		}

		ccGLMemoryReservation& reservation()
		{
			return m_reservation;
		}

		//! Builds of a kind that was not built; calls of the trim callback
		unsigned builds = 0;
		unsigned trims  = 0;

	  private:
		void trim(bool ownAsk)
		{
			++trims;
			const unsigned used = m_use.usedKinds(ownAsk);
			for (unsigned k = 0; k < m_built.size(); ++k)
			{
				m_built[k] = m_built[k] && (used & (1u << k));
			}
			QVERIFY(m_reservation.resize(builtBytes()));
		}

		std::uint64_t builtBytes() const
		{
			std::uint64_t bytes = 0;
			for (unsigned k = 0; k < m_built.size(); ++k)
			{
				bytes += m_built[k] ? m_kindBytes[k] : 0;
			}
			return bytes;
		}

		void releaseAll()
		{
			m_built.assign(m_built.size(), false);
			m_reservation.clear();
		}

		ccGLKindUse                m_use; // before the reservation: its callbacks read it
		ccGLMemoryReservation      m_reservation;
		std::vector<std::uint64_t> m_kindBytes;
		std::vector<bool>          m_built;
	};

	constexpr unsigned KindA = 0;
	constexpr unsigned KindB = 1;
	constexpr unsigned KindC = 2;
	constexpr unsigned BitA  = 1u << KindA;
	constexpr unsigned BitB  = 1u << KindB;
	constexpr unsigned BitC  = 1u << KindC;

	//! The rows of a test of one paint of the objects A, B and C: a row per draw order (#147)
	void AddDrawOrders()
	{
		QTest::addColumn<QByteArray>("order");
		for (const char* const order : {"ABC", "ACB", "BAC", "BCA", "CAB", "CBA"})
		{
			QTest::newRow(order) << QByteArray(order);
		}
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
		ccGLMemoryReservation a(residency, Key(1));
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
		ccGLMemoryReservation r2(residency, Key(1));
		ccGLMemoryReservation r3(residency, Key(2));
		ccGLMemoryReservation asker(residency, Key(3));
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
		ccGLMemoryReservation resident(residency, Key(1));
		ccGLMemoryReservation asker(residency, Key(2));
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
		ccGLMemoryReservation low(residency, Key(1));
		ccGLMemoryReservation high(residency, Key(2));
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
		ccGLMemoryReservation low(residency, Key(1));
		ccGLMemoryReservation high(residency, Key(2));
		residency.beginFrame();
		MakeResident(low, 30, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(150), ccGLReserveResult::Refused);
		const ccGLMemoryResidency::HolderInfo* row = Find(residency.snapshot(), Key(2));
		QVERIFY(row);
		QCOMPARE(row->refusedBytes, std::uint64_t(150));
		QCOMPARE(row->bytes, std::uint64_t(0));

		residency.budget().setLimit(200);
		QCOMPARE(high.reserveFor(150), ccGLReserveResult::Taken);
		const std::vector<ccGLMemoryResidency::HolderInfo> after = residency.snapshot();
		row                                                      = Find(after, Key(2));
		QVERIFY(row);
		QCOMPARE(row->refusedBytes, std::uint64_t(0));
		QCOMPARE(row->bytes, std::uint64_t(150));
	}

	void evictingRecordsWantedBytes()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(1));
		ccGLMemoryReservation high(residency, Key(2));
		residency.beginFrame();
		MakeResident(low, 80, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(50), ccGLReserveResult::Evicting);
		// not resident in this frame: the panel shows it as drawn from RAM
		const ccGLMemoryResidency::HolderInfo* row = Find(residency.snapshot(), Key(2));
		QVERIFY(row);
		QCOMPARE(row->refusedBytes, std::uint64_t(50));
		QCOMPARE(row->bytes, std::uint64_t(0));
	}

	void beginFrameDropsRequests()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(1));
		ccGLMemoryReservation high(residency, Key(2));
		residency.beginFrame();
		MakeResident(low, 80, 5);
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(low.evictRequested()); // positive control: named in this frame
		QVERIFY(Find(residency.snapshot(), Key(1))->evictRequested);

		residency.beginFrame();
		QVERIFY(!low.evictRequested()); // a stale request never makes a target release for nothing
		QVERIFY(!Find(residency.snapshot(), Key(1))->evictRequested);
		QCOMPARE(low.bytes(), std::uint64_t(80)); // the bytes stay held
	}

	void lowerLimitTrimsByRank()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(1));
		ccGLMemoryReservation high(residency, Key(2));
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
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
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
		ccGLMemoryReservation b(residency, Key(1));
		ccGLMemoryReservation a(residency, Key(2));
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
			ccGLMemoryReservation a(residency, Key(1));
			ccGLMemoryReservation b(residency, Key(2));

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
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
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

	//! Two views paint in turn (#112 Ruling 16): the paints of view B do not end a claim made in view A
	void claimSurvivesPaintsOfOtherView()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation high(residency, Key(1));
		ccGLMemoryReservation low(residency, Key(2));

		// A: L draws first and holds; H asks, L is the target and gives back at the end of the paint
		residency.beginFrame(ViewA);
		MakeResident(low, 60, 2);
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(low.evictRequested());
		low.clear();

		for (int round = 0; round < 3; ++round)
		{
			residency.beginFrame(ViewB); // B draws neither holder
			residency.beginFrame(ViewA);
			low.markDrawn(2, false); // L draws first again
			QVERIFY2(!low.canFit(60), qPrintable(QString("round %1").arg(round)));
			if (round == 0)
			{
				QCOMPARE(low.reserveFor(60), ccGLReserveResult::Refused);
			}
			high.markDrawn(1, false);
			QCOMPARE(high.reserveFor(60), ccGLReserveResult::Taken);
			QCOMPARE(high.bytes(), std::uint64_t(60));
			QCOMPARE(low.bytes(), std::uint64_t(0));
		}
	}

	//! A paint of the asker's own view in which it does not draw ends its claim (an asker that stops drawing)
	void claimEndsAfterPaintOfItsViewWithoutAsker()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation high(residency, Key(1));
		ccGLMemoryReservation low(residency, Key(2));
		residency.beginFrame(ViewA);
		MakeResident(low, 60, 2);
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		low.clear();

		residency.beginFrame(ViewB);
		residency.beginFrame(ViewA); // H is hidden: it does not draw in this paint of A
		low.markDrawn(2, false);
		QVERIFY(!low.canFit(60)); // the claim holds until the end of this paint
		residency.beginFrame(ViewA);
		low.markDrawn(2, false);
		QVERIFY(low.canFit(60));
		QCOMPARE(low.reserveFor(60), ccGLReserveResult::Taken);
	}

	//! The asker's own next draw in a later frame ends its claim; its reserve then takes the bytes or asks again
	void claimEndsAtAskersNextDraw()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation high(residency, Key(1));
		ccGLMemoryReservation low(residency, Key(2));
		residency.beginFrame(ViewA);
		MakeResident(low, 60, 2);
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		low.clear();

		// H draws in B and asks for nothing (it needs no buffer there): its claim ends
		residency.beginFrame(ViewB);
		high.markDrawn(1, false);
		low.markDrawn(2, false);
		QVERIFY(low.canFit(60));

		// positive control: in the frame of the Evicting reserve, a second draw of H (the other stereo eye) keeps the claim
		ccGLMemoryReservation other(residency, Key(3));
		residency.beginFrame(ViewA);
		MakeResident(other, 60, 3);
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		other.clear();
		high.markDrawn(1, false);
		low.markDrawn(2, false);
		QVERIFY(!low.canFit(60));
	}

	//! A claim of a view that never paints again ends after ClaimExpiryFrames frames
	void claimExpiresAfterBound()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation high(residency, Key(1));
		ccGLMemoryReservation low(residency, Key(2));
		residency.beginFrame(ViewA);
		MakeResident(low, 60, 2);
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		low.clear();
		const std::uint64_t claimFrame = residency.frame();

		// view A is closed: only B paints
		while (residency.frame() < claimFrame + ccGLMemoryResidency::ClaimExpiryFrames - 1)
		{
			residency.beginFrame(ViewB);
			low.markDrawn(2, false);
			QVERIFY2(!low.canFit(60), qPrintable(QString("frame %1").arg(residency.frame() - claimFrame)));
		}
		residency.beginFrame(ViewB);
		low.markDrawn(2, false);
		QVERIFY(low.canFit(60));
	}

	void claimCoversFullBytesWhenAskerReleases()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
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
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		ccGLMemoryReservation c(residency, Key(3));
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
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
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
		ccGLMemoryReservation t1(residency, Key(1));
		ccGLMemoryReservation t2(residency, Key(2));
		ccGLMemoryReservation asker(residency, Key(3));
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
		auto                  target = std::make_unique<ccGLMemoryReservation>(residency, Key(1));
		ccGLMemoryReservation asker(residency, Key(2));
		residency.beginFrame();
		MakeResident(*target, 80, 5);

		residency.beginFrame();
		asker.markDrawn(1, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(target->evictRequested());

		target.reset(); // deleted before its release
		QCOMPARE(residency.budget().inUse(), std::uint64_t(0));
		QVERIFY(!Find(residency.snapshot(), Key(1)));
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
		ccGLMemoryReservation r(residency, Key(1));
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
		ccGLMemoryReservation small(residency, Key(10));
		ccGLMemoryReservation large(residency, Key(20));
		QVERIFY(!residency.rankTakenByOther(3, Key(20))); // no holder has a rank before its first draw
		small.markDrawn(3, false);
		large.markDrawn(3, false);
		QVERIFY(residency.rankTakenByOther(3, Key(20)));
		QVERIFY(!residency.rankTakenByOther(3, Key(10))); // the smaller owner keeps it
		QVERIFY(!residency.rankTakenByOther(4, Key(20)));
	}

	//! The rank index (#112 Ruling 17) follows a new rank, a new owner ID, setRankOf and the destruction of a holder
	void rankIndexFollowsHolders()
	{
		ccGLMemoryResidency residency;
		auto                first  = std::make_unique<ccGLMemoryReservation>(residency, Key(10));
		auto                second = std::make_unique<ccGLMemoryReservation>(residency, Key(10)); // same object
		first->markDrawn(3, false);
		second->markDrawn(3, false);
		QVERIFY(residency.rankTakenByOther(3, Key(20)));

		// one holder of the object leaves: the other still has the rank
		second.reset();
		QVERIFY(residency.rankTakenByOther(3, Key(20)));

		// a new owner ID (setUniqueID): the rank moves with it
		first->setKey(Key(30));
		QVERIFY(!residency.rankTakenByOther(3, Key(20)));
		QVERIFY(residency.rankTakenByOther(3, Key(40)));

		// a new rank at a draw
		first->markDrawn(4, false);
		QVERIFY(!residency.rankTakenByOther(3, Key(40)));
		QVERIFY(residency.rankTakenByOther(4, Key(40)));

		// a rank written by the owner side
		residency.setRankOf(Key(30), 7);
		QVERIFY(!residency.rankTakenByOther(4, Key(40)));
		QVERIFY(residency.rankTakenByOther(7, Key(40)));

		// the last holder leaves
		first.reset();
		QVERIFY(!residency.rankTakenByOther(7, Key(40)));

		// a holder that never drew is not in the index
		ccGLMemoryReservation idle(residency, Key(1));
		idle.setKey(Key(2));
		QVERIFY(!residency.rankTakenByOther(ccGLMemoryResidency::RankUnset, Key(40)));
	}

	void snapshotListsOwnerIds()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(7));
		ccGLMemoryReservation b(residency, Key(8));
		residency.setFocusSelection(true);
		residency.beginFrame();
		a.markDrawn(3, true);
		QCOMPARE(a.reserveFor(30), ccGLReserveResult::Taken);
		b.markDrawn(1, false);
		QCOMPARE(b.reserveFor(20), ccGLReserveResult::Taken);

		const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
		QCOMPARE(rows.size(), std::size_t(2));
		const ccGLMemoryResidency::HolderInfo* ra = Find(rows, Key(7));
		const ccGLMemoryResidency::HolderInfo* rb = Find(rows, Key(8));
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
		ccGLMemoryReservation cache(residency, Key(1));
		ccGLMemoryReservation vbos(residency, Key(1));
		ccGLMemoryReservation other(residency, Key(2));
		ccGLMemoryReservation asker(residency, Key(3));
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
		ccGLMemoryReservation cache(residency, Key(1));
		ccGLMemoryReservation vbos(residency, Key(1));
		ccGLMemoryReservation other(residency, Key(2));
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

	//! A holder with no key of an object is an object of its own (#267): the residency gives it a new key, never 0.
	//! So two such holders are two objects: each has its own entry, and the release of one keeps the bytes of the other.
	//! Control "holders-of-one-key" (#274): two holders made with one key, which are one object on purpose.
	void holdersWithTheirOwnKeysAreTwoObjects()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		const bool                             oneKey = TestControl::Is("holders-of-one-key");
		const ccGLResidencyKey                 shared = ccGLMemoryResidency::NewKey();
		std::unique_ptr<ccGLMemoryReservation> a(oneKey ? new ccGLMemoryReservation(residency, shared) : new ccGLMemoryReservation(residency));
		std::unique_ptr<ccGLMemoryReservation> b(oneKey ? new ccGLMemoryReservation(residency, shared) : new ccGLMemoryReservation(residency));
		a->setOnEvict([&]() { a->clear(); });
		b->setOnEvict([&]() { b->clear(); });
		residency.beginFrame();
		MakeResident(*a, 20, 3);
		MakeResident(*b, 30, 4);

		QVERIFY(a->key().value() != 0);
		QVERIFY(b->key().value() != 0);
		QVERIFY2(!(a->key() == b->key()), "two holders with no key of an object have one key");
		QCOMPARE(residency.owners().size(), std::size_t(2));
		QCOMPARE(residency.bytesOf(a->key()), std::uint64_t(20));
		QCOMPARE(residency.bytesOf(b->key()), std::uint64_t(30));

		residency.evictOwnerNow(a->key());
		QCOMPARE(a->bytes(), std::uint64_t(0)); // positive control: the release ran
		QCOMPARE(b->bytes(), std::uint64_t(30));
		QVERIFY(!b->evictRequested());
	}

	//! Each object has its own key of the residency, whatever its unique ID (#267): two objects made with the unique ID 0
	//! (as the helpers of the clip box) and a copy of an object have three keys.
	//! Control "objects-are-one" (#274): one object under two names, which has one key.
	void objectsWithOneUniqueIDHaveTheirOwnKeys()
	{
		ccHObject        first("first", 0);
		ccHObject        another("second", 0);
		const ccHObject& second = TestControl::Is("objects-are-one") ? first : another;
		const ccHObject  copy(first);
		// the fixture: one unique ID for the two objects
		QCOMPARE(first.getUniqueID(), 0u);
		QCOMPARE(second.getUniqueID(), 0u);

		QVERIFY(first.glResidencyKey().id().value() != 0);
		QVERIFY2(!(first.glResidencyKey().id() == second.glResidencyKey().id()), "two objects with one unique ID have one key of the residency");
		QVERIFY2(!(copy.glResidencyKey().id() == first.glResidencyKey().id()), "the copy of an object has the key of its source");
		// the key of an object stays: a new unique ID changes nothing
		const ccGLResidencyKey::Id before = another.glResidencyKey();
		another.setUniqueID(first.getUniqueID() + 12345);
		QVERIFY(another.glResidencyKey().id() == before);

		// a holder of each object: two objects of the residency
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation ofFirst(residency, first.glResidencyKey());
		ccGLMemoryReservation ofSecond(residency, second.glResidencyKey());
		QVERIFY(ofFirst.resize(10));
		QVERIFY(ofSecond.resize(20));
		QCOMPARE(residency.bytesOf(first.glResidencyKey()), std::uint64_t(10));
		QCOMPARE(residency.bytesOf(second.glResidencyKey()), std::uint64_t(20));
	}

	void evictOwnerNowReleasesEveryHolder()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(1));
		ccGLMemoryReservation other(residency, Key(2));
		int                   calls = 0;
		a.setOnEvict([&]() { ++calls; a.clear(); });
		b.setOnEvict([&]() { ++calls; b.clear(); });
		other.setOnEvict([&]() { ++calls; other.clear(); });
		residency.beginFrame();
		MakeResident(a, 20, 3);
		MakeResident(b, 20, 3);
		MakeResident(other, 20, 2);
		QCOMPARE(residency.bytesOf(Key(1)), std::uint64_t(40));

		residency.evictOwnerNow(Key(1));
		QCOMPARE(calls, 2);
		QCOMPARE(residency.bytesOf(Key(1)), std::uint64_t(0));
		QCOMPARE(other.bytes(), std::uint64_t(20));
		QVERIFY(!other.evictRequested());
		QCOMPARE(residency.budget().inUse(), std::uint64_t(20));
	}

	void reserveTogetherTakesOnceForAll()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation v(residency, Key(1));
		ccGLMemoryReservation i(residency, Key(1));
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
		ccGLMemoryReservation high(residency, Key(2));
		ccGLMemoryReservation v(residency, Key(1));
		ccGLMemoryReservation i(residency, Key(1));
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
		QCOMPARE(Find(residency.snapshot(), Key(1))->refusedBytes, std::uint64_t(60)); // the first holder records the object
	}

	void reserveTogetherEvictingClaimsTotal()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(3));
		ccGLMemoryReservation v(residency, Key(1));
		ccGLMemoryReservation i(residency, Key(1));
		ccGLMemoryReservation middle(residency, Key(4));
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

	//! The outcome of a holder (#112 panel reason): one value, set by the draws
	void outcomeFollowsTheDraws()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(3));
		ccGLMemoryReservation high(residency, Key(1));
		QCOMPARE(low.outcome(), ccGLHolderOutcome::NotDrawn);

		residency.beginFrame();
		low.markDrawn(9, false);
		QCOMPARE(low.outcome(), ccGLHolderOutcome::Drawn); // drawn, nothing asked yet
		QCOMPARE(low.reserveFor(60), ccGLReserveResult::Taken);
		QCOMPARE(low.outcome(), ccGLHolderOutcome::Held);

		// refused, then taken: the outcome follows the last ask
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(200), ccGLReserveResult::Refused);
		QCOMPARE(high.outcome(), ccGLHolderOutcome::OverBudget);

		// evicting: the asker is over budget, and the target that gives back on the request too
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		QCOMPARE(high.outcome(), ccGLHolderOutcome::OverBudget);
		QVERIFY(low.evictRequested());
		low.clear();
		QCOMPARE(low.outcome(), ccGLHolderOutcome::OverBudget);

		// a release with no request (a data change) keeps the outcome
		residency.beginFrame();
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Taken);
		QCOMPARE(high.outcome(), ccGLHolderOutcome::Held);
		high.markAllocationFailed();
		high.clear();
		QCOMPARE(high.outcome(), ccGLHolderOutcome::GpuError);
		QCOMPARE(high.reserveFor(10), ccGLReserveResult::Taken);
		QCOMPARE(high.outcome(), ccGLHolderOutcome::Held);
		high.clear();
		high.markNoFastPath();
		QCOMPARE(high.outcome(), ccGLHolderOutcome::NoFastPath);
		QVERIFY(high.outcomeStamp() > low.outcomeStamp()); // a later event, a larger stamp
	}

	//! The latest event of the holders of one object gives its outcome (Task 8 fix round 1, M2): a stale GpuError of one
	//! holder does not hide a later refusal of another, and a later no-buffer draw replaces both
	void ownersTakeTheLatestEvent()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation cache(residency, Key(7));
		ccGLMemoryReservation vbos(residency, Key(7));
		residency.beginFrame();
		cache.markDrawn(4, false);
		vbos.markDrawn(4, false);
		QCOMPARE(residency.owners().at(Key(7)).outcome, ccGLHolderOutcome::Drawn); // drawn, no event yet

		cache.markAllocationFailed();
		QCOMPARE(residency.owners().at(Key(7)).outcome, ccGLHolderOutcome::GpuError);
		QCOMPARE(vbos.reserveFor(200), ccGLReserveResult::Refused); // later
		QCOMPARE(residency.owners().at(Key(7)).outcome, ccGLHolderOutcome::OverBudget);
		vbos.markNoFastPath(); // later still
		QCOMPARE(residency.owners().at(Key(7)).outcome, ccGLHolderOutcome::NoFastPath);
		cache.markAllocationFailed(); // the latest again
		QCOMPARE(residency.owners().at(Key(7)).outcome, ccGLHolderOutcome::GpuError);
	}

	//! owners() folds the holders of one owner: their bytes, the smallest rank, the outcome of the latest event
	void ownersFoldTheHolders()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(7));
		ccGLMemoryReservation b(residency, Key(7));
		ccGLMemoryReservation c(residency, Key(8));
		residency.beginFrame();
		MakeResident(a, 30, 4);
		b.markDrawn(4, false);
		b.markAllocationFailed();
		c.markDrawn(5, false);

		const std::map<ccGLResidencyKey::Id, ccGLMemoryResidency::OwnerInfo> owners = residency.owners();
		QCOMPARE(owners.size(), std::size_t(2));
		QCOMPARE(owners.at(Key(7)).bytes, std::uint64_t(30));
		QCOMPARE(owners.at(Key(7)).rank, std::int64_t(4));
		QCOMPARE(owners.at(Key(7)).outcome, ccGLHolderOutcome::GpuError);
		QCOMPARE(owners.at(Key(8)).outcome, ccGLHolderOutcome::Drawn);
	}

	//! settlingIn: an open claim of the view, or an open eviction request, leaves work for a later paint
	void settlingWhileClaimOrRequestIsOpen()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(3));
		ccGLMemoryReservation high(residency, Key(1));
		residency.beginFrame(ViewA);
		MakeResident(low, 60, 9);
		QVERIFY(!residency.settlingIn(ViewA)); // positive control: nothing is open

		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(residency.settlingIn(ViewA)); // the request and the claim
		low.clear();
		QVERIFY(residency.settlingIn(ViewA)); // the claim of view A
		QVERIFY(!residency.settlingIn(ViewB)); // not a claim of view B

		// the next paint of A: the asker takes the bytes, nothing is open
		residency.beginFrame(ViewA);
		high.markDrawn(1, false);
		QCOMPARE(high.reserveFor(60), ccGLReserveResult::Taken);
		QVERIFY(!residency.settlingIn(ViewA));
	}

	//! The holders of one owner follow an owner change (#116: the owner index)
	void ownerIndexFollowsOwnerChange()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation h(residency, Key(1));
		residency.beginFrame();
		MakeResident(h, 40, 5);
		QCOMPARE(residency.bytesOf(Key(1)), std::uint64_t(40)); // positive control: the old owner holds the bytes

		h.setKey(Key(2));
		QCOMPARE(residency.bytesOf(Key(1)), std::uint64_t(0));
		QCOMPARE(residency.bytesOf(Key(2)), std::uint64_t(40));

		// the other reads for one owner follow too
		residency.setRankOf(Key(1), 7);
		QCOMPARE(residency.snapshot().front().rank, std::int64_t(5));
		residency.setRankOf(Key(2), 8);
		QCOMPARE(residency.snapshot().front().rank, std::int64_t(8));
		residency.evictOwnerNow(Key(1));
		QVERIFY(!h.evictRequested());
		residency.evictOwnerNow(Key(2));
		QVERIFY(h.evictRequested());
	}

	//! A destroyed holder leaves its owner's holders (#116)
	void ownerIndexDropsDestroyedHolder()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation kept(residency, Key(1));
		auto                  gone = std::make_unique<ccGLMemoryReservation>(residency, Key(1));
		residency.beginFrame();
		MakeResident(kept, 30, 5);
		MakeResident(*gone, 20, 5);
		QCOMPARE(residency.bytesOf(Key(1)), std::uint64_t(50)); // positive control: both count

		gone.reset();
		QCOMPARE(residency.bytesOf(Key(1)), std::uint64_t(30));
	}

	//! setRankOf gives the rank to every holder of the owner, and to no other (#116)
	void setRankOfReachesEveryHolderOfOwner()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(1));
		ccGLMemoryReservation c(residency, Key(1));
		ccGLMemoryReservation other(residency, Key(2));
		residency.beginFrame();
		a.markDrawn(5, false);
		b.markDrawn(5, false);
		c.markDrawn(5, false);
		other.markDrawn(6, false);

		residency.setRankOf(Key(1), 3);
		int ownerRows = 0;
		for (const ccGLMemoryResidency::HolderInfo& row : residency.snapshot())
		{
			if (row.key == Key(1))
			{
				QCOMPARE(row.rank, std::int64_t(3));
				++ownerRows;
			}
			else
			{
				QCOMPARE(row.rank, std::int64_t(6));
			}
		}
		QCOMPARE(ownerRows, 3);
		QVERIFY(!residency.rankTakenByOther(5, Key(2))); // the rank index follows: no holder keeps rank 5
		QVERIFY(residency.rankTakenByOther(3, Key(2)));
	}

	//! A hidden holder of a better rank is a target of a shown asker (B-2, #120)
	void hiddenBetterRankIsTargetOfShownAsker()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));

		residency.beginFrame(View);
		MakeResident(a, 60, 1);
		residency.endFrame();
		QVERIFY(a.shown()); // positive control: drawn in the paint that ends

		// a paint of the view in which A does not draw: A is hidden from its end on
		residency.beginFrame(View);
		residency.endFrame();
		QVERIFY(!a.shown());
		const ccGLMemoryResidency::HolderInfo* row = Find(residency.snapshot(), Key(1));
		QVERIFY(row && !row->shown);

		residency.beginFrame(View);
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(a.evictRequested());
		QCOMPARE(a.bytes(), std::uint64_t(60)); // nothing is released at the ask
	}

	//! A holder of a better rank drawn in every paint is never a target, whatever the draw order (B-2, #120)
	void shownBetterRankIsNotTarget()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));

		residency.beginFrame(View);
		MakeResident(a, 60, 1);
		residency.endFrame();
		for (int paint = 0; paint < 3; ++paint)
		{
			residency.beginFrame(View);
			const bool askerFirst = (paint % 2 == 0);
			if (!askerFirst)
			{
				a.markDrawn(1, false);
			}
			b.markDrawn(5, false);
			QVERIFY2(b.reserveFor(60) == ccGLReserveResult::Refused, qPrintable(QString("paint %1").arg(paint)));
			QVERIFY(!a.evictRequested());
			if (askerFirst)
			{
				a.markDrawn(1, false);
			}
			residency.endFrame();
			QVERIFY(a.shown());
			QCOMPARE(a.bytes(), std::uint64_t(60));
		}
	}

	//! A hidden holder keeps its bytes while the free room fits the asker (owner: not released at once)
	void hiddenKeepsBytesWithRoomFree()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		a.setOnEvict([&a]() { a.clear(); }); // as a cache does: a request is served at the end of the paint

		// each paint ends as the window ends it: endFrame, then releaseRequested
		residency.beginFrame(View);
		MakeResident(a, 40, 1);
		residency.endFrame();
		residency.releaseRequested();
		residency.beginFrame(View);
		residency.endFrame();
		residency.releaseRequested();
		QVERIFY(!a.shown());
		QCOMPARE(a.bytes(), std::uint64_t(40)); // hidden is not released at once

		residency.beginFrame(View);
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(40), ccGLReserveResult::Taken);
		QVERIFY(!a.evictRequested());
		residency.endFrame();
		residency.releaseRequested();
		QCOMPARE(a.bytes(), std::uint64_t(40));
		QCOMPARE(b.bytes(), std::uint64_t(40));
	}

	//! A holder drawn in one of two views stays shown through the paints of the other view, in both paint orders
	void drawnInOneOfTwoViewsStaysShown()
	{
		constexpr std::uintptr_t View1 = 1;
		constexpr std::uintptr_t View2 = 2;
		for (const bool view1First : {true, false})
		{
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation a(residency, Key(1));
			bool                  drawn = false;
			for (int paint = 0; paint < 6; ++paint)
			{
				const bool inView1 = ((paint % 2 == 0) == view1First);
				residency.beginFrame(inView1 ? View1 : View2);
				if (inView1)
				{
					a.markDrawn(1, false);
					drawn = true;
				}
				residency.endFrame();
				QVERIFY2(a.shown() == drawn, qPrintable(QString("view 1 first %1, paint %2").arg(view1First).arg(paint)));
			}
		}
	}

	//! A holder drawn only in a view that never paints again is hidden after ClaimExpiryFrames paints of other views
	void viewThatNeverPaintsExpires()
	{
		constexpr std::uintptr_t View1 = 1;
		constexpr std::uintptr_t View2 = 2;
		ccGLMemoryResidency      residency;
		ccGLMemoryReservation    a(residency, Key(1));
		residency.beginFrame(View1);
		a.markDrawn(1, false);
		residency.endFrame();
		for (std::uint64_t paint = 1; paint <= ccGLMemoryResidency::ClaimExpiryFrames; ++paint)
		{
			residency.beginFrame(View2);
			residency.endFrame();
			QVERIFY2(a.shown() == (paint < ccGLMemoryResidency::ClaimExpiryFrames), qPrintable(QString("paint %1").arg(paint)));
		}
	}

	//! A picking draw (a markDrawn with no beginFrame before it) keeps the holder shown
	void pickingDrawKeepsShown()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		ccGLMemoryReservation    a(residency, Key(1));
		residency.beginFrame(View);
		a.markDrawn(1, false);
		residency.endFrame();
		a.markDrawn(1, false); // the picking draw: no residency frame
		QVERIFY(a.shown());
		// the next paint of the view draws it again: still shown at its end
		residency.beginFrame(View);
		a.markDrawn(1, false);
		residency.endFrame();
		QVERIFY(a.shown());
	}

	//! Shown is a fact of the object (owner ruling: a family stays in VRAM together): one holder of the owner drawn in
	//! the paint keeps every holder of the owner shown, so a hidden holder with bytes does not make the family a target
	void familyWithShownHolderIsNotTarget()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation parentIndexes(residency, Key(1)); // the parent mesh: hidden after the first paint
		ccGLMemoryReservation sub(residency, Key(1));           // a sub-mesh: drawn in every paint
		ccGLMemoryReservation asker(residency, Key(2));

		residency.beginFrame(View);
		MakeResident(parentIndexes, 30, 1);
		MakeResident(sub, 30, 1);
		residency.endFrame();

		residency.beginFrame(View);
		sub.markDrawn(1, false);
		residency.endFrame();
		QVERIFY(parentIndexes.shown()); // the object is shown
		const ccGLMemoryResidency::HolderInfo* row = Find(residency.snapshot(), Key(1));
		QVERIFY(row && row->shown);

		residency.beginFrame(View);
		asker.markDrawn(5, false);
		QCOMPARE(asker.reserveFor(60), ccGLReserveResult::Refused);
		QVERIFY(!parentIndexes.evictRequested());
		QVERIFY(!sub.evictRequested());
		sub.markDrawn(1, false);
		residency.endFrame();

		// positive control: a paint with no holder of the family drawn hides the object; then it is a whole target
		residency.beginFrame(View);
		asker.markDrawn(5, false);
		residency.endFrame();
		QVERIFY(!sub.shown() && !parentIndexes.shown());
		residency.beginFrame(View);
		asker.markDrawn(5, false);
		QCOMPARE(asker.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(parentIndexes.evictRequested());
		QVERIFY(sub.evictRequested());
	}

	//! endFrame asks one more paint of the view when an object with bytes becomes hidden while an asker of that view
	//! was refused (in this frame or the last ClaimExpiryFrames frames); else not
	void endFrameAsksPaintWhenHiddenCanGiveWay()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));

		residency.beginFrame(View);
		MakeResident(a, 60, 1);
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);
		QVERIFY(!residency.endFrame()); // A drew: nothing became hidden

		// A is hidden: it holds bytes and B was refused in this view
		residency.beginFrame(View);
		b.markDrawn(5, false);
		QVERIFY(residency.endFrame());
		// once: A is already hidden at the next end of paint
		residency.beginFrame(View);
		b.markDrawn(5, false);
		QVERIFY(!residency.endFrame());
	}

	//! No paint is asked when the hidden object holds no bytes, or when no asker of that view was refused
	void endFrameAsksNoPaintWithoutRefusedAsker()
	{
		constexpr std::uintptr_t View  = 1;
		constexpr std::uintptr_t Other = 2;
		{
			// a refused asker of another view only
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation a(residency, Key(1));
			ccGLMemoryReservation b(residency, Key(2));
			residency.beginFrame(Other);
			b.markDrawn(5, false);
			residency.beginFrame(View);
			MakeResident(a, 60, 1);
			residency.endFrame();
			residency.beginFrame(Other);
			b.markDrawn(5, false);
			QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);
			residency.endFrame();
			residency.beginFrame(View);
			QVERIFY(!residency.endFrame()); // A becomes hidden in View; the refused asker is of Other
		}
		{
			// the hidden object holds no bytes
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation a(residency, Key(1));
			ccGLMemoryReservation b(residency, Key(2));
			ccGLMemoryReservation c(residency, Key(3));
			residency.beginFrame(View);
			a.markDrawn(1, false);
			MakeResident(c, 60, 2);
			b.markDrawn(5, false);
			QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);
			QVERIFY(!residency.endFrame());
			residency.beginFrame(View);
			b.markDrawn(5, false);
			c.markDrawn(2, false);
			QVERIFY(!residency.endFrame()); // A is hidden, with no bytes
		}
		{
			// the refused asker did not draw in this paint (fix round 1: the asker of the paint, not the age of the refusal)
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation a(residency, Key(1));
			ccGLMemoryReservation b(residency, Key(2));
			residency.beginFrame(View);
			MakeResident(a, 60, 1);
			b.markDrawn(5, false);
			QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);
			residency.endFrame();
			residency.beginFrame(View);
			QVERIFY(!residency.endFrame()); // A becomes hidden; B did not draw in this paint
		}
	}

	//! A hide asks for the paint however old the refusal is: the refused asker drew in this paint (fix round 1, I-1)
	void hideLongAfterRefusalAsksPaint()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		residency.beginFrame(View);
		MakeResident(a, 60, 1);
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Refused);
		QVERIFY(!residency.endFrame());
		// more than ClaimExpiryFrames paints: both draw, B asks nothing (its budget mark holds, as a cache does)
		for (std::uint64_t i = 0; i < ccGLMemoryResidency::ClaimExpiryFrames + 6; ++i)
		{
			residency.beginFrame(View);
			a.markDrawn(1, false);
			b.markDrawn(5, false);
			QVERIFY(!residency.endFrame());
		}
		residency.beginFrame(View);
		b.markDrawn(5, false);
		QVERIFY(residency.endFrame()); // A became hidden, B drew in this paint and is still refused
	}

	//! A holder that gave back its bytes on a request, and asks nothing since (a budget mark holds: canFit only), is a
	//! holder without room: a hide asks for the paint for it too (fix round 1, I-1; it has no refused bytes)
	void hideAsksPaintForEvictedHolder()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		residency.beginFrame(View);
		MakeResident(b, 60, 5);
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Evicting);
		b.clear(); // B gives back its bytes on the request
		QVERIFY(!residency.endFrame());
		residency.beginFrame(View);
		a.markDrawn(1, false);
		QCOMPARE(a.reserveFor(60), ccGLReserveResult::Taken);
		b.markDrawn(5, false);
		QVERIFY(!residency.endFrame());
		QCOMPARE(b.outcome(), ccGLHolderOutcome::OverBudget); // positive control: without room, no refused bytes
		QCOMPARE(Find(residency.snapshot(), Key(2))->refusedBytes, std::uint64_t(0));

		residency.beginFrame(View);
		b.markDrawn(5, false); // A is hidden in this paint
		QVERIFY(residency.endFrame());
	}

	//! An object shown again in the paint in which an asker names it only because it is hidden keeps its bytes, and
	//! the asker's claim ends: both draw orders give the same result (fix round 1, I-2)
	void shownAgainInAskPaintKeepsBytesInBothOrders()
	{
		constexpr std::uintptr_t View = 1;
		for (const bool askerFirst : {true, false})
		{
			const QString       label = QString("asker first %1").arg(askerFirst);
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation a(residency, Key(1));
			ccGLMemoryReservation b(residency, Key(2));
			a.setOnEvict([&a]() { a.clear(); });

			residency.beginFrame(View);
			MakeResident(a, 60, 1);
			residency.endFrame();
			residency.beginFrame(View);
			residency.endFrame();
			QVERIFY2(!a.shown(), qPrintable(label)); // A is hidden

			// the paint in which A is shown again, and B asks
			residency.beginFrame(View);
			if (askerFirst)
			{
				b.markDrawn(5, false);
				QVERIFY2(b.reserveFor(60) == ccGLReserveResult::Evicting, qPrintable(label)); // positive control
				QVERIFY2(a.evictRequested(), qPrintable(label));
				a.markDrawn(1, false); // shown again: the request and the claim end
			}
			else
			{
				a.markDrawn(1, false);
				b.markDrawn(5, false);
				QVERIFY2(b.reserveFor(60) == ccGLReserveResult::Refused, qPrintable(label));
			}
			QVERIFY2(!a.evictRequested(), qPrintable(label));
			QVERIFY2(!residency.settlingIn(View), qPrintable(label)); // no claim, no request is open
			QVERIFY2(b.fitsNow(0) && !b.canFit(60), qPrintable(label)); // the room of A is not kept for B
			residency.endFrame();
			residency.releaseRequested();
			QVERIFY2(a.bytes() == 60, qPrintable(label));
			QVERIFY2(b.bytes() == 0, qPrintable(label));

			// the next paint: the same in both orders
			residency.beginFrame(View);
			a.markDrawn(1, false);
			b.markDrawn(5, false);
			QVERIFY2(b.reserveFor(60) == ccGLReserveResult::Refused, qPrintable(label));
		}
	}

	//! A hidden object that would be a target also when shown (a worse rank) stays a target when it draws again
	void shownAgainWorseRankStaysTarget()
	{
		constexpr std::uintptr_t View = 1;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		residency.beginFrame(View);
		MakeResident(a, 60, 9);
		residency.endFrame();
		residency.beginFrame(View);
		residency.endFrame();
		QVERIFY(!a.shown());
		residency.beginFrame(View);
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Evicting);
		a.markDrawn(9, false);
		QVERIFY(a.evictRequested()); // its rank alone makes it a target of B
		QVERIFY(residency.settlingIn(View));
	}

	//! An ask that names a hidden object and a shown one ends as a whole when the hidden object is shown again in that
	//! paint: the shown object keeps its bytes (#147). A row per draw order of the paint.
	//! Row BCA is a pin of accepted behaviour, not coverage of the #147 fault: accepted by the owner 2026-12-12, (a):
	//! in this draw order C gives back at its own draw (it draws after the ask, before A is shown again).
	//! The user path: A (rank 1) and C (rank 9) are resident; the user hides A, which keeps its bytes; then one step
	//! (key V on A and B) shows A again and shows B (rank 5), which has no bytes. B needs the room of A and of C.
	//! Control "ask-outlives-its-hidden-target" (#274): the look-alike gives back the bytes of C that the ask named at
	//! the end of the paint, as if the ask still stood.
	void targetNamedWithAHiddenObjectKeepsItsBytesWhenThatObjectIsShownAgain_data()
	{
		AddDrawOrders();
	}

	void targetNamedWithAHiddenObjectKeepsItsBytesWhenThatObjectIsShownAgain()
	{
		QFETCH(QByteArray, order);
		constexpr std::uintptr_t View      = 1;
		const bool               lookAlike = TestControl::Is("ask-outlives-its-hidden-target");
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(80);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		ccGLMemoryReservation c(residency, Key(3));
		a.setOnEvict([&a]() { a.clear(); });
		c.setOnEvict([&c]() { c.clear(); });
		bool          cNamed     = false; // the ask of B in this paint named C
		std::uint64_t cAfterDraw = 0;     // the bytes of C right after its draw in this paint
		// as a cache draws: the draw first, then a request to give back all its bytes is served
		const auto draw = [](ccGLMemoryReservation& holder, std::int64_t rank)
		{
			holder.markDrawn(rank, false);
			if (holder.evictRequested())
			{
				holder.clear();
			}
		};
		// each paint ends as the window ends it: endFrame, then releaseRequested
		const auto endPaint = [&]()
		{
			residency.endFrame();
			residency.releaseRequested();
			if (lookAlike && cNamed)
			{
				c.clear();
			}
		};
		ccGLReserveResult asked = ccGLReserveResult::Taken;
		// one paint of the three objects (A only when shown), in the order of the row
		const auto paint = [&](bool withA)
		{
			cNamed = false;
			residency.beginFrame(View);
			for (const char object : order)
			{
				switch (object)
				{
				case 'A':
					if (withA)
					{
						draw(a, 1);
					}
					break;
				case 'B':
					b.markDrawn(5, false);
					asked  = b.reserveFor(60);
					cNamed = c.evictRequested();
					break;
				default:
					draw(c, 9);
					cAfterDraw = c.bytes();
					break;
				}
			}
			endPaint();
		};

		residency.beginFrame(View);
		MakeResident(a, 40, 1);
		MakeResident(c, 30, 9);
		endPaint();
		// the user hides A: it keeps its bytes (no asker needs them)
		residency.beginFrame(View);
		draw(c, 9);
		endPaint();
		QVERIFY(!a.shown() && a.bytes() == 40 && c.bytes() == 30);

		// the user shows A and B in one step: one paint draws the three objects
		paint(true);
		// positive control of the fixture: when B draws before A, its ask names A (hidden) and C; else nothing covers it
		const bool askerBeforeA = order.indexOf('B') < order.indexOf('A');
		QCOMPARE(asked, askerBeforeA ? ccGLReserveResult::Evicting : ccGLReserveResult::Refused);
		QCOMPARE(cNamed, askerBeforeA);
		// the pin of BCA (accepted, (a)): C gave back at its own draw, before A drew
		const bool    accepted = order == "BCA";
		std::uint64_t cKept    = 30;
		if (accepted)
		{
			QVERIFY2(cAfterDraw == 0, "BCA (accepted): C did not give back at its own draw, before A was shown again");
			cKept = 0;
		}
		QVERIFY2(c.bytes() == cKept, "a shown object lost its bytes for an ask that ended in the same paint");
		QVERIFY(a.bytes() == 40 && b.bytes() == 0);
		QVERIFY(!residency.settlingIn(View)); // no claim, no request stays open

		// the next paint: B is refused in each order (C draws without an ask in this model: it builds nothing)
		paint(true);
		QCOMPARE(asked, ccGLReserveResult::Refused);
		QVERIFY(a.bytes() == 40 && b.bytes() == 0 && c.bytes() == cKept);
		QVERIFY(!residency.settlingIn(View));
	}

	//! The unused kinds of a shown object, named in an ask together with a hidden object, stay when the hidden object is
	//! shown again in that paint (#147, B-3). A row per draw order of the paint.
	//! Row BCA is a pin of accepted behaviour, not coverage of the #147 fault: accepted by the owner 2026-12-12, (a):
	//! in this draw order C gives back its unused kinds at its own draw.
	//! Control "ask-outlives-its-hidden-target" (#274): the look-alike trims the unused kinds of C that the ask named at
	//! the end of the paint, as if the ask still stood.
	void unusedKindsNamedWithAHiddenObjectStayWhenThatObjectIsShownAgain_data()
	{
		AddDrawOrders();
	}

	void unusedKindsNamedWithAHiddenObjectStayWhenThatObjectIsShownAgain()
	{
		QFETCH(QByteArray, order);
		constexpr std::uintptr_t View      = 1;
		const bool               lookAlike = TestControl::Is("ask-outlives-its-hidden-target");
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(80);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		KindCache             c(residency, Key(3), {20, 10}); // kind A: 20 bytes, kind B: 10 bytes
		a.setOnEvict([&a]() { a.clear(); });
		bool       cNamed   = false; // the ask of B in this paint named the unused kinds of C
		const auto endPaint = [&]()
		{
			residency.endFrame();
			residency.releaseRequested();
			if (lookAlike && cNamed)
			{
				c.trimUnusedKinds();
			}
		};

		residency.beginFrame(View);
		MakeResident(a, 40, 1);
		QCOMPARE(c.draw(9, BitA | BitB), ccGLReserveResult::Taken);
		endPaint();
		// the user hides A, and C stops the use of its kind B: both keep their bytes (no asker needs them)
		residency.beginFrame(View);
		QCOMPARE(c.draw(9, BitA), ccGLReserveResult::Taken);
		endPaint();
		QVERIFY(!a.shown() && a.bytes() == 40 && c.reservation().bytes() == 30);

		// the user shows A and B in one step. B (rank 5) asks 50: the room is 10, the unused kind of C gives 10, and
		// the hidden A gives 40. With A shown, C whole gives 20 more only: nothing covers the ask
		ccGLReserveResult asked      = ccGLReserveResult::Taken;
		unsigned          trimsAfter = 0; // the trims of C right after its draw in this paint
		residency.beginFrame(View);
		for (const char object : order)
		{
			switch (object)
			{
			case 'A':
				a.markDrawn(1, false);
				if (a.evictRequested())
				{
					a.clear();
				}
				break;
			case 'B':
				b.markDrawn(5, false);
				asked  = b.reserveFor(50);
				cNamed = c.reservation().trimRequested();
				break;
			default:
				QCOMPARE(c.draw(9, BitA), ccGLReserveResult::Taken);
				trimsAfter = c.trims;
				break;
			}
		}
		endPaint();
		// positive control of the fixture: when B draws before A, its ask names A (hidden) and the unused kind of C
		const bool askerBeforeA = order.indexOf('B') < order.indexOf('A');
		QCOMPARE(asked, askerBeforeA ? ccGLReserveResult::Evicting : ccGLReserveResult::Refused);
		QCOMPARE(cNamed, askerBeforeA);
		if (order == "BCA")
		{
			// the pin of BCA (accepted, (a)): C gave back its unused kind at its own draw, before A drew
			QVERIFY2(trimsAfter == 1 && !c.built(KindB) && c.reservation().bytes() == 20,
			         "BCA (accepted): C did not give back its unused kind at its own draw, before A was shown again");
		}
		else
		{
			QVERIFY2(c.reservation().bytes() == 30 && c.built(KindB) && c.trims == 0,
			         "a shown object lost its unused kinds for an ask that ended in the same paint");
		}
		QVERIFY(a.bytes() == 40 && b.bytes() == 0);
		QVERIFY(!residency.settlingIn(View)); // no claim, no request stays open
	}

	//! Two asks of one object in a paint: when a hidden object named by one of them is shown again, only the claim of
	//! that ask ends (#287). The claim of the other ask stands: the room that its targets free is kept for its holder,
	//! and the view paints once more for it.
	//! The user path: a cloud with its octree shown (two holders of the key of the cloud: the cache of the cloud, then
	//! the octree, which draws after it). X (rank 1) and W (rank 9) are resident; the user hides both, they keep their
	//! bytes; then the user shows X again, which draws after the cloud and its octree. The cache asks 60: W covers it.
	//! The octree asks 100: W and the hidden X cover it. X draws: the ask of the octree ends, the one of the cache stays.
	//! Control "ask-end-ends-every-claim-of-the-object" (#274): the look-alike ends the claim of the cache when X draws
	//! (a pin and an unpin end the claim of a holder), as a residency that ends every claim of the object.
	void claimOfAnAskThatDidNotEndStaysWhenAnotherAskOfTheObjectEnds()
	{
		constexpr std::uintptr_t View      = 1;
		const bool               lookAlike = TestControl::Is("ask-end-ends-every-claim-of-the-object");
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(120);
		ccGLMemoryReservation x(residency, Key(1));
		ccGLMemoryReservation cache(residency, Key(2));  // the cache of the cloud
		ccGLMemoryReservation octree(residency, Key(2)); // the octree of the same cloud
		ccGLMemoryReservation w(residency, Key(3));
		ccGLMemoryReservation z(residency, Key(4)); // a shown object less important than the cloud
		x.setOnEvict([&x]() { x.clear(); });
		w.setOnEvict([&w]() { w.clear(); });
		const auto endPaint = [&residency]()
		{
			residency.endFrame();
			residency.releaseRequested();
		};

		residency.beginFrame(View);
		MakeResident(x, 40, 1);
		MakeResident(w, 30, 9);
		z.markDrawn(7, false);
		endPaint();
		// the user hides X and W: they keep their bytes (no asker needs them)
		residency.beginFrame(View);
		z.markDrawn(7, false);
		endPaint();
		QVERIFY(!x.shown() && !w.shown() && x.bytes() == 40 && w.bytes() == 30);

		// the user shows X again: the cloud and its octree draw first. The room is 120 - 70 = 50
		residency.beginFrame(View);
		cache.markDrawn(5, false);
		QCOMPARE(cache.reserveFor(60), ccGLReserveResult::Evicting);
		// positive control of the fixture: the ask of the cache lacks 10, and W (the least important) covers it
		QVERIFY(w.evictRequested() && !x.evictRequested());
		octree.markDrawn(5, false);
		QCOMPARE(octree.reserveFor(100), ccGLReserveResult::Evicting);
		// the ask of the octree lacks 50: W (30) and the hidden X (40) cover it
		QVERIFY(w.evictRequested() && x.evictRequested());
		x.markDrawn(1, false);
		if (lookAlike)
		{
			cache.setPinned(true);
			cache.setPinned(false);
		}
		z.markDrawn(7, false);
		// the ask of the octree ended with the draw of X; the ask of the cache stands, and its request on W
		QVERIFY(!x.evictRequested() && w.evictRequested());
		// the open claim of the cache (60) keeps the room of 50 from the less important Z
		QVERIFY2(residency.roomFor(z) == 0, "the claim of an ask that did not end ended with another ask of its object");
		endPaint();
		// W gave back at the end of the paint, for the ask of the cache
		QVERIFY(w.bytes() == 0 && x.bytes() == 40);
		QVERIFY2(residency.settlingIn(View), "no paint follows for the claim of an ask that did not end");

		// the next paint: the cache takes its bytes from the room that W freed
		residency.beginFrame(View);
		cache.markDrawn(5, false);
		QCOMPARE(cache.reserveFor(60), ccGLReserveResult::Taken);
		endPaint();
	}

	//! A pin (green before #147 and after): when the hidden object stays hidden, the ask that names it and a shown
	//! object is served. Both give back their bytes in the paint of the ask, whether the shown one draws before the
	//! asker or after it, and the asker takes its bytes at its next draw.
	void hiddenObjectAndShownObjectGiveWayToOneAsk()
	{
		constexpr std::uintptr_t View = 1;
		for (const bool askerFirst : {true, false})
		{
			const QString       label = QString("asker first %1").arg(askerFirst);
			ccGLMemoryResidency residency;
			residency.budget().setLimit(80);
			ccGLMemoryReservation a(residency, Key(1));
			ccGLMemoryReservation b(residency, Key(2));
			ccGLMemoryReservation c(residency, Key(3));
			a.setOnEvict([&a]() { a.clear(); });
			c.setOnEvict([&c]() { c.clear(); });
			const auto drawC = [&c]()
			{
				c.markDrawn(9, false);
				if (c.evictRequested())
				{
					c.clear();
				}
			};

			residency.beginFrame(View);
			MakeResident(a, 40, 1);
			MakeResident(c, 30, 9);
			residency.endFrame();
			residency.releaseRequested();
			residency.beginFrame(View);
			drawC();
			residency.endFrame();
			residency.releaseRequested();
			QVERIFY2(!a.shown(), qPrintable(label));

			residency.beginFrame(View);
			if (!askerFirst)
			{
				drawC();
			}
			b.markDrawn(5, false);
			QVERIFY2(b.reserveFor(60) == ccGLReserveResult::Evicting, qPrintable(label));
			QVERIFY2(residency.settlingIn(View), qPrintable(label));
			if (askerFirst)
			{
				drawC();
			}
			residency.endFrame();
			residency.releaseRequested();
			QVERIFY2(a.bytes() == 0 && c.bytes() == 0, qPrintable(label));

			residency.beginFrame(View);
			b.markDrawn(5, false);
			QVERIFY2(b.reserveFor(60) == ccGLReserveResult::Taken, qPrintable(label));
			QCOMPARE(b.bytes(), std::uint64_t(60));
		}
	}

	//! A pin (#147): a request that a lower limit made stays when an ask that named the same holder ends. The unused
	//! kind of C, named by the limit and by an ask that named the hidden A, goes when A is shown again in that paint.
	//! Control "lasting-reason-ends-with-ask" (#274): the look-alike drops the request of C when the ask ends, with the
	//! reason of the limit (a pin and an unpin drop every request of a holder).
	void requestOfTheLimitStaysWhenAnAskOnTheSameHolderEnds()
	{
		constexpr std::uintptr_t View      = 1;
		const bool               lookAlike = TestControl::Is("lasting-reason-ends-with-ask");
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(80);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		KindCache             c(residency, Key(3), {20, 10}); // kind A: 20 bytes, kind B: 10 bytes
		a.setOnEvict([&a]() { a.clear(); });
		const auto endPaint = [&residency]()
		{
			residency.endFrame();
			residency.releaseRequested();
		};

		residency.beginFrame(View);
		MakeResident(a, 40, 1);
		QCOMPARE(c.draw(9, BitA | BitB), ccGLReserveResult::Taken);
		endPaint();
		// A hidden, kind B of C unused: 70 bytes in use
		residency.beginFrame(View);
		QCOMPARE(c.draw(9, BitA), ccGLReserveResult::Taken);
		endPaint();

		residency.beginFrame(View);
		// as ccGui::ApplyCloudGPUBudget at the start of a paint: a lower limit names the unused kind of C (10 bytes)
		residency.budget().setLimit(60);
		residency.trimToLimit();
		QVERIFY(c.reservation().trimRequested());
		// B (rank 5) asks 30: the unused kind of C and the hidden A cover it
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(30), ccGLReserveResult::Evicting);
		QVERIFY(c.reservation().trimRequested() && a.evictRequested());
		// A is shown again: the ask ends, A keeps its bytes
		a.markDrawn(1, false);
		QVERIFY(!a.evictRequested());
		if (lookAlike)
		{
			c.reservation().setPinned(true);
			c.reservation().setPinned(false);
		}
		QVERIFY2(c.reservation().trimRequested(), "the request of the limit ended with the ask");
		QCOMPARE(c.draw(9, BitA), ccGLReserveResult::Taken);
		endPaint();
		QVERIFY2(!c.built(KindB) && c.trims == 1, "C did not give back its unused kind for the limit");
		QCOMPARE(a.bytes(), std::uint64_t(40));
		QVERIFY(residency.budget().inUse() <= residency.budget().limit());
	}

	//! When an ask ends in its paint (its hidden target is shown again) while the budget is above the limit, the
	//! limit names its targets again: the bytes that it counted on from that ask do not come (#147).
	//! A pinned holder grows above the limit after the ask: the limit counts the bytes named by the ask (A and C).
	//! Control "limit-does-not-name-again" (#274): the look-alike drops the request that the limit makes when the ask
	//! ends (a pin and an unpin drop every request of a holder), as a residency that does not name again.
	void limitNamesAgainWhenAnAskThatItCountedOnEnds()
	{
		constexpr std::uintptr_t View      = 1;
		const bool               lookAlike = TestControl::Is("limit-does-not-name-again");
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(80);
		ccGLMemoryReservation a(residency, Key(1));
		ccGLMemoryReservation b(residency, Key(2));
		ccGLMemoryReservation c(residency, Key(3));
		ccGLMemoryReservation pinned(residency, Key(4));
		pinned.setPinned(true);
		a.setOnEvict([&a]() { a.clear(); });
		c.setOnEvict([&c]() { c.clear(); });
		const auto endPaint = [&residency]()
		{
			residency.endFrame();
			residency.releaseRequested();
		};

		residency.beginFrame(View);
		MakeResident(a, 40, 1);
		MakeResident(c, 30, 9);
		endPaint();
		// the user hides A: it keeps its bytes
		residency.beginFrame(View);
		c.markDrawn(9, false);
		endPaint();

		residency.beginFrame(View);
		// B (rank 5) asks 60: it names the hidden A and C
		b.markDrawn(5, false);
		QCOMPARE(b.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(a.evictRequested() && c.evictRequested());
		// the pinned holder takes 20 above the limit: the 70 bytes named by the ask cover the 10 over it
		pinned.markDrawn(0, false);
		QCOMPARE(pinned.reserveFor(20), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));
		// A is shown again: the ask ends, so neither A nor C gives back for it
		a.markDrawn(1, false);
		QVERIFY(!a.evictRequested());
		if (lookAlike)
		{
			c.setPinned(true);
			c.setPinned(false);
		}
		// the limit names C again: the least important object (A is shown and more important)
		QVERIFY2(c.evictRequested(), "the limit did not name its targets again when an ask that it counted on ended");
		c.markDrawn(9, false);
		if (c.evictRequested())
		{
			c.clear();
		}
		endPaint();
		QVERIFY2(residency.budget().inUse() <= residency.budget().limit(),
		         "the budget stays above the limit after an ask that the limit counted on ended");
		// the limit names the least important object: C (A is shown and more important)
		QCOMPARE(a.bytes(), std::uint64_t(40));
		QCOMPARE(c.bytes(), std::uint64_t(0));
	}

	//! A picking draw changes no shown state: an object drawn in view 1, picked while view 2 is the last view, stays
	//! shown through the next paint of view 2 (fix round 1, M-1)
	void pickingDrawKeepsShownInTwoViews()
	{
		constexpr std::uintptr_t View1 = 1;
		constexpr std::uintptr_t View2 = 2;
		ccGLMemoryResidency      residency;
		ccGLMemoryReservation    a(residency, Key(1));
		residency.beginFrame(View1);
		a.markDrawn(1, false);
		residency.endFrame();
		residency.beginFrame(View2);
		residency.endFrame();
		a.markDrawn(1, false); // the picking draw: no residency frame is open
		QVERIFY(a.shown());
		residency.beginFrame(View2); // view 2 does not draw A
		residency.endFrame();
		QVERIFY(a.shown());
		// positive control: a paint of view 1 without A hides it
		residency.beginFrame(View1);
		residency.endFrame();
		QVERIFY(!a.shown());
	}

	//! A pinned ask above the room is taken; the trim then names buffer holders, least important first (B-4, #122)
	void pinnedAskAboveRoomSucceedsAndNamesTargets()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryReservation high(residency, Key(1));
		ccGLMemoryReservation low(residency, Key(2));
		ccGLMemoryReservation pinned(residency, Key(3));
		pinned.setPinned(true);
		residency.budget().setLimit(100);
		residency.beginFrame();
		MakeResident(high, 40, 1);
		MakeResident(low, 40, 2);

		// room 20: a growth of 30 is taken past the limit
		QCOMPARE(pinned.reserveFor(30), ccGLReserveResult::Taken);
		QCOMPARE(pinned.bytes(), std::uint64_t(30));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(110));
		QVERIFY(low.evictRequested());   // 110 - 40 <= 100: the largest rank alone
		QVERIFY(!high.evictRequested());
		QVERIFY(!pinned.evictRequested());

		// pinned bytes alone above the limit: every buffer holder is a target
		QCOMPARE(pinned.reserveFor(150), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(230));
		QVERIFY(low.evictRequested());
		QVERIFY(high.evictRequested());
		QVERIFY(!pinned.evictRequested());

		// a shrink is taken too
		QCOMPARE(pinned.reserveFor(10), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));

		// positive control: the same ask from an unpinned holder is not taken
		ccGLMemoryReservation plain(residency, Key(4));
		plain.markDrawn(0, false);
		QVERIFY(plain.reserveFor(150) != ccGLReserveResult::Taken);
		QCOMPARE(plain.bytes(), std::uint64_t(0));
	}

	//! A pinned holder is never an eviction target: not of an asker, not of a trim, not of a release of its owner
	void pinnedIsNeverTarget()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryReservation pinned(residency, Key(1));
		ccGLMemoryReservation asker(residency, Key(2));
		pinned.setPinned(true);
		residency.budget().setLimit(100);
		residency.beginFrame();
		QCOMPARE(pinned.reserveFor(60), ccGLReserveResult::Taken);
		pinned.markDrawn(9, false); // no rank: the order never sees it

		asker.markDrawn(1, false);
		QVERIFY(!asker.canFit(50));
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Refused);
		QVERIFY(!pinned.evictRequested());

		residency.budget().setLimit(10);
		residency.trimToLimit();
		QVERIFY(!pinned.evictRequested());

		residency.evictOwnerNow(Key(1));
		QVERIFY(!pinned.evictRequested());
		QCOMPARE(pinned.bytes(), std::uint64_t(60));
		QVERIFY(!residency.settlingIn(0));

		// no rank: bottomRank and the rank index never saw rank 9
		QCOMPARE(residency.bottomRank(), std::int64_t(2));
		QVERIFY(!residency.rankTakenByOther(9, Key(100)));

		// positive control: unpinned, the same holder is a target of the same asker
		pinned.setPinned(false);
		residency.budget().setLimit(100);
		pinned.markDrawn(9, false);
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(pinned.evictRequested());
	}

	//! A pinned holder has no row: snapshot() and owners() (the panel rows) do not list it; its bytes are in use
	void pinnedHasNoRow()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryReservation pinned(residency, Key(5));
		ccGLMemoryReservation other(residency, Key(6));
		pinned.setPinned(true);
		residency.budget().setLimit(100);
		residency.beginFrame();
		QCOMPARE(pinned.reserveFor(30), ccGLReserveResult::Taken);
		pinned.markDrawn(1, false);
		MakeResident(other, 20, 2);

		QCOMPARE(residency.budget().inUse(), std::uint64_t(50));
		QVERIFY(!Find(residency.snapshot(), Key(5)));
		QVERIFY(Find(residency.snapshot(), Key(6)));
		QCOMPARE(residency.owners().count(Key(5)), std::size_t(0));
		QCOMPARE(residency.owners().count(Key(6)), std::size_t(1));
		QCOMPARE(residency.bytesOf(Key(5)), std::uint64_t(0));

		// positive control: unpinned, it has its row
		pinned.setPinned(false);
		QVERIFY(Find(residency.snapshot(), Key(5)));
		QCOMPARE(residency.owners().at(Key(5)).bytes, std::uint64_t(30));
	}

	//! B5 (#118): an optional ask takes the room, as a Taken reserveFor
	void optionalReserveTakesRoom()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation a(residency, Key(1));
		residency.beginFrame();
		MakeResident(a, 40, 1);
		QVERIFY(a.reserveOptional(90));
		QCOMPARE(a.bytes(), std::uint64_t(90));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));
		QCOMPARE(a.outcome(), ccGLHolderOutcome::Held);
	}

	//! B5 (#118): an optional ask above the room names no target, makes no claim, and changes nothing
	void optionalReserveNeverNamesTargets()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(1));
		ccGLMemoryReservation asker(residency, Key(2));
		residency.beginFrame();
		MakeResident(low, 60, 9);
		MakeResident(asker, 30, 1);
		const std::uint64_t stamp = asker.outcomeStamp();

		residency.beginFrame();
		asker.markDrawn(1, false);
		QVERIFY(!asker.reserveOptional(50)); // 20 more fit, 20 do not
		QVERIFY(!low.evictRequested());
		QCOMPARE(asker.bytes(), std::uint64_t(30));
		QCOMPARE(low.bytes(), std::uint64_t(60));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));
		QCOMPARE(asker.outcomeStamp(), stamp);
		// no claim: the room stays for the less important holder
		QCOMPARE(residency.roomFor(low), std::uint64_t(10));

		// positive control: reserveFor of the same bytes names the less important holder
		QCOMPARE(asker.reserveFor(50), ccGLReserveResult::Evicting);
		QVERIFY(low.evictRequested());
	}

	//! B-3: a kind asked in the last ended paint is used; while a paint runs, the paint before it counts too
	void kindUseKeepsTheLastEndedPaint()
	{
		constexpr std::uintptr_t View  = 1;
		constexpr std::uintptr_t Other = 2;
		ccGLMemoryResidency      residency;
		ccGLKindUse              use(residency);
		QCOMPARE(use.usedKinds(), 0u);

		residency.beginFrame(View);
		use.noteAsk(BitA | BitB);
		residency.endFrame();
		QCOMPARE(use.usedKinds(), BitA | BitB);

		// the next paint asks A only: while it runs, B (asked in the last ended paint) is used; at its end B is not
		residency.beginFrame(View);
		QCOMPARE(use.usedKinds(), BitA | BitB);
		use.noteAsk(BitA);
		QCOMPARE(use.usedKinds(), BitA | BitB);
		residency.endFrame();
		QCOMPARE(use.usedKinds(), BitA);

		// a paint with no ask of the cache keeps the kinds of the last paint in which it asked
		residency.beginFrame(View);
		residency.endFrame();
		QCOMPARE(use.usedKinds(), BitA);

		// an ask with no paint running (a picking draw) adds its kinds and starts no paint
		use.noteAsk(BitC);
		QCOMPARE(use.usedKinds(), BitA | BitC);

		// no time limit (G2, review I-2): an open view that does not paint keeps its kinds
		for (std::uint64_t paint = 0; paint < 4 * ccGLMemoryResidency::ClaimExpiryFrames; ++paint)
		{
			residency.beginFrame(Other);
			residency.endFrame();
		}
		QCOMPARE(use.usedKinds(), BitA | BitC);

		// the view closes: its kinds count no more; a new view at the same value does not inherit them
		residency.viewClosed(View);
		QCOMPARE(use.usedKinds(), 0u);
		QCOMPARE(residency.epochOf(View), std::uint64_t(0));
		residency.beginFrame(View);
		QVERIFY(residency.epochOf(View) != 0);
		QCOMPARE(use.usedKinds(), 0u);
		residency.endFrame();
	}

	//! Review I-1: a still draw names its Moving kinds (notThisPaint); for its own ask only, they are unused at once
	void stillAskDropsOwnMovingKindsForOwnAskOnly()
	{
		constexpr std::uintptr_t View   = 1;
		constexpr unsigned       Moving = BitB;
		ccGLMemoryResidency      residency;
		ccGLKindUse              use(residency);
		residency.beginFrame(View);
		use.noteAsk(BitA | Moving); // a moving paint
		residency.endFrame();

		// the first still paint: the Moving kind was asked in the last ended paint
		residency.beginFrame(View);
		use.noteAsk(BitA, Moving);
		QCOMPARE(use.usedKinds(), BitA | Moving); // every other reader: still used in this paint
		QCOMPARE(use.usedKinds(true), BitA);      // the own ask: unused
		// positive control: a draw of this paint that asks the kind keeps it used for the own ask too
		use.noteAsk(Moving);
		QCOMPARE(use.usedKinds(true), BitA | Moving);
		residency.endFrame();
	}

	//! Review I-2 (G2): view A shows the family as wire and then stays idle (no paint) while view B paints the solid many
	//! times; the wire kind is never trimmed. Closing view A releases its record: then the wire kind gives its room
	void idleOpenViewKeepsItsKinds()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		constexpr unsigned       Wire  = BitA;
		constexpr unsigned       Solid = BitB;
		ccGLMemoryResidency      residency;
		residency.budget().setLimit(100);
		KindCache             family(residency, Key(1), {30, 30});
		ccGLMemoryReservation asker(residency, Key(2)); // less important: it can only take unused kinds

		residency.beginFrame(ViewA);
		QCOMPARE(family.draw(1, Wire), ccGLReserveResult::Taken);
		residency.endFrame();
		for (std::uint64_t paint = 0; paint < 4 * ccGLMemoryResidency::ClaimExpiryFrames; ++paint)
		{
			residency.beginFrame(ViewB);
			QCOMPARE(family.draw(1, Solid), ccGLReserveResult::Taken);
			asker.markDrawn(9, false);
			(void)asker.reserveFor(60); // 40 of room: only the wire kind could cover it
			residency.endFrame();
			residency.releaseRequested();
		}
		QCOMPARE(family.trims, 0u);
		QVERIFY(family.built(KindA) && family.built(KindB));
		QCOMPARE(family.builds, 2u);

		// view A closes: the wire kind is unused, and goes for the asker
		residency.viewClosed(ViewA);
		residency.beginFrame(ViewB);
		QCOMPARE(family.draw(1, Solid), ccGLReserveResult::Taken);
		asker.markDrawn(9, false);
		QCOMPARE(asker.reserveFor(60), ccGLReserveResult::Evicting);
		residency.endFrame();
		residency.releaseRequested();
		QVERIFY(!family.built(KindA));
		QVERIFY(family.built(KindB));
	}

	//! Review I-2: no bound on the views: twelve open views, each with its own kind, keep all twelve kinds
	void manyViewsKeepEveryKind()
	{
		constexpr unsigned  Views = 12;
		ccGLMemoryResidency residency;
		ccGLKindUse         use(residency);
		for (unsigned v = 0; v < Views; ++v)
		{
			residency.beginFrame(100 + v);
			use.noteAsk(1u << v);
			residency.endFrame();
		}
		QCOMPARE(use.usedKinds(), (1u << Views) - 1);
		residency.viewClosed(100);
		QCOMPARE(use.usedKinds(), ((1u << Views) - 1) & ~1u);
	}

	//! Review I-1 with the owner ruling "Least important first": the first still paint after a stop gives the own Moving
	//! kind now (no other holder has unused kinds), Taken, and the whole object of a larger key keeps its bytes
	void firstStillPaintGivesOwnMovingKind()
	{
		constexpr unsigned  Still  = BitA;
		constexpr unsigned  Moving = BitB;
		constexpr unsigned  Colour = BitC; // a still kind built again (a colour change)
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(1));
		KindCache             mesh(residency, Key(2), {30, 20, 20});

		residency.beginFrame();
		MakeResident(low, 40, 9);
		QCOMPARE(mesh.draw(5, Still), ccGLReserveResult::Taken);
		residency.endFrame();
		residency.beginFrame();
		low.markDrawn(9, false);
		QCOMPARE(mesh.draw(5, Still | Moving), ccGLReserveResult::Taken); // the moving paint
		residency.endFrame();

		// the first still paint: 20 more (the colour) with 10 of room
		residency.beginFrame();
		low.markDrawn(9, false);
		QCOMPARE(mesh.draw(5, Still | Colour, Moving), ccGLReserveResult::Taken);
		QVERIFY(!low.evictRequested());
		QCOMPARE(low.bytes(), std::uint64_t(40));
		QVERIFY(mesh.built(KindA) && !mesh.built(KindB) && mesh.built(KindC));
		residency.endFrame();
	}

	//! Owner ruling 2026-11-30, "Least important first": the unused kinds of all objects, least important first, the
	//! asker's own included at its own key
	void roomOrderIsLeastImportantFirstOwnIncluded()
	{
		// a less important holder with an unused kind gives first: the asker keeps its own and draws a frame from RAM
		{
			ccGLMemoryResidency residency;
			residency.budget().setLimit(90);
			KindCache less(residency, Key(1), {10, 20});
			KindCache asker(residency, Key(2), {30, 20, 20});
			residency.beginFrame();
			QCOMPARE(less.draw(9, BitA | BitB), ccGLReserveResult::Taken);
			QCOMPARE(asker.draw(5, BitA | BitB), ccGLReserveResult::Taken);
			residency.endFrame();
			residency.beginFrame();
			QCOMPARE(less.draw(9, BitA), ccGLReserveResult::Taken);
			QCOMPARE(asker.draw(5, BitA), ccGLReserveResult::Taken);
			residency.endFrame();

			residency.beginFrame();
			QCOMPARE(less.draw(9, BitA), ccGLReserveResult::Taken);
			QCOMPARE(asker.draw(5, BitA | BitC), ccGLReserveResult::Evicting); // 20 more, 10 of room
			QCOMPARE(asker.trims, 0u);
			QVERIFY(less.reservation().trimRequested());
			QVERIFY(!less.reservation().evictRequested());
			residency.endFrame();
			residency.releaseRequested();
			QVERIFY(less.built(KindA) && !less.built(KindB));
		}
		// a more important holder with an unused kind gives after the asker: the asker's own kind goes now, Taken
		{
			ccGLMemoryResidency residency;
			residency.budget().setLimit(90);
			KindCache more(residency, Key(1), {10, 20});
			KindCache asker(residency, Key(2), {30, 20, 20});
			residency.beginFrame();
			QCOMPARE(more.draw(1, BitA | BitB), ccGLReserveResult::Taken);
			QCOMPARE(asker.draw(5, BitA | BitB), ccGLReserveResult::Taken);
			residency.endFrame();
			residency.beginFrame();
			QCOMPARE(more.draw(1, BitA), ccGLReserveResult::Taken);
			QCOMPARE(asker.draw(5, BitA), ccGLReserveResult::Taken);
			residency.endFrame();

			residency.beginFrame();
			QCOMPARE(more.draw(1, BitA), ccGLReserveResult::Taken);
			QCOMPARE(asker.draw(5, BitA | BitC), ccGLReserveResult::Taken);
			QCOMPARE(asker.trims, 1u);
			QVERIFY(!more.reservation().trimRequested());
			QVERIFY(more.built(KindB));
			residency.endFrame();
		}
	}

	//! Review I-4: a lower limit (trimToLimit) takes unused kinds first, least important first; whole objects only after
	void lowerLimitTrimsUnusedKindsFirst()
	{
		for (const bool deep : {false, true})
		{
			const QString       label = deep ? "control: the unused kind is not enough" : "the unused kind is enough";
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation x(residency, Key(1));
			KindCache             y(residency, Key(2), {30, 20});
			residency.beginFrame();
			MakeResident(x, 40, 5);
			QCOMPARE(y.draw(9, BitA | BitB), ccGLReserveResult::Taken);
			residency.endFrame();
			residency.beginFrame();
			x.markDrawn(5, false);
			QCOMPARE(y.draw(9, BitA), ccGLReserveResult::Taken);
			residency.endFrame();

			residency.budget().setLimit(deep ? 50 : 75); // 15 over, or 40 over
			residency.trimToLimit();
			QVERIFY2(y.reservation().trimRequested(), qPrintable(label));
			QVERIFY2(y.reservation().evictRequested() == deep, qPrintable(label));
			QVERIFY2(!x.evictRequested(), qPrintable(label));
			if (!deep)
			{
				residency.releaseRequested();
				QVERIFY(y.built(KindA) && !y.built(KindB));
				QCOMPARE(y.reservation().bytes(), std::uint64_t(30));
				QCOMPARE(x.bytes(), std::uint64_t(40));
			}
		}
	}

	//! Review I-4: a pinned growth (a material texture, B-4) takes unused kinds first, not a whole object
	void pinnedGrowthTrimsUnusedKindsFirst()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation x(residency, Key(1));
		KindCache             y(residency, Key(2), {30, 20});
		ccGLMemoryReservation textures(residency, Key(3));
		textures.setPinned(true);
		residency.beginFrame();
		MakeResident(x, 40, 5);
		QCOMPARE(y.draw(9, BitA | BitB), ccGLReserveResult::Taken);
		residency.endFrame();
		residency.beginFrame();
		x.markDrawn(5, false);
		QCOMPARE(y.draw(9, BitA), ccGLReserveResult::Taken);
		residency.endFrame();

		QVERIFY(textures.resize(25)); // 15 above the limit
		QVERIFY(y.reservation().trimRequested());
		QVERIFY(!y.reservation().evictRequested());
		QVERIFY(!x.evictRequested());
		residency.releaseRequested();
		QVERIFY(y.built(KindA) && !y.built(KindB));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(95));
	}

	//! B-3: the unused kinds of a holder are named before a whole object of a larger key
	void unusedBytesNamedBeforeWholeObject()
	{
		for (const bool leaveB : {true, false})
		{
			const QString       label = leaveB ? "B left" : "control: B still asked";
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation low(residency, Key(1));
			KindCache             cache(residency, Key(2), {30, 20});
			ccGLMemoryReservation asker(residency, Key(3));

			residency.beginFrame();
			MakeResident(low, 40, 9);
			QCOMPARE(cache.draw(5, BitA | BitB), ccGLReserveResult::Taken);
			residency.endFrame();
			residency.beginFrame();
			low.markDrawn(9, false);
			QCOMPARE(cache.draw(5, leaveB ? BitA : (BitA | BitB)), ccGLReserveResult::Taken);
			residency.endFrame();

			// 20 asked, 10 of room: B of the cache (20 unused) covers it; the whole object 'low' is not named
			residency.beginFrame();
			low.markDrawn(9, false);
			asker.markDrawn(1, false);
			QCOMPARE(asker.reserveFor(20), ccGLReserveResult::Evicting);
			QVERIFY2(low.evictRequested() == !leaveB, qPrintable(label));
			QVERIFY2(cache.reservation().trimRequested() == leaveB, qPrintable(label));
			QVERIFY2(!cache.reservation().evictRequested(), qPrintable(label));
			residency.endFrame();
			residency.releaseRequested();
			if (!leaveB)
			{
				continue;
			}
			QCOMPARE(cache.trims, 1u);
			QVERIFY(cache.built(KindA));
			QVERIFY(!cache.built(KindB));
			QCOMPARE(cache.reservation().bytes(), std::uint64_t(30));
			QCOMPARE(low.bytes(), std::uint64_t(40));

			// the next paint takes the room
			residency.beginFrame();
			low.markDrawn(9, false);
			asker.markDrawn(1, false);
			QCOMPARE(asker.reserveFor(20), ccGLReserveResult::Taken);
			QCOMPARE(low.bytes(), std::uint64_t(40));
		}
	}

	//! B-3: an object more important than the asker loses its unused kinds, never its used ones
	void betterRankLosesOnlyUnusedKinds()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		KindCache             better(residency, Key(1), {30, 20});
		ccGLMemoryReservation asker(residency, Key(2));

		residency.beginFrame();
		QCOMPARE(better.draw(1, BitA | BitB), ccGLReserveResult::Taken);
		residency.endFrame();
		residency.beginFrame();
		QCOMPARE(better.draw(1, BitA), ccGLReserveResult::Taken);
		residency.endFrame();

		// more than the unused bytes cover: the better object is no target, and loses nothing (no naming at all)
		residency.beginFrame();
		asker.markDrawn(5, false);
		QCOMPARE(asker.reserveFor(80), ccGLReserveResult::Refused);
		QVERIFY(!better.reservation().trimRequested());
		QVERIFY(!better.reservation().evictRequested());

		// within the unused bytes: only B goes, at the next draw of the better object
		QCOMPARE(asker.reserveFor(60), ccGLReserveResult::Evicting);
		QVERIFY(better.reservation().trimRequested());
		QVERIFY(!better.reservation().evictRequested());
		residency.endFrame();
		residency.releaseRequested(); // no draw of the better object in this paint: the end of the paint serves it

		QCOMPARE(better.trims, 1u);
		QVERIFY(better.built(KindA));
		QVERIFY(!better.built(KindB));
		QCOMPARE(better.reservation().bytes(), std::uint64_t(30));

		residency.beginFrame();
		const unsigned builds = better.builds;
		QCOMPARE(better.draw(1, BitA), ccGLReserveResult::Taken);
		QCOMPARE(better.builds, builds); // A was never released
		asker.markDrawn(5, false);
		QCOMPARE(asker.reserveFor(60), ccGLReserveResult::Taken);
		QCOMPARE(residency.budget().inUse(), std::uint64_t(90));
	}

	//! B-3 and the Task 14 review I-1: an asker gives its own unused kinds, now, before a whole object or a refusal
	void askerGivesOwnUnusedBeforeRefusal()
	{
		for (const bool leaveB : {true, false})
		{
			const QString       label = leaveB ? "B left" : "control: B still asked";
			ccGLMemoryResidency residency;
			residency.budget().setLimit(100);
			ccGLMemoryReservation low(residency, Key(1));
			KindCache             cache(residency, Key(2), {30, 20, 20});

			residency.beginFrame();
			MakeResident(low, 40, 9);
			QCOMPARE(cache.draw(5, BitA | BitB), ccGLReserveResult::Taken);
			residency.endFrame();
			residency.beginFrame();
			low.markDrawn(9, false);
			QCOMPARE(cache.draw(5, leaveB ? BitA : (BitA | BitB)), ccGLReserveResult::Taken);
			residency.endFrame();

			// C asks 20 with 10 of room. B left: its 20 go now, in the ask: Taken, and 'low' keeps its bytes.
			// Control (B still asked): the same ask names 'low'
			residency.beginFrame();
			low.markDrawn(9, false);
			const ccGLReserveResult result = cache.draw(5, BitA | BitC);
			QVERIFY2(result == (leaveB ? ccGLReserveResult::Taken : ccGLReserveResult::Evicting), qPrintable(label));
			QVERIFY2(low.evictRequested() == !leaveB, qPrintable(label));
			QCOMPARE(low.bytes(), std::uint64_t(40));
			if (!leaveB)
			{
				continue;
			}
			QCOMPARE(cache.trims, 1u);
			QVERIFY(cache.built(KindA) && !cache.built(KindB) && cache.built(KindC));
			QCOMPARE(cache.reservation().bytes(), std::uint64_t(50));
			QCOMPARE(residency.budget().inUse(), std::uint64_t(90));

			// with no other holder to name, the same case is Taken, not Refused
			ccGLMemoryResidency alone;
			alone.budget().setLimit(60);
			KindCache only(alone, Key(1), {30, 20, 20});
			alone.beginFrame();
			QCOMPARE(only.draw(5, BitA | BitB), ccGLReserveResult::Taken);
			alone.endFrame();
			alone.beginFrame();
			QCOMPARE(only.draw(5, BitA), ccGLReserveResult::Taken);
			alone.endFrame();
			alone.beginFrame();
			QVERIFY(only.reservation().canFit(70)); // canFit counts the unused kinds of the object as room
			QCOMPARE(only.draw(5, BitA | BitC), ccGLReserveResult::Taken);
			QCOMPARE(only.reservation().bytes(), std::uint64_t(50));
		}
	}

	//! B-3 with the owner ruling G2 ("any view counts"): one family drawn in two views, wire in view A only, solid in
	//! view B only. Across alternating paints neither kind is trimmed and nothing is built again (a view that still paints
	//! keeps the kinds of its last paint: the kinds are of any view, not of the view that paints now)
	void twoViewsKeepTheKindsOfEachView()
	{
		constexpr std::uintptr_t ViewA = 1;
		constexpr std::uintptr_t ViewB = 2;
		constexpr unsigned       Wire  = BitA;
		constexpr unsigned       Solid = BitB;
		for (const bool askerFirst : {false, true})
		{
			for (const bool twoViews : {true, false})
			{
				const QString label = QString("asker first %1, %2").arg(askerFirst).arg(twoViews ? "two views" : "control: both views wire");
				ccGLMemoryResidency residency;
				residency.budget().setLimit(100);
				KindCache             family(residency, Key(1), {30, 30});
				ccGLMemoryReservation asker(residency, Key(2)); // less important: it can only take unused kinds

				// one paint of each view: the family builds its wire, then its solid
				residency.beginFrame(ViewA);
				QCOMPARE(family.draw(1, Wire), ccGLReserveResult::Taken);
				residency.endFrame();
				residency.beginFrame(ViewB);
				QCOMPARE(family.draw(1, Solid), ccGLReserveResult::Taken);
				residency.endFrame();
				QCOMPARE(family.builds, 2u);

				for (int paint = 0; paint < 8; ++paint)
				{
					const bool inA = (paint % 2 == 0);
					// the control: view B leaves the solid kind too (both views draw the wire)
					const unsigned kinds = (inA || !twoViews) ? Wire : Solid;
					residency.beginFrame(inA ? ViewA : ViewB);
					// 60 asked, 40 of room: only an unused kind of the family could cover it
					if (askerFirst)
					{
						asker.markDrawn(9, false);
						(void)asker.reserveFor(60);
					}
					QVERIFY2(family.draw(1, kinds) == ccGLReserveResult::Taken, qPrintable(label));
					if (!askerFirst)
					{
						asker.markDrawn(9, false);
						(void)asker.reserveFor(60);
					}
					residency.endFrame();
					residency.releaseRequested();
					if (!twoViews)
					{
						continue;
					}
					QVERIFY2(family.trims == 0, qPrintable(QString("%1, paint %2").arg(label).arg(paint)));
					QVERIFY2(family.built(KindA) && family.built(KindB), qPrintable(label));
					QVERIFY2(family.builds == 2, qPrintable(label));
					QVERIFY2(asker.bytes() == 0, qPrintable(label));
				}
				if (!twoViews)
				{
					// positive control: no view draws the solid kind: it is unused and goes for the asker
					QVERIFY2(family.trims >= 1, qPrintable(label));
					QVERIFY2(family.built(KindA) && !family.built(KindB), qPrintable(label));
					QVERIFY2(asker.bytes() == 60, qPrintable(label));
				}
			}
		}
	}

	//! B-3 and B5: an optional ask names the unused kinds of another holder, never a whole object, and claims nothing
	void optionalAskNamesOnlyUnusedKinds()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation low(residency, Key(1));
		KindCache             cache(residency, Key(2), {30, 20});
		ccGLMemoryReservation asker(residency, Key(3));

		residency.beginFrame();
		MakeResident(low, 30, 9);
		QCOMPARE(cache.draw(5, BitA | BitB), ccGLReserveResult::Taken);
		MakeResident(asker, 10, 1);
		residency.endFrame();
		residency.beginFrame();
		low.markDrawn(9, false);
		QCOMPARE(cache.draw(5, BitA), ccGLReserveResult::Taken);
		residency.endFrame();

		// 20 more with 10 of room: B (20 unused) is named; 'low' (a larger key) is not; nothing is taken now
		residency.beginFrame();
		asker.markDrawn(1, false);
		QVERIFY(!asker.reserveOptional(30));
		QVERIFY(cache.reservation().trimRequested());
		QVERIFY(!low.evictRequested());
		QCOMPARE(asker.bytes(), std::uint64_t(10));
		QCOMPARE(residency.roomFor(low), std::uint64_t(10)); // no claim
		residency.endFrame();
		residency.releaseRequested();
		QVERIFY(!cache.built(KindB));

		// more than the unused kinds cover: nothing is named
		residency.beginFrame();
		asker.markDrawn(1, false);
		QVERIFY(!asker.reserveOptional(100));
		QVERIFY(!low.evictRequested());
		QVERIFY(!cache.reservation().trimRequested());
		// the freed room is taken by the next optional ask
		QVERIFY(asker.reserveOptional(30));
		QCOMPARE(low.bytes(), std::uint64_t(30));
	}
	//! The holders that an ask names, against a model, through random changes of the holders: the importance order of
	//! the holder list follows every change (a draw with another rank or selected flag, an object that becomes hidden,
	//! bytes taken and given back, the focus setting, another owner ID, a pin, a holder destroyed and a new one)
	/** The model reads snapshot() (the rows in the order of registration, with the shown and focused state of each
	    holder): the holders with bytes of a larger key than the asker, the largest key first, ties in the order of
	    registration; whole objects until they cover the growth; none when they cannot (the class comment of
	    ccGLMemoryResidency). The budget is full and no claim is open at each ask. No unused kind.
	    Positive control: the run must hold asks that name one object, asks that name several, and refused asks.
	**/
	void namedObjectsFollowAModelThroughRandomChanges()
	{
		constexpr std::uint64_t Huge    = 1ull << 40;
		constexpr int           Objects = 40;
		constexpr int           Steps   = 1500;

		ccGLMemoryResidency residency; // first: every reservation is destroyed before it
		residency.budget().setLimit(Huge);
		std::mt19937 rng(20261209u); // the same numbers on every platform (no distribution object)
		const auto   pick = [&rng](unsigned n) { return static_cast<unsigned>(rng() % n); };

		struct Object
		{
			std::unique_ptr<ccGLMemoryReservation> a;
			std::unique_ptr<ccGLMemoryReservation> b;
		};
		std::vector<Object>                 objects(Objects);
		std::vector<ccGLMemoryReservation*> order; // the registered holders, in the order of registration
		std::size_t                         nextKey = 100; // the number of the next new key (Key)
		bool                                ok     = true; // every setup call did what the model assumes
		const auto                          make   = [&](Object& o)
		{
			const ccGLResidencyKey& key = Key(nextKey++);
			o.a.reset(new ccGLMemoryReservation(residency, key));
			o.b.reset(new ccGLMemoryReservation(residency, key));
			// the first use registers the holder
			ok = ok && o.a->resize(0) && o.b->resize(0);
			order.push_back(o.a.get());
			order.push_back(o.b.get());
		};
		const auto leave = [&](const ccGLMemoryReservation* h) { order.erase(std::find(order.begin(), order.end(), h)); };
		for (Object& o : objects)
		{
			make(o);
		}

		// the key of a row, and its order (the class comment of ccGLMemoryResidency)
		struct Key
		{
			int          shown;
			int          focused;
			std::int64_t rank;
		};
		const auto keyOf = [](const ccGLMemoryResidency::HolderInfo& row) { return Key{row.shown ? 0 : 1, row.focused ? 0 : 1, row.rank}; };
		const auto lessImportant = [](const Key& a, const Key& b)
		{
			if (a.shown != b.shown)
			{
				return a.shown > b.shown;
			}
			if (a.focused != b.focused)
			{
				return a.focused > b.focused;
			}
			return a.rank > b.rank;
		};

		int oneObject      = 0;
		int severalObjects = 0;
		int refused        = 0;
		for (int step = 0; step < Steps; ++step)
		{
			// one change
			Object&                o = objects[pick(Objects)];
			ccGLMemoryReservation* h = pick(2) ? o.a.get() : o.b.get();
			switch (pick(8))
			{
			case 0:
			case 1:
			{
				// a paint: about two objects of three draw; the others become hidden
				residency.beginFrame();
				for (Object& drawn : objects)
				{
					if (pick(3) == 0)
					{
						continue;
					}
					const std::int64_t rank     = 1 + pick(12); // few ranks: ties between objects
					const bool         selected = pick(4) == 0;
					drawn.a->markDrawn(rank, selected);
					// the other holder: sometimes another selected flag, sometimes another rank
					// one draw per statement: the compiler chooses the order of two draws in one argument list (#214)
					const std::int64_t otherRank     = pick(10) == 0 ? rank + 1 : rank;
					const bool         otherSelected = pick(8) == 0 ? !selected : selected;
					drawn.b->markDrawn(otherRank, otherSelected);
				}
				residency.endFrame();
				break;
			}
			case 2:
			case 3:
				// bytes taken or given back (the limit is huge: taken)
				ok = ok && h->resize(pick(3) == 0 ? 0 : 10 + pick(40));
				break;
			case 4:
				residency.setFocusSelection(!residency.focusSelection());
				break;
			case 5:
			{
				// another key: of the object, or of one holder only (the holders then are two objects)
				const ccGLResidencyKey& key = ResidencyTestKeys::Key(nextKey++);
				h->setKey(key);
				if (pick(4) != 0)
				{
					(h == o.a.get() ? o.b : o.a)->setKey(key);
				}
				break;
			}
			case 6:
				// a pin and its end: the holder leaves the list, then enters it again as a holder never drawn, the last one
				h->setPinned(true);
				h->setPinned(false);
				leave(h);
				order.push_back(h);
				break;
			default:
				// the object is destroyed; a new one takes its place
				leave(o.a.get());
				leave(o.b.get());
				make(o);
				break;
			}
			QVERIFY2(ok, "a setup call of the model failed");

			// the ask: a full budget, no claim, a random holder asks a random growth
			const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
			QCOMPARE(rows.size(), order.size());
			for (std::size_t i = 0; i < rows.size(); ++i)
			{
				QCOMPARE(rows[i].bytes, order[i]->bytes());
			}
			const std::size_t      askerRow = pick(static_cast<unsigned>(order.size()));
			ccGLMemoryReservation& asker    = *order[askerRow];
			const std::uint64_t    growth   = 1 + pick(120);
			const Key              askerKey = keyOf(rows[askerRow]);
			residency.budget().setLimit(residency.budget().inUse());

			// the model
			std::vector<std::size_t> candidates;
			for (std::size_t i = 0; i < rows.size(); ++i)
			{
				if (rows[i].bytes > 0 && rows[i].key != rows[askerRow].key && lessImportant(keyOf(rows[i]), askerKey))
				{
					candidates.push_back(i);
				}
			}
			std::stable_sort(candidates.begin(), candidates.end(), [&](std::size_t a, std::size_t b) { return lessImportant(keyOf(rows[a]), keyOf(rows[b])); });
			std::set<std::size_t>   named;
			std::set<ccGLResidencyKey::Id> namedOwners;
			std::uint64_t           freed = 0;
			for (const std::size_t c : candidates)
			{
				if (freed >= growth)
				{
					break;
				}
				if (!namedOwners.insert(rows[c].key).second)
				{
					continue;
				}
				for (std::size_t i = 0; i < rows.size(); ++i)
				{
					if (rows[i].key == rows[c].key && rows[i].bytes > 0)
					{
						named.insert(i);
						freed += rows[i].bytes;
					}
				}
			}
			const bool covered = freed >= growth;
			if (!covered)
			{
				named.clear();
				namedOwners.clear();
			}

			QCOMPARE(asker.reserveFor(asker.bytes() + growth), covered ? ccGLReserveResult::Evicting : ccGLReserveResult::Refused);
			for (std::size_t i = 0; i < order.size(); ++i)
			{
				if (order[i]->evictRequested() != (named.count(i) != 0))
				{
					QFAIL(qPrintable(QString("step %1: holder %2 of owner %3 is %4, the model says %5").arg(step).arg(i).arg(rows[i].key.value()).arg(order[i]->evictRequested() ? "named" : "not named", named.count(i) != 0 ? "named" : "not named")));
				}
			}
			oneObject += namedOwners.size() == 1 ? 1 : 0;
			severalObjects += namedOwners.size() > 1 ? 1 : 0;
			refused += covered ? 0 : 1;

			// the next step starts with room, no claim and no request
			residency.budget().setLimit(Huge);
			QCOMPARE(asker.reserveFor(asker.bytes()), ccGLReserveResult::Taken);
			residency.beginFrame();
		}
		// the run held every kind of ask (else the comparison above proved little)
		QVERIFY2(oneObject >= 50 && severalObjects >= 50 && refused >= 50, qPrintable(QString("asks that named one object: %1, several: %2, refused: %3").arg(oneObject).arg(severalObjects).arg(refused)));
	}

	//! The order of registration (snapshot()) through many removals: the holder list closes the empty places of the
	//! holders that left (more than half of 300 leave here), and the holders that stay keep their order; a new holder
	//! is the last one. The expected rows are the shape of the fixture
	void snapshotKeepsTheOrderOfRegistrationThroughRemovals()
	{
		constexpr int Count   = 300;
		constexpr int Removed = 240; // of the first 240 holders, four of five leave: 192 holders
		constexpr int Added   = 10;

		ccGLMemoryResidency residency; // first: every reservation is destroyed before it
		std::vector<std::unique_ptr<ccGLMemoryReservation>> holders;
		for (int i = 0; i < Count; ++i)
		{
			holders.emplace_back(new ccGLMemoryReservation(residency, Key(1000 + i)));
			QVERIFY(holders.back()->resize(1));
		}
		std::vector<ccGLResidencyKey::Id> expected;
		for (int i = 0; i < Count; ++i)
		{
			if (i < Removed && i % 5 != 0)
			{
				holders[i].reset();
			}
			else
			{
				expected.push_back(Key(1000 + i));
			}
		}
		for (int i = 0; i < Added; ++i)
		{
			holders.emplace_back(new ccGLMemoryReservation(residency, Key(2000 + i)));
			QVERIFY(holders.back()->resize(1));
			expected.push_back(Key(2000 + i));
		}
		QCOMPARE(expected.size(), std::size_t(Count - 192 + Added));

		const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
		QCOMPARE(rows.size(), expected.size());
		for (std::size_t i = 0; i < rows.size(); ++i)
		{
			QVERIFY(rows[i].key == expected[i]);
		}
		// every holder that stays is found, with its bytes; a holder that left is not an owner any more
		for (const std::unique_ptr<ccGLMemoryReservation>& h : holders)
		{
			if (h)
			{
				QVERIFY(residency.searchOf(*h).found);
			}
		}
		QCOMPARE(residency.bytesOf(Key(1000)), std::uint64_t(1));
		QCOMPARE(residency.bytesOf(Key(1001)), std::uint64_t(0));
		QCOMPARE(residency.bytesOf(Key(2000 + Added - 1)), std::uint64_t(1));

		// the importance order still names the least important holder: the last one registered (the largest rank)
		residency.beginFrame();
		std::int64_t rank = 0;
		for (const std::unique_ptr<ccGLMemoryReservation>& h : holders)
		{
			if (h)
			{
				h->markDrawn(++rank, false);
			}
		}
		residency.budget().setLimit(residency.budget().inUse()); // full
		QCOMPARE(holders.front()->reserveFor(2), ccGLReserveResult::Evicting);
		for (const std::unique_ptr<ccGLMemoryReservation>& h : holders)
		{
			if (h)
			{
				QCOMPARE(h->evictRequested(), h == holders.back());
			}
		}
	}
};

QTEST_MAIN(TestGLMemoryResidency)
#include "TestGLMemoryResidency.moc"
