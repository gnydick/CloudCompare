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

// GPU memory budget (ccGLMemoryBudget) and its automatic limit (ccGLAutomaticBudget).
// The budget tests need no GL. The automatic limit needs a current context.
// No image is drawn, so no view is set (view rule: draw tests only).

// qCC_db
#include <ccGLMemoryResidency.h>

// Local
#include "GLTestHarness.h"

// Qt
#include <QObject>
#include <QOpenGLFunctions_2_1>
#include <QTest>

// System
#include <cstdint>
#include <limits>

class TestGLMemoryBudget : public QObject
{
	Q_OBJECT

  private slots:
	void newBudgetIsEmptyWithFallbackLimit()
	{
		ccGLMemoryBudget budget;
		QCOMPARE(budget.limit(), ccGLMemoryBudget::FallbackLimit);
		QCOMPARE(budget.inUse(), std::uint64_t(0));
		QCOMPARE(budget.generation(), std::uint64_t(0));
	}

	void refusesAboveLimit()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		QVERIFY(budget.reserve(600));
		QVERIFY(!budget.reserve(401)); // 600 + 401 > 1000
		QCOMPARE(budget.inUse(), std::uint64_t(600)); // a refusal reserves nothing
		QVERIFY(budget.reserve(400)); // exact fit is allowed
		QCOMPARE(budget.inUse(), std::uint64_t(1000));
		QVERIFY(!budget.reserve(1));
	}

	void refusesWithoutWrapping()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		QVERIFY(budget.reserve(10));
		// 10 + max wraps to 9 in 64 bits: it must still be refused
		QVERIFY(!budget.reserve(std::numeric_limits<std::uint64_t>::max()));
		QCOMPARE(budget.inUse(), std::uint64_t(10));
	}

	void releaseReturnsBytes()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		QVERIFY(budget.reserve(1000));
		QVERIFY(!budget.reserve(1));
		budget.release(300);
		QCOMPARE(budget.inUse(), std::uint64_t(700));
		QVERIFY(budget.reserve(300));
		QCOMPARE(budget.inUse(), std::uint64_t(1000));
	}

	void releaseMoreThanInUseStopsAtZero()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		QVERIFY(budget.reserve(100));
		budget.release(500); // a caller bug: the counter must not wrap
		QCOMPARE(budget.inUse(), std::uint64_t(0));
		QVERIFY(!budget.reserve(1001));
	}

	void lowerLimitBumpsGeneration()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		const std::uint64_t before = budget.generation();
		budget.setLimit(999);
		QVERIFY(budget.generation() > before);
		QCOMPARE(budget.limit(), std::uint64_t(999));
	}

	void higherLimitKeepsGeneration()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		const std::uint64_t before = budget.generation();
		budget.setLimit(1001);
		QCOMPARE(budget.generation(), before);
		budget.setLimit(1001); // the same value is not a lower one
		QCOMPARE(budget.generation(), before);
		QCOMPARE(budget.limit(), std::uint64_t(1001));
	}

	void reserveAfterLimitFellBelowInUse()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		QVERIFY(budget.reserve(800));
		budget.setLimit(500); // in use is now above the limit
		QCOMPARE(budget.inUse(), std::uint64_t(800));
		QVERIFY(!budget.reserve(1));
		QVERIFY(budget.reserve(0)); // zero bytes always fit
		budget.release(800);
		QVERIFY(budget.reserve(500));
	}

	void roomIsLimitMinusInUse()
	{
		ccGLMemoryBudget budget;
		budget.setLimit(1000);
		QCOMPARE(budget.room(), std::uint64_t(1000));
		QVERIFY(budget.reserve(300));
		QCOMPARE(budget.room(), std::uint64_t(700));
		budget.setLimit(200); // in use above the limit: no room, no wrap
		QCOMPARE(budget.room(), std::uint64_t(0));
	}

	void reservationHoldsItsBytes()
	{
		ccGLMemoryResidency residency;
		ccGLMemoryBudget&   budget = residency.budget();
		budget.setLimit(1000);
		{
			ccGLMemoryReservation r(residency, 1);
			QCOMPARE(r.bytes(), std::uint64_t(0));
			QVERIFY(r.resize(600));
			QCOMPARE(budget.inUse(), std::uint64_t(600));
			// a refused growth changes nothing
			QVERIFY(!r.resize(1001));
			QCOMPARE(r.bytes(), std::uint64_t(600));
			QCOMPARE(budget.inUse(), std::uint64_t(600));
			// a shrink gives the difference back
			QVERIFY(r.resize(100));
			QCOMPARE(budget.inUse(), std::uint64_t(100));
			r.clear();
			QCOMPARE(budget.inUse(), std::uint64_t(0));
			QVERIFY(r.resize(400));
		}
		// the destructor gives the bytes back
		QCOMPARE(budget.inUse(), std::uint64_t(0));
	}

	void reservationGenerationAfterLimitFell()
	{
		ccGLMemoryResidency   residency;
		ccGLMemoryBudget&     budget = residency.budget();
		ccGLMemoryReservation a(residency, 1);
		ccGLMemoryReservation b(residency, 2);
		budget.setLimit(1000);
		QVERIFY(a.resize(500));
		QVERIFY(b.resize(500));
		QVERIFY(!a.generationChanged()); // positive control: no fall yet

		budget.setLimit(600); // fits one of them
		QVERIFY(a.generationChanged());
		QVERIFY(b.generationChanged());
		// clear() stores the generation, then a refused resize keeps 0 bytes
		a.clear();
		QVERIFY(!a.generationChanged());
		QVERIFY(!a.resize(500)); // b still holds its bytes
		QCOMPARE(a.bytes(), std::uint64_t(0));
		QVERIFY(b.resize(500)); // the same count is no growth: it always succeeds and stores the generation
		QCOMPARE(b.bytes(), std::uint64_t(500));
		QCOMPARE(budget.inUse(), std::uint64_t(500));
		QVERIFY(!b.generationChanged());
	}

	void destroyedReservationGivesBytesBackOnce()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(1000);
		{
			ccGLMemoryReservation r(residency, 1);
			QVERIFY(r.resize(300));
			r.clear();
			QVERIFY(r.resize(200));
		}
		QCOMPARE(residency.budget().inUse(), std::uint64_t(0));
		QVERIFY(residency.snapshot().empty());
	}

	void processResidencyIsOneObject()
	{
		QCOMPARE(&ccGLProcessMemoryResidency(), &ccGLProcessMemoryResidency());
		QCOMPARE(&ccGLProcessMemoryResidency().budget(), &ccGLProcessMemoryResidency().budget());
	}

	void automaticBudgetIsPositive()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		const std::uint64_t value = ccGLAutomaticBudget(h.gl());
		qInfo("automatic budget: %llu bytes (%.3f GiB)",
		      static_cast<unsigned long long>(value),
		      double(value) / double(1ull << 30));
		QVERIFY(value > 0);
		QCOMPARE(h.gl()->glGetError(), GLenum(GL_NO_ERROR)); // the read leaves no GL error
	}

	void automaticBudgetWithoutGLIsFallback()
	{
		QCOMPARE(ccGLAutomaticBudget(nullptr), ccGLMemoryBudget::FallbackLimit);
	}
};

QTEST_MAIN(TestGLMemoryBudget)
#include "TestGLMemoryBudget.moc"
