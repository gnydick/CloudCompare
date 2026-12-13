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

// Boost (header only; in this file only: no header of qCC_db includes it)
#include <boost/multi_index/hashed_index.hpp>
#include <boost/multi_index/member.hpp>
#include <boost/multi_index/ordered_index.hpp>
#include <boost/multi_index/ranked_index.hpp>
#include <boost/multi_index_container.hpp>

// System
#include <algorithm>
#include <cassert>
#include <new>
#include <unordered_set>

//! The registered holders of a residency: one container with three indexes, the owner index, the rank index, the focus
/** The container (boost::multi_index_container) keeps its indexes in step:
      - by holder (a hash): add, remove and the search of a holder cost one bucket (#260);
      - 'unused' order: the holders with bytes and an unused-bytes callback first, the least important first;
      - 'whole' order: the holders with bytes first, the least important first (with the rank of an entry: a count
        of a range costs no walk).
    Ties of the importance are in the order of registration (the sequence number of add), as a stable sort gave them.
    The holders in the order of registration (the scans of every holder, snapshot()) are an array of slots beside the
    container (registered()): a walk of an array, as the former vector (a walk of the nodes of the container is
    about 3 times slower for the scans of every holder, measured). A removal empties its slot (no shift); the array
    closes its empty slots when they are more than half of it. Only add(), remove() and that step write the array.
    The key of an entry is a copy of what the fields of its holder say (ccGLOrderField), the shown state of its object
    and the focus setting. Only this class writes those fields (it is their one friend), and only through apply(), which
    moves the entry, and the entries of the holders of the same object, in the same step. So a key cannot go stale.
    The caller holds the mutex of the residency for every call.
**/
class ccGLHolderList
{
  public:
	//! The order key of a holder: (shown ? 0 : 1, focused ? 0 : 1, rank); a larger key is less important
	struct OrderKey
	{
		int          shown;
		int          focused;
		std::int64_t rank;

		//! Whether this key is larger (less important) than 'other'
		bool lessImportantThan(const OrderKey& other) const
		{
			if (shown != other.shown)
			{
				return shown > other.shown;
			}
			if (focused != other.focused)
			{
				return focused > other.focused;
			}
			return rank > other.rank;
		}

		bool operator==(const OrderKey& other) const
		{
			return shown == other.shown && focused == other.focused && rank == other.rank;
		}
	};

	//! What the two importance orders read of an entry
	struct Key
	{
		bool          hasBytes;  //!< the holder holds bytes
		bool          hasUnused; //!< the holder has an unused-bytes callback
		OrderKey      order;
		std::uint64_t seq; //!< the order of registration (unique)

		//! Whether the holder can have an unused kind (it enters the 'unused' order)
		bool unusedCandidate() const
		{
			return hasBytes && hasUnused;
		}

		bool operator==(const Key& other) const
		{
			return hasBytes == other.hasBytes && hasUnused == other.hasUnused && order == other.order && seq == other.seq;
		}
	};

	struct Entry
	{
		ccGLMemoryReservation* holder;
		Key                    key;
		std::size_t            slot; //!< its place in the array of the order of registration
	};

	//! The registered holders in the order of registration: the slots that hold one
	class Registered
	{
	  public:
		class iterator
		{
		  public:
			iterator(ccGLMemoryReservation* const* at, ccGLMemoryReservation* const* end)
			    : m_at(at)
			    , m_end(end)
			{
				skipEmpty();
			}

			ccGLMemoryReservation* operator*() const
			{
				return *m_at;
			}

			iterator& operator++()
			{
				++m_at;
				skipEmpty();
				return *this;
			}

			bool operator!=(const iterator& other) const
			{
				return m_at != other.m_at;
			}

		  private:
			void skipEmpty()
			{
				while (m_at != m_end && !*m_at)
				{
					++m_at;
				}
			}

			ccGLMemoryReservation* const* m_at;
			ccGLMemoryReservation* const* m_end;
		};

		explicit Registered(const std::vector<ccGLMemoryReservation*>& slots)
		    : m_begin(slots.data())
		    , m_end(slots.data() + slots.size())
		{
		}

		iterator begin() const
		{
			return iterator(m_begin, m_end);
		}

		iterator end() const
		{
			return iterator(m_end, m_end);
		}

	  private:
		ccGLMemoryReservation* const* m_begin;
		ccGLMemoryReservation* const* m_end;
	};

	//! A bound of the 'whole' order: the end of the holders with bytes that are less important than 'order'
	struct LessImportantThan
	{
		OrderKey order;
	};

	//! The 'unused' order
	struct UnusedLess
	{
		bool operator()(const Key& a, const Key& b) const
		{
			if (a.unusedCandidate() != b.unusedCandidate())
			{
				return a.unusedCandidate();
			}
			if (!(a.order == b.order))
			{
				return a.order.lessImportantThan(b.order);
			}
			return a.seq < b.seq;
		}
	};

