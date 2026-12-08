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

// qCC_db
#include <ccGLDrawContext.h>
#include <ccLODCycle.h>
#include <ccOneWayFlag.h>
#include <ccPointCloudLOD.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

class ccGLWindowInterface;

namespace
{
	//! The owner of the flags of this test: the only code here that starts a new round of them
	class RoundOwner
	{
	  public:
		static void NewRound(ccOneWayFlag<RoundOwner>& flag)
		{
			flag.clear();
		}
	};

	//! A one-way flag of this test
	using Flag = ccOneWayFlag<RoundOwner>;
	//! The type of the two LOD flags of a frame: the window is their owner
	using FrameFlag = ccOneWayFlag<ccGLWindowInterface>;

	//! Whether "target |= answer" compiles
	template <typename Target, typename Answer, typename = void>
	struct HasOrAssign : std::false_type
	{
	};
	template <typename Target, typename Answer>
	struct HasOrAssign<Target, Answer, std::void_t<decltype(std::declval<Target&>() |= std::declval<Answer>())>> : std::true_type
	{
	};

	//! Whether "target = {}" compiles
	template <typename Target, typename = void>
	struct HasAssignFromBraces : std::false_type
	{
	};
	template <typename Target>
	struct HasAssignFromBraces<Target, std::void_t<decltype(std::declval<Target&>() = {})>> : std::true_type
	{
	};

	//! Whether "target.clear()" compiles in code that is not the owner of the target
	template <typename Target, typename = void>
	struct HasClear : std::false_type
	{
	};
	template <typename Target>
	struct HasClear<Target, std::void_t<decltype(std::declval<Target&>().clear())>> : std::true_type
	{
	};

	//! A look-alike of ccOneWayFlag without its guards: a bool makes one, so "flag = false" compiles, and any code clears it
	class LooseFlag
	{
	  public:
		constexpr LooseFlag() = default;
		constexpr LooseFlag(bool yes)
		    : m_yes(yes)
		{
		}
		LooseFlag& operator|=(bool answer)
		{
			m_yes = m_yes || answer;
			return *this;
		}
		void clear()
		{
			m_yes = false;
		}
		constexpr operator bool() const
		{
			return m_yes;
		}

	  private:
		bool m_yes = false;
	};

	//! A flag with no way to add an answer, and that does not read as a bool
	struct ClosedFlag
	{
	};

	//! A look-alike of ccPointCloudLOD::Pass without its guard: a level makes one
	class LoosePass
	{
	  public:
		explicit LoosePass(unsigned char level)
		    : m_level(level)
		{
		}
		unsigned char level() const
		{
			return m_level;
		}

	  private:
		unsigned char m_level;
	};

	//! A look-alike of ccLODCycle without its guard: a number makes one
	class LooseCycle
	{
	  public:
		constexpr LooseCycle() = default;
		explicit constexpr LooseCycle(std::uint64_t id)
		    : m_id(id)
		{
		}
		bool operator==(const LooseCycle& other) const
		{
			return m_id == other.m_id;
		}

	  private:
		std::uint64_t m_id = 0;
	};

	//! The call of ccPointCloudLOD::getIndexMap
	using GetIndexMap = decltype(&ccPointCloudLOD::getIndexMap);

	//! Number of pairs of equal cycles in a list
	size_t EqualPairs(const std::vector<ccLODCycle>& cycles)
	{
		size_t pairs = 0;
		for (size_t i = 0; i < cycles.size(); ++i)
		{
			for (size_t j = i + 1; j < cycles.size(); ++j)
			{
				if (cycles[i] == cycles[j])
				{
					++pairs;
				}
			}
		}
		return pairs;
	}
} // namespace

