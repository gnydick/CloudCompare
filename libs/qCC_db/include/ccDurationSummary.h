#pragma once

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

// Local
#include "qCC_db.h"

// System
#include <cstddef>
#include <cstdint>
#include <vector>

//! Median and 90th percentile of a set of durations (for example the frame times of a measurement)
/** Percentiles use the nearest-rank rule: the p-th percentile of n sorted values is the value of rank ceil(p * n / 100).
    So every result is one of the input values. The only constructor is Of(): a summary always matches its samples.
**/
class QCC_DB_LIB_API ccDurationSummary
{
  public:
	//! Summary of the given durations (any order, any unit). No duration: count 0, median and p90 are 0.
	static ccDurationSummary Of(std::vector<std::int64_t> durations);

	//! Number of durations
	std::size_t count() const
	{
		return m_count;
	}
	//! Median (nearest rank: rank ceil(n / 2))
	std::int64_t median() const
	{
		return m_median;
	}
	//! 90th percentile (nearest rank: rank ceil(0.9 n))
	std::int64_t p90() const
	{
		return m_p90;
	}

  private:
	ccDurationSummary(std::size_t count, std::int64_t median, std::int64_t p90)
	    : m_count(count)
	    , m_median(median)
	    , m_p90(p90)
	{
	}

	std::size_t  m_count;
	std::int64_t m_median;
	std::int64_t m_p90;
};
