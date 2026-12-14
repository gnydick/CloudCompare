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

// Block bounding boxes, clip-space frustum test and range merge (#69)

// qCC_db
#include <ccBlockBoxes.h>
#include <ccChunk.h>

// Qt
#include <QTest>

// System
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <random>

namespace
{
	std::vector<CCVector3> RandomPoints(std::size_t n, unsigned seed)
	{
		std::mt19937                          rng(seed);
		std::uniform_real_distribution<float> d(-100.0f, 100.0f);
		std::vector<CCVector3>                pts(n);
		for (CCVector3& p : pts)
		{
			// one draw per statement: the order of the draws is the same with every compiler (#214)
			const float x = d(rng);
			const float y = d(rng);
			const float z = d(rng);
			p             = CCVector3(x, y, z);
		}
		return pts;
	}

	//! 3 random vertex numbers below pointCount per triangle
	std::vector<unsigned> RandomTriangles(std::size_t triangleCount, std::size_t pointCount, unsigned seed)
	{
		std::mt19937                            rng(seed);
		std::uniform_int_distribution<unsigned> d(0, static_cast<unsigned>(pointCount - 1));
		std::vector<unsigned>                   vertices(3 * triangleCount);
		for (unsigned& v : vertices)
		{
			v = d(rng);
		}
		return vertices;
	}

	//! Column-major product a * b
	void Multiply(const double a[16], const double b[16], double out[16])
	{
		for (int c = 0; c < 4; ++c)
		{
			for (int r = 0; r < 4; ++r)
			{
				double s = 0;
				for (int k = 0; k < 4; ++k)
				{
					s += a[k * 4 + r] * b[c * 4 + k];
				}
				out[c * 4 + r] = s;
			}
		}
	}

	void Ortho(double l, double r, double b, double t, double n, double f, double m[16])
	{
		for (int i = 0; i < 16; ++i)
		{
			m[i] = 0;
		}
		m[0]  = 2 / (r - l);
		m[5]  = 2 / (t - b);
		m[10] = -2 / (f - n);
		m[12] = -(r + l) / (r - l);
		m[13] = -(t + b) / (t - b);
		m[14] = -(f + n) / (f - n);
		m[15] = 1;
	}

	void Perspective(double half, double n, double f, double m[16])
	{
		for (int i = 0; i < 16; ++i)
		{
			m[i] = 0;
		}
		m[0]  = n / half;
		m[5]  = n / half;
		m[10] = -(f + n) / (f - n);
		m[11] = -1;
		m[14] = -2 * f * n / (f - n);
	}

	void Translate(double x, double y, double z, double m[16])
	{
		for (int i = 0; i < 16; ++i)
		{
			m[i] = (i % 5 == 0) ? 1 : 0;
		}
		m[12] = x;
		m[13] = y;
		m[14] = z;
	}

	//! True when the point projects inside the NDC square in front of the eye
	bool InView(const double mvp[16], const float p[3])
	{
		const double x = mvp[0] * p[0] + mvp[4] * p[1] + mvp[8] * p[2] + mvp[12];
		const double y = mvp[1] * p[0] + mvp[5] * p[1] + mvp[9] * p[2] + mvp[13];
		const double w = mvp[3] * p[0] + mvp[7] * p[1] + mvp[11] * p[2] + mvp[15];
		return w > 0 && std::abs(x / w) <= 1 && std::abs(y / w) <= 1;
	}
} // namespace

