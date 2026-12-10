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
#include <cassert>
#include <new>
#include <unordered_set>

ccGLMemoryResidency::ccGLMemoryResidency()
{
	// view 0: a caller that never names a view (its epoch is the first one, m_viewEpoch)
	m_viewEpochs[0] = m_lastEpoch;
}

std::uint64_t ccGLMemoryResidency::epochOf(std::uintptr_t view) const
{
	// no lock: the GUI thread is the only writer (beginFrame, viewClosed), and the readers are on it
	const auto it = m_viewEpochs.find(view);
	return it != m_viewEpochs.end() ? it->second : 0;
}

void ccGLMemoryResidency::viewClosed(std::uintptr_t view)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_viewEpochs.erase(view);
	if (view == m_view)
	{
		// a draw after this, before the next beginFrame, notes in a record that never counts
		m_viewEpoch = 0;
	}
}

void ccGLMemoryResidency::beginFrame(std::uintptr_t view)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// the epoch of the view: a view that opens (again) takes a new one (G2: the records of a closed view never count)
	std::uint64_t& epoch = m_viewEpochs[view];
	if (epoch == 0)
	{
		epoch = ++m_lastEpoch;
	}
	m_viewEpoch = epoch;
	// the paint of frame m_frame (view m_view) ends: a claim made in an earlier paint of that view, whose asker did not
	// draw in it (its draw would have ended or renewed the claim), ends. A claim of a view that never paints again
	// ends after ClaimExpiryFrames
	for (ccGLMemoryReservation* h : m_holders)
	{
		if (h->m_claimTotal != 0
		    && ((h->m_claimView == m_view && h->m_claimFrame < m_frame) || m_frame - h->m_claimFrame + 1 >= ClaimExpiryFrames))
		{
			h->m_claimTotal = 0;
		}
	}
	++m_frame;
	m_view      = view;
	m_frameOpen = true;
	for (ccGLMemoryReservation* h : m_holders)
	{
		h->dropEvictRequestLocked();
		h->m_trimRequested = false;
	}
}

bool ccGLMemoryResidency::endFrame()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_frameOpen = false;
	// the paint of frame m_frame (view m_view) ends: the draw of a holder of that view that did not draw in it stops
	// counting. The draw of a view that never paints again stops counting after ClaimExpiryFrames
	std::vector<std::uint64_t> ended; // the owners of the draws that stop counting here
	for (ccGLMemoryReservation* h : m_holders)
	{
		if (h->m_shownByDraw
		    && ((h->m_shownView == m_view && h->m_shownFrame != m_frame) || m_frame - h->m_shownFrame >= ClaimExpiryFrames))
		{
			h->m_shownByDraw = false;
			ended.push_back(h->m_ownerId);
		}
	}

	// an object that holds bytes became hidden: one more paint of the view lets a refused asker of the view name it
	bool hiddenWithBytes = false;
	for (const std::uint64_t ownerId : ended)
	{
		if (hiddenWithBytes)
		{
			break;
		}
		if (shownOfLocked(ownerId))
		{
			continue;
		}
		for (const ccGLMemoryReservation* h : holdersOfLocked(ownerId))
		{
			hiddenWithBytes = hiddenWithBytes || h->m_bytes > 0;
		}
	}
	if (!hiddenWithBytes)
	{
		return false;
	}
	for (const ccGLMemoryReservation* h : m_holders)
	{
		// a holder without room that drew in this paint: refused (a Taken ask sets the refused bytes to 0), or kept out
		// by the budget mark of its cache after it gave back its bytes (it asks through canFit only). However old
		const bool withoutRoom = h->m_refusedBytes != 0 || h->m_outcome == ccGLHolderOutcome::OverBudget;
		if (withoutRoom && h->m_shownByDraw && h->m_shownView == m_view && h->m_shownFrame == m_frame)
		{
			return true;
		}
	}
	return false;
}

bool ccGLMemoryResidency::shownOf(std::uint64_t ownerId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return shownOfLocked(ownerId);
}

bool ccGLMemoryResidency::shownOfLocked(std::uint64_t ownerId) const
{
	for (const ccGLMemoryReservation* h : holdersOfLocked(ownerId))
	{
		if (h->m_shownByDraw)
		{
			return true;
		}
	}
	return false;
}