	//! The 'whole' order
	struct WholeLess
	{
		bool operator()(const Key& a, const Key& b) const
		{
			if (a.hasBytes != b.hasBytes)
			{
				return a.hasBytes;
			}
			if (!(a.order == b.order))
			{
				return a.order.lessImportantThan(b.order);
			}
			return a.seq < b.seq;
		}
		bool operator()(const Key& a, const LessImportantThan& bound) const
		{
			return a.hasBytes && a.order.lessImportantThan(bound.order);
		}
		bool operator()(const LessImportantThan& bound, const Key& a) const
		{
			return !a.hasBytes || bound.order.lessImportantThan(a.order);
		}
	};

	struct ByHolder
	{
	};
	struct ByUnused
	{
	};
	struct ByWhole
	{
	};

	using Set = boost::multi_index_container<
	    Entry,
	    boost::multi_index::indexed_by<
	        boost::multi_index::hashed_unique<boost::multi_index::tag<ByHolder>, boost::multi_index::member<Entry, ccGLMemoryReservation*, &Entry::holder>>,
	        boost::multi_index::ordered_unique<boost::multi_index::tag<ByUnused>, boost::multi_index::member<Entry, Key, &Entry::key>, UnusedLess>,
	        boost::multi_index::ranked_unique<boost::multi_index::tag<ByWhole>, boost::multi_index::member<Entry, Key, &Entry::key>, WholeLess>>>;

	using UnusedOrder = Set::index<ByUnused>::type;
	using WholeOrder  = Set::index<ByWhole>::type;
	using Search      = ccGLMemoryResidency::HolderSearch;

	//! The registered holders in the order of registration. No holder registers or deregisters during a walk of it
	Registered registered() const
	{
		return Registered(m_slots);
	}

	//! The entries in the 'unused' order (read only: an entry is changed through this class only)
	const UnusedOrder& unusedOrder() const
	{
		return m_set.get<ByUnused>();
	}

	//! The entries in the 'whole' order
	const WholeOrder& wholeOrder() const
	{
		return m_set.get<ByWhole>();
	}

	std::size_t size() const
	{
		return m_set.size();
	}

	//! Searches a holder, with the work of the search: the entries of its bucket that the search compared
	Search search(const ccGLMemoryReservation* holder) const
	{
		Search search;
		search.found = locate(holder, search.entriesCompared) != byHolder().end();
		return search;
	}

	bool contains(const ccGLMemoryReservation* holder) const
	{
		return search(holder).found;
	}

	//! Registers a holder (it is in no list), after the others
	void add(ccGLMemoryReservation* holder)
	{
		ownerAdd(holder, holder->m_ownerId);
		if (holder->m_ranked)
		{
			rankAdd(holder->m_rank, holder->m_ownerId);
		}
		m_slots.push_back(holder);
		m_set.insert(Entry{holder, keyOf(*holder, ++m_lastSeq), m_slots.size() - 1});
		// its object may be shown through it
		rekeyOwner(holder->m_ownerId);
	}

	//! Deregisters a holder. \return whether it was registered
	bool remove(ccGLMemoryReservation* holder)
	{
		std::size_t compared = 0;
		const auto  it       = locate(holder, compared);
		if (it == byHolder().end())
		{
			return false;
		}
		leaveSlot(it->slot);
		m_set.get<ByHolder>().erase(it);
		ownerRemove(holder, holder->m_ownerId);
		if (holder->m_ranked)
		{
			rankRemove(holder->m_rank, holder->m_ownerId);
		}
		// its object may have been shown through it only
		rekeyOwner(holder->m_ownerId);
		return true;
	}

	// The writes of the order fields of a holder: the only ones (see ccGLOrderField). A holder in no list is written
	// as it is: no index reads it

	void setOwner(ccGLMemoryReservation& holder, ccGLResidencyKey::Id ownerId)
	{
		const auto write = [&]() { holder.m_ownerId.m_value = ownerId; };
		apply(holder, write);
	}

	void setBytes(ccGLMemoryReservation& holder, std::uint64_t bytes)
	{
		const auto write = [&]() { holder.m_bytes.m_value = bytes; };
		apply(holder, write);
	}

	void setRank(ccGLMemoryReservation& holder, std::int64_t rank)
	{
		const auto write = [&]()
		{
			holder.m_rank.m_value   = rank;
			holder.m_ranked.m_value = true;
		};
		apply(holder, write);
	}

