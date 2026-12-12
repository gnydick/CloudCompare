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

// qCC_db
#include <ccGLMemoryBudget.h>
#include <ccGLMemoryResidency.h>
#include <ccGLResidencyKey.h>

// System
#include <cstdint>

//! Look-alike of the GPU cache of a cloud with the fault that #271 names (the controls of #274)
/** The cache of a cloud keeps the buffers of the kinds that no draw uses while the budget has room, and it gives them
    to the residency as unused kinds (ccGLMemoryReservation::setUnused): they go first when the budget needs room.
    This look-alike is a holder with the positions and the colors of a cloud that gives the residency no unused kind:
    it keeps its colors after the draws stop using them, for as long as it holds a byte. No GL: it counts bytes only.
    A draw does what a cache draw does: markDrawn, an eviction request is served, one reserve of the peak (the built
    kinds that the draw does not ask for stay), then the missing kinds are built; not Taken: every kind goes.
    A test of the unused kinds runs its checks on this look-alike in a control: the colors stay, or a whole object
    goes in their place, and the check must fail.
**/
class CloudCacheThatKeepsUnusedKinds
{
  public:
	//! \param positionBytes bytes of the positions when built \param colorBytes bytes of the colors when built
	CloudCacheThatKeepsUnusedKinds(ccGLMemoryResidency& residency, const ccGLResidencyKey& key, std::uint64_t positionBytes, std::uint64_t colorBytes)
	    : m_reservation(residency, key)
	    , m_positionSize(positionBytes)
	    , m_colorSize(colorBytes)
	{
		m_reservation.setOnEvict([this]() { releaseAll(); });
		// the fault: no setUnused
	}

	//! One draw of the positions, with the colors or without them
	/** \return whether the draw has its buffers (resident) **/
	bool draw(std::int64_t rank, bool withColors)
	{
		m_reservation.markDrawn(rank, false);
		if (m_reservation.evictRequested())
		{
			releaseAll();
			return false;
		}
		const bool          colorsAfter = m_colorsBuilt || withColors;
		const std::uint64_t peak        = m_positionSize + (colorsAfter ? m_colorSize : 0);
		if (m_reservation.reserveFor(peak) != ccGLReserveResult::Taken)
		{
			releaseAll();
			return false;
		}
		positionBuilds += m_positionsBuilt ? 0 : 1;
		m_positionsBuilt = true;
		m_colorsBuilt    = colorsAfter;
		return true;
	}

	std::uint64_t positionBytes() const
	{
		return m_positionsBuilt ? m_positionSize : 0;
	}

	std::uint64_t colorBytes() const
	{
		return m_colorsBuilt ? m_colorSize : 0;
	}

	//! Builds of the positions
	unsigned positionBuilds = 0;

  private:
	void releaseAll()
	{
		m_positionsBuilt = false;
		m_colorsBuilt    = false;
		m_reservation.clear();
	}

	ccGLMemoryReservation m_reservation;
	std::uint64_t         m_positionSize;
	std::uint64_t         m_colorSize;
	bool                  m_positionsBuilt = false;
	bool                  m_colorsBuilt    = false;
};
