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

// Median and 90th percentile of durations, nearest-rank rule (LOD frame-rate test, #65)

// qCC_db
#include <ccDurationSummary.h>

// Qt
#include <QTest>

class TestDurationSummary : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void emptyIsZero()
	{
		const ccDurationSummary s = ccDurationSummary::Of({});
		QCOMPARE(s.count(), std::size_t(0));
		QCOMPARE(s.median(), std::int64_t(0));
		QCOMPARE(s.p90(), std::int64_t(0));
	}

	void oneValue()
	{
		const ccDurationSummary s = ccDurationSummary::Of({7});
		QCOMPARE(s.count(), std::size_t(1));
		QCOMPARE(s.median(), std::int64_t(7));
		QCOMPARE(s.p90(), std::int64_t(7));
	}

	//! Any order: rank ceil(5 / 2) = 3 and rank ceil(4.5) = 5 of the sorted values
	void unsortedFive()
	{
		const ccDurationSummary s = ccDurationSummary::Of({5, 1, 4, 2, 3});
		QCOMPARE(s.count(), std::size_t(5));
		QCOMPARE(s.median(), std::int64_t(3));
		QCOMPARE(s.p90(), std::int64_t(5));
	}

	//! 1..10: rank 5 and rank 9
	void tenValues()
	{
		const ccDurationSummary s = ccDurationSummary::Of({10, 9, 8, 7, 6, 5, 4, 3, 2, 1});
		QCOMPARE(s.median(), std::int64_t(5));
		QCOMPARE(s.p90(), std::int64_t(9));
	}

	//! Positive control: a rank, not a mean (the mean of these is 25.75)
	void notTheMean()
	{
		const ccDurationSummary s = ccDurationSummary::Of({1, 1, 1, 100});
		QCOMPARE(s.median(), std::int64_t(1));
		QCOMPARE(s.p90(), std::int64_t(100));
	}
};

QTEST_MAIN(TestDurationSummary)
#include "TestDurationSummary.moc"