	//! A draw: the rank, the selected flag, and with 'shown' the draw keeps the object shown
	void setDrawn(ccGLMemoryReservation& holder, std::int64_t rank, bool selected, bool shown)
	{
		if (holder.m_ranked && holder.m_rank == rank && holder.m_selected == selected && (!shown || holder.m_shownByDraw))
		{
			// the draw of each frame of a holder that keeps its rank and its flags: nothing to write
			return;
		}
		const auto write = [&]()
		{
			holder.m_rank.m_value     = rank;
			holder.m_ranked.m_value   = true;
			holder.m_selected.m_value = selected;
			if (shown)
			{
				holder.m_shownByDraw.m_value = true;
			}
		};
		apply(holder, write);
	}

	void setShownByDraw(ccGLMemoryReservation& holder, bool shown)
	{
		const auto write = [&]() { holder.m_shownByDraw.m_value = shown; };
		apply(holder, write);
	}

	//! No rank, not selected, not shown: as a holder never drawn
	void clearDrawState(ccGLMemoryReservation& holder)
	{
		const auto write = [&]()
		{
			holder.m_rank.m_value        = ccGLMemoryResidency::RankUnset;
			holder.m_ranked.m_value      = false;
			holder.m_selected.m_value    = false;
			holder.m_shownByDraw.m_value = false;
		};
		apply(holder, write);
	}

	void setUnusedBytes(ccGLMemoryReservation& holder, std::function<std::uint64_t(bool)> unusedBytes)
	{
		const auto write = [&]() { holder.m_unusedBytes.m_value = std::move(unusedBytes); };
		apply(holder, write);
	}

	//! Whether the selected holders rank above every other holder: every entry takes its new key
	void setFocusSelection(bool on)
	{
		if (on == m_focusSelection)
		{
			return;
		}
		m_focusSelection = on;
		for (auto it = byHolder().begin(); it != byHolder().end(); ++it)
		{
			rekey(it);
		}
	}

	bool focusSelection() const
	{
		return m_focusSelection;
	}

	//! The registered holders of the owner (empty when none), in the order they entered the owner index
	const std::vector<ccGLMemoryReservation*>& holdersOf(ccGLResidencyKey::Id ownerId) const
	{
		static const std::vector<ccGLMemoryReservation*> None;
		const auto                                       byOwner = m_ownerHolders.find(ownerId);
		return byOwner != m_ownerHolders.end() ? byOwner->second : None;
	}

	//! Whether the object is shown: the draw of one of its registered holders still counts
	bool shownOf(ccGLResidencyKey::Id ownerId) const
	{
		for (const ccGLMemoryReservation* h : holdersOf(ownerId))
		{
			if (h->m_shownByDraw)
			{
				return true;
			}
		}
		return false;
	}

	//! The order key that the fields of a holder give now (for a registered holder: the one of its entry)
	OrderKey orderOf(const ccGLMemoryReservation& holder) const
	{
		// shown is of the object (B-2, #120). The VRAM of a hidden object draws nothing, also when it is selected:
		// so shown comes before focus
		return OrderKey{shownOf(holder.m_ownerId) ? 0 : 1, (m_focusSelection && holder.m_selected) ? 0 : 1, holder.m_rank};
	}

	//! Whether a ranked registered holder of another owner, with an earlier key, has the rank
	bool rankTakenByOther(std::int64_t rank, ccGLResidencyKey::Id ownerId) const
	{
		// the owners of the rank, the smallest ID first
		const auto byRank = m_rankOwners.find(rank);
		return byRank != m_rankOwners.end() && !byRank->second.empty() && byRank->second.begin()->first < ownerId;
	}

  private:
	using HolderIndex = Set::index<ByHolder>::type;

	const HolderIndex& byHolder() const
	{
		return m_set.get<ByHolder>();
	}

	//! The one search of a holder (add, remove, apply, search): by the pointer value only (it may be a destroyed holder)
	HolderIndex::const_iterator locate(const ccGLMemoryReservation* holder, std::size_t& compared) const
	{
		ccGLMemoryReservation* const key  = const_cast<ccGLMemoryReservation*>(holder);
		const auto                   same = [&compared](const ccGLMemoryReservation* a, const ccGLMemoryReservation* b)
		{
			++compared;
			return a == b;
		};
		return byHolder().find(key, byHolder().hash_function(), same);
	}

