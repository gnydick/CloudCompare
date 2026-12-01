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

	//! Task 15: the cached limit is the setting "When moved, decimate ... over" times the factor of its kind
	void cachedLimitIsSettingTimesFactor()
	{
		for (unsigned setting : {1u, 1000u, 2500000u, 50000000u})
		{
			const std::uint64_t meshLimit  = std::uint64_t(setting) * ccGLCachedMeshMovingFactor;
			const std::uint64_t cloudLimit = std::uint64_t(setting) * ccGLCachedCloudMovingFactor;
			if (meshLimit <= 0xFFFFFFFFull)
			{
				QCOMPARE(ccGLMovingLimit::CachedMesh(setting), ccGLMovingLimit::Of(static_cast<unsigned>(meshLimit)));
			}
			if (cloudLimit <= 0xFFFFFFFFull)
			{
				QCOMPARE(ccGLMovingLimit::CachedCloud(setting), ccGLMovingLimit::Of(static_cast<unsigned>(cloudLimit)));
			}
			for (unsigned count : {1u, 3000u, 10000000u, 4294967295u})
			{
				QCOMPARE(ccGLMovingLimit::CachedMesh(setting).step(count),
				         ccGLDecimStepExact(count, static_cast<unsigned>(std::min<std::uint64_t>(meshLimit, 0xFFFFFFFFull))));
				QCOMPARE(ccGLMovingLimit::CachedCloud(setting).step(count),
				         ccGLDecimStepExact(count, static_cast<unsigned>(std::min<std::uint64_t>(cloudLimit, 0xFFFFFFFFull))));
			}
		}
	}

	//! The product saturates (no wrap), and a setting of 0 is the smallest limit (as Of(0))
	void cachedLimitEdges()
	{
		QCOMPARE(ccGLMovingLimit::CachedMesh(4294967295u), ccGLMovingLimit::Of(4294967295u));
		QCOMPARE(ccGLMovingLimit::CachedCloud(4294967295u), ccGLMovingLimit::Of(4294967295u));
		QCOMPARE(ccGLMovingLimit::CachedMesh(4294967295u).step(4294967295u), 1u);
		QCOMPARE(ccGLMovingLimit::CachedMesh(0), ccGLMovingLimit::Of(1));
		QCOMPARE(ccGLMovingLimit::CachedCloud(0), ccGLMovingLimit::Of(1));
		QVERIFY(ccGLMovingLimit::CachedMesh(0).any());
	}

	//! Positive control: the factors are not 1, so a draw that used the setting alone would fail the tests above
	void factorsAreNotOne()
	{
		QVERIFY(ccGLMovingLimit::CachedMesh(1000) != ccGLMovingLimit::Of(1000));
		QVERIFY(ccGLMovingLimit::CachedCloud(1000) != ccGLMovingLimit::Of(1000));
	}
};

QTEST_APPLESS_MAIN(TestDecimStep)
#include "TestDecimStep.moc"