//! The guard types of the LOD cycle (#215): what each of them refuses, at compile time
/** A check that a type refuses something holds for any type that has no such member at all. So each check has a
    positive control in the same test: a look-alike type without the guard, for which the same trait gives the
    opposite answer. No GL.
**/
class TestLODGuards : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void noFlagFromABool();
	void noFlagFromAnotherFlag();
	void flagTakesAnswersAndReadsAsBool();
	void aYesStays();
	void noClearOutsideTheOwner();
	void frameFlagsAreOneWay();
	void noPassFromALevel();
	void indexMapTakesAPassOnly();
	void noCycleFromANumber();
	void nextNeverGivesTheSameCycleTwice();
};

void TestLODGuards::noFlagFromABool()
{
	// "flag = false" and "flag = true" do not compile, and no bool (or number) makes a flag
	QVERIFY(!(std::is_assignable_v<Flag&, bool>));
	QVERIFY(!(std::is_assignable_v<Flag&, int>));
	QVERIFY(!(std::is_constructible_v<Flag, bool>));
	QVERIFY(!(std::is_convertible_v<bool, Flag>));
	// the checks can see such an assignment: the type of the flags before #215, and a look-alike that a bool makes
	QVERIFY((std::is_assignable_v<bool&, bool>));
	QVERIFY((std::is_assignable_v<LooseFlag&, bool>));
	QVERIFY((std::is_assignable_v<LooseFlag&, int>));
	QVERIFY((std::is_constructible_v<LooseFlag, bool>));
	QVERIFY((std::is_convertible_v<bool, LooseFlag>));
}

void TestLODGuards::noFlagFromAnotherFlag()
{
	// "flag = ccOneWayFlag()", "flag = otherFlag" and "flag = {}" do not compile: each of them can take a yes back
	QVERIFY(!(std::is_copy_assignable_v<Flag>));
	QVERIFY(!(std::is_move_assignable_v<Flag>));
	QVERIFY(!(std::is_assignable_v<Flag&, Flag&>));
	QVERIFY(!(HasAssignFromBraces<Flag>::value));
	// the checks can see such an assignment: the type of the flags before #215, and a look-alike with the default assignment
	QVERIFY((std::is_copy_assignable_v<bool>));
	QVERIFY((std::is_copy_assignable_v<LooseFlag>));
	QVERIFY((std::is_move_assignable_v<LooseFlag>));
	QVERIFY((std::is_assignable_v<LooseFlag&, LooseFlag&>));
	QVERIFY((HasAssignFromBraces<LooseFlag>::value));
	QVERIFY((HasAssignFromBraces<bool>::value));
}

void TestLODGuards::flagTakesAnswersAndReadsAsBool()
{
	// a party adds its answer with |=, the reader takes a bool, the owner makes a flag with no yes
	QVERIFY((HasOrAssign<Flag, bool>::value));
	QVERIFY((std::is_convertible_v<Flag, bool>));
	QVERIFY((std::is_default_constructible_v<Flag>));
	// the checks can see a type with none of these
	QVERIFY(!(HasOrAssign<ClosedFlag, bool>::value));
	QVERIFY(!(std::is_convertible_v<ClosedFlag, bool>));
	QVERIFY(!(std::is_default_constructible_v<LoosePass>));
}

void TestLODGuards::aYesStays()
{
	// a new flag has no yes
	Flag flag;
	QCOMPARE(static_cast<bool>(flag), false);
	// no | no = no
	flag |= false;
	QCOMPARE(static_cast<bool>(flag), false);
	// no | yes = yes
	flag |= true;
	QCOMPARE(static_cast<bool>(flag), true);
	// yes | no = yes: a later no does not take the yes back
	flag |= false;
	QCOMPARE(static_cast<bool>(flag), true);
	// yes | yes = yes
	flag |= true;
	QCOMPARE(static_cast<bool>(flag), true);
	// the owner starts a new round
	RoundOwner::NewRound(flag);
	QCOMPARE(static_cast<bool>(flag), false);
	// |= gives the flag itself: (no | yes) | no = yes, in the same flag
	Flag& same = ((flag |= true) |= false);
	QCOMPARE(&same, &flag);
	QCOMPARE(static_cast<bool>(flag), true);
}