void ccGLMemoryResidency::add(ccGLMemoryReservation* holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_holders.push_back(holder);
	ownerAddLocked(holder);
	if (holder->m_ranked)
	{
		indexAddLocked(*holder);
	}
}

void ccGLMemoryResidency::remove(ccGLMemoryReservation* holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const auto it = std::find(m_holders.begin(), m_holders.end(), holder);
	if (it == m_holders.end())
	{
		return;
	}
	m_holders.erase(it);
	ownerRemoveLocked(holder);
	if (holder->m_ranked)
	{
		indexRemoveLocked(*holder);
	}
}

void ccGLMemoryResidency::ownerAddLocked(ccGLMemoryReservation* holder)
{
	m_ownerHolders[holder->m_ownerId].push_back(holder);
}

void ccGLMemoryResidency::ownerRemoveLocked(ccGLMemoryReservation* holder)
{
	const auto byOwner = m_ownerHolders.find(holder->m_ownerId);
	if (byOwner == m_ownerHolders.end())
	{
		assert(false);
		return;
	}
	std::vector<ccGLMemoryReservation*>& holders = byOwner->second;
	const auto                           it      = std::find(holders.begin(), holders.end(), holder);
	if (it == holders.end())
	{
		assert(false);
		return;
	}
	holders.erase(it);
	if (holders.empty())
	{
		m_ownerHolders.erase(byOwner);
	}
}

const std::vector<ccGLMemoryReservation*>& ccGLMemoryResidency::holdersOfLocked(std::uint64_t ownerId) const
{
	static const std::vector<ccGLMemoryReservation*> None;
	const auto                                       byOwner = m_ownerHolders.find(ownerId);
	return byOwner != m_ownerHolders.end() ? byOwner->second : None;
}

void ccGLMemoryResidency::indexAddLocked(const ccGLMemoryReservation& holder)
{
	++m_rankOwners[holder.m_rank][holder.m_ownerId];
}

void ccGLMemoryResidency::indexRemoveLocked(const ccGLMemoryReservation& holder)
{
	const auto byRank = m_rankOwners.find(holder.m_rank);
	if (byRank == m_rankOwners.end())
	{
		assert(false);
		return;
	}
	const auto byOwner = byRank->second.find(holder.m_ownerId);
	if (byOwner == byRank->second.end())
	{
		assert(false);
		return;
	}
	if (--byOwner->second == 0)
	{
		byRank->second.erase(byOwner);
		if (byRank->second.empty())
		{
			m_rankOwners.erase(byRank);
		}
	}
}

void ccGLMemoryResidency::setOwnerOf(ccGLMemoryReservation& holder, std::uint64_t ownerId)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (holder.m_ownerId == ownerId)
	{
		return;
	}
	if (holder.m_ranked)
	{
		indexRemoveLocked(holder);
	}
	ownerRemoveLocked(&holder);
	holder.m_ownerId = ownerId;
	ownerAddLocked(&holder);
	if (holder.m_ranked)
	{
		indexAddLocked(holder);
	}
}

bool ccGLMemoryResidency::isRegisteredLocked(const ccGLMemoryReservation* holder) const
{
	return std::find(m_holders.begin(), m_holders.end(), holder) != m_holders.end();
}

void ccGLMemoryResidency::markDrawn(ccGLMemoryReservation& holder, std::int64_t rank, bool selected)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (!holder.m_ranked || holder.m_rank != rank)
	{
		if (holder.m_ranked)
		{
			indexRemoveLocked(holder);
		}
		holder.m_rank   = rank;
		holder.m_ranked = true;
		indexAddLocked(holder);
	}
	holder.m_selected = selected;
	if (m_frameOpen)
	{
		// shown again in a frame in which an asker named it only because it was hidden: that naming ends first
		if (holder.m_evictRequested && holder.m_namedForHidden)
		{
			endHiddenNamingLocked(holder.m_ownerId);
		}
		holder.m_shownByDraw = true;
		holder.m_shownFrame  = m_frame;
		holder.m_shownView   = m_view;
	}
	// else a picking draw (no residency frame): the shown state stays as it is
	if (holder.m_claimTotal != 0 && holder.m_claimFrame < m_frame)
	{
		// the asker's own next draw: its claim ends here; its reserve in this draw takes the bytes or asks again
		holder.m_claimTotal = 0;
	}
	noteRankLocked(rank);
}

