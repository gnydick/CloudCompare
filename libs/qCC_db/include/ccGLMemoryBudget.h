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
#include "ccGLResidencyKey.h"
#include "qCC_db.h"

// System
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

class QOpenGLFunctions_2_1;

//! Byte budget for GPU buffers that a cache holds. Generic: it knows nothing about clouds or meshes.
/** A cache calls reserve() before it builds buffers, and release() when it frees them.
    A refused reserve changes nothing.

    All byte counts are 64-bit. reserve() and release() never wrap the counter.
    release() of more than inUse() sets inUse() to 0 (same result in every build profile).

    GUI thread only, like all GL work. The class has no lock.

    A lower limit can leave inUse() above limit(). Every reserve() of more than 0 bytes
    is then refused until the holders release. generation() tells them to look: it grows
    each time the limit falls.
    A pinned ccGLMemoryReservation also takes bytes above the limit (B-4, #122): the only caller of takeAboveLimit().
**/
class QCC_DB_LIB_API ccGLMemoryBudget
{
  public:
	//! Limit of a new budget, and the automatic limit when the driver reports no memory size (2 GiB)
	static constexpr std::uint64_t FallbackLimit = 2ull << 30;

	//! Sets the limit. A lower value than the current one increments generation().
	void setLimit(std::uint64_t bytes);

	std::uint64_t limit() const
	{
		return m_limit;
	}

	//! Takes 'bytes' when inUse() + bytes <= limit(). Otherwise it takes nothing.
	/** \return true when the bytes were taken
	**/
	[[nodiscard]] bool reserve(std::uint64_t bytes);

	//! Gives back 'bytes' (at most inUse(); more sets inUse() to 0)
	void release(std::uint64_t bytes);

	std::uint64_t inUse() const
	{
		return m_inUse;
	}

	//! Bytes that reserve() takes now: limit() - inUse(), or 0 when inUse() is at or above limit()
	std::uint64_t room() const
	{
		return (m_inUse < m_limit) ? (m_limit - m_inUse) : 0;
	}

	//! Number of times the limit fell
	std::uint64_t generation() const
	{
		return m_generation;
	}

  private:
	friend class ccGLMemoryReservation;

	//! Takes 'bytes' whatever the limit (a pinned reservation only). It never wraps: inUse() stops at its largest value
	void takeAboveLimit(std::uint64_t bytes);

	std::uint64_t m_limit      = FallbackLimit;
	std::uint64_t m_inUse      = 0;
	std::uint64_t m_generation = 0;
};

class ccGLMemoryResidency;
class ccGLHolderList;
enum class ccGLReserveResult;

//! A field of a holder that the lists of its residency read (the owner index, the rank index, the importance order)
/** Everyone reads it. Only ccGLHolderList writes it (the one friend), and it moves the holder in its indexes in the same
    step: so no index of the list can go stale. A write from any other class does not compile (no assignment, no copy).
**/
template <typename T>
class ccGLOrderField
{
  public:
	explicit ccGLOrderField(T initial)
	    : m_value(std::move(initial))
	{
	}

	ccGLOrderField(const ccGLOrderField&)            = delete;
	ccGLOrderField& operator=(const ccGLOrderField&) = delete;

	const T& get() const
	{
		return m_value;
	}

	operator const T&() const
	{
		return m_value;
	}

  private:
	friend class ccGLHolderList;

	T m_value;
};

//! What the latest ask of a holder did about its GPU bytes (#112): why a holder with no bytes holds none
/** One value per holder, so two reasons cannot be held at once. Every value but NotDrawn and Drawn is an event with a
    stamp (ccGLMemoryReservation::outcomeStamp): of the holders of one object, the latest event gives the reason
    (ccGLMemoryResidency::owners), so a stale reason never hides the current one.
**/
enum class ccGLHolderOutcome : std::uint8_t
{
	NotDrawn,   //!< no draw used the holder yet
	Drawn,      //!< drawn, and no ask or mark yet (no stamp)
	Held,       //!< the latest ask was taken, or the holder took bytes
	OverBudget, //!< the latest ask was refused or is evicting, or the holder gave back its bytes on an eviction request
	GpuError,   //!< the GL allocation of the owner failed (markAllocationFailed)
	NoFastPath  //!< the latest draw used no GPU buffer (markNoFastPath): a draw path that asks for no byte
};

