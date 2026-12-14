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

// The clouds of CloudFixtures are the same with every compiler (#214): each number of the generator goes to a fixed
// coordinate. The expected values come from arithmetic on the generator, written here apart from the fixtures.

#include "CloudFixtures.h"
#include "FixtureDraws.h"

// qCC_db
#include <ccNormalVectors.h>
#include <ccPointCloud.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace
{
	//! The generator of the fixtures, written again for the expected values (on purpose not the code under test)
	/** state = state x 1664525 + 1013904223 modulo 2^32; a draw is the high 24 bits of the new state.
	    The draws of point 0 of seed 12345 are checked against hand arithmetic in oracleFollowsHandArithmetic.
	**/
	class Oracle
	{
	  public:
		explicit Oracle(std::uint32_t seed)
		    : m_state(seed)
		{
		}

		//! The next draw as its 24-bit integer (the fixture's number is this value / 2^24)
		std::uint32_t bits()
		{
			m_state = m_state * 1664525u + 1013904223u;
			return m_state >> 8;
		}

		//! The next draw as the number in [0, 1) of the fixtures
		double number()
		{
			return Number(bits());
		}

		//! The number in [0, 1) of a 24-bit draw
		static double Number(std::uint32_t bits)
		{
			return static_cast<double>(bits) / 16777216.0; // 2^24
		}

	  private:
		std::uint32_t m_state;
	};

	//! The 5 draws of the two first points of MakeCloud (seed 12345), by hand
	/** Draw 1: 12345 x 1664525 + 1013904223 = 21562465348 = 5 x 2^32 + 87628868; 87628868 / 256 = 342300 (rest 68).
	    The next states (each one the state before x 1664525 + 1013904223 modulo 2^32) and their high 24 bits:
	    71072467 -> 277626, 2332836374 -> 9112642, 2726892157 -> 10651922, 3908547000 -> 15267761,
	    483019191 -> 1886793, 2129828778 -> 8319643, 2355140353 -> 9199767, 2560230508 -> 10000900, 3364893915 -> 13144116.
	**/
	constexpr std::array<std::uint32_t, 10> HandDraws = {342300u, 277626u, 9112642u, 10651922u, 15267761u,
	                                                     1886793u, 8319643u, 9199767u, 10000900u, 13144116u};

	// What the stream of the fixtures refuses at compile time (#214).
	// A draw returns nothing: it cannot be an argument or an operand, where the compiler chooses the order of the calls
	static_assert(std::is_void_v<decltype(std::declval<FixtureDraws::Stream&>().next(std::declval<std::array<double, 3>&>()))>,
	              "a draw of FixtureDraws::Stream must return nothing");
	// no copy: a copy would give the same numbers again
	static_assert(!std::is_copy_constructible_v<FixtureDraws::Stream> && !std::is_copy_assignable_v<FixtureDraws::Stream>,
	              "FixtureDraws::Stream must not be copied");

	//! Number of points of the cloud of the smoke test BenchMeshDrawSmoke_scenarioCutCloud
	constexpr unsigned CutCloudPoints = 4096;

	PointCoordinateType Coordinate(double value)
	{
		return static_cast<PointCoordinateType>(value);
	}

	//! The normal index that the cloud stores for the draws 'nx' and 'ny' of a point
	CompressedNormType NormalIndex(double nx, double ny)
	{
		CCVector3 n(Coordinate(nx - 0.5), Coordinate(ny - 0.5), 1);
		n.normalize();
		return ccNormalVectors::GetNormIndex(n);
	}
} // namespace

class TestCloudFixtures : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void oracleFollowsHandArithmetic();
	void streamFollowsHandArithmetic();
	void randomCloudDrawsXThenYThenZ();
	void randomCloudFollowsTheOracle();
	void normalsDrawXThenY();
	void scanCloudFollowsTheOracle();
	void octantCloudFollowsTheOracle();
	void cutCloudKeptPoints();
};

//! The oracle of this file gives the draws worked out by hand: the other tests may trust it
void TestCloudFixtures::oracleFollowsHandArithmetic()
{
	Oracle oracle(12345u);
	for (std::uint32_t expected : HandDraws)
	{
		QCOMPARE(oracle.bits(), expected);
	}
}

//! FixtureDraws::Stream fills an array in index order with the draws worked out by hand
void TestCloudFixtures::streamFollowsHandArithmetic()
{
	FixtureDraws::Stream  stream(12345u);
	std::array<double, 5> first{};
	std::array<double, 5> second{};
	stream.next(first);
	stream.next(second);
	for (std::size_t i = 0; i < 5; ++i)
	{
		QCOMPARE(first[i], Oracle::Number(HandDraws[i]));
		QCOMPARE(second[i], Oracle::Number(HandDraws[5 + i]));
	}
}

