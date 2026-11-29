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
#include "ccGLMemoryBudget.h"
#include "qCC_db.h"

// System
#include <cstdint>
#include <vector>

//! Priority level of a holder of GPU memory: the eviction order is Low, then Normal, then High
enum class ccGLPriority : std::uint8_t
{
	Low    = 0,
	Normal = 1,
	High   = 2
};

//! Result of ccGLMemoryReservation::reserveFor
enum class ccGLReserveResult
{
	Taken,    //!< the bytes are held
	Evicting, //!< lower-ranked holders are eviction targets; nothing is taken, the asker retries at its next draw
	Refused   //!< eviction cannot make room; nothing is taken, no holder is a target
};

//! The budget of GPU memory and the list of its holders (#112). Generic: it knows nothing about clouds or meshes.
/** Each ccGLMemoryReservation registers in one residency. The residency ranks the holders by
    (effective priority, last drawn frame): a lower rank is evicted first.
    The effective priority is High when focusSelection() is on and the holder is selected, else its priority.

    Eviction targets of an asker: the resident holders (bytes > 0), not the asker, not drawn in the current
    frame, of lower rank than the asker, lowest rank first, until room() plus their bytes covers the growth.
    When they cannot cover it, no holder is a target.
    A target gives back all its bytes (ccGLMemoryReservation::clear) at its next draw, or through
    releaseUndrawn() when it is not drawn.

    The frames start at 1. GUI thread only, like the budget: the class has no lock.
    Every reservation must be destroyed before its residency.
**/
class QCC_DB_LIB_API ccGLMemoryResidency
{
  public:
	//! One row of snapshot()
	struct HolderInfo
	{
		std::uint64_t ownerId;
		std::uint64_t bytes;
		std::uint64_t refusedBytes; //!< bytes of the last reserveFor that took nothing (Refused or Evicting; 0 after a Taken one)
		ccGLPriority  priority;
		ccGLPriority  effective;
		bool          evictRequested;
	};

	ccGLMemoryResidency() = default;

	ccGLMemoryResidency(const ccGLMemoryResidency&)            = delete;
	ccGLMemoryResidency& operator=(const ccGLMemoryResidency&) = delete;

	ccGLMemoryBudget& budget()
	{
		return m_budget;
	}

	const ccGLMemoryBudget& budget() const
	{
		return m_budget;
	}

	//! Starts a new frame (the frame counter grows by 1) and drops every eviction request
	/** Each request is served in the frame that names it: by the later draw of the target in that frame,
	    or by releaseUndrawn() at the end of the paint. So a stale request never makes a target release for nothing.
	**/
	void beginFrame();

	std::uint64_t frame() const
	{
		return m_frame;
	}

	//! Whether the selected holders rank as High
	void setFocusSelection(bool on)
	{
		m_focusSelection = on;
	}

	bool focusSelection() const
	{
		return m_focusSelection;
	}

	//! Marks targets, lowest rank first, until inUse() minus the bytes of the targets is at most limit()
	/** Holders drawn in the current frame are never marked. **/
	void trimToLimit();

	//! Calls the release callback of each target not drawn in the current frame
	/** A target without a callback is skipped. A callback may destroy reservations. **/
	void releaseUndrawn();

	//! One row per registered holder
	std::vector<HolderInfo> snapshot() const;

  private:
	friend class ccGLMemoryReservation;

	void add(ccGLMemoryReservation* holder);
	void remove(ccGLMemoryReservation* holder);

	//! Whether the holder was drawn in the current frame
	bool drawnNow(const ccGLMemoryReservation& holder) const;
	ccGLPriority effective(const ccGLMemoryReservation& holder) const;
	//! Whether 'a' ranks below 'b' (evicted first)
	bool ranksBelow(const ccGLMemoryReservation& a, const ccGLMemoryReservation& b) const;

	//! Targets of 'asker' for 'growth' bytes, lowest rank first; empty when they cannot cover the growth
	std::vector<ccGLMemoryReservation*> targetsFor(const ccGLMemoryReservation& asker, std::uint64_t growth) const;

	ccGLMemoryBudget                    m_budget;
	std::vector<ccGLMemoryReservation*> m_holders;
	std::uint64_t                       m_frame          = 1;
	bool                                m_focusSelection = false;
};

//! The one residency of the process: its budget covers every GPU buffer that the caches hold
QCC_DB_LIB_API ccGLMemoryResidency& ccGLProcessMemoryResidency();
