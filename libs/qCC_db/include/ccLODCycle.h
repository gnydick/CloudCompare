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
#include <cstdint>

//! The identity of one LOD cycle of a 3D view (#215)
/** A cycle is one level-0 frame of a view with LOD on and the frames of the later levels that follow it.
    The view takes a new cycle (Next) at each level-0 frame and gives it to the draws through CC_DRAW_CONTEXT::lodCycle.
    Next is the only source of a new cycle, and it is process-wide: two frames have the same cycle only when the
    second one copies it from the first one.
    The default value is the cycle of a draw context that no view drives (a context made by hand, a draw with LOD off).
**/
class QCC_DB_LIB_API ccLODCycle
{
  public:
	//! The cycle of a draw context that no view drives
	constexpr ccLODCycle() = default;

	//! A new cycle: a value that this process never gave before
	static ccLODCycle Next();

	bool operator==(const ccLODCycle& other) const
	{
		return m_id == other.m_id;
	}
	bool operator!=(const ccLODCycle& other) const
	{
		return m_id != other.m_id;
	}

  private:
	explicit constexpr ccLODCycle(std::uint64_t id)
	    : m_id(id)
	{
	}

	std::uint64_t m_id = 0;
};