//! The work of one ask for its room order (#29): each count is of that ask only, returned by it, never kept
/** A test asserts the counts (TestGLResidencyCost): the work of an ask that finds no room is bounded by the holders that
    can give room to it, not by the holders that hold bytes.
**/
struct ccGLAskWork
{
	std::size_t plans          = 0; //!< the times the ask read the room order of the residency (0 when the room fits)
	std::size_t holdersOrdered = 0; //!< the holders that can give room to the ask, as far as its reads went (ccGLMemoryResidency::Plan::ordered), in total
	std::size_t holdersVisited = 0; //!< the holders of the list that those reads stepped on, in total (the room scan of roomFor is not in it, #146)
};

//! The result of an ask, with its work (ccGLMemoryReservation::askFor, askTogether)
struct ccGLAskOutcome
{
	ccGLReserveResult result;
	ccGLAskWork       work;
};

//! The result of an optional ask, with its work (ccGLMemoryReservation::askOptional)
struct ccGLOptionalOutcome
{
	bool        held = false;
	ccGLAskWork work;
};

//! One ask that named targets (#147): one call of ccGLMemoryResidency::nameTargets
/** It ends in its frame when a target that it named only because that target was hidden draws again: then none of
    the requests that it made stands, and the claim that stands on it ends (ccGLClaim, #287). Only ccGLMemoryResidency
    makes one and ends one, under its mutex.
**/
class ccGLNamingAsk
{
  public:
	//! The key of the asker
	ccGLResidencyKey::Id namer() const
	{
		return m_namer;
	}

	//! Whether the ask ended
	bool ended() const
	{
		return m_ended;
	}

  private:
	friend class ccGLMemoryResidency;

	explicit ccGLNamingAsk(ccGLResidencyKey::Id namer)
	    : m_namer(namer)
	{
	}

	ccGLResidencyKey::Id m_namer;
	bool                 m_ended = false;
};

//! A request of the residency that a holder gives back bytes: all its bytes, or its unused kinds (B-3)
/** It stands while one of its reasons stands (#147): a reason that no draw ends (a lower limit, the release of a whole
    object), or an ask that named the holder and did not end. So when an ask ends, each request that it made ends with
    it, unless another reason holds the request: no other record says that a request is open.
    Only ccGLMemoryResidency and ccGLMemoryReservation write it, under the residency mutex.
**/
class ccGLGiveBackRequest
{
  public:
	//! Whether the request stands: a lasting reason, or an ask that did not end
	bool standing() const
	{
		if (m_lasting)
		{
			return true;
		}
		for (const Reason& reason : m_asks)
		{
			if (!reason.ask->ended())
			{
				return true;
			}
		}
		return false;
	}

	//! Whether it stands only on asks that named the holder because its object was hidden (a draw of the object ends them)
	bool onlyForHidden() const
	{
		if (m_lasting)
		{
			return false;
		}
		bool standing = false;
		for (const Reason& reason : m_asks)
		{
			if (!reason.ask->ended())
			{
				if (!reason.forHidden)
				{
					return false;
				}
				standing = true;
			}
		}
		return standing;
	}

  private:
	friend class ccGLMemoryResidency;
	friend class ccGLMemoryReservation;

	//! One ask that made the request
	struct Reason
	{
		std::shared_ptr<ccGLNamingAsk> ask;
		bool                           forHidden; //!< named only because its object is hidden
	};

	//! A reason that no draw ends
	void addLasting()
	{
		m_lasting = true;
	}