void TestLODGuards::noClearOutsideTheOwner()
{
	// "flag.clear()" does not compile in code that is not the owner of the flag: this test is not the owner
	QVERIFY(!(HasClear<Flag>::value));
	QVERIFY(!(HasClear<FrameFlag>::value));
	QVERIFY(!(HasClear<decltype(CC_DRAW_CONTEXT::moreLODPointsAvailable)>::value));
	QVERIFY(!(HasClear<decltype(CC_DRAW_CONTEXT::higherLODLevelsAvailable)>::value));
	// a flag of one owner is not a flag of another owner
	QVERIFY(!(std::is_same_v<Flag, FrameFlag>));
	QVERIFY(!(std::is_constructible_v<FrameFlag, Flag>));
	// the check can see a clear() that any code can call: a look-alike with a public clear(), and a list
	QVERIFY((HasClear<LooseFlag>::value));
	QVERIFY((HasClear<std::vector<int>>::value));
	// and it can see a type with no clear() at all
	QVERIFY(!(HasClear<ClosedFlag>::value));
}

void TestLODGuards::frameFlagsAreOneWay()
{
	// the two LOD flags of a frame are one-way flags: a cloud cannot write a no over the yes of another cloud
	QVERIFY((std::is_same_v<decltype(CC_DRAW_CONTEXT::moreLODPointsAvailable), FrameFlag>));
	QVERIFY((std::is_same_v<decltype(CC_DRAW_CONTEXT::higherLODLevelsAvailable), FrameFlag>));
	QVERIFY(!(std::is_assignable_v<decltype(CC_DRAW_CONTEXT::moreLODPointsAvailable)&, bool>));
	QVERIFY(!(std::is_assignable_v<decltype(CC_DRAW_CONTEXT::higherLODLevelsAvailable)&, bool>));
	// the checks can see a member of another type, and one that takes a bool: the LOD level of the same context
	QVERIFY(!(std::is_same_v<decltype(CC_DRAW_CONTEXT::currentLODLevel), FrameFlag>));
	QVERIFY((std::is_assignable_v<decltype(CC_DRAW_CONTEXT::currentLODLevel)&, bool>));
}

void TestLODGuards::noPassFromALevel()
{
	using Pass = ccPointCloudLOD::Pass;
	// no code outside ccPointCloudLOD makes a pass: not from nothing, not from a level
	QVERIFY(!(std::is_default_constructible_v<Pass>));
	QVERIFY(!(std::is_constructible_v<Pass, unsigned char>));
	QVERIFY(!(std::is_constructible_v<Pass, int>));
	QVERIFY(!(std::is_convertible_v<unsigned char, Pass>));
	// passAt is the source of a pass, and it can give none
	QVERIFY((std::is_same_v<decltype(std::declval<const ccPointCloudLOD&>().passAt(static_cast<unsigned char>(0), ccLODCycle())), std::optional<Pass>>));
	// the draw keeps the pass that passAt gave
	QVERIFY((std::is_copy_constructible_v<Pass>));
	// the checks can see a public constructor: a look-alike that a level makes
	QVERIFY((std::is_constructible_v<LoosePass, unsigned char>));
	QVERIFY((std::is_constructible_v<LoosePass, int>));
	QVERIFY((std::is_default_constructible_v<LooseFlag>));
	QVERIFY((std::is_convertible_v<bool, LooseFlag>));
}

