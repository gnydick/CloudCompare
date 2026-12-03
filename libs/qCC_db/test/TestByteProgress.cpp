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

// Progress of a byte count on a fixed range, for files of any size (#184). No GL.

// qCC_db
#include <ccByteProgress.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <cstdint>

class TestByteProgress : public QObject
{
	Q_OBJECT

  private slots:
	void rangeIsPositive()
	{
		QVERIFY(ccByteProgress::Range > 0);
	}

	void endsAndMiddle_data()
	{
		QTest::addColumn<qint64>("total");
		QTest::newRow("1") << qint64(1);
		QTest::newRow("2^31-1") << qint64(2147483647);
		QTest::newRow("2^31") << qint64(2147483648LL);
		QTest::newRow("3.4e9") << qint64(3400000000LL);
		QTest::newRow("2^40") << qint64(1LL << 40);
		QTest::newRow("max") << qint64(INT64_MAX);
	}

	void endsAndMiddle()
	{
		QFETCH(qint64, total);
		QCOMPARE(ccByteProgress::Value(0, total), 0);
		QCOMPARE(ccByteProgress::Value(total, total), ccByteProgress::Range);
		const int middle = ccByteProgress::Value(total / 2, total);
		QVERIFY(middle >= 0 && middle <= ccByteProgress::Range);
		if (total >= 1000)
		{
			QVERIFY(qAbs(middle - ccByteProgress::Range / 2) <= 1);
		}
	}

	void monotonic()
	{
		const qint64 total = 3400000000LL;
		int          last  = -1;
		for (qint64 done = 0; done <= total; done += total / 997)
		{
			const int value = ccByteProgress::Value(done, total);
			QVERIFY(value >= last);
			QVERIFY(value >= 0 && value <= ccByteProgress::Range);
			last = value;
		}
	}

	void emptyOrOutOfRangeIsClamped()
	{
		QCOMPARE(ccByteProgress::Value(0, 0), 0);
		QCOMPARE(ccByteProgress::Value(5, 0), 0);
		QCOMPARE(ccByteProgress::Value(-1, 100), 0);
		QCOMPARE(ccByteProgress::Value(200, 100), ccByteProgress::Range);
	}
};

QTEST_GUILESS_MAIN(TestByteProgress)
#include "TestByteProgress.moc"