	//! A reason that ends with 'ask'
	void addAsk(std::shared_ptr<ccGLNamingAsk> ask, bool forHidden)
	{
		m_asks.push_back({std::move(ask), forHidden});
	}

	//! No reason left: the request is served, or the frame ends
	void drop()
	{
		m_lasting = false;
		m_asks.clear();
	}

	bool                m_lasting = false;
	std::vector<Reason> m_asks;
};

//! The claim of a holder: the bytes of its last Evicting ask, kept for it while the ask that named the targets stands
/** It stands on that one ask (#287): when the ask ends (ccGLNamingAsk), the claim ends with it, and the end of no other
    ask ends it. So no record but the ask says that it ended, and a claim with no ask cannot stand. The residency also
    ends it at the holder's next draw in a later frame, and at its bounds (see ccGLMemoryResidency).
    Only ccGLMemoryReservation starts one; only ccGLMemoryResidency and ccGLMemoryReservation end one, under the
    residency mutex.
**/
class ccGLClaim
{
  public:
	//! Whether the claim stands: started, not ended, and its ask did not end
	bool stands() const
	{
		return m_ask && !m_ask->ended();
	}

	//! The bytes asked that a holder of 'held' bytes does not hold now (0 when the claim does not stand)
	std::uint64_t openBytes(std::uint64_t held) const
	{
		return (stands() && m_total > held) ? m_total - held : 0;
	}

	//! The frame of the ask
	std::uint64_t frame() const
	{
		return m_frame;
	}

	//! The view of that frame
	std::uintptr_t view() const
	{
		return m_view;
	}

  private:
	friend class ccGLMemoryResidency;
	friend class ccGLMemoryReservation;

	//! The claim of 'total' bytes, on 'ask' (the ask that named the targets), made in 'frame' of 'view'
	void start(std::shared_ptr<const ccGLNamingAsk> ask, std::uint64_t total, std::uint64_t frame, std::uintptr_t view)
	{
		m_ask   = std::move(ask);
		m_total = total;
		m_frame = frame;
		m_view  = view;
	}

	//! No claim: taken, refused, a later draw of the holder, or a bound of the residency
	void end()
	{
		m_ask.reset();
		m_total = 0;
	}

	std::shared_ptr<const ccGLNamingAsk> m_ask; //!< the ask that the claim stands on (none: no claim)
	std::uint64_t                        m_total = 0;
	std::uint64_t                        m_frame = 0;
	std::uintptr_t                       m_view  = 0;
};

//! The bytes that one holder took from a ccGLMemoryBudget. Generic: it knows nothing about clouds or meshes.
/** The holder changes its bytes only through resize(), reserveFor() and clear(); the destructor gives them all back.
    So the bytes taken from the budget by this object are always bytes(), and they go back exactly once.
    It also keeps the budget generation() of its last successful change: generationChanged() tells
    the holder that the limit fell since then.

    The reservation is a holder of a ccGLMemoryResidency (#112): it registers at its first use (markDrawn, resize or
    reserveFor: the first draw of its object, GUI thread), not in the constructor; the destructor deregisters it.
    Unused kinds (B-3, #29): the owner can report and release the buffers of its kinds that no draw uses (setUnused).
    Every ask (reserveFor, reserveTogether, reserveOptional) that does not fit the room follows the room order of the
    residency: the unused kinds of every holder, least important first, its own object included at its own key (owner
    ruling 2026-11-30, "Least important first"), then whole objects. When its own unused kinds alone cover it, they go now
    and each ask drops the bytes its holder gave back; else the other targets are named and the ask is not taken.
**/
class QCC_DB_LIB_API ccGLMemoryReservation
{
  public:
	//! A reservation of 0 bytes of 'residency', for an object of its own: the residency gives it a new key (#267)
	/** For a holder with no object that has a key. It registers at its first use. **/
	explicit ccGLMemoryReservation(ccGLMemoryResidency& residency);
	//! A reservation of 0 bytes of 'residency', for the object of 'key': it joins the holders of that key, on purpose
	/** Only the key itself is taken: no number and no name of a key (see ccGLResidencyKey). It registers at its first use. **/
	ccGLMemoryReservation(ccGLMemoryResidency& residency, const ccGLResidencyKey& key);
	//! When registered: deregisters, then gives back bytes(). Else nothing.
	~ccGLMemoryReservation();