void TestLODGuards::indexMapTakesAPassOnly()
{
	// getIndexMap takes no level, and no look-alike of a pass
	QVERIFY(!(std::is_invocable_v<GetIndexMap, ccPointCloudLOD&, unsigned char, unsigned&, unsigned&>));
	QVERIFY(!(std::is_invocable_v<GetIndexMap, ccPointCloudLOD&, int, unsigned&, unsigned&>));
	QVERIFY(!(std::is_invocable_v<GetIndexMap, ccPointCloudLOD&, LoosePass, unsigned&, unsigned&>));
	// the check can see the call
	QVERIFY((std::is_invocable_v<GetIndexMap, ccPointCloudLOD&, ccPointCloudLOD::Pass, unsigned&, unsigned&>));
}

void TestLODGuards::noCycleFromANumber()
{
	// Next is the only source of a new cycle: no number makes one
	QVERIFY(!(std::is_constructible_v<ccLODCycle, std::uint64_t>));
	QVERIFY(!(std::is_constructible_v<ccLODCycle, int>));
	QVERIFY(!(std::is_convertible_v<std::uint64_t, ccLODCycle>));
	QVERIFY(!(std::is_assignable_v<ccLODCycle&, std::uint64_t>));
	// a context that no view drives has the default cycle, and a frame copies the cycle of the frame before it
	QVERIFY((std::is_default_constructible_v<ccLODCycle>));
	QVERIFY((std::is_copy_constructible_v<ccLODCycle>));
	QVERIFY((std::is_same_v<decltype(CC_DRAW_CONTEXT::lodCycle), ccLODCycle>));
	// the checks can see a public constructor: a look-alike that a number makes
	QVERIFY((std::is_constructible_v<LooseCycle, std::uint64_t>));
	QVERIFY((std::is_constructible_v<LooseCycle, int>));
	QVERIFY((std::is_convertible_v<bool, LooseFlag>));
	QVERIFY((std::is_assignable_v<LooseFlag&, std::uint64_t>));
}

void TestLODGuards::nextNeverGivesTheSameCycleTwice()
{
	// Next is process-wide: 4 threads take 500 cycles each
	constexpr size_t                     Threads   = 4;
	constexpr size_t                     PerThread = 500;
	std::vector<std::vector<ccLODCycle>> taken(Threads);
	{
		std::vector<std::thread> threads;
		for (size_t t = 0; t < Threads; ++t)
		{
			threads.emplace_back([&taken, t]
			                     {
				                     taken[t].reserve(PerThread);
				                     for (size_t i = 0; i < PerThread; ++i)
				                     {
					                     taken[t].push_back(ccLODCycle::Next());
				                     } });
		}
		for (std::thread& thread : threads)
		{
			thread.join();
		}
	}
	std::vector<ccLODCycle> cycles;
	for (const std::vector<ccLODCycle>& part : taken)
	{
		cycles.insert(cycles.end(), part.begin(), part.end());
	}
	QCOMPARE(cycles.size(), Threads * PerThread);

	// no cycle is the cycle of a context that no view drives
	const ccLODCycle noView;
	size_t           defaults = 0;
	for (const ccLODCycle& cycle : cycles)
	{
		if (cycle == noView)
		{
			++defaults;
		}
	}
	QCOMPARE(defaults, size_t(0));
	// no two cycles are the same
	QCOMPARE(EqualPairs(cycles), size_t(0));

	// positive control: the counts can see a default cycle and a pair. One copy of a cycle makes one pair,
	// and one default cycle is one default
	QVERIFY(noView == ccLODCycle());
	QVERIFY(!(noView != ccLODCycle()));
	QVERIFY(cycles.front() != cycles.back());
	cycles.push_back(cycles.front());
	QCOMPARE(EqualPairs(cycles), size_t(1));
	cycles.push_back(noView);
	QCOMPARE(EqualPairs(cycles), size_t(1));
	QCOMPARE(static_cast<size_t>(std::count_if(cycles.begin(), cycles.end(), [&noView](const ccLODCycle& cycle)
	                                           { return cycle == noView; })),
	         size_t(1));
}

QTEST_MAIN(TestLODGuards)
#include "TestLODGuards.moc"
