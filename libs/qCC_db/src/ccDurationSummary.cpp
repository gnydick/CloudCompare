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

#include "ccDurationSummary.h"

// System
#include <algorithm>

namespace
{
	//! Value of rank ceil(percent * n / 100) (1-based) of n sorted values (n > 0)
	std::int64_t NearestRank(const std::vector<std::int64_t>& sorted, std::size_t percent)
	{
		const std::size_t n    = sorted.size();
		const std::size_t rank = std::max<std::size_t>(1, (percent * n + 99) / 100);
		return sorted[std::min(rank, n) - 1];
	}
} // namespace

ccDurationSummary ccDurationSummary::Of(std::vector<std::int64_t> durations)
{
	if (durations.empty())
	{
		return ccDurationSummary(0, 0, 0);
	}
	std::sort(durations.begin(), durations.end());
	return ccDurationSummary(durations.size(), NearestRank(durations, 50), NearestRank(durations, 90));
}