	//! Empties the slot of a holder that leaves; closes the empty slots when they are more than half of the array
	/** So a removal costs no shift of the array, and the array stays within twice the holders (and MinEmptySlots). **/
	void leaveSlot(std::size_t slot)
	{
		m_slots[slot] = nullptr;
		++m_emptySlots;
		// the empty slots at the end go at once (holders that leave in the reverse order of their registration)
		while (!m_slots.empty() && !m_slots.back())
		{
			m_slots.pop_back();
			--m_emptySlots;
		}
		if (m_emptySlots < MinEmptySlots || m_emptySlots * 2 <= m_slots.size())
		{
			return;
		}
		std::size_t to = 0;
		for (std::size_t from = 0; from < m_slots.size(); ++from)
		{
			ccGLMemoryReservation* const h = m_slots[from];
			if (!h)
			{
				continue;
			}
			if (to != from)
			{
				m_slots[to]          = h;
				std::size_t compared = 0;
				const auto  it       = locate(h, compared);
				assert(it != byHolder().end());
				if (it != byHolder().end())
				{
					const auto place = [to](Entry& entry) { entry.slot = to; };
					m_set.get<ByHolder>().modify(it, place);
				}
			}
			++to;
		}
		m_slots.resize(to);
		m_emptySlots = 0;
	}

	//! The key that the holder gives now
	Key keyOf(const ccGLMemoryReservation& holder, std::uint64_t seq) const
	{
		return Key{holder.m_bytes > 0, static_cast<bool>(holder.m_unusedBytes.get()), orderOf(holder), seq};
	}

	//! Gives an entry the key of its holder now (the container moves it in the two importance orders)
	void rekey(HolderIndex::const_iterator it)
	{
		const Key key = keyOf(*it->holder, it->key.seq);
		if (!(key == it->key))
		{
			const auto give = [&key](Entry& entry) { entry.key = key; };
			m_set.get<ByHolder>().modify(it, give);
		}
	}

	//! rekey for every registered holder of the owner (the shown state is of the object)
	void rekeyOwner(ccGLResidencyKey::Id ownerId)
	{
		for (const ccGLMemoryReservation* h : holdersOf(ownerId))
		{
			std::size_t compared = 0;
			const auto  it       = locate(h, compared);
			if (it != byHolder().end())
			{
				rekey(it);
			}
		}
	}

	//! The one route of a write of the order fields: the write, then the owner index, the rank index and the keys follow
	/** A write that changes no field costs no search (a draw of a holder whose rank, flags and shown state stay). **/
	template <typename Write>
	void apply(ccGLMemoryReservation& holder, Write write)
	{
		// the indexes read the entries, the owner index and the rank index, never the fields: so the write comes first
		const ccGLResidencyKey::Id owner = holder.m_ownerId;
		const bool          ranked    = holder.m_ranked;
		const std::int64_t  rank      = holder.m_rank;
		const bool          shown     = holder.m_shownByDraw;
		const bool          selected  = holder.m_selected;
		const bool          hasBytes  = holder.m_bytes > 0;
		const bool          hasUnused = static_cast<bool>(holder.m_unusedBytes.get());
		write();
		const ccGLResidencyKey::Id ownerNow = holder.m_ownerId;
		const bool          rankChanged = ranked != holder.m_ranked || rank != holder.m_rank;
		if (owner == ownerNow && !rankChanged && shown == holder.m_shownByDraw && selected == holder.m_selected
		    && hasBytes == (holder.m_bytes > 0) && hasUnused == static_cast<bool>(holder.m_unusedBytes.get()))
		{
			// no index reads a value that changed (the bytes: only whether the holder holds some)
			return;
		}
		std::size_t compared = 0;
		const auto  it       = locate(&holder, compared);
		if (it == byHolder().end())
		{
			// in no list (not registered, or pinned): no index reads the fields
			return;
		}
		if (rankChanged || owner != ownerNow)
		{
			// the rank index: a ranked holder is in it under (its rank, its owner)
			if (ranked)
			{
				rankRemove(rank, owner);
			}
			if (holder.m_ranked)
			{
				rankAdd(holder.m_rank, ownerNow);
			}
		}
		if (owner != ownerNow)
		{
			ownerRemove(&holder, owner);
			ownerAdd(&holder, ownerNow);
			// the shown state of both objects may have changed
			rekeyOwner(owner);
			rekeyOwner(ownerNow);
		}
		else if (shown != holder.m_shownByDraw)
		{
			// the shown state is of the object: the keys of its other holders may change too
			rekeyOwner(owner);
		}
		else
		{
			rekey(it);
		}
	}

	void ownerAdd(ccGLMemoryReservation* holder, ccGLResidencyKey::Id ownerId)
	{
		m_ownerHolders[ownerId].push_back(holder);
	}