	ccGLMemoryReservation(const ccGLMemoryReservation&)            = delete;
	ccGLMemoryReservation& operator=(const ccGLMemoryReservation&) = delete;

	//! Holds 'bytes': takes the difference from the budget, or gives it back (no rank rule)
	/** A growth that the budget refuses changes nothing and returns false. A shrink always succeeds.
	    Each success stores the budget generation.
	**/
	[[nodiscard]] bool resize(std::uint64_t bytes);

	//! The holder joins the object of 'key' (and leaves its object of before)
	/** For a holder whose object can change: the index cache of a sub-mesh follows the mesh of the sub-mesh. **/
	void setKey(const ccGLResidencyKey& key);

	//! The name of the key of the object of the holder
	ccGLResidencyKey::Id key() const
	{
		return m_ownerId;
	}

	//! Stores the rank (smaller = more important) and the selected flag of a draw; the residency notes the rank
	/** It also makes the object of the holder shown, and stores the view and the frame of the draw
	    (ccGLMemoryResidency::view() and frame(); see ccGLMemoryResidency::endFrame).
	**/
	void markDrawn(std::int64_t rank, bool selected);

	//! Whether the object of the holder is shown (ccGLMemoryResidency::shownOf its key); false before the first use
	bool shown() const;

	//! Holds 'bytes' through the rank rule of the residency
	/** 'bytes' counts the bytes of the owner's kinds that this ask does not ask for (they stay), as a peak does.
	    A growth that does not fit the room first releases the unused kinds of the object (B-3): their bytes leave the ask.
	    Taken: the bytes are held (a shrink is always taken). A growth must fit ccGLMemoryResidency::roomFor.
	    Evicting: the growth does not fit the room; less important holders are now eviction targets; nothing is taken
	    (the bytes are recorded as refused: the holder is not resident in this frame).
	    The bytes asked are claimed until the holder's next draw in a later frame (with the bounds of
	    ccGLMemoryResidency): less important holders cannot take the part the holder does not hold (all of it after the
	    holder releases every buffer).
	    Refused: the targets cannot make room; nothing is taken and no holder is a target.
	**/
	[[nodiscard]] ccGLReserveResult reserveFor(std::uint64_t bytes)
	{
		return askFor(bytes).result;
	}

	//! reserveFor, with the work of the ask (the one body of reserveFor)
	[[nodiscard]] ccGLAskOutcome askFor(std::uint64_t bytes);

	//! One holder and the bytes it must hold, for reserveTogether
	struct Ask
	{
		ccGLMemoryReservation* holder;
		std::uint64_t          bytes;
	};

	//! One reserve for several holders of one object (#112: one object reserves once per draw)
	/** The holders share the residency and the key. The growth of all of them (each ask above its bytes())
	    goes through the rank rule once, as the reserveFor of the first holder.
	    A growth that does not fit the room first releases the unused kinds of the object (B-3): each ask drops the bytes
	    that its holder gave back (an ask counts the bytes that stay, as reserveFor).
	    Taken: each holder holds the bytes of its ask. Evicting or Refused: no holder changes but by that release, and the
	    first holder records the total asked (its refused bytes, and for Evicting its claim): the bytes that the object
	    needs after it releases every buffer (all or none).
	    The number of asks is part of the type: a local copy of fixed size, with no allocation.
	**/
	template <std::size_t N>
	[[nodiscard]] static ccGLReserveResult reserveTogether(const Ask (&asks)[N])
	{
		return askTogether(asks).result;
	}