bool ccGLMemoryResidency::focused(const ccGLMemoryReservation& holder) const
{
	return m_focusSelection && holder.m_selected;
}

ccGLMemoryResidency::OrderKey ccGLMemoryResidency::keyOfLocked(const ccGLMemoryReservation& holder) const
{
	// shown is of the object (B-2, #120). The VRAM of a hidden object draws nothing, also when it is selected:
	// so shown comes before focus
	return OrderKey{shownOfLocked(holder.m_ownerId) ? 0 : 1, focused(holder) ? 0 : 1, holder.m_rank};
}

bool ccGLMemoryResidency::dropEvictRequestOf(ccGLMemoryReservation& holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const bool requested = holder.m_evictRequested;
	holder.dropEvictRequestLocked();
	return requested;
}

void ccGLMemoryResidency::requestEvictLocked(ccGLMemoryReservation& holder, const std::uint64_t* hiddenNamer)
{
	if (!hiddenNamer)
	{
		// a reason that a draw does not end
		holder.m_namedForHidden = false;
		holder.m_hiddenNamers.clear();
	}
	else if (!holder.m_evictRequested || holder.m_namedForHidden)
	{
		holder.m_namedForHidden = true;
		holder.m_hiddenNamers.push_back(*hiddenNamer);
	}
	holder.m_evictRequested = true;
}

void ccGLMemoryResidency::nameTargets(const ccGLMemoryReservation& asker, const std::vector<Target>& targets)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const std::uint64_t         namer = asker.m_ownerId;
	for (const Target& t : targets)
	{
		if (!isRegisteredLocked(t.holder))
		{
			continue;
		}
		if (t.own)
		{
			// the asker's own unused kinds are never named: released in the ask, or with every buffer (Evicting)
			continue;
		}
		if (t.trimOnly)
		{
			// B-3: its unused kinds only, at its next draw or at the end of the paint
			t.holder->m_trimRequested = true;
		}
		else
		{
			requestEvictLocked(*t.holder, t.forHidden ? &namer : nullptr);
		}
	}
}

void ccGLMemoryResidency::endHiddenNamingLocked(std::uint64_t ownerId)
{
	std::vector<std::uint64_t> namers;
	for (ccGLMemoryReservation* h : holdersOfLocked(ownerId))
	{
		if (h->m_evictRequested && h->m_namedForHidden)
		{
			namers.insert(namers.end(), h->m_hiddenNamers.begin(), h->m_hiddenNamers.end());
			h->dropEvictRequestLocked();
		}
	}
	for (const std::uint64_t namer : namers)
	{
		for (ccGLMemoryReservation* h : holdersOfLocked(namer))
		{
			if (h->m_claimTotal != 0 && h->m_claimFrame == m_frame)
			{
				h->m_claimTotal = 0;
			}
		}
	}
}

void ccGLMemoryResidency::noteRank(std::int64_t rank)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	noteRankLocked(rank);
}

void ccGLMemoryResidency::noteRankLocked(std::int64_t rank)
{
	if (!m_rankSeen)
	{
		m_rankSeen     = true;
		m_smallestRank = rank;
		m_largestRank  = rank;
		return;
	}
	m_smallestRank = std::min(m_smallestRank, rank);
	m_largestRank  = std::max(m_largestRank, rank);
}

std::int64_t ccGLMemoryResidency::bottomRank() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (!m_rankSeen)
	{
		return 1;
	}
	return m_largestRank < INT64_MAX ? m_largestRank + 1 : INT64_MAX;
}

std::int64_t ccGLMemoryResidency::topRank() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (!m_rankSeen)
	{
		return 0;
	}
	return m_smallestRank > INT64_MIN ? m_smallestRank - 1 : INT64_MIN;
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::setRankOf(std::uint64_t ownerId, std::int64_t rank)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	OwnerLoopWork               work;
	for (ccGLMemoryReservation* h : holdersOfLocked(ownerId))
	{
		++work.holdersVisited;
		if (!(h->m_ranked && h->m_rank == rank))
		{
			if (h->m_ranked)
			{
				indexRemoveLocked(*h);
			}
			h->m_rank   = rank;
			h->m_ranked = true;
			indexAddLocked(*h);
		}
	}
	noteRankLocked(rank);
	return work;
}

