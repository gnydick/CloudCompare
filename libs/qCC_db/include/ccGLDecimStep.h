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

// System
#include <algorithm>
#include <cstdint>

//! The step of a decimated draw that sends at most 'maxPoints' of 'count' points: ceil(count / maxPoints)
/** Exact integer math: a float quotient loses precision above 16.7M points (#65).
    'maxPoints' 0 is taken as 1 (the fewest points). The result is at least 1 and never wraps
    (the 64-bit quotient is capped at the largest unsigned).
**/
inline unsigned ccGLDecimStepExact(unsigned count, unsigned maxPoints)
{
	const std::uint64_t divisor = std::max(maxPoints, 1u);
	const std::uint64_t step    = (static_cast<std::uint64_t>(count) + divisor - 1) / divisor;
	return static_cast<unsigned>(std::max<std::uint64_t>(step, 1));
}