	//! reserveTogether, with the work of the ask (the one body of reserveTogether)
	template <std::size_t N>
	[[nodiscard]] static ccGLAskOutcome askTogether(const Ask (&asks)[N])
	{
		static_assert(N != 0, "one ask at least");
		Pending pending[N];
		for (std::size_t i = 0; i < N; ++i)
		{
			pending[i] = Pending{asks[i], 0};
		}
		return reserveAsks(pending, N);
	}

	//! Holds 'bytes' only when that is possible now with no eviction: an optional buffer (B5, #118)
	/** The room of an optional ask, in order (here: the one place that decides what an optional ask may take):
	    the room left by the claims (roomFor); then the unused kinds of every holder, least important first, its own
	    object included (B-3). When its own unused kinds alone cover it, they go now and the bytes are held.
	    True: the bytes are held, as a Taken reserveFor (a shrink, or a growth within that room).
	    False: the holders keep their bytes (no refused bytes, no claim, no outcome event). When the unused kinds of the
	    other holders cover the rest, they are named as trim targets (B-3: they give back unused kinds only, at their next
	    draw or at the end of the paint), with no claim. No whole object is ever named: an optional ask never makes
	    another object give way, nor its own family (B5).
	**/
	[[nodiscard]] bool reserveOptional(std::uint64_t bytes)
	{
		return askOptional(bytes).held;
	}

	//! reserveOptional, with the work of the ask (the one body of reserveOptional)
	[[nodiscard]] ccGLOptionalOutcome askOptional(std::uint64_t bytes);

	//! Whether reserveFor(bytes) would be taken now: a shrink, or a growth within ccGLMemoryResidency::roomFor (no side effect)
	bool fitsNow(std::uint64_t bytes) const;

	//! Whether reserveFor(bytes) would not be refused now: the room fits, with the unused kinds of the object, or enough
	//! targets exist (no side effect)
	bool canFit(std::uint64_t bytes) const;

	//! Whether the residency asks this holder to give back all its bytes
	bool evictRequested() const
	{
		return m_evict.standing();
	}

	//! Gives back every byte and drops the eviction request (the generation is stored)
	void clear();

	//! The owner's release of all its buffers, called by ccGLMemoryResidency::releaseRequested
	/** It needs no GL call, or the caller's context is current. A holder with none is skipped. **/
	void setOnEvict(std::function<void()> release);

	//! The owner reports and releases its unused kinds (B-3, #29): the kinds that no draw uses now (see ccGLKindUse)
	/** unusedBytes(ownAsk): the bytes of the owner's built buffers of its unused kinds. 'ownAsk': read for an ask of the
	    owner's own object (ccGLKindUse::usedKinds(true)). It runs with the residency mutex held: it calls no function of
	    the residency that locks (frame(), view(), frameOpen(), viewEpoch() and epochOf() take no lock).
	    trimUnused(ownAsk): releases those buffers and sets the reservation to the bytes left (resize). It needs no GL call,
	    or the caller's context is current. It is called in an ask of the object (ownAsk true), at the next draw of a trim
	    target (markDrawn), and by ccGLMemoryResidency::releaseRequested (ownAsk false).
	    A holder without them has no unused kind.
	**/
	void setUnused(std::function<std::uint64_t(bool ownAsk)> unusedBytes, std::function<void(bool ownAsk)> trimUnused);

	//! Whether the residency asks this holder to give back its unused kinds (B-3)
	bool trimRequested() const
	{
		return m_trim.standing();
	}

	//! Pins the holder, or makes it an ordinary holder again (B-4, #122: owner ruling "Count, never evict")
	/** A pinned holder is in no list of the residency: so it is never an eviction target, has no rank, no claim, no
	    shown state and no row (snapshot, owners). Its bytes count in budget().inUse().
	    Each ask of a pinned holder is taken, above the limit too (fitsNow is true; reserveFor gives Taken). After a growth
	    the residency names buffer holders down to the limit (trimToLimit); every buffer holder when the pinned bytes
	    alone are above the limit.
	    A change of the pin leaves the lists (with the rank), or enters them as a holder never drawn (no rank, no claim,
	    no request). The bytes stay.
	**/
	void setPinned(bool pinned);

