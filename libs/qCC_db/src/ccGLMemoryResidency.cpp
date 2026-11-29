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

#include "../include/ccGLMemoryResidency.h"

// System
#include <algorithm>

void ccGLMemoryResidency::beginFrame()
{
	++m_frame;
	for (ccGLMemoryReservation* h : m_holders)
	{
		h->m_evictRequested = false;
	}
}

void ccGLMemoryResidency::add(ccGLMemoryReservation* holder)
{
	m_holders.push_back(holder);
}

void ccGLMemoryResidency::remove(ccGLMemoryReservation* holder)
{
	m_holders.erase(std::remove(m_holders.begin(), m_holders.end(), holder), m_holders.end());
}

bool ccGLMemoryResidency::drawnNow(const ccGLMemoryReservation& holder) const
{
	return holder.m_lastDrawnFrame == m_frame;
}

ccGLPriority ccGLMemoryResidency::effective(const ccGLMemoryReservation& holder) const
{
	return (m_focusSelection && holder.m_selected) ? ccGLPriority::High : holder.m_priority;
}

bool ccGLMemoryResidency::ranksBelow(const ccGLMemoryReservation& a, const ccGLMemoryReservation& b) const
{
	const ccGLPriority pa = effective(a);
	const ccGLPriority pb = effective(b);
	if (pa != pb)
	{
		return pa < pb;
	}
	return a.m_lastDrawnFrame < b.m_lastDrawnFrame;
}

std::vector<ccGLMemoryReservation*> ccGLMemoryResidency::targetsFor(const ccGLMemoryReservation& asker, std::uint64_t growth) const
{
	std::vector<ccGLMemoryReservation*> candidates;
	for (ccGLMemoryReservation* h : m_holders)
	{
		if (h != &asker && h->m_bytes > 0 && !drawnNow(*h) && ranksBelow(*h, asker))
		{
			candidates.push_back(h);
		}
	}
	std::stable_sort(candidates.begin(), candidates.end(), [this](const ccGLMemoryReservation* a, const ccGLMemoryReservation* b) { return ranksBelow(*a, *b); });

	// compared as 'freed >= growth - room': no sum with the room, so no wrap (freed is at most inUse())
	const std::uint64_t room = m_budget.room();
	if (growth <= room)
	{
		return {};
	}
	const std::uint64_t missing = growth - room;
	std::uint64_t       freed   = 0;
	for (std::size_t i = 0; i < candidates.size(); ++i)
	{
		freed += candidates[i]->m_bytes;
		if (freed >= missing)
		{
			candidates.resize(i + 1);
			return candidates;
		}
	}
	return {};
}

void ccGLMemoryResidency::trimToLimit()
{
	const std::uint64_t inUse = m_budget.inUse();
	const std::uint64_t limit = m_budget.limit();

	// the targets already named count first: their bytes are on the way back
	std::uint64_t                       freed = 0;
	std::vector<ccGLMemoryReservation*> candidates;
	for (ccGLMemoryReservation* h : m_holders)
	{
		if (h->m_bytes == 0)
		{
			continue;
		}
		if (h->m_evictRequested)
		{
			freed += h->m_bytes;
		}
		else if (!drawnNow(*h))
		{
			candidates.push_back(h);
		}
	}
	std::stable_sort(candidates.begin(), candidates.end(), [this](const ccGLMemoryReservation* a, const ccGLMemoryReservation* b) { return ranksBelow(*a, *b); });

	for (ccGLMemoryReservation* h : candidates)
	{
		if (inUse <= limit || inUse - limit <= freed)
		{
			return;
		}
		h->m_evictRequested = true;
		freed += h->m_bytes;
	}
}

void ccGLMemoryResidency::releaseUndrawn()
{
	// a copy: a callback may destroy reservations (each one leaves m_holders)
	std::vector<ccGLMemoryReservation*> targets;
	for (ccGLMemoryReservation* h : m_holders)
	{
		if (h->m_evictRequested && !drawnNow(*h) && h->m_onEvict)
		{
			targets.push_back(h);
		}
	}
	for (ccGLMemoryReservation* h : targets)
	{
		// still registered, and still a target (an earlier callback may have released it)
		if (std::find(m_holders.begin(), m_holders.end(), h) != m_holders.end() && h->m_evictRequested)
		{
			h->m_onEvict();
		}
	}
}

std::vector<ccGLMemoryResidency::HolderInfo> ccGLMemoryResidency::snapshot() const
{
	std::vector<HolderInfo> rows;
	rows.reserve(m_holders.size());
	for (const ccGLMemoryReservation* h : m_holders)
	{
		rows.push_back(HolderInfo{h->m_ownerId, h->m_bytes, h->m_refusedBytes, h->m_priority, effective(*h), h->m_evictRequested});
	}
	return rows;
}

ccGLMemoryResidency& ccGLProcessMemoryResidency()
{
	static ccGLMemoryResidency residency;
	return residency;
}