bool ccGLMemoryResidency::rankTakenByOther(std::int64_t rank, std::uint64_t ownerId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// the owners of the rank, the smallest ID first
	const auto byRank = m_rankOwners.find(rank);
	return byRank != m_rankOwners.end() && !byRank->second.empty() && byRank->second.begin()->first < ownerId;
}

std::uint64_t ccGLMemoryResidency::roomFor(const ccGLMemoryReservation& holder) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return roomForLocked(holder);
}

std::uint64_t ccGLMemoryResidency::roomForLocked(const ccGLMemoryReservation& holder, std::uint64_t freed) const
{
	// the room of the budget once 'freed' bytes are given back (no wrap: inUse() never goes below 0)
	const std::uint64_t inUse = m_budget.inUse() - (freed < m_budget.inUse() ? freed : m_budget.inUse());
	std::uint64_t       room  = (inUse < m_budget.limit()) ? m_budget.limit() - inUse : 0;
	const OrderKey      key   = keyOfLocked(holder);
	for (const ccGLMemoryReservation* h : m_holders)
	{
		// the open part of a claim: the bytes that the claimant asked and does not hold now
		const std::uint64_t open = (h->m_claimTotal > h->m_bytes) ? h->m_claimTotal - h->m_bytes : 0;
		if (h != &holder && open > 0 && key.lessImportantThan(keyOfLocked(*h)))
		{
			room -= (open < room ? open : room);
		}
	}
	return room;
}

ccGLMemoryResidency::Plan ccGLMemoryResidency::planLocked(const ccGLMemoryReservation* asker, std::uint64_t missing, std::uint64_t named, TargetScope scope) const
{
	Plan plan;
	if (named >= missing)
	{
		plan.covered = true;
		return plan;
	}
	const bool forLimit = (asker == nullptr);

	// the key of the asker once, and of each candidate once (I-3): the sort compares the stored keys
	const OrderKey askerKey = asker ? keyOfLocked(*asker) : OrderKey{0, 0, 0};
	struct Candidate
	{
		OrderKey               key;
		ccGLMemoryReservation* holder;
		bool                   own;    //!< a holder of the asker's object
		std::uint64_t          unused; //!< the bytes of its unused kinds (B-3)
		bool                   whole;  //!< its object can be named whole: of a larger key than the asker (never its own); for the limit, every object
	};
	// only the holders that can give room enter the order (#29): the ones with an unused kind, and the ones whose object
	// can be named whole. So an ask that no holder can give room to sorts nothing, whatever the number of holders with bytes
	std::vector<Candidate> candidates;
	for (ccGLMemoryReservation* h : m_holders)
	{
		// the limit skips the holders already named for all their bytes (they are in 'named')
		if (h->m_bytes == 0 || (forLimit && h->m_evictRequested))
		{
			continue;
		}
		const bool          own      = asker && h->m_ownerId == asker->m_ownerId;
		const std::uint64_t unused   = unusedOfLocked(*h, own);
		const bool          mayWhole = scope == TargetScope::WholeObjects && !own;
		if (unused == 0 && !mayWhole)
		{
			continue;
		}
		const OrderKey key   = keyOfLocked(*h);
		const bool     whole = mayWhole && (forLimit || key.lessImportantThan(askerKey));
		if (unused == 0 && !whole)
		{
			continue;
		}
		candidates.push_back({key, h, own, unused, whole});
	}
	plan.ordered = candidates.size();
	// largest key first; the holders of the asker's object at its own key (owner ruling "Least important first")
	std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.key.lessImportantThan(b.key); });

	std::uint64_t freed = named;
	// B-3: first the unused kinds of every holder, least important first, whatever its key
	for (const Candidate& c : candidates)
	{
		if (c.unused == 0 || (forLimit && c.holder->m_trimRequested))
		{
			// none, or already named for the limit (its unused bytes are in 'named')
			continue;
		}
		plan.targets.push_back({c.holder, false, true, c.own});
		freed += c.unused;
		if (freed >= missing)
		{
			plan.covered = true;
			return plan;
		}
	}
	// an optional ask never names a whole object (B5): none of its candidates is 'whole'

	// then whole objects: for an asker of a larger key, never its own; for the limit every object. Every holder of the
	// object that holds bytes is named; its unused bytes are counted above
	std::unordered_set<std::uint64_t> namedOwners;
	for (const Candidate& c : candidates)
	{
		if (!c.whole || !namedOwners.insert(c.holder->m_ownerId).second)
		{
			continue;
		}
		// shown, would the object still be a target? If not, it is named only because it is hidden
		const bool forHidden = asker && c.key.shown == 1 && !OrderKey{0, c.key.focused, c.key.rank}.lessImportantThan(askerKey);
		for (ccGLMemoryReservation* h : holdersOfLocked(c.holder->m_ownerId))
		{
			++plan.objects.holdersVisited;
			if (h->m_bytes > 0 && !(forLimit && h->m_evictRequested))
			{
				plan.targets.push_back({h, forHidden, false, false});
				freed += h->m_bytes - unusedOfLocked(*h, false);
			}
		}
		if (freed >= missing)
		{
			plan.covered = true;
			return plan;
		}
	}
	return plan;
}