//! Point 0 and point 1 of MakeCloud: x from the first draw of the point, y from the second, z from the third
/** The expected values are the hand draws only: no generator runs for them. **/
void TestCloudFixtures::randomCloudDrawsXThenYThenZ()
{
	const std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(2);
	QVERIFY(cloud);
	QCOMPARE(cloud->size(), 2u);

	// the test can tell the orders apart: the first and the third draw of each point differ
	QVERIFY(HandDraws[0] != HandDraws[2]);
	QVERIFY(HandDraws[5] != HandDraws[7]);

	for (unsigned i = 0; i < 2; ++i)
	{
		const CCVector3* p = cloud->getPoint(i);
		QCOMPARE(p->x, Coordinate(10.0 * Oracle::Number(HandDraws[5 * i])));
		QCOMPARE(p->y, Coordinate(10.0 * Oracle::Number(HandDraws[5 * i + 1])));
		QCOMPARE(p->z, Coordinate(Oracle::Number(HandDraws[5 * i + 2])));
	}
}

//! Every point of a MakeCloud of 4096: 5 draws per point, in the order x, y, z, normal x, normal y
void TestCloudFixtures::randomCloudFollowsTheOracle()
{
	const std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(CutCloudPoints);
	QVERIFY(cloud);
	QCOMPARE(cloud->size(), CutCloudPoints);

	Oracle oracle(12345u);
	for (unsigned i = 0; i < CutCloudPoints; ++i)
	{
		const double x  = oracle.number();
		const double y  = oracle.number();
		const double z  = oracle.number();
		const double nx = oracle.number();
		const double ny = oracle.number();

		const CCVector3* p = cloud->getPoint(i);
		QCOMPARE(p->x, Coordinate(10.0 * x));
		QCOMPARE(p->y, Coordinate(10.0 * y));
		QCOMPARE(p->z, Coordinate(z));
		QCOMPARE(cloud->getPointNormalIndex(i), NormalIndex(nx, ny));
	}
}

//! The normal of point 0 and of point 1 of MakeCloud: x from the fourth draw of the point, y from the fifth
void TestCloudFixtures::normalsDrawXThenY()
{
	const std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(2);
	QVERIFY(cloud);
	QVERIFY(cloud->hasNormals());

	for (unsigned i = 0; i < 2; ++i)
	{
		const double fourth = Oracle::Number(HandDraws[5 * i + 3]);
		const double fifth  = Oracle::Number(HandDraws[5 * i + 4]);
		// the test can tell the orders apart: the other order gives another stored normal
		QVERIFY(NormalIndex(fourth, fifth) != NormalIndex(fifth, fourth));
		QCOMPARE(cloud->getPointNormalIndex(i), NormalIndex(fourth, fifth));
	}
}

//! PointOrder::Scan: the same 5 draws per point, x and y inside the cell of the point
/** The points of this order had one draw per statement before #214 (only the normals failed here before the change):
    the test guards the move of the fixtures to the shared stream of draws.
**/
void TestCloudFixtures::scanCloudFollowsTheOracle()
{
	constexpr unsigned                  Count = 4096;
	const std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(Count, CloudFixtures::PointOrder::Scan);
	QVERIFY(cloud);
	QCOMPARE(cloud->size(), Count);

	// point 0 by hand: cell (0, 0), so x = 10 x (0 + first draw) / 1024
	QCOMPARE(cloud->getPoint(0)->x, Coordinate(10.0 * (0 + Oracle::Number(HandDraws[0])) / 1024));
	QCOMPARE(cloud->getPoint(0)->y, Coordinate(10.0 * (0 + Oracle::Number(HandDraws[1])) / 1024));
	QCOMPARE(cloud->getPoint(0)->z, Coordinate(Oracle::Number(HandDraws[2])));

	Oracle oracle(12345u);
	for (unsigned i = 0; i < Count; ++i)
	{
		unsigned column = 0;
		unsigned row    = 0;
		CloudFixtures::ScanCell(i, Count, column, row);
		const double x  = oracle.number();
		const double y  = oracle.number();
		const double z  = oracle.number();
		const double nx = oracle.number();
		const double ny = oracle.number();

		const CCVector3* p = cloud->getPoint(i);
		QCOMPARE(p->x, Coordinate(10.0 * (column + x) / CloudFixtures::ScanGridSide));
		QCOMPARE(p->y, Coordinate(10.0 * (row + y) / CloudFixtures::ScanGridSide));
		QCOMPARE(p->z, Coordinate(z));
		QCOMPARE(cloud->getPointNormalIndex(i), NormalIndex(nx, ny));
	}
}

