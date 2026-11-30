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

#include "ccBlockBoxes.h"

// Qt
#include <QOpenGLFunctions_2_1>

// System
#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

namespace
{
	//! The one scan of Compute and ComputeTriangles: one box per block of blockSize items
	/** Item i has PointsPerItem points: pointOf(i, k) for k in [0, PointsPerItem). The box of a block starts at the first
	    point of its first item and grows with each other point, in item order. A block with a NaN coordinate anywhere
	    has a box of NaN values (MayBeVisible never skips it).
	    No box when itemCount or blockSize is 0. May throw std::bad_alloc (then 'boxes' is untouched).
	**/
	template <unsigned PointsPerItem, class PointOf>
	void ComputeBlocks(std::size_t itemCount, std::size_t blockSize, std::vector<ccBlockBoxes::Box>& boxes, ccParallel::Mode mode, const PointOf& pointOf)
	{
		static_assert(PointsPerItem != 0, "an item has a point");
		if (itemCount == 0 || blockSize == 0)
		{
			boxes.clear();
			return;
		}

		std::vector<ccBlockBoxes::Box> table(itemCount / blockSize + (itemCount % blockSize != 0 ? 1 : 0)); // may throw: 'boxes' is untouched then

		ccParallel::ForBlocks(
		    itemCount,
		    blockSize,
		    [&](std::size_t begin, std::size_t end)
		    {
			    ccBlockBoxes::Box& box   = table[begin / blockSize];
			    const CCVector3&   first = pointOf(begin, 0u);
			    for (int d = 0; d < 3; ++d)
			    {
				    box.min[d] = first.u[d];
				    box.max[d] = first.u[d];
			    }
			    // std::min and std::max keep the finite value of a NaN pair: a NaN anywhere is noted apart
			    bool nan = (first.x != first.x) || (first.y != first.y) || (first.z != first.z);
			    for (std::size_t i = begin; i < end; ++i)
			    {
				    for (unsigned k = (i == begin ? 1u : 0u); k < PointsPerItem; ++k)
				    {
					    const CCVector3& p = pointOf(i, k);
					    for (int d = 0; d < 3; ++d)
					    {
						    nan |= (p.u[d] != p.u[d]);
						    box.min[d] = std::min(box.min[d], p.u[d]);
						    box.max[d] = std::max(box.max[d], p.u[d]);
					    }
				    }
			    }
			    if (nan)
			    {
				    // a NaN box: MayBeVisible never skips it
				    for (int d = 0; d < 3; ++d)
				    {
					    box.min[d] = std::numeric_limits<float>::quiet_NaN();
					    box.max[d] = std::numeric_limits<float>::quiet_NaN();
				    }
			    }
		    },
		    mode);

		boxes.swap(table);
	}

	//! The 4 linear tests of MayBeVisible: test i fails at a position p when tests[i][0..2] . p + tests[i][3] < 0
	/** Left: x + (1 + marginX) w; right: (1 + marginX) w - x; bottom and top: the same with y and marginY.
	    Row r of the clip coordinates is mvp[r], mvp[4 + r], mvp[8 + r], mvp[12 + r]; x is row 0, y row 1, w row 3.
	**/
	void MakeTests(const double mvp[16], double marginX, double marginY, double tests[4][4])
	{
		const double kx = 1.0 + marginX;
		const double ky = 1.0 + marginY;
		for (int c = 0; c < 4; ++c)
		{
			tests[0][c] = mvp[4 * c + 0] + kx * mvp[4 * c + 3];
			tests[1][c] = kx * mvp[4 * c + 3] - mvp[4 * c + 0];
			tests[2][c] = mvp[4 * c + 1] + ky * mvp[4 * c + 3];
			tests[3][c] = ky * mvp[4 * c + 3] - mvp[4 * c + 1];
		}
	}