	//! Whether the holder is pinned (see setPinned)
	bool pinned() const
	{
		return m_pinned;
	}

	//! Bytes held
	std::uint64_t bytes() const
	{
		return m_bytes;
	}

	//! What the latest ask did about the bytes (see ccGLHolderOutcome). Every event goes through setOutcome
	ccGLHolderOutcome outcome() const
	{
		return m_outcome;
	}

	//! The order of the outcome events of one residency (0: no event yet; a later event has a larger stamp)
	std::uint64_t outcomeStamp() const
	{
		return m_outcomeStamp;
	}

	//! The owner's GL allocation failed: the outcome is GpuError until a later event
	/** The owner gives back its buffers first (clear), as a failed build leaves none. **/
	void markAllocationFailed();

	//! The owner's draw uses no GPU buffer (a draw path with no GPU copy): the outcome is NoFastPath until a later event
	/** As an ask of no byte: the owner gives back its buffers first, when it holds some. **/
	void markNoFastPath();

	//! Whether the budget limit fell since the last successful change
	bool generationChanged() const;

	//! The budget of the reservation
	const ccGLMemoryBudget& budget() const;

  private:
	friend class ccGLMemoryResidency;
	friend class ccGLHolderList;

	//! One ask of reserveTogether, and the bytes its holder held before the release of the unused kinds of the object
	struct Pending
	{
		Ask           ask;
		std::uint64_t held;
	};

	//! The body of reserveTogether, on a local copy of the asks (giveOwnUnused lowers them)
	static ccGLAskOutcome reserveAsks(Pending* asks, std::size_t count);

	//! What the room gives to an ask (decide)
	enum class RoomStep
	{
		Fits,  //!< the growth fits the room now
		Named, //!< it does not fit; the targets of the room order are named
		NoRoom //!< it does not fit, and the room order has no target that covers it
	};

	//! The step of an ask, and the work of its reads of the room order
	struct Decided
	{
		RoomStep    step = RoomStep::NoRoom;
		ccGLAskWork work;
		//! Named: the ask that named the targets (the claim of an Evicting reserve stands on it, #287)
		std::shared_ptr<const ccGLNamingAsk> ask;
	};

	//! The one route of every ask to the room order (reserveFor, reserveTogether, reserveOptional; #29)
	/** Whether the growth of the asks fits the room; else one read of the room order (ccGLMemoryResidency::planFor), and
	    the act on that same plan: no target (NoRoom), or the targets are named (Named). When the plan names only unused
	    kinds of the asks' own object, they go now (giveOwnUnused, the asks are lowered) and the step is read once more,
	    because the room changed. So an ask reads the room order once for each state of the holders: at most twice.
	    'optional': unused kinds only (B5). It registers the first holder.
	**/
	static Decided decide(Pending* asks, std::size_t count, bool optional);

	//! The bytes that the asks lack: the sum of each ask above the bytes of its holder
	static std::uint64_t growthOf(const Pending* asks, std::size_t count);

	//! B-3: releases the unused kinds of the object of the asks now, and lowers each ask by the bytes its holder gave back
	/** The one step that takes the object's own unused kinds, for every kind of ask (reserveFor, reserveTogether,
	    reserveOptional). An ask counts the bytes of the kinds that it does not ask for (they stay); the unused kinds are
	    never kinds of the ask (ccGLKindUse::noteAsk comes first), so the bytes given back leave the ask exactly.
	**/
	static void giveOwnUnused(Pending* asks, std::size_t count);

