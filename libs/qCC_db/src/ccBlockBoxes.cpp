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

// System
#include <algorithm>
#include <cassert>
#include <limits>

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
} // namespace ccBlockBoxes