ccGLMemoryResidency::Plan ccGLMemoryResidency::planFor(const ccGLMemoryReservation& asker, std::uint64_t growth, TargetScope scope) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// compared as 'freed >= growth - room': no sum with the room, so no wrap (freed is at most inUse())
	const std::uint64_t room = roomForLocked(asker);
	if (growth <= room)
	{
		return {};
	}
	Plan plan = planLocked(&asker, growth - room, 0, scope);
	if (!plan.covered)
	{
		// they cannot cover the growth: no holder is a target (the work was done all the same)
		plan.targets.clear();
	}
	return plan;
}

std::vector<ccGLMemoryResidency::Target> ccGLMemoryResidency::targetsFor(const ccGLMemoryReservation& asker, std::uint64_t growth, TargetScope scope) const
{
	return planFor(asker, growth, scope).targets;
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::targetsWorkFor(const ccGLMemoryReservation& asker, std::uint64_t growth) const
{
	return planFor(asker, growth, TargetScope::WholeObjects).objects;
}

std::uint64_t ccGLMemoryResidency::unusedOfLocked(const ccGLMemoryReservation& holder, bool ownAsk)
{
	if (!holder.m_unusedBytes || holder.m_bytes == 0)
	{
		return 0;
	}
	const std::uint64_t unused = holder.m_unusedBytes(ownAsk);
	return unused < holder.m_bytes ? unused : holder.m_bytes;
}

std::uint64_t ccGLMemoryResidency::trimUnusedOfOwnerNow(std::uint64_t ownerId)
{
	// a copy: the callbacks run with the mutex free (each one resizes its reservation)
	std::vector<ccGLMemoryReservation*> holders;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (ccGLMemoryReservation* h : holdersOfLocked(ownerId))
		{
			if (unusedOfLocked(*h, true) != 0)
			{
				holders.push_back(h);
			}
		}
	}
	std::uint64_t given = 0;
	for (ccGLMemoryReservation* h : holders)
	{
		bool call = false;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			call = isRegisteredLocked(h);
		}
		if (call)
		{
			const std::uint64_t before = h->m_bytes;
			h->m_trimUnused(true);
			given += before > h->m_bytes ? before - h->m_bytes : 0;
		}
	}
	return given;
}

bool ccGLMemoryResidency::takeTrimRequest(ccGLMemoryReservation& holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const bool requested   = holder.m_trimRequested;
	holder.m_trimRequested = false;
	return requested;
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::trimToLimit()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const std::uint64_t inUse = m_budget.inUse();
	const std::uint64_t limit = m_budget.limit();
	if (inUse <= limit)
	{
		return {};
	}

	// the targets already named count first: their bytes (or their unused bytes) are on the way back
	std::uint64_t named = 0;
	for (const ccGLMemoryReservation* h : m_holders)
	{
		if (h->m_evictRequested)
		{
			named += h->m_bytes;
		}
		else if (h->m_trimRequested)
		{
			named += unusedOfLocked(*h, false);
		}
	}

	// the room order of an asker (B-3): unused kinds first, least important first, then whole objects. Named even when
	// they cannot cover it (pinned bytes alone above the limit: every buffer holder). A lower limit: a draw does not end it
	const Plan plan = planLocked(nullptr, inUse - limit, named, TargetScope::WholeObjects);
	for (const Target& t : plan.targets)
	{
		if (t.trimOnly)
		{
			t.holder->m_trimRequested = true;
		}
		else
		{
			requestEvictLocked(*t.holder, nullptr);
		}
	}
	return plan.objects;
}