	void ownerRemove(ccGLMemoryReservation* holder, ccGLResidencyKey::Id ownerId)
	{
		const auto byOwner = m_ownerHolders.find(ownerId);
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

	void rankAdd(std::int64_t rank, ccGLResidencyKey::Id ownerId)
	{
		++m_rankOwners[rank][ownerId];
	}

	void rankRemove(std::int64_t rank, ccGLResidencyKey::Id ownerId)
	{
		const auto byRank = m_rankOwners.find(rank);
		if (byRank == m_rankOwners.end())
		{
			assert(false);
			return;
		}
		const auto byOwner = byRank->second.find(ownerId);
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

	//! Empty slots below this number are never closed (the step costs one pass of the array)
	static constexpr std::size_t MinEmptySlots = 64;

	Set m_set;
	//! the holders of m_set in the order of registration, with empty slots (null): Entry::slot is the place of a holder
	std::vector<ccGLMemoryReservation*> m_slots;
	std::size_t                         m_emptySlots = 0; //!< the empty slots of m_slots
	//! key -> its registered holders: exactly the holders of m_set with that key (#116)
	/** So a read for one owner (bytesOf, setRankOf, evictOwnerNow, a whole-object target) costs the holders of that
	    owner, not a scan of every holder.
	**/
	std::unordered_map<ccGLResidencyKey::Id, std::vector<ccGLMemoryReservation*>> m_ownerHolders;
	//! rank -> (key -> number of its ranked registered holders with that rank); the earliest key first
	std::unordered_map<std::int64_t, std::map<ccGLResidencyKey::Id, std::uint32_t>> m_rankOwners;
	std::uint64_t m_lastSeq        = 0; //!< the last sequence number given (add)
	bool          m_focusSelection = false;
};

ccGLMemoryResidency::ccGLMemoryResidency()
    : m_list(new ccGLHolderList)
{
	// view 0: a caller that never names a view (its epoch is the first one, m_viewEpoch)
	m_viewEpochs[0] = m_lastEpoch;
}

ccGLMemoryResidency::~ccGLMemoryResidency() = default;

void ccGLMemoryResidency::setFocusSelection(bool on)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_list->setFocusSelection(on);
}

bool ccGLMemoryResidency::focusSelection() const
{
	// no lock: the GUI thread is the only writer (setFocusSelection), and the readers are on it
	return m_list->focusSelection();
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
	for (ccGLMemoryReservation* h : m_list->registered())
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
	for (ccGLMemoryReservation* h : m_list->registered())
	{
		h->dropEvictRequestLocked();
		h->m_trim.drop();
	}
}

bool ccGLMemoryResidency::endFrame()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_frameOpen = false;
	// the paint of frame m_frame (view m_view) ends: the draw of a holder of that view that did not draw in it stops
	// counting. The draw of a view that never paints again stops counting after ClaimExpiryFrames
	std::vector<ccGLResidencyKey::Id> ended; // the owners of the draws that stop counting here
	for (ccGLMemoryReservation* h : m_list->registered())
	{
		if (h->m_shownByDraw
		    && ((h->m_shownView == m_view && h->m_shownFrame != m_frame) || m_frame - h->m_shownFrame >= ClaimExpiryFrames))
		{
			// the entries move in the importance orders only: this walk is in the order of registration
			m_list->setShownByDraw(*h, false);
			ended.push_back(h->m_ownerId);
		}
	}

	// an object that holds bytes became hidden: one more paint of the view lets a refused asker of the view name it
	bool hiddenWithBytes = false;
	for (const ccGLResidencyKey::Id ownerId : ended)
	{
		if (hiddenWithBytes)
		{
			break;
		}
		if (m_list->shownOf(ownerId))
		{
			continue;
		}
		for (const ccGLMemoryReservation* h : m_list->holdersOf(ownerId))
		{
			hiddenWithBytes = hiddenWithBytes || h->m_bytes > 0;
		}
	}
	if (!hiddenWithBytes)
	{
		return false;
	}
	for (const ccGLMemoryReservation* h : m_list->registered())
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

bool ccGLMemoryResidency::shownOf(ccGLResidencyKey::Id ownerId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_list->shownOf(ownerId);
}

void ccGLMemoryResidency::add(ccGLMemoryReservation* holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_list->add(holder);
}

void ccGLMemoryResidency::remove(ccGLMemoryReservation* holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_list->remove(holder);
}

void ccGLMemoryResidency::setOwnerOf(ccGLMemoryReservation& holder, ccGLResidencyKey::Id ownerId)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	if (holder.m_ownerId == ownerId)
	{
		return;
	}
	m_list->setOwner(holder, ownerId);
}

void ccGLMemoryResidency::setBytesOf(ccGLMemoryReservation& holder, std::uint64_t bytes)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_list->setBytes(holder, bytes);
}

void ccGLMemoryResidency::clearDrawStateOf(ccGLMemoryReservation& holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_list->clearDrawState(holder);
}

void ccGLMemoryResidency::setUnusedBytesOf(ccGLMemoryReservation& holder, std::function<std::uint64_t(bool)> unusedBytes)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	m_list->setUnusedBytes(holder, std::move(unusedBytes));
}