//! MakeOctantCloud: the corner of each octant, then 3 draws per point in the order x, y, z (seed 24680)
/** This fixture had one draw per statement before #214 (the test passed before the change): it guards the move of the
    fixtures to the shared stream of draws.
**/
void TestCloudFixtures::octantCloudFollowsTheOracle()
{
	const std::array<unsigned, 8>       counts = {3, 1, 4, 2, 5, 3, 2, 6};
	const CCVector3                     origin(1, -2, 3);
	const PointCoordinateType           side  = 4;
	const std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeOctantCloud(counts, origin, side);
	QVERIFY(cloud);
	QCOMPARE(cloud->size(), 26u); // the sum of the counts

	Oracle   oracle(24680u);
	unsigned index = 0;
	for (unsigned octant = 0; octant < 8; ++octant)
	{
		const bool highX = (octant & 1u) != 0;
		const bool highY = (octant & 2u) != 0;
		const bool highZ = (octant & 4u) != 0;
		// the corner
		const CCVector3 corner = origin + CCVector3(highX ? side : 0, highY ? side : 0, highZ ? side : 0);
		QCOMPARE(cloud->getPoint(index)->x, corner.x);
		QCOMPARE(cloud->getPoint(index)->y, corner.y);
		QCOMPARE(cloud->getPoint(index)->z, corner.z);
		++index;
		for (unsigned i = 1; i < counts[octant]; ++i, ++index)
		{
			const double    x        = (highX ? 0.52 : 0.02) + 0.46 * oracle.number();
			const double    y        = (highY ? 0.52 : 0.02) + 0.46 * oracle.number();
			const double    z        = (highZ ? 0.52 : 0.02) + 0.46 * oracle.number();
			const CCVector3 expected = origin + CCVector3(Coordinate(x * side), Coordinate(y * side), Coordinate(z * side));
			QCOMPARE(cloud->getPoint(index)->x, expected.x);
			QCOMPARE(cloud->getPoint(index)->y, expected.y);
			QCOMPARE(cloud->getPoint(index)->z, expected.z);
		}
	}
	QCOMPARE(index, 26u);
}

//! The count that the smoke test BenchMeshDrawSmoke_scenarioCutCloud expects (CC_CUT_CLOUD_KEPT_POINTS of the CMake file)
/** The last frame of the smoke hides x < centre, the centre of the box of the cloud in X. The count comes from the oracle
    (x of point i = the first of its 5 draws x 10), not from a run of the bench. The same value goes to the regex of the
    smoke test and to this test: one definition in the CMake file.
**/
void TestCloudFixtures::cutCloudKeptPoints()
{
	// from the oracle alone
	std::array<PointCoordinateType, CutCloudPoints> xs{};
	Oracle                                          oracle(12345u);
	for (PointCoordinateType& x : xs)
	{
		x = Coordinate(10.0 * oracle.number());
		for (int other = 0; other < 4; ++other)
		{
			oracle.bits(); // y, z, normal x, normal y
		}
	}
	PointCoordinateType minX = xs[0];
	PointCoordinateType maxX = xs[0];
	for (PointCoordinateType x : xs)
	{
		minX = std::min(minX, x);
		maxX = std::max(maxX, x);
	}
	const PointCoordinateType centre = (minX + maxX) * static_cast<PointCoordinateType>(0.5);
	unsigned                  kept   = 0;
	unsigned                  onCut  = 0;
	for (PointCoordinateType x : xs)
	{
		kept += (x >= centre) ? 1 : 0;
		onCut += (x == centre) ? 1 : 0;
	}
	QCOMPARE(onCut, 0u); // no point at the centre: the two halves of the cut share no point
	QCOMPARE(kept, static_cast<unsigned>(CC_CUT_CLOUD_KEPT_POINTS));

	// the cloud of the fixture, cut as the bench cuts it
	const std::unique_ptr<ccPointCloud> cloud = CloudFixtures::MakeCloud(CutCloudPoints);
	QVERIFY(cloud);
	const PointCoordinateType centreX = cloud->getOwnBB().getCenter().x;
	unsigned                  visible = 0;
	for (unsigned i = 0; i < cloud->size(); ++i)
	{
		visible += (cloud->getPoint(i)->x < centreX) ? 0 : 1;
	}
	QCOMPARE(visible, static_cast<unsigned>(CC_CUT_CLOUD_KEPT_POINTS));
}

QTEST_MAIN(TestCloudFixtures)
#include "TestCloudFixtures.moc"
