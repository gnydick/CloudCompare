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
#include <cassert>
#include <cmath>
#include <limits>
#include <new>

namespace ccBlockBoxes
{
	void Compute(const CCVector3* points, std::size_t count, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode)
	{
		if (count == 0)
		{
			boxes.clear();
			return;
		}
		assert(blockSize != 0);

		std::vector<Box> table(count / blockSize + (count % blockSize != 0 ? 1 : 0)); // may throw: 'boxes' is untouched then

		ccParallel::ForBlocks(
		    count,
		    blockSize,
		    [&](std::size_t begin, std::size_t end)
		    {
			    Box& box = table[begin / blockSize];
			    for (int d = 0; d < 3; ++d)
			    {
				    box.min[d] = points[begin].u[d];
				    box.max[d] = points[begin].u[d];
			    }
			    for (std::size_t i = begin + 1; i < end; ++i)
			    {
				    for (int d = 0; d < 3; ++d)
				    {
					    box.min[d] = std::min(box.min[d], points[i].u[d]);
					    box.max[d] = std::max(box.max[d], points[i].u[d]);
				    }
			    }
		    },
		    mode);

		boxes.swap(table);
	}

	bool MayBeVisible(const Box& box, const double mvp[16], double marginX, double marginY)
	{
		enum : unsigned
		{
			Left   = 1,
			Right  = 2,
			Bottom = 4,
			Top    = 8
		};
		unsigned allOut = Left | Right | Bottom | Top; // the tests that failed at every corner so far

		for (int corner = 0; corner < 8; ++corner)
		{
			const double px = (corner & 1) ? box.max[0] : box.min[0];
			const double py = (corner & 2) ? box.max[1] : box.min[1];
			const double pz = (corner & 4) ? box.max[2] : box.min[2];

			const double x = mvp[0] * px + mvp[4] * py + mvp[8] * pz + mvp[12];
			const double y = mvp[1] * px + mvp[5] * py + mvp[9] * pz + mvp[13];
			const double w = mvp[3] * px + mvp[7] * py + mvp[11] * pz + mvp[15];

			unsigned out = 0;
			if (x + (1.0 + marginX) * w < 0.0)
				out |= Left;
			if ((1.0 + marginX) * w - x < 0.0)
				out |= Right;
			if (y + (1.0 + marginY) * w < 0.0)
				out |= Bottom;
			if ((1.0 + marginY) * w - y < 0.0)
				out |= Top;

			allOut &= out;
			if (allOut == 0)
			{
				return true;
			}
		}
		return false;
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

	std::optional<ViewTest> ViewTest::Make(const double projection[16], const double modelView[16], const int viewport[4], const PointSizeState& points)
	{
		const std::optional<double> largest = LargestPointSize(points);
		if (!largest || viewport[2] <= 0 || viewport[3] <= 0)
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
		// (largest / 2 + 1) pixels; one pixel is 2 / size in NDC
		const double pixels = *largest / 2.0 + 1.0;
		test.m_marginX      = pixels * 2.0 / viewport[2];
		test.m_marginY      = pixels * 2.0 / viewport[3];
		return test;
	}

	std::optional<ViewTest> ViewTest::FromGL(QOpenGLFunctions_2_1* gl)
	{
		GLint    viewport[4] = {0, 0, 0, 0};
		GLdouble projection[16];
		GLdouble modelView[16];
		gl->glGetIntegerv(GL_VIEWPORT, viewport);
		gl->glGetDoublev(GL_PROJECTION_MATRIX, projection);
		gl->glGetDoublev(GL_MODELVIEW_MATRIX, modelView);

		PointSizeState points;
		gl->glGetFloatv(GL_POINT_SIZE, &points.size);
		gl->glGetFloatv(GL_POINT_SIZE_MIN, &points.sizeMin);
		gl->glGetFloatv(GL_POINT_SIZE_MAX, &points.sizeMax);
		gl->glGetFloatv(GL_POINT_DISTANCE_ATTENUATION, points.attenuation);
		points.programPointSize = (gl->glIsEnabled(GL_VERTEX_PROGRAM_POINT_SIZE) == GL_TRUE);

		const int view[4] = {viewport[0], viewport[1], viewport[2], viewport[3]};
		return Make(projection, modelView, view, points);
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