ccGLMemoryResidency::HolderSearch ccGLMemoryResidency::searchOf(const ccGLMemoryReservation& holder) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_list->search(&holder);
}

void ccGLMemoryResidency::markDrawn(ccGLMemoryReservation& holder, std::int64_t rank, bool selected)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// shown again in a frame in which an asker named it only because it was hidden: that naming ends first
	const bool asksEnded = m_frameOpen && holder.m_evict.onlyForHidden() && endHiddenNamingLocked(holder.m_ownerId);
	// the rank, the selected flag and, in a residency frame, the shown state: one step of the list.
	// A picking draw (no residency frame) leaves the shown state as it is
	m_list->setDrawn(holder, rank, selected, m_frameOpen);
	if (m_frameOpen)
	{
		holder.m_shownFrame = m_frame;
		holder.m_shownView  = m_view;
	}
	if (holder.m_claimTotal != 0 && holder.m_claimFrame < m_frame)
	{
		// the asker's own next draw: its claim ends here; its reserve in this draw takes the bytes or asks again
		holder.m_claimTotal = 0;
	}
	noteRankLocked(rank);
	if (asksEnded)
	{
		// the limit may have counted the bytes of the requests of those asks (a pinned growth after an ask): it names
		// its targets again, with this holder shown
		trimToLimitLocked();
	}
}

bool ccGLMemoryResidency::dropEvictRequestOf(ccGLMemoryReservation& holder)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const bool requested = holder.m_evict.standing();
	holder.dropEvictRequestLocked();
	return requested;
}

void ccGLMemoryResidency::nameTargets(const ccGLMemoryReservation& asker, const std::vector<Target>& targets)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	// each request made here stands on this ask (#147): when the ask ends, every one of them ends with it
	const std::shared_ptr<ccGLNamingAsk> ask(new ccGLNamingAsk(asker.m_ownerId));
	for (const Target& t : targets)
	{
		if (!m_list->contains(t.holder))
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
			t.holder->m_trim.addAsk(ask, false);
		}
		else
		{
			t.holder->m_evict.addAsk(ask, t.forHidden);
		}
	}
}

bool ccGLMemoryResidency::endHiddenNamingLocked(ccGLResidencyKey::Id ownerId)
{
	// the asks that named the object only because it was hidden end: with them every request that they made (the
	// requests of the object, and of each other target that no other reason holds)
	std::vector<ccGLResidencyKey::Id> namers;
	for (ccGLMemoryReservation* h : m_list->holdersOf(ownerId))
	{
		if (h->m_evict.onlyForHidden())
		{
			for (const ccGLGiveBackRequest::Reason& reason : h->m_evict.m_asks)
			{
				if (!reason.ask->m_ended)
				{
					reason.ask->m_ended = true;
					namers.push_back(reason.ask->m_namer);
				}
			}
		}
	}
	for (const ccGLResidencyKey::Id namer : namers)
	{
		for (ccGLMemoryReservation* h : m_list->holdersOf(namer))
		{
			if (h->m_claimTotal != 0 && h->m_claimFrame == m_frame)
			{
				h->m_claimTotal = 0;
			}
		}
	}
	return !namers.empty();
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

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::setRankOf(ccGLResidencyKey::Id ownerId, std::int64_t rank)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	OwnerLoopWork               work;
	for (ccGLMemoryReservation* h : m_list->holdersOf(ownerId))
	{
		++work.holdersVisited;
		if (!(h->m_ranked && h->m_rank == rank))
		{
			m_list->setRank(*h, rank);
		}
	}
	noteRankLocked(rank);
	return work;
}

