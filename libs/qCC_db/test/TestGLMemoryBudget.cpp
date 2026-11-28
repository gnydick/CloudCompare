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
#include <ccGLMemoryBudget.h>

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

	void processBudgetIsOneObject()
	{
		QCOMPARE(&ccCloudGLMemoryBudget(), &ccCloudGLMemoryBudget());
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
