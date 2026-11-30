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
#include <functional>
#include <initializer_list>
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
enum class ccGLReserveResult;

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

//! The bytes that one holder took from a ccGLMemoryBudget. Generic: it knows nothing about clouds or meshes.
/** The holder changes its bytes only through resize(), reserveFor() and clear(); the destructor gives them all back.
    So the bytes taken from the budget by this object are always bytes(), and they go back exactly once.
    It also keeps the budget generation() of its last successful change: generationChanged() tells
    the holder that the limit fell since then.

    The reservation is a holder of a ccGLMemoryResidency (#112): it registers at its first use (markDrawn, resize or
    reserveFor: the first draw of its object, GUI thread), not in the constructor; the destructor deregisters it.
    So the constructor and the destructor of a reservation never used touch nothing but its own members: an object
    made and deleted on a worker thread is safe. The residency orders the holders (focus on selection, then rank)
    and names eviction targets (evictRequested()).
    The residency must outlive the reservation. Once used: GUI thread only, like the budget.
**/
class QCC_DB_LIB_API ccGLMemoryReservation
{
  public:
	//! A reservation of 0 bytes for the object 'ownerId', of 'residency' (it registers at its first use)
	explicit ccGLMemoryReservation(ccGLMemoryResidency& residency, std::uint64_t ownerId);
	//! When registered: deregisters, then gives back bytes(). Else nothing.
	~ccGLMemoryReservation();

	ccGLMemoryReservation(const ccGLMemoryReservation&)            = delete;
	ccGLMemoryReservation& operator=(const ccGLMemoryReservation&) = delete;

	//! Holds 'bytes': takes the difference from the budget, or gives it back (no rank rule)
	/** A growth that the budget refuses changes nothing and returns false. A shrink always succeeds.
	    Each success stores the budget generation.
	**/
	[[nodiscard]] bool resize(std::uint64_t bytes);

	//! Sets the object that the holder belongs to (its current unique ID)
	/** The ID of an object can change (ccObject::setUniqueID). The owner calls it at each draw, before it asks for
	    its rank (ccGLRankOf reads the owner IDs of the holders through ccGLMemoryResidency::rankTakenByOther).
	**/
	void setOwnerId(std::uint64_t ownerId);

	//! Stores the rank (smaller = more important) and the selected flag of a draw; the residency notes the rank
	/** It also makes the object of the holder shown, and stores the view and the frame of the draw
	    (ccGLMemoryResidency::view() and frame(); see ccGLMemoryResidency::endFrame).
	**/
	void markDrawn(std::int64_t rank, bool selected);

	//! Whether the object of the holder is shown (ccGLMemoryResidency::shownOf its owner ID); false before the first use
	bool shown() const;

	//! Holds 'bytes' through the rank rule of the residency
	/** Taken: the bytes are held (a shrink is always taken). A growth must fit ccGLMemoryResidency::roomFor.
	    Evicting: the growth does not fit the room; less important holders are now eviction targets; nothing is taken
	    (the bytes are recorded as refused: the holder is not resident in this frame).
	    The bytes asked are claimed until the holder's next draw in a later frame (with the bounds of
	    ccGLMemoryResidency): less important holders cannot take the part the holder does not hold (all of it after the
	    holder releases every buffer).
	    Refused: the targets cannot make room; nothing is taken and no holder is a target.
	**/
	[[nodiscard]] ccGLReserveResult reserveFor(std::uint64_t bytes);

	//! One holder and the bytes it must hold, for reserveTogether
	struct Ask
	{
		ccGLMemoryReservation* holder;
		std::uint64_t          bytes;
	};

	//! One reserve for several holders of one object (#112: one object reserves once per draw)
	/** The holders share the residency and the owner ID. The growth of all of them (each ask above its bytes())
	    goes through the rank rule once, as the reserveFor of the first holder.
	    Taken: each holder holds the bytes of its ask. Evicting or Refused: no holder changes, and the first holder
	    records the total asked (its refused bytes, and for Evicting its claim): the bytes that the object needs after
	    it releases every buffer (all or none).
	**/
	[[nodiscard]] static ccGLReserveResult reserveTogether(std::initializer_list<Ask> asks);

