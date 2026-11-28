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
#include <cmath>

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
};

QTEST_APPLESS_MAIN(TestDecimStep)
#include "TestDecimStep.moc"
