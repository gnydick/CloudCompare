// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// Measures and console line of the LOD frame-rate test (#65). No GL.

// qCC_db
#include <ccStateSnapshot.h>

// Qt
#include <QTest>

// System
#include <limits>

namespace
{
	struct State
	{
		bool   shown  = true;
		int    count  = 3;
		double depth  = std::numeric_limits<double>::quiet_NaN();
		float  pos[4] = {1.0f, 2.0f, 3.0f, 4.0f};
		int*   object = nullptr;
	};

	ccStateSnapshot SnapshotOf(const State& state)
	{
		ccStateSnapshot snapshot;
		snapshot.add(state.shown);
		snapshot.add(state.count);
		snapshot.add(state.depth);
		snapshot.add(state.pos);
		snapshot.add(state.object);
		return snapshot;
	}
} // namespace

//! A copy of the values of a state (ccStateSnapshot)
class TestStateSnapshot : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The same values give equal copies, also for a 'not a number' value
	void sameValuesAreEqual()
	{
		const State a;
		const State b;
		QVERIFY(SnapshotOf(a) == SnapshotOf(b));
		QVERIFY(!(SnapshotOf(a) != SnapshotOf(b)));
		QVERIFY(ccStateSnapshot() == ccStateSnapshot());
	}

	//! A change of each value gives another copy
	void eachValueCounts()
	{
		const ccStateSnapshot before = SnapshotOf(State());
		int                   object = 0;
		{
			State state;
			state.shown = false;
			QVERIFY(SnapshotOf(state) != before);
		}
		{
			State state;
			state.count = 4;
			QVERIFY(SnapshotOf(state) != before);
		}
		{
			State state;
			state.depth = 1.0;
			QVERIFY(SnapshotOf(state) != before);
		}
		{
			State state;
			state.pos[3] = 5.0f;
			QVERIFY(SnapshotOf(state) != before);
		}
		{
			State state;
			state.object = &object;
			QVERIFY(SnapshotOf(state) != before);
		}
	}

	//! One value more, or the values in another order, give another copy
	void countAndOrderCount()
	{
		ccStateSnapshot one;
		one.add(1);
		ccStateSnapshot oneTwo = one;
		oneTwo.add(2);
		ccStateSnapshot twoOne;
		twoOne.add(2);
		twoOne.add(1);
		QVERIFY(one != oneTwo);
		QVERIFY(oneTwo != twoOne);
		QVERIFY(one != ccStateSnapshot());
	}
};

QTEST_APPLESS_MAIN(TestStateSnapshot)
#include "TestStateSnapshot.moc"