bool ccGLMemoryResidency::rankTakenByOther(std::int64_t rank, ccGLResidencyKey::Id ownerId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return m_list->rankTakenByOther(rank, ownerId);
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
	const ccGLHolderList::OrderKey key = m_list->orderOf(holder);
	for (const ccGLMemoryReservation* h : m_list->registered())
	{
		// the open part of a claim: the bytes that the claimant asked and does not hold now
		const std::uint64_t open = (h->m_claimTotal > h->m_bytes) ? h->m_claimTotal - h->m_bytes : 0;
		if (h != &holder && open > 0 && key.lessImportantThan(m_list->orderOf(*h)))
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
	using OrderKey = ccGLHolderList::OrderKey;
	const bool     forLimit = (asker == nullptr);
	const bool     mayWhole = scope == TargetScope::WholeObjects;
	const OrderKey askerKey = asker ? m_list->orderOf(*asker) : OrderKey{0, 0, 0};

	std::uint64_t freed = named;
	// B-3: first the unused kinds of every holder, least important first, whatever its key. Only a holder with bytes and
	// an unused-bytes callback can have one: the walk is over those holders (the 'unused' order).
	// The walk stops at the holder whose unused kinds cover the bytes missing: no later holder is asked for its unused bytes
	std::size_t withUnused = 0; // the holders with an unused kind that the walk reached
	std::size_t both       = 0; // the ones of them that are in the range of the whole objects too
	for (const ccGLHolderList::Entry& e : m_list->unusedOrder())
	{
		if (!e.key.unusedCandidate())
		{
			break; // the end of the holders with bytes and a callback
		}
		++plan.visited;
		ccGLMemoryReservation* h = e.holder;
		// the limit skips the holders already named for all their bytes (they are in 'named')
		if (forLimit && h->m_evict.standing())
		{
			continue;
		}
		// the holders of the asker's object at its own key (owner ruling "Least important first")
		const bool          own    = asker && h->m_ownerId == asker->m_ownerId;
		const std::uint64_t unused = unusedOfLocked(*h, own);
		if (unused == 0)
		{
			continue;
		}
		++withUnused;
		both += (mayWhole && !forLimit && !own && e.key.order.lessImportantThan(askerKey)) ? 1 : 0;
		if (forLimit && h->m_trim.standing())
		{
			// already named for the limit (its unused bytes are in 'named')
			continue;
		}
		plan.targets.push_back({h, false, true, own});
		freed += unused;
		if (freed >= missing)
		{
			plan.covered = true;
			break;
		}
	}
	if (plan.covered || !mayWhole)
	{
		// the unused kinds cover, or an optional ask, which never names a whole object (B5): no whole object is read
		plan.ordered = forLimit ? 0 : withUnused;
		return plan;
	}

	// the whole objects that can be named: the holders with bytes, the least important first; for an asker those of a
	// larger key than its own (never its own); for the limit every one. A range of the 'whole' order: no scan, no sort
	const ccGLHolderList::WholeOrder&          whole      = m_list->wholeOrder();
	ccGLHolderList::WholeOrder::const_iterator wholeEnd   = whole.begin();
	std::size_t                                wholeCount = 0; // the holders of that range (an ask), without a walk
	if (!forLimit)
	{
		wholeEnd   = whole.lower_bound(ccGLHolderList::LessImportantThan{askerKey});
		wholeCount = whole.rank(wholeEnd);
		for (const ccGLMemoryReservation* h : m_list->holdersOf(asker->m_ownerId))
		{
			if (h->m_bytes > 0 && m_list->orderOf(*h).lessImportantThan(askerKey))
			{
				--wholeCount; // its own object is never named whole
			}
		}
	}
	plan.ordered = forLimit ? 0 : withUnused + wholeCount - both;

	// then whole objects: for an asker of a larger key, never its own; for the limit every object. Every holder of the
	// object that holds bytes is named; its unused bytes are counted above. The walk stops at the object that covers
	std::unordered_set<ccGLResidencyKey::Id> namedOwners;
	for (auto it = whole.begin(); forLimit ? (it != whole.end() && it->key.hasBytes) : (it != wholeEnd); ++it)
	{
		++plan.visited;
		const ccGLMemoryReservation* first = it->holder;
		const bool                   own   = asker && first->m_ownerId == asker->m_ownerId;
		// the limit skips the holders already named for all their bytes (they are in 'named')
		if (own || (forLimit && first->m_evict.standing()) || !namedOwners.insert(first->m_ownerId).second)
		{
			continue;
		}
		// shown, would the object still be a target? If not, it is named only because it is hidden
		const OrderKey& key       = it->key.order;
		const bool      forHidden = asker && key.shown == 1 && !OrderKey{0, key.focused, key.rank}.lessImportantThan(askerKey);
		for (ccGLMemoryReservation* h : m_list->holdersOf(first->m_ownerId))
		{
			++plan.objects.holdersVisited;
			if (h->m_bytes > 0 && !(forLimit && h->m_evict.standing()))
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
	const std::function<std::uint64_t(bool)>& unusedBytes = holder.m_unusedBytes;
	if (!unusedBytes || holder.m_bytes == 0)
	{
		return 0;
	}
	const std::uint64_t unused = unusedBytes(ownAsk);
	return unused < holder.m_bytes ? unused : holder.m_bytes;
}

std::uint64_t ccGLMemoryResidency::trimUnusedOfOwnerNow(ccGLResidencyKey::Id ownerId)
{
	// a copy: the callbacks run with the mutex free (each one resizes its reservation)
	std::vector<ccGLMemoryReservation*> holders;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (ccGLMemoryReservation* h : m_list->holdersOf(ownerId))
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
			call = m_list->contains(h);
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
	const bool requested = holder.m_trim.standing();
	holder.m_trim.drop();
	return requested;
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::trimToLimit()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return trimToLimitLocked();
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::trimToLimitLocked()
{
	const std::uint64_t inUse = m_budget.inUse();
	const std::uint64_t limit = m_budget.limit();
	if (inUse <= limit)
	{
		return {};
	}

	// the targets already named count first: their bytes (or their unused bytes) are on the way back
	std::uint64_t named = 0;
	for (const ccGLMemoryReservation* h : m_list->registered())
	{
		if (h->m_evict.standing())
		{
			named += h->m_bytes;
		}
		else if (h->m_trim.standing())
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
			t.holder->m_trim.addLasting();
		}
		else
		{
			t.holder->m_evict.addLasting();
		}
	}
	return plan.objects;
}

std::uint64_t ccGLMemoryResidency::bytesOf(ccGLResidencyKey::Id ownerId) const
{
	return readBytesOf(ownerId).bytes;
}

ccGLMemoryResidency::OwnerBytesRead ccGLMemoryResidency::readBytesOf(ccGLResidencyKey::Id ownerId) const
{
	std::lock_guard<std::mutex> lock(m_mutex);
	OwnerBytesRead              read;
	for (const ccGLMemoryReservation* h : m_list->holdersOf(ownerId))
	{
		// one step of the loop: the count is the work that this read did
		++read.holdersVisited;
		read.bytes += h->m_bytes;
	}
	return read;
}

ccGLMemoryResidency::OwnerLoopWork ccGLMemoryResidency::evictOwnerNow(ccGLResidencyKey::Id ownerId)
{
	// a copy: a callback may destroy reservations (each one leaves the holder list). The callbacks run with the mutex free
	std::vector<ccGLMemoryReservation*> targets;
	OwnerLoopWork                       work;
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (ccGLMemoryReservation* h : m_list->holdersOf(ownerId))
		{
			++work.holdersVisited;
			if (h->m_bytes > 0)
			{
				h->m_evict.addLasting();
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
			call = m_list->contains(h) && h->m_evict.standing() && h->m_onEvict;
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
	// a copy: a callback may destroy reservations (each one leaves the holder list). The callbacks run with the mutex free
	std::vector<ccGLMemoryReservation*> targets;
	std::vector<ccGLMemoryReservation*> trims; // B-3: the trim targets that no draw served
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (ccGLMemoryReservation* h : m_list->registered())
		{
			if (h->m_evict.standing() && h->m_onEvict)
			{
				targets.push_back(h);
			}
			if (h->m_trim.standing() && h->m_trimUnused)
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
			call = m_list->contains(h) && h->m_evict.standing();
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
			call = m_list->contains(h) && h->m_trim.standing();
			if (call)
			{
				h->m_trim.drop();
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
	rows.reserve(m_list->size());
	for (const ccGLMemoryReservation* h : m_list->registered())
	{
		// shown and focused: as the importance order reads them
		const ccGLHolderList::OrderKey key = m_list->orderOf(*h);
		rows.push_back(HolderInfo{h->m_ownerId, h->m_bytes, h->m_refusedBytes, h->m_rank, key.shown == 0, key.focused == 0, h->m_evict.standing(), h->m_outcome, h->m_outcomeStamp});
	}
	return rows;
}

std::map<ccGLResidencyKey::Id, ccGLMemoryResidency::OwnerInfo> ccGLMemoryResidency::owners() const
{
	std::map<ccGLResidencyKey::Id, OwnerInfo>     out;
	std::map<ccGLResidencyKey::Id, std::uint64_t> latest; // key -> stamp of its latest outcome event
	for (const HolderInfo& info : snapshot())
	{
		OwnerInfo& owner = out[info.key];
		owner.bytes += info.bytes;
		owner.rank = std::min(owner.rank, info.rank);
		std::uint64_t& stamp = latest[info.key];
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
	for (const ccGLMemoryReservation* h : m_list->registered())
	{
		if (h->m_evict.standing() || h->m_trim.standing() || (h->m_claimTotal != 0 && h->m_claimView == view))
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

ccGLResidencyKey ccGLMemoryResidency::NewKey()
{
	// one counter for the process, so a key is new in every residency. The first number is 1; 2^64 keys never come
	static std::atomic<std::uint64_t> s_lastKey{0};
	return ccGLResidencyKey(s_lastKey.fetch_add(1, std::memory_order_relaxed) + 1);
}

ccGLMemoryResidency& ccGLProcessMemoryResidency()
{
	// never destroyed (#112): file-scope statics of qCC_db own meshes (a label marker, a clip box, a plane normal).
	// They are built before the first call here, so a function-static residency would die before them, and their
	// reservations would deregister from a destroyed list at exit. The leak is one object, freed by the process exit
	static ccGLMemoryResidency* const residency = new ccGLMemoryResidency;
	return *residency;
}