	//! Ends an ask of this holder after its step: Fits takes 'bytes' (Taken); Named records 'needed' as the refused bytes
	//! and the claim, on the ask of the step (Evicting); NoRoom records 'needed' as the refused bytes (Refused)
	ccGLReserveResult settle(const Decided& decided, std::uint64_t bytes, std::uint64_t needed);

	//! Sets the held bytes after a change of the budget (drops the eviction request at 0 bytes)
	void setBytes(std::uint64_t bytes);

	//! Registers in the residency at the first use (the generation is stored then)
	void registerOnce();

	//! Whether the holder is in the lists of the residency: registered and not pinned (the one test of list membership)
	bool listed() const
	{
		return m_registered && !m_pinned;
	}

	//! The one place that drops the eviction request, with all its reasons
	/** Only ccGLMemoryResidency calls it, with its mutex held (dropEvictRequestOf is the entry for this class). **/
	void dropEvictRequestLocked();

	//! The one writer of an outcome event: the value and the next stamp of the residency
	void setOutcome(ccGLHolderOutcome outcome);

	ccGLMemoryResidency&  m_residency;
	// the fields that the lists of the residency read (ccGLOrderField): written through the residency only
	// (setOwnerOf, setBytesOf, markDrawn, setRankOf, endFrame, clearDrawStateOf, setUnusedBytesOf)
	ccGLOrderField<ccGLResidencyKey::Id> m_ownerId; //!< the name of the key of its object (key())
	ccGLOrderField<std::uint64_t> m_bytes{0};
	ccGLOrderField<std::int64_t>  m_rank{INT64_MAX}; //!< ccGLMemoryResidency::RankUnset before the first markDrawn
	ccGLOrderField<bool>          m_ranked{false};   //!< a markDrawn gave the rank
	ccGLOrderField<bool>          m_shownByDraw{false}; //!< the last markDrawn keeps the object shown (ccGLMemoryResidency::endFrame clears it)
	ccGLOrderField<bool>          m_selected{false};
	ccGLOrderField<std::function<std::uint64_t(bool)>> m_unusedBytes{nullptr}; //!< B-3: see setUnused
	std::uint64_t         m_generation     = 0;
	std::uint64_t         m_refusedBytes   = 0;
	ccGLClaim             m_claim; //!< the bytes of the last Evicting ask (ccGLMemoryResidency says when a claim ends)
	std::uint64_t         m_shownFrame     = 0;         //!< frame of the last markDrawn (ccGLMemoryResidency::endFrame reads it)
	std::uintptr_t        m_shownView      = 0;         //!< view of that frame
	ccGLGiveBackRequest   m_evict; //!< give back all the bytes (written under the residency mutex)
	ccGLGiveBackRequest   m_trim;  //!< B-3: give back the unused kinds (written under the residency mutex)
	bool                  m_registered     = false; //!< registered in the residency (at the first use)
	bool                  m_pinned         = false; //!< see setPinned: a registered pinned holder is in no list (listed())
	ccGLHolderOutcome     m_outcome        = ccGLHolderOutcome::NotDrawn;
	std::uint64_t         m_outcomeStamp   = 0; //!< see outcomeStamp()
	std::function<void()> m_onEvict;
	std::function<void(bool)>          m_trimUnused;  //!< B-3: see setUnused
};

//! The automatic limit: half of the dedicated video memory of the current context
/** Order: half of GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX (0x9047, KiB);
    else half of the first value of GL_VBO_FREE_MEMORY_ATI (0x87FB, KiB; this one is FREE memory,
    the ATI extension has no total); else ccGLMemoryBudget::FallbackLimit.
    Each query runs only when the extension string of the current context lists its extension.
    GL errors are cleared after each query.
    Needs a current context on the calling thread.
    \param gl the GL functions of the current context (nullptr gives the fallback)
    \return a value above 0
**/
QCC_DB_LIB_API std::uint64_t ccGLAutomaticBudget(QOpenGLFunctions_2_1* gl);