std::uint64_t ccGLMemoryResidency::bytesOf(std::uint64_t ownerId) const
{
	return readBytesOf(ownerId).bytes;
}

ccGLMemoryResidency::OwnerBytesRead ccGLMemoryResidency::readBytesOf(std::uint64_t ownerId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	OwnerBytesRead              read;
	for (const ccGLMemoryReservation* h : holdersOfLocked(ownerId))
	{
		// one step of the loop: the count is the work that this read did
		++read.holdersVisited;
		read.bytes += h->m_bytes;
	}
	return read;
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::evictOwnerNow(std::uint64_t ownerId)
{
	// a copy: a callback may destroy reservations (each one leaves m_holders). The callbacks run with the mutex free
	std::vector<ccGLMemoryReservation*> targets;
	OwnerLoopWork                       work;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (ccGLMemoryReservation* h : holdersOfLocked(ownerId))
		{
			++work.holdersVisited;
			if (h->m_bytes > 0)
			{
				requestEvictLocked(*h, nullptr);
				targets.push_back(h);
			}
		}
	}
	for (ccGLMemoryReservation* h : targets)
	{
		// still registered, still a target, and with a callback (else the request waits for its draw)
		bool call = false;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			call = isRegisteredLocked(h) && h->m_evictRequested && h->m_onEvict;
		}
		if (call)
		{
			h->m_onEvict();
		}
	}
	return work;
}

void ccGLMemoryResidency::releaseRequested()
{
	// a copy: a callback may destroy reservations (each one leaves m_holders). The callbacks run with the mutex free
	std::vector<ccGLMemoryReservation*> targets;
	std::vector<ccGLMemoryReservation*> trims; // B-3: the trim targets that no draw served
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (ccGLMemoryReservation* h : m_holders)
		{
			if (h->m_evictRequested && h->m_onEvict)
			{
				targets.push_back(h);
			}
			if (h->m_trimRequested && h->m_trimUnused)
			{
				trims.push_back(h);
			}
		}
	}
	for (ccGLMemoryReservation* h : targets)
	{
		// still registered, and still a target (an earlier callback may have released it)
		bool call = false;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			call = isRegisteredLocked(h) && h->m_evictRequested;
		}
		if (call)
		{
			h->m_onEvict();
		}
	}
	for (ccGLMemoryReservation* h : trims)
	{
		// still registered (a callback may destroy reservations), and still a trim target
		bool call = false;
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			call = isRegisteredLocked(h) && h->m_trimRequested;
			if (call)
			{
				h->m_trimRequested = false;
			}
		}
		if (call)
		{
			h->m_trimUnused(false);
		}
	}
}

std::vector<ccGLMemoryResidency::HolderInfo> ccGLMemoryResidency::snapshot() const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	std::vector<HolderInfo> rows;
	rows.reserve(m_holders.size());
	for (const ccGLMemoryReservation* h : m_holders)
	{
		rows.push_back(HolderInfo{h->m_ownerId, h->m_bytes, h->m_refusedBytes, h->m_rank, shownOfLocked(h->m_ownerId), focused(*h), h->m_evictRequested, h->m_outcome, h->m_outcomeStamp});
	}
	return rows;
}

std::map<std::uint64_t, ccGLMemoryResidency::OwnerInfo> ccGLMemoryResidency::owners() const
{
	std::map<std::uint64_t, OwnerInfo>     out;
	std::map<std::uint64_t, std::uint64_t> latest; // owner ID -> stamp of its latest outcome event
	for (const HolderInfo& info : snapshot())
	{
		OwnerInfo& owner = out[info.ownerId];
		owner.bytes += info.bytes;
		owner.rank = std::min(owner.rank, info.rank);
		std::uint64_t& stamp = latest[info.ownerId];
		if (info.outcomeStamp > stamp)
		{
			stamp         = info.outcomeStamp;
			owner.outcome = info.outcome;
		}
		else if (stamp == 0 && info.outcome == ccGLHolderOutcome::Drawn)
		{
			owner.outcome = ccGLHolderOutcome::Drawn; // drawn, no event yet
		}
	}
	return out;
}