	//! False only when one test fails in the whole box
	/** A linear test fails at all 8 corners exactly when it fails at the corner where it is largest: on each axis the max
	    side for a coefficient >= 0, the min side else. One corner per test, not 8 (#19: the cull cost of each frame).
	    A NaN coordinate or coefficient gives a NaN value: '< 0' is false, so the box is kept.
	**/
	bool PassesTests(const ccBlockBoxes::Box& box, const double tests[4][4])
	{
		for (int i = 0; i < 4; ++i)
		{
			const double* c       = tests[i];
			double        largest = c[3];
			for (int d = 0; d < 3; ++d)
			{
				largest += c[d] * static_cast<double>(c[d] >= 0.0 ? box.max[d] : box.min[d]);
			}
			if (largest < 0.0)
			{
				return false;
			}
		}
		return true;
	}
} // namespace

namespace ccBlockBoxes
{
	void Compute(const CCVector3* points, std::size_t count, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode)
	{
		ComputeBlocks<1>(count, blockSize, boxes, mode, [points](std::size_t i, unsigned) -> const CCVector3& { return points[i]; });
	}

	void ComputeTriangles(const CCVector3* points, const unsigned* triangleVertices, std::size_t triangleCount, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode)
	{
		ComputeBlocks<3>(triangleCount, blockSize, boxes, mode, [points, triangleVertices](std::size_t t, unsigned k) -> const CCVector3& { return points[triangleVertices[3 * t + k]]; });
	}

	bool MayBeVisible(const Box& box, const double mvp[16], double marginX, double marginY)
	{
		double tests[4][4];
		MakeTests(mvp, marginX, marginY, tests);
		return PassesTests(box, tests);
	}

	bool ViewTest::mayBeVisible(const Box& box) const
	{
		return PassesTests(box, m_tests);
	}

	bool RangesFit(std::size_t total)
	{
		return total <= static_cast<std::size_t>(std::numeric_limits<GLsizei>::max());
	}

	void MergeVisible(const std::vector<char>& visible, std::size_t blockSize, std::size_t total, std::vector<Range>& ranges)
	{
		ranges.clear();
		// a release build gives no range for these inputs, as a debug build does (no assert stands in for the test)
		if (blockSize == 0 || !RangesFit(total))
		{
			return;
		}

		for (std::size_t b = 0; b < visible.size(); ++b)
		{
			const std::size_t begin = b * blockSize;
			if (begin >= total)
			{
				break;
			}
			if (!visible[b])
			{
				continue;
			}
			const std::size_t end = std::min(begin + blockSize, total);

			if (!ranges.empty() && static_cast<std::size_t>(ranges.back().first) + static_cast<std::size_t>(ranges.back().count) == begin)
			{
				ranges.back().count += static_cast<GLsizei>(end - begin);
			}
			else
			{
				ranges.push_back({static_cast<GLint>(begin), static_cast<GLsizei>(end - begin)});
			}
		}
	}

	std::optional<double> LargestPointSize(const PointSizeState& state)
	{
		if (state.programPointSize)
		{
			return std::nullopt;
		}
		const bool defaultAttenuation = (state.attenuation[0] == 1.0f && state.attenuation[1] == 0.0f && state.attenuation[2] == 0.0f);
		double     largest            = std::max(static_cast<double>(state.size), static_cast<double>(state.sizeMin));
		if (!defaultAttenuation)
		{
			largest = std::max(largest, static_cast<double>(state.sizeMax));
			if (!std::isfinite(static_cast<double>(state.sizeMax)))
			{
				return std::nullopt;
			}
		}
		if (!std::isfinite(static_cast<double>(state.size)) || !std::isfinite(static_cast<double>(state.sizeMin)) || !std::isfinite(largest))
		{
			return std::nullopt;
		}
		return largest;
	}

	std::optional<double> WireMarginPixels(float lineWidth)
	{
		if (!std::isfinite(lineWidth))
		{
			return std::nullopt;
		}
		return static_cast<double>(lineWidth) / 2.0 + 1.0;
	}

	std::optional<ViewTest> ViewTest::Make(const double projection[16], const double modelView[16], const int viewport[4], const PointSizeState& points)
	{
		const std::optional<double> largest = LargestPointSize(points);
		if (!largest)
		{
			return std::nullopt;
		}
		// (largest / 2 + 1) pixels
		return MakeForPixels(projection, modelView, viewport, *largest / 2.0 + 1.0);
	}