class TestBlockBoxes : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void boxesHoldTheirPoints()
	{
		const std::size_t      n   = 300000; // 4 full blocks and a short one
		std::vector<CCVector3> pts = RandomPoints(n, 1);

		std::vector<ccBlockBoxes::Box> boxes;
		ccBlockBoxes::Compute(pts.data(), n, ccChunk::SIZE, boxes, ccParallel::Mode::Parallel);

		QCOMPARE(boxes.size(), std::size_t(5));
		for (std::size_t i = 0; i < n; ++i)
		{
			const ccBlockBoxes::Box& b = boxes[i / ccChunk::SIZE];
			for (int d = 0; d < 3; ++d)
			{
				QVERIFY(pts[i].u[d] >= b.min[d] && pts[i].u[d] <= b.max[d]);
			}
		}
		// tight: each side is reached by a point of its block
		for (std::size_t blk = 0; blk < boxes.size(); ++blk)
		{
			const std::size_t end = std::min((blk + 1) * ccChunk::SIZE, n);
			for (int d = 0; d < 3; ++d)
			{
				bool hitMin = false;
				bool hitMax = false;
				for (std::size_t i = blk * ccChunk::SIZE; i < end; ++i)
				{
					hitMin |= pts[i].u[d] == boxes[blk].min[d];
					hitMax |= pts[i].u[d] == boxes[blk].max[d];
				}
				QVERIFY(hitMin && hitMax);
			}
		}
	}

	void emptyInputGivesEmptyTable()
	{
		std::vector<ccBlockBoxes::Box> boxes(3);
		ccBlockBoxes::Compute(nullptr, 0, ccChunk::SIZE, boxes, ccParallel::Mode::Serial);
		QVERIFY(boxes.empty());
	}

	void parallelEqualsSerial()
	{
		const std::size_t      n   = 300000;
		std::vector<CCVector3> pts = RandomPoints(n, 2);

		std::vector<ccBlockBoxes::Box> s;
		std::vector<ccBlockBoxes::Box> p;
		ccBlockBoxes::Compute(pts.data(), n, ccChunk::SIZE, s, ccParallel::Mode::Serial);
		ccBlockBoxes::Compute(pts.data(), n, ccChunk::SIZE, p, ccParallel::Mode::Parallel);
		QCOMPARE(p.size(), s.size());
		QVERIFY(std::memcmp(s.data(), p.data(), s.size() * sizeof(ccBlockBoxes::Box)) == 0);
	}

	void neverSkipsVisiblePoint()
	{
		std::mt19937                           rng(3);
		std::uniform_real_distribution<double> u(-1, 1);
		std::uniform_real_distribution<float>  c(-20.0f, 20.0f);
		std::uniform_real_distribution<float>  e(0.0f, 6.0f);

		int skipped   = 0;
		int checked   = 0;
		int keptCases = 0;
		for (int iter = 0; iter < 10000; ++iter)
		{
			double proj[16];
			double view[16];
			double mvp[16];
			if (iter % 2 == 0)
			{
				Ortho(-10, 10, -10, 10, 1, 100, proj);
			}
			else
			{
				Perspective(5, 5, 100, proj);
			}
			// one draw per statement: the order of the draws is the same with every compiler (#214)
			const double tx = u(rng) * 10;
			const double ty = u(rng) * 10;
			const double tz = -30 + u(rng) * 40; // some boxes end up behind the eye
			Translate(tx, ty, tz, view);
			Multiply(proj, view, mvp);

			ccBlockBoxes::Box box;
			for (int d = 0; d < 3; ++d)
			{
				box.min[d] = c(rng);
				box.max[d] = box.min[d] + e(rng);
			}
			const double margin = (iter % 3 == 0) ? 0.0 : 0.02;
			const bool   may    = ccBlockBoxes::MayBeVisible(box, mvp, margin, margin);
			skipped += may ? 0 : 1;
			keptCases += may ? 1 : 0;

			for (int k = 0; k < 20; ++k)
			{
				float p[3];
				for (int d = 0; d < 3; ++d)
				{
					p[d] = box.min[d] + (box.max[d] - box.min[d]) * static_cast<float>(std::abs(u(rng)));
				}
				if (InView(mvp, p))
				{
					++checked;
					QVERIFY2(may, "a box holding a visible point was skipped");
				}
			}
		}
		// positive control: the data holds both outcomes and many visible points, so the check above can fail
		QVERIFY(checked > 1000);
		QVERIFY(skipped > 1000);
		QVERIFY(keptCases > 1000);
	}

	void skipsBoxBehindLeftPlane()
	{
		double mvp[16];
		Ortho(-10, 10, -10, 10, 1, 100, mvp);
		const ccBlockBoxes::Box left{{-30, -1, -50}, {-11, 1, -40}};
		QVERIFY(!ccBlockBoxes::MayBeVisible(left, mvp, 0.0, 0.0));
		const ccBlockBoxes::Box inside{{-1, -1, -50}, {1, 1, -40}};
		QVERIFY(ccBlockBoxes::MayBeVisible(inside, mvp, 0.0, 0.0));
		const ccBlockBoxes::Box touching{{-30, -1, -50}, {-10, 1, -40}};
		QVERIFY(ccBlockBoxes::MayBeVisible(touching, mvp, 0.0, 0.0));
	}

	void marginKeepsEdgeBox()
	{
		double mvp[16];
		Ortho(-10, 10, -10, 10, 1, 100, mvp);
		// just outside the right plane (x = 10): NDC x = 1.05 at the nearest side
		const ccBlockBoxes::Box edge{{10.5f, -1, -50}, {12, 1, -40}};
		QVERIFY(!ccBlockBoxes::MayBeVisible(edge, mvp, 0.0, 0.0));
		QVERIFY(ccBlockBoxes::MayBeVisible(edge, mvp, 0.06, 0.06));
		QVERIFY(!ccBlockBoxes::MayBeVisible(edge, mvp, 0.04, 0.06));
	}

	void boxCrossingTheEyePlaneIsKept()
	{
		double proj[16];
		Perspective(5, 5, 100, proj);
		// spans z from -10 to +10: some corners have w <= 0, the middle is in view
		const ccBlockBoxes::Box crossing{{-1, -1, -10}, {1, 1, 10}};
		QVERIFY(ccBlockBoxes::MayBeVisible(crossing, proj, 0.0, 0.0));
	}

	void mergeGivesSamePointSet_data()
	{
		QTest::addColumn<QString>("pattern");
		QTest::newRow("all") << "1111";
		QTest::newRow("none") << "0000";
		QTest::newRow("alternate") << "1010";
		QTest::newRow("last only") << "0001";
		QTest::newRow("first only") << "1000";
		QTest::newRow("middle pair") << "0110";
	}

	void mergeGivesSamePointSet()
	{
		QFETCH(QString, pattern);
		const std::size_t blockSize = 100;
		const std::size_t total     = 350; // 4 blocks, the last one holds 50
		std::vector<char> visible;
		for (QChar ch : pattern)
		{
			visible.push_back(ch == '1' ? 1 : 0);
		}

		std::vector<ccBlockBoxes::Range> ranges;
		ccBlockBoxes::MergeVisible(visible, blockSize, total, ranges);

		std::vector<char> covered(total, 0);
		for (std::size_t r = 0; r < ranges.size(); ++r)
		{
			QVERIFY(ranges[r].count > 0);
			if (r > 0)
			{
				// strictly apart: no two ranges touch
				QVERIFY(ranges[r].first > ranges[r - 1].first + ranges[r - 1].count);
			}
			for (GLint i = ranges[r].first; i < ranges[r].first + ranges[r].count; ++i)
			{
				covered[static_cast<std::size_t>(i)] = 1;
			}
		}
		for (std::size_t i = 0; i < total; ++i)
		{
			QCOMPARE(covered[i], visible[i / blockSize]);
		}
	}

	void mergeIgnoresEntriesPastLastBlock()
	{
		// 350 points of blocks of 100: 4 blocks. Entries 4 and 5 name no block.
		const std::vector<char>          visible = {0, 0, 0, 1, 1, 1};
		std::vector<ccBlockBoxes::Range> ranges;
		ccBlockBoxes::MergeVisible(visible, 100, 350, ranges);
		QCOMPARE(ranges.size(), std::size_t(1));
		QCOMPARE(ranges[0].first, GLint(300));
		QCOMPARE(ranges[0].count, GLsizei(50));
	}

	void mergeTreatsMissingEntriesAsNotVisible()
	{
		// a vector shorter than the block count: the blocks it does not name are not drawn
		const std::vector<char>          visible = {1, 1};
		std::vector<ccBlockBoxes::Range> ranges;
		ccBlockBoxes::MergeVisible(visible, 100, 350, ranges);
		QCOMPARE(ranges.size(), std::size_t(1));
		QCOMPARE(ranges[0].first, GLint(0));
		QCOMPARE(ranges[0].count, GLsizei(200));
	}

	void mergeWithBlockSizeZeroGivesNothing()
	{
		const std::vector<char>          visible = {1, 1, 1};
		std::vector<ccBlockBoxes::Range> ranges(3);
		ccBlockBoxes::MergeVisible(visible, 0, 300, ranges);
		QVERIFY(ranges.empty());
	}

	void mergeBeyondTheGLRangeGivesNothing()
	{
		if (sizeof(std::size_t) < 8)
		{
			QSKIP("a size_t above the GLsizei range needs 64 bits");
		}
		// no allocation: one block that holds more points than a draw range can name
		const std::size_t                total   = static_cast<std::size_t>(std::numeric_limits<GLsizei>::max()) + 1;
		const std::vector<char>          visible = {1};
		std::vector<ccBlockBoxes::Range> ranges(2);
		ccBlockBoxes::MergeVisible(visible, total, total, ranges);
		QVERIFY(ranges.empty());
		QVERIFY(!ccBlockBoxes::RangesFit(total));
		// positive control: the largest size that fits is merged
		const std::size_t fits = static_cast<std::size_t>(std::numeric_limits<GLsizei>::max());
		QVERIFY(ccBlockBoxes::RangesFit(fits));
		ccBlockBoxes::MergeVisible(visible, fits, fits, ranges);
		QCOMPARE(ranges.size(), std::size_t(1));
		QCOMPARE(ranges[0].count, std::numeric_limits<GLsizei>::max());
	}

	void largestPointSize_data()
	{
		QTest::addColumn<float>("size");
		QTest::addColumn<float>("sizeMin");
		QTest::addColumn<float>("sizeMax");
		QTest::addColumn<float>("attenuationA");
		QTest::addColumn<bool>("programPointSize");
		QTest::addColumn<bool>("known");
		QTest::addColumn<double>("largest");
		QTest::newRow("size 10") << 10.0f << 0.0f << 63.0f << 1.0f << false << true << 10.0;
		QTest::newRow("size below the min") << 1.0f << 4.0f << 63.0f << 1.0f << false << true << 4.0;
		QTest::newRow("attenuation: the max") << 1.0f << 0.0f << 63.0f << 0.01f << false << true << 63.0;
		QTest::newRow("attenuation, size above the max") << 80.0f << 0.0f << 63.0f << 0.01f << false << true << 80.0;
		QTest::newRow("program point size: unknown") << 1.0f << 0.0f << 63.0f << 1.0f << true << false << 0.0;
		QTest::newRow("size not finite: unknown") << std::numeric_limits<float>::infinity() << 0.0f << 63.0f << 1.0f << false << false << 0.0;
		QTest::newRow("max not finite with attenuation: unknown") << 1.0f << 0.0f << std::numeric_limits<float>::quiet_NaN() << 0.5f << false << false << 0.0;
	}

	void largestPointSize()
	{
		QFETCH(float, size);
		QFETCH(float, sizeMin);
		QFETCH(float, sizeMax);
		QFETCH(float, attenuationA);
		QFETCH(bool, programPointSize);
		QFETCH(bool, known);
		QFETCH(double, largest);

		ccBlockBoxes::PointSizeState state;
		state.size             = size;
		state.sizeMin          = sizeMin;
		state.sizeMax          = sizeMax;
		state.attenuation[0]   = attenuationA;
		state.programPointSize = programPointSize;
		const std::optional<double> got = ccBlockBoxes::LargestPointSize(state);
		QCOMPARE(got.has_value(), known);
		if (known)
		{
			QCOMPARE(*got, largest);
		}
	}

	void viewTestMarginHoldsTheLargestPoint()
	{
		double identity[16];
		Translate(0, 0, 0, identity);
		const int                    viewport[4] = {0, 0, 200, 100};
		ccBlockBoxes::PointSizeState state;
		state.size = 10.0f;

		const std::optional<ccBlockBoxes::ViewTest> test = ccBlockBoxes::ViewTest::Make(identity, identity, viewport, state);
		QVERIFY(test);
		// half the size plus one pixel (rounding of the width and of the centre), in NDC: (10 / 2 + 1) * 2 / 200
		QCOMPARE(test->marginX(), 6.0 * 2.0 / 200.0);
		QCOMPARE(test->marginY(), 6.0 * 2.0 / 100.0);

		// a point 5.9 pixels beyond the right edge is kept, one 6.1 pixels beyond is not
		const float in  = static_cast<float>(1.0 + 5.9 * 2.0 / 200.0);
		const float out = static_cast<float>(1.0 + 6.1 * 2.0 / 200.0);
		QVERIFY(test->mayBeVisible(ccBlockBoxes::Box{{in, 0, 0}, {in, 0, 0}}));
		QVERIFY(!test->mayBeVisible(ccBlockBoxes::Box{{out, 0, 0}, {out, 0, 0}}));
	}

	void viewTestUsesProjectionTimesModelView()
	{
		double projection[16];
		double modelView[16];
		Ortho(-1, 1, -1, 1, -1, 1, projection);
		Translate(100, 0, 0, modelView);
		const int                    viewport[4] = {0, 0, 256, 256};
		const ccBlockBoxes::PointSizeState state;
		const std::optional<ccBlockBoxes::ViewTest> test = ccBlockBoxes::ViewTest::Make(projection, modelView, viewport, state);
		QVERIFY(test);
		QVERIFY(test->mayBeVisible(ccBlockBoxes::Box{{-100, 0, 0}, {-100, 0, 0}}));
		QVERIFY(!test->mayBeVisible(ccBlockBoxes::Box{{0, 0, 0}, {0, 0, 0}}));
	}

	void viewTestNeedsAViewportAndAKnownSize()
	{
		double identity[16];
		Translate(0, 0, 0, identity);
		ccBlockBoxes::PointSizeState state;
		const int                    empty[4] = {0, 0, 0, 256};
		QVERIFY(!ccBlockBoxes::ViewTest::Make(identity, identity, empty, state));
		const int viewport[4] = {0, 0, 256, 256};
		QVERIFY(ccBlockBoxes::ViewTest::Make(identity, identity, viewport, state)); // positive control
		state.programPointSize = true;
		QVERIFY(!ccBlockBoxes::ViewTest::Make(identity, identity, viewport, state));
	}

	void selectionKeepsTheBlocksInView()
	{
		double identity[16];
		Translate(0, 0, 0, identity);
		const int                    viewport[4] = {0, 0, 256, 256};
		const ccBlockBoxes::PointSizeState state;
		const std::optional<ccBlockBoxes::ViewTest> test = ccBlockBoxes::ViewTest::Make(identity, identity, viewport, state);
		QVERIFY(test);

		const std::vector<ccBlockBoxes::Box> boxes = {
		    {{0, 0, 0}, {0, 0, 0}}, // in
		    {{5, 0, 0}, {5, 0, 0}}, // out
		    {{0.5f, 0, 0}, {0.5f, 0, 0}}, // in
		};
		const ccBlockBoxes::Selection s = ccBlockBoxes::Selection::InView(boxes, 3, *test);
		QCOMPARE(s.blockCount(), std::size_t(3));
		QCOMPARE(s.drawnCount(), std::size_t(2));
		QVERIFY(!s.drawsAll());
		QVERIFY(s.isDrawn(0));
		QVERIFY(!s.isDrawn(1));
		QVERIFY(s.isDrawn(2));

		std::vector<ccBlockBoxes::Range> ranges;
		s.ranges(100, 250, ranges);
		QCOMPARE(ranges.size(), std::size_t(2));
		QCOMPARE(ranges[1].first, GLint(200));
		QCOMPARE(ranges[1].count, GLsizei(50));

		// a table that does not hold one box per block: every block
		const ccBlockBoxes::Selection mismatch = ccBlockBoxes::Selection::InView(boxes, 4, *test);
		QVERIFY(mismatch.drawsAll());
		QCOMPARE(mismatch.drawnCount(), std::size_t(4));

		const ccBlockBoxes::Selection all = ccBlockBoxes::Selection::All(5);
		QVERIFY(all.drawsAll());
		QCOMPARE(all.drawnCount(), std::size_t(5));
		QVERIFY(all.isDrawn(4));
		all.ranges(100, 450, ranges);
		QCOMPARE(ranges.size(), std::size_t(1));
		QCOMPARE(ranges[0].count, GLsizei(450));
	}

	void triangleBoxHoldsEveryVertex()
	{
		const std::size_t             pointCount    = 50000;
		const std::size_t             triangleCount = 300000; // 4 full blocks and a short one
		const std::vector<CCVector3>  pts           = RandomPoints(pointCount, 4);
		const std::vector<unsigned>   vertices      = RandomTriangles(triangleCount, pointCount, 5);

		std::vector<ccBlockBoxes::Box> boxes;
		ccBlockBoxes::ComputeTriangles(pts.data(), vertices.data(), triangleCount, ccChunk::SIZE, boxes, ccParallel::Mode::Parallel);

		QCOMPARE(boxes.size(), std::size_t(5));
		for (std::size_t t = 0; t < triangleCount; ++t)
		{
			const ccBlockBoxes::Box& b = boxes[t / ccChunk::SIZE];
			for (int k = 0; k < 3; ++k)
			{
				const CCVector3& p = pts[vertices[3 * t + k]];
				for (int d = 0; d < 3; ++d)
				{
					QVERIFY(p.u[d] >= b.min[d] && p.u[d] <= b.max[d]);
				}
			}
		}
		// tight: each side is reached by a vertex of a triangle of its block (in sequence order: block b holds triangles
		// b * SIZE to (b + 1) * SIZE - 1)
		for (std::size_t blk = 0; blk < boxes.size(); ++blk)
		{
			const std::size_t end = std::min((blk + 1) * ccChunk::SIZE, triangleCount);
			for (int d = 0; d < 3; ++d)
			{
				bool hitMin = false;
				bool hitMax = false;
				for (std::size_t e = 3 * blk * ccChunk::SIZE; e < 3 * end; ++e)
				{
					hitMin |= pts[vertices[e]].u[d] == boxes[blk].min[d];
					hitMax |= pts[vertices[e]].u[d] == boxes[blk].max[d];
				}
				QVERIFY(hitMin && hitMax);
			}
		}

		// no triangle, or a block size of 0 (in debug and release builds alike): no box
		boxes.resize(3);
		ccBlockBoxes::ComputeTriangles(pts.data(), vertices.data(), 0, ccChunk::SIZE, boxes, ccParallel::Mode::Serial);
		QVERIFY(boxes.empty());
		boxes.resize(3);
		ccBlockBoxes::ComputeTriangles(pts.data(), vertices.data(), triangleCount, 0, boxes, ccParallel::Mode::Serial);
		QVERIFY(boxes.empty());
	}

	void triangleBoxesSerialEqualsParallel()
	{
		const std::size_t            pointCount    = 50000;
		const std::size_t            triangleCount = 300000;
		const std::vector<CCVector3> pts           = RandomPoints(pointCount, 6);
		const std::vector<unsigned>  vertices      = RandomTriangles(triangleCount, pointCount, 7);

		std::vector<ccBlockBoxes::Box> s;
		std::vector<ccBlockBoxes::Box> p;
		ccBlockBoxes::ComputeTriangles(pts.data(), vertices.data(), triangleCount, 16384, s, ccParallel::Mode::Serial);
		ccBlockBoxes::ComputeTriangles(pts.data(), vertices.data(), triangleCount, 16384, p, ccParallel::Mode::Parallel);
		QCOMPARE(s.size(), std::size_t(19));
		QCOMPARE(p.size(), s.size());
		QVERIFY(std::memcmp(s.data(), p.data(), s.size() * sizeof(ccBlockBoxes::Box)) == 0);
	}

	void nanAnywhereMakesTheBoxNaN_data()
	{
		QTest::addColumn<int>("position"); // the point (or triangle vertex entry) of block 1 that holds the NaN; -1: none
		QTest::addColumn<int>("axis");
		QTest::newRow("none: positive control") << -1 << 0;
		QTest::newRow("first point, x") << 0 << 0;
		QTest::newRow("second point, y") << 1 << 1;
		QTest::newRow("middle point, z") << 777 << 2;
		QTest::newRow("last point, x") << 1023 << 0;
	}

	//! M-2 of #19: a NaN coordinate anywhere in a block makes its box NaN, so the view test never skips it (points and triangles)
	void nanAnywhereMakesTheBoxNaN()
	{
		QFETCH(int, position);
		QFETCH(int, axis);
		constexpr std::size_t Block = 1024;
		// 2 blocks of points at x in [10, 11]: right of a view of [-1, 1]
		std::vector<CCVector3> pts(2 * Block);
		for (std::size_t i = 0; i < pts.size(); ++i)
		{
			pts[i] = CCVector3(10.0f + static_cast<float>(i % 2), 0.5f, 0.0f);
		}
		if (position >= 0)
		{
			pts[Block + static_cast<std::size_t>(position)].u[axis] = std::numeric_limits<float>::quiet_NaN();
		}
		// triangle t has the vertices t, t, t: the triangle blocks follow the point blocks
		std::vector<unsigned> vertices(3 * pts.size());
		for (std::size_t e = 0; e < vertices.size(); ++e)
		{
			vertices[e] = static_cast<unsigned>(e / 3);
		}
		double identity[16];
		Translate(0, 0, 0, identity);
		const int viewport[4] = {0, 0, 100, 100};
		const std::optional<ccBlockBoxes::ViewTest> test = ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, 1.0);
		QVERIFY(test);

		for (const ccParallel::Mode mode : {ccParallel::Mode::Serial, ccParallel::Mode::Parallel})
		{
			std::vector<ccBlockBoxes::Box> points;
			std::vector<ccBlockBoxes::Box> triangles;
			ccBlockBoxes::Compute(pts.data(), pts.size(), Block, points, mode);
			ccBlockBoxes::ComputeTriangles(pts.data(), vertices.data(), pts.size(), Block, triangles, mode);
			for (const std::vector<ccBlockBoxes::Box>* boxes : {&points, &triangles})
			{
				QCOMPARE(boxes->size(), std::size_t(2));
				// block 0 has no NaN: out of view
				QVERIFY(!test->mayBeVisible((*boxes)[0]));
				QCOMPARE(test->mayBeVisible((*boxes)[1]), position >= 0);
				for (int d = 0; d < 3; ++d)
				{
					QCOMPARE(std::isnan((*boxes)[1].min[d]), position >= 0);
					QCOMPARE(std::isnan((*boxes)[1].max[d]), position >= 0);
				}
			}
		}
	}

	void pixelMarginViewTest()
	{
		double identity[16];
		Translate(0, 0, 0, identity);
		const int viewport[4] = {0, 0, 200, 100};

		const std::optional<ccBlockBoxes::ViewTest> test = ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, ccBlockBoxes::TriangleMarginPixels);
		QVERIFY(test);
		// one pixel in NDC: 2 / width, 2 / height
		QCOMPARE(test->marginX(), 2.0 / 200.0);
		QCOMPARE(test->marginY(), 2.0 / 100.0);

		// a box 0.5 pixel beyond the right edge is visible with a margin of 1 pixel, one 1.5 pixels beyond is not
		const float inX  = static_cast<float>(1.0 + 0.5 * 2.0 / 200.0);
		const float outX = static_cast<float>(1.0 + 1.5 * 2.0 / 200.0);
		QVERIFY(test->mayBeVisible(ccBlockBoxes::Box{{inX, 0, 0}, {inX + 1, 0, 0}}));
		QVERIFY(!test->mayBeVisible(ccBlockBoxes::Box{{outX, 0, 0}, {outX + 1, 0, 0}}));
		// the same below the bottom edge (the height gives the pixel of y)
		const float inY  = static_cast<float>(-1.0 - 0.5 * 2.0 / 100.0);
		const float outY = static_cast<float>(-1.0 - 1.5 * 2.0 / 100.0);
		QVERIFY(test->mayBeVisible(ccBlockBoxes::Box{{0, inY - 1, 0}, {0, inY, 0}}));
		QVERIFY(!test->mayBeVisible(ccBlockBoxes::Box{{0, outY - 1, 0}, {0, outY, 0}}));

		// wire: half the line width plus one pixel
		QCOMPARE(ccBlockBoxes::WireMarginPixels(3.0f).value_or(-1.0), 2.5);
		QVERIFY(!ccBlockBoxes::WireMarginPixels(std::numeric_limits<float>::infinity()));
		QVERIFY(!ccBlockBoxes::WireMarginPixels(std::numeric_limits<float>::quiet_NaN()));
		const std::optional<ccBlockBoxes::ViewTest> wire = ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, *ccBlockBoxes::WireMarginPixels(3.0f));
		QVERIFY(wire);
		QCOMPARE(wire->marginX(), 2.5 * 2.0 / 200.0);

		// no view test: a viewport with no size, a margin that is negative or not finite
		const int empty[4] = {0, 0, 200, 0};
		QVERIFY(!ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, empty, 1.0));
		QVERIFY(!ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, -0.5));
		QVERIFY(!ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, std::numeric_limits<double>::quiet_NaN()));
		QVERIFY(!ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, std::numeric_limits<double>::infinity()));
		QVERIFY(ccBlockBoxes::ViewTest::MakeForPixels(identity, identity, viewport, 0.0)); // positive control
	}
};

QTEST_MAIN(TestBlockBoxes)
#include "TestBlockBoxes.moc"
