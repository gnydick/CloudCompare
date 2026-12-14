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

// The exact stride of the moving draw (#65, ruling 13). No GL, no view.

// qCC_db
#include <ccGLDecimStep.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <cstdint>

class TestDecimStep : public QObject
{
	Q_OBJECT

  private slots:
	void largeCountRoundsUp()
	{
		// a float quotient gives 2 here: 100,000,001 is not representable in a float
		QCOMPARE(ccGLDecimStepExact(100000001u, 50000000u), 3u);
		QCOMPARE(ccGLDecimStepExact(100000000u, 50000000u), 2u);
		QCOMPARE(ccGLDecimStepExact(4294967295u, 1u), 4294967295u);
	}

	void smallCases()
	{
		QCOMPARE(ccGLDecimStepExact(0u, 50000000u), 1u);
		QCOMPARE(ccGLDecimStepExact(10u, 50000000u), 1u);
		QCOMPARE(ccGLDecimStepExact(300000u, 100000u), 3u);
		QCOMPARE(ccGLDecimStepExact(300001u, 100000u), 4u);
		QCOMPARE(ccGLDecimStepExact(300000u, 0u), 300000u); // 0 is taken as 1
	}

	//! Positive control: the old float formula is wrong at the pinned case, so the test can fail
	void floatFormulaWasWrong()
	{
		const unsigned old = static_cast<unsigned>(std::ceil(static_cast<float>(100000001u) / 50000000u));
		QCOMPARE(old, 2u);
	}

	//! #198: a stride of step(count) over 'count' elements draws ceil(count / step) of them: at most the limit, and
	//! more than half of it when the count is above the limit (the step is the smallest one that keeps the limit)
	void stepDrawsAtMostTheLimit()
	{
		for (unsigned limit : {1u, 2u, 3u, 1000u, 2500000u, 50000000u, 4294967295u})
		{
			for (unsigned count : {1u, 2u, 999u, 1000u, 1001u, 3000u, 10000000u, 100000001u, 4294967295u})
			{
				const std::uint64_t step  = ccGLMovingLimit::Of(limit).step(count);
				const std::uint64_t drawn = (std::uint64_t(count) + step - 1) / step;
				QVERIFY(drawn <= limit);
				if (count <= limit)
				{
					QCOMPARE(step, std::uint64_t(1)); // no reduction at or below the limit
				}
				else
				{
					QVERIFY(2 * drawn > limit);
					// the step below it draws more than the limit
					QVERIFY((std::uint64_t(count) + step - 2) / (step - 1) > limit);
				}
			}
		}
	}

	//! Arithmetic cases: 10,000 over 3,000 is step 4 (2,500 drawn); 300,000 over 100,000 is step 3 (100,000 drawn)
	void stepCases()
	{
		QCOMPARE(ccGLMovingLimit::Of(3000).step(10000), 4u);
		QCOMPARE(ccGLMovingLimit::Of(5000).step(10000), 2u);
		QCOMPARE(ccGLMovingLimit::Of(100000).step(300000), 3u);
		QCOMPARE(ccGLMovingLimit::Of(100000).step(300001), 4u);
		QCOMPARE(ccGLMovingLimit::Of(4294967295u).step(4294967295u), 1u);
	}

	//! No limit: step 1 for every count. A limit of 0 is the smallest limit (as Of(1))
	void limitEdges()
	{
		QCOMPARE(ccGLMovingLimit::None().step(4294967295u), 1u);
		QVERIFY(!ccGLMovingLimit::None().any());
		QCOMPARE(ccGLMovingLimit::Of(0), ccGLMovingLimit::Of(1));
		QVERIFY(ccGLMovingLimit::Of(0).any());
		QVERIFY(ccGLMovingLimit::Of(1000) != ccGLMovingLimit::Of(1001));
	}
};

QTEST_APPLESS_MAIN(TestDecimStep)
#include "TestDecimStep.moc"