bool ccGLMemoryResidency::settlingIn(std::uintptr_t view) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	for (const ccGLMemoryReservation* h : m_holders)
	{
		if (h->m_evictRequested || h->m_trimRequested || (h->m_claimTotal != 0 && h->m_claimView == view))
		{
			return true;
		}
	}
	return false;
}

void ccGLKindUse::noteAsk(unsigned kinds, unsigned notThisPaint)
{
	const std::uint64_t  frame = m_residency.frame();
	const std::uintptr_t view  = m_residency.view();
	const std::uint64_t  epoch = m_residency.viewEpoch();
	const bool           paint = m_residency.frameOpen();
	const auto           note  = [&](ViewAsks& record)
	{
		if (record.frame == frame || !paint)
		{
			// the same paint, or an ask with no paint running (a picking draw): no new paint
			record.asked |= kinds;
			record.dropped |= (paint ? notThisPaint : 0u);
		}
		else
		{
			// the first ask of a new paint of the view: the last paint becomes the one before
			record.before  = record.asked;
			record.asked   = kinds;
			record.dropped = notThisPaint;
			record.frame   = frame;
		}
		// a kind that a draw of this paint asks is used in it, whatever another draw said
		record.dropped &= ~record.asked;
	};

	// the record of this view (no lookup of the residency: the epoch of view() is at hand)
	for (ViewAsks& r : m_first)
	{
		if (r.epoch == epoch && r.view == view && epoch != 0)
		{
			note(r);
			return;
		}
	}
	for (ViewAsks& r : m_more)
	{
		if (r.epoch == epoch && r.view == view && epoch != 0)
		{
			note(r);
			return;
		}
	}
	// a new view: a free record (empty, or of a closed view), else one more
	ViewAsks* freeRecord = nullptr;
	for (ViewAsks& r : m_first)
	{
		if (!freeRecord && !live(r))
		{
			freeRecord = &r;
		}
	}
	for (ViewAsks& r : m_more)
	{
		if (!freeRecord && !live(r))
		{
			freeRecord = &r;
		}
	}
	ViewAsks fresh;
	fresh.view  = view;
	fresh.epoch = epoch;
	fresh.frame = frame;
	note(fresh);
	if (freeRecord)
	{
		*freeRecord = fresh;
		return;
	}
	try
	{
		m_more.push_back(fresh);
	}
	catch (const std::bad_alloc&)
	{
		// no memory for one more view: the kinds join a record of another open view (used longer, never trimmed early)
		m_first[0].asked |= kinds;
	}
}

unsigned ccGLKindUse::usedKinds(bool ownAsk) const
{
	const std::uint64_t  frame   = m_residency.frame();
	const std::uintptr_t view    = m_residency.view();
	const bool           running = m_residency.frameOpen();
	unsigned             used    = 0;
	const auto           read    = [&](const ViewAsks& r)
	{
		if (!live(r))
		{
			// no record, or a closed view
			return;
		}
		// the kinds of the paint of the record. While that paint runs, the paint before it is the last ended one; for the
		// own ask, the kinds that the draws of this paint said they do not use are not in it (I-1)
		used |= r.asked;
		if (r.frame == frame && r.view == view && running)
		{
			used |= ownAsk ? (r.before & ~r.dropped) : r.before;
		}
	};
	for (const ViewAsks& r : m_first)
	{
		read(r);
	}
	for (const ViewAsks& r : m_more)
	{
		read(r);
	}
	return used;
}

ccGLMemoryResidency& ccGLProcessMemoryResidency()
{
	// never destroyed (#112): file-scope statics of qCC_db own meshes (a label marker, a clip box, a plane normal).
	// They are built before the first call here, so a function-static residency would die before them, and their
	// reservations would deregister from a destroyed list at exit. The leak is one object, freed by the process exit
	static ccGLMemoryResidency* const residency = new ccGLMemoryResidency;
	return *residency;
}