	std::optional<ViewTest> ViewTest::MakeForPixels(const double projection[16], const double modelView[16], const int viewport[4], double marginPixels)
	{
		if (!std::isfinite(marginPixels) || marginPixels < 0.0 || viewport[2] <= 0 || viewport[3] <= 0)
		{
			return std::nullopt;
		}

		ViewTest test;
		// column-major product projection * modelView
		for (int c = 0; c < 4; ++c)
		{
			for (int r = 0; r < 4; ++r)
			{
				double s = 0.0;
				for (int k = 0; k < 4; ++k)
				{
					s += projection[k * 4 + r] * modelView[c * 4 + k];
				}
				test.m_mvp[c * 4 + r] = s;
			}
		}
		// one pixel is 2 / size in NDC
		test.m_marginX = marginPixels * 2.0 / viewport[2];
		test.m_marginY = marginPixels * 2.0 / viewport[3];
		MakeTests(test.m_mvp, test.m_marginX, test.m_marginY, test.m_tests);
		return test;
	}

	ViewTest::GLView ViewTest::ReadGLView(QOpenGLFunctions_2_1* gl)
	{
		static_assert(sizeof(GLdouble) == sizeof(double), "the matrices are read as GLdouble");
		GLint  viewport[4] = {0, 0, 0, 0};
		GLView view;
		gl->glGetIntegerv(GL_VIEWPORT, viewport);
		gl->glGetDoublev(GL_PROJECTION_MATRIX, view.projection);
		gl->glGetDoublev(GL_MODELVIEW_MATRIX, view.modelView);
		for (int i = 0; i < 4; ++i)
		{
			view.viewport[i] = viewport[i];
		}
		return view;
	}

	std::optional<ViewTest> ViewTest::FromGLForPixels(QOpenGLFunctions_2_1* gl, double marginPixels)
	{
		const GLView view = ReadGLView(gl);
		return MakeForPixels(view.projection, view.modelView, view.viewport, marginPixels);
	}

	std::optional<ViewTest> ViewTest::FromGL(QOpenGLFunctions_2_1* gl)
	{
		const GLView view = ReadGLView(gl);

		PointSizeState points;
		gl->glGetFloatv(GL_POINT_SIZE, &points.size);
		gl->glGetFloatv(GL_POINT_SIZE_MIN, &points.sizeMin);
		gl->glGetFloatv(GL_POINT_SIZE_MAX, &points.sizeMax);
		gl->glGetFloatv(GL_POINT_DISTANCE_ATTENUATION, points.attenuation);
		points.programPointSize = (gl->glIsEnabled(GL_VERTEX_PROGRAM_POINT_SIZE) == GL_TRUE);

		return Make(view.projection, view.modelView, view.viewport, points);
	}

	Selection Selection::All(std::size_t blockCount)
	{
		Selection s;
		s.m_blockCount = blockCount;
		s.m_drawnCount = blockCount;
		return s;
	}

	Selection Selection::InView(const std::vector<Box>& boxes, std::size_t blockCount, const ViewTest& test)
	{
		if (boxes.size() != blockCount)
		{
			return All(blockCount);
		}
		Selection s;
		try
		{
			s.m_visible.resize(blockCount);
		}
		catch (const std::bad_alloc&)
		{
			return All(blockCount);
		}
		s.m_blockCount = blockCount;
		for (std::size_t b = 0; b < blockCount; ++b)
		{
			const bool visible = test.mayBeVisible(boxes[b]);
			s.m_visible[b]     = visible ? 1 : 0;
			s.m_drawnCount += visible ? 1 : 0;
		}
		return s;
	}

	void Selection::ranges(std::size_t blockSize, std::size_t total, std::vector<Range>& out) const
	{
		if (m_visible.empty())
		{
			out.clear();
			if (m_blockCount != 0 && total != 0 && RangesFit(total))
			{
				out.push_back({0, static_cast<GLsizei>(total)});
			}
			return;
		}
		MergeVisible(m_visible, blockSize, total, out);
	}
} // namespace ccBlockBoxes