	//! Holds 'bytes' only when that is possible now with no eviction: an optional buffer (B5, #118)
	/** True: the bytes are held, as a Taken reserveFor (a shrink, or a growth within ccGLMemoryResidency::roomFor: fitsNow).
	    False: nothing changes (no refused bytes, no claim, no outcome event). In both cases no eviction target is named:
	    an optional ask never makes another holder give way.
	    The room of an optional ask is the room left by the claims (roomFor). Task 16 (B-3, #29 item 3) adds the unused kinds
	    of the other holders to it, here: the one place that decides what an optional ask may take.
	**/
	[[nodiscard]] bool reserveOptional(std::uint64_t bytes);

	//! Whether reserveFor(bytes) would be taken now: a shrink, or a growth within ccGLMemoryResidency::roomFor (no side effect)
	bool fitsNow(std::uint64_t bytes) const;

	//! Whether reserveFor(bytes) would not be refused now: the room fits, or enough targets exist (no side effect)
	bool canFit(std::uint64_t bytes) const;

	//! Whether the residency asks this holder to give back all its bytes
	bool evictRequested() const
	{
		return m_evictRequested;
	}

	//! Gives back every byte and drops the eviction request (the generation is stored)
	void clear();

	//! The owner's release of all its buffers, called by ccGLMemoryResidency::releaseRequested
	/** It needs no GL call, or the caller's context is current. A holder with none is skipped. **/
	void setOnEvict(std::function<void()> release);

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

	//! Sets the held bytes after a change of the budget (drops the eviction request at 0 bytes)
	void setBytes(std::uint64_t bytes);

	//! Registers in the residency at the first use (the generation is stored then)
	void registerOnce();

	//! Whether the holder is in the lists of the residency: registered and not pinned (the one test of list membership)
	bool listed() const
	{
		return m_registered && !m_pinned;
	}

	//! The one place that drops the eviction request, with what came with it (named for hidden, the namers)
	/** Only ccGLMemoryResidency calls it, with its mutex held (dropEvictRequestOf is the entry for this class). **/
	void dropEvictRequestLocked();

	//! The one writer of an outcome event: the value and the next stamp of the residency
	void setOutcome(ccGLHolderOutcome outcome);

	ccGLMemoryResidency&  m_residency;
	std::uint64_t         m_ownerId;
	std::uint64_t         m_bytes          = 0;
	std::uint64_t         m_generation     = 0;
	std::uint64_t         m_refusedBytes   = 0;
	std::int64_t          m_rank           = INT64_MAX; //!< ccGLMemoryResidency::RankUnset before the first markDrawn
	bool                  m_ranked         = false;     //!< a markDrawn gave the rank
	std::uint64_t         m_claimTotal     = 0;         //!< bytes asked by the last Evicting reserveFor (0: no claim)
	std::uint64_t         m_claimFrame     = 0;         //!< frame of that reserve (ccGLMemoryResidency says when a claim ends)
	std::uintptr_t        m_claimView      = 0;         //!< view of that frame
	bool                  m_shownByDraw    = false;     //!< the last markDrawn keeps the object shown (ccGLMemoryResidency::endFrame clears it)
	std::uint64_t         m_shownFrame     = 0;         //!< frame of the last markDrawn (ccGLMemoryResidency::endFrame reads it)
	std::uintptr_t        m_shownView      = 0;         //!< view of that frame
	bool                  m_selected       = false;
	bool                  m_evictRequested = false;
	//! the request was made only because the object was hidden (B-2 fix round 1, I-2): a draw of the object later in
	//! the frame ends it. Written only with m_evictRequested (ccGLMemoryResidency::requestEvictLocked, dropEvictRequestLocked), under the residency mutex
	bool                       m_namedForHidden = false;
	std::vector<std::uint64_t> m_hiddenNamers; //!< the owner IDs of the askers that named it for hidden (their claims end too)
	bool                  m_registered     = false; //!< registered in the residency (at the first use)
	bool                  m_pinned         = false; //!< see setPinned: a registered pinned holder is in no list (listed())
	ccGLHolderOutcome     m_outcome        = ccGLHolderOutcome::NotDrawn;
	std::uint64_t         m_outcomeStamp   = 0; //!< see outcomeStamp()
	std::function<void()> m_onEvict;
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
