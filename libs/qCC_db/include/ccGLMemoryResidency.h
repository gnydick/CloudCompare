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
#include "ccGLResidencyKey.h"
#include "qCC_db.h"

// System
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

//! Result of ccGLMemoryReservation::reserveFor
enum class ccGLReserveResult
{
	Taken,    //!< the bytes are held
	Evicting, //!< less important holders are eviction targets; nothing is taken, the asker retries at its next draw
	Refused   //!< eviction cannot make room; nothing is taken, no holder is a target
};

//! The budget of GPU memory and the list of its holders (#112). Generic: it knows nothing about clouds or meshes.
/** Each ccGLMemoryReservation registers in one residency at its first use (markDrawn, resize, reserveFor: the first
    draw of its object, on the GUI thread), not at its construction. So an object made and deleted on another thread,
    and never drawn, touches no list (#112 Ruling 18). Each holder has a rank (smaller = more important),
    given by ccGLMemoryReservation::markDrawn. An owner is the object of one key (ccGLResidencyKey, #267): the
    holders that were made with that key. No number names an owner: not the unique ID of an entity, which several
    entities can share. The holders of one owner share its rank; two owners never share one
    (the owner side keeps the ranks unique, see ccGLRankOf).
    The order key of a holder is (0 when its object is shown, else 1; then 0 when focusSelection() is on and the holder
    is selected, else 1; then its rank). A larger key is less important. The draw order never decides.
    Shown (B-2, #120) is a fact of the object, not of one holder (a family stays in VRAM together): an object is shown
    while the draw of one of its holders still counts (shownOf). A markDrawn makes the draw count; endFrame() ends the
    draws of the painting view that did not draw in that paint (see endFrame). So a hidden object is a target of every
    shown asker, whatever its rank or focus. It keeps its bytes while the room fits the askers: it is released only
    when a shown asker needs its room.

    Eviction targets of an asker (after the unused kinds, B-3 below): the resident holders (bytes > 0) with a larger
    key than the asker, largest key first, until room() plus their bytes covers the growth.
    A target is a whole object: with one holder, every holder of its key that holds bytes is named,
    and its bytes count (trimToLimit names whole objects too, after the unused kinds). The holders of the asker's own owner are never targets.
    When they cannot cover it, no holder is a target.
    A target drawn earlier in the frame is still a target.
    An Evicting asker claims the bytes it asked. The open part of a claim is the bytes asked minus the bytes the asker
    holds now (all of them when it released every buffer). The room left to a less important holder is room() minus
    those open parts (roomFor). So the freed room goes to the asker, whatever the draw order, also when other views
    paint between two paints of its view (#112 Ruling 16).
    A claim ends at the asker's own next draw in a later frame: its markDrawn ends it, then its reserve takes the bytes
    or asks again. Bounds for an asker that stops drawing: the claim also ends at the end of the next paint of the view
    that made it (a paint of that view in which the asker did not draw), and at the latest ClaimExpiryFrames frames
    after it was made (a view that never paints again).
    A target gives back all its bytes (ccGLMemoryReservation::clear) at its next draw in the frame,
    or through releaseRequested() at the end of the paint. beginFrame() drops the requests still open.
    Each request keeps its reasons (ccGLGiveBackRequest, #147): the asks that made it (ccGLNamingAsk), or a reason that
    no draw ends (a lower limit, evictOwnerNow). An ask that named an object only because it was hidden ends, as a
    whole, when that object draws again in the frame: no request of the ask stands now, unless another reason holds it,
    and the claim of the ask ends (ccGLClaim, #287); a claim of another ask of the same object stays.
    A target that gave back before that draw (it drew between the ask and that draw) has given back.

    The frames start at 1. A mutex guards every operation on the holder list and the seen ranks (register, deregister,
    the scans, snapshot()): a registered holder deleted on another thread leaves a whole list.
    The budget, the bytes and the draw state of a holder stay GUI-thread only (all GL work is). The release callbacks
    run with the mutex free (a callback may destroy reservations).
    Every reservation must be destroyed before its residency.
    A pinned holder (ccGLMemoryReservation::setPinned, B-4, #122) is in no list: the holder list, its owner index and its
    rank index never hold it. So no order key, target, trim, claim, shown state or row reads it. Only its bytes count, in the
    budget: a pinned growth calls trimToLimit().

    Unused kinds (B-3, #29; owner: "Only when needed"): a holder can report the bytes of its buffer kinds that no draw
    uses now, and release them (ccGLMemoryReservation::setUnused; ccGLKindUse says which kinds are used). They stay while
    the budget has room. One order serves an asker (targetsFor) and the limit (trimToLimit), in planLocked:
      1. the room (an asker: roomFor; the limit: the bytes already named);
      2. the unused kinds of every holder, least important first, of any key. For an asker its own object is in that
         order too, at its own key (owner ruling 2026-11-30, "Least important first"): the own unused kinds of an ask
         count what its own draw no longer uses (ccGLKindUse::usedKinds with ownAsk);
      3. whole objects: for an asker those of a larger key than its own, never its own; for the limit every object.
    When the unused kinds of the asker's own object alone cover an ask, they are released now, in the ask (its context
    is current), and the ask is taken. Else the asker names the targets (its own kinds are never named: an Evicting
    asker gives back every buffer anyway, all or none) and draws one frame from RAM.
    A trim target releases its unused kinds only (all or none stays: an object keeps every kind that its draws ask for),
    with the timing of an eviction: at its next draw (ccGLMemoryReservation::markDrawn), or through releaseRequested() at
    the end of the paint. beginFrame() drops the trim requests still open.
    An optional ask (ccGLMemoryReservation::reserveOptional, B5) takes steps 1 and 2 only, with no claim.
    Views (G2): the residency knows the views that are open: a view opens at its first beginFrame and closes at
    viewClosed (the window's destructor). A closed view gets a new epoch if it opens again (a new window at the same
    address), so the kind records of the closed view never count again (ccGLKindUse).

    The holder list (ccGLHolderList, in the source file): one container with an index by holder (register, deregister and
    the search of a holder cost one bucket, #260) and two in the importance order (the room order walks them from the
    least important holder; no sort per ask), and the holders in the order of registration (snapshot(), the scans of
    every holder). The fields of a holder that the indexes read (ccGLOrderField) are written by the list only, which
    moves the holder in the same step.
**/
class QCC_DB_LIB_API ccGLMemoryResidency
{
  public:
	//! One row of snapshot()
	struct HolderInfo
	{
		ccGLResidencyKey::Id key; //!< the name of the key of its object (ccGLMemoryReservation::key)
		std::uint64_t bytes;
		std::uint64_t refusedBytes; //!< bytes of the last reserveFor that took nothing (Refused or Evicting; 0 after a Taken one)
		std::int64_t  rank;         //!< the rank of the last markDrawn (RankUnset before the first one)
		bool          shown;        //!< its object is shown (shownOf): a holder of a hidden object ranks below every other
		bool          focused;      //!< focus on selection is on and the holder is selected: of the shown holders, it ranks above every unfocused one
		bool          evictRequested;
		ccGLHolderOutcome outcome;      //!< what the latest ask did about the bytes (why a holder with no bytes holds none)
		std::uint64_t     outcomeStamp; //!< the order of that event (0: none)
	};

	//! One object: the holders of one key, folded (see owners())
	struct OwnerInfo
	{
		std::uint64_t     bytes   = 0;         //!< the bytes of all its holders
		std::int64_t      rank    = INT64_MAX; //!< the smallest rank of its holders (RankUnset: none was drawn)
		//! the outcome of the latest event of its holders; Drawn when a holder was drawn with no event; else NotDrawn
		ccGLHolderOutcome outcome = ccGLHolderOutcome::NotDrawn;
	};

	//! The result of readBytesOf: the bytes of one owner, with the work of that read (#116)
	struct OwnerBytesRead
	{
		std::uint64_t bytes          = 0; //!< the bytes held by every holder of the owner
		std::size_t   holdersVisited = 0; //!< the holders that the loop of the read went through (one step each)
	};

	//! The work of a call for whole objects (#116): the steps of its loops over the holders of one owner
	/** A call returns it; the residency keeps no count. It is the number of holders of the owners that the call reads
	    or names, whatever the number of other holders (the owner index); a test asserts it. A scan that a call makes
	    of every holder for another purpose (the candidates of the room order) is not in it.
	**/
	struct OwnerLoopWork
	{
		std::size_t holdersVisited = 0;
	};

	//! The work of the search of one holder in the list (#260): the search of remove (the one body)
	struct HolderSearch
	{
		bool        found           = false; //!< the holder is in the list (registered, not pinned)
		std::size_t entriesCompared = 0;     //!< the entries of the list that the search compared with the holder
	};

	//! Rank of a holder before its first markDrawn: the least important
	static constexpr std::int64_t RankUnset = INT64_MAX;

	//! The longest life of a claim in frames (paints of any view): the bound for a claim made in a view that never paints again
	static constexpr std::uint64_t ClaimExpiryFrames = 64;

	//! A residency with view 0 open (a caller that never names a view)
	ccGLMemoryResidency();
	//! Every reservation is destroyed before it
	~ccGLMemoryResidency();

	ccGLMemoryResidency(const ccGLMemoryResidency&)            = delete;
	ccGLMemoryResidency& operator=(const ccGLMemoryResidency&) = delete;

	//! A new key, for one object (#267): the one maker of a key (see ccGLResidencyKey)
	/** Each call gives the next number of one counter of the process, from 1: no key is 0, and no two keys are equal,
	    in any residency. Any thread may call it (an object made on a worker thread); it touches no list.
	    The result has no copy: write 'const ccGLResidencyKey key = ccGLMemoryResidency::NewKey();' or give the call to
	    the initialiser of a member.
	**/
	[[nodiscard]] static ccGLResidencyKey NewKey();

	ccGLMemoryBudget& budget()
	{
		return m_budget;
	}

	const ccGLMemoryBudget& budget() const
	{
		return m_budget;
	}

	//! Starts a new frame: one paint of the view 'view' (the frame counter grows by 1); drops every eviction request
	/** Call it once per paint that draws the 3D scene (not once per stereo eye). 'view' names the painting view
	    (any value unique per view; 0 for a single caller).
	    Each request is served in the frame that names it: by the later draw of the target in that frame,
	    or by releaseRequested() at the end of the paint. So a stale request never makes a target release for nothing.
	    The claims of the paint that ends are checked first: a claim made in an earlier paint of the same view,
	    whose asker did not draw in this paint, ends; so does a claim of ClaimExpiryFrames frames or more.
	**/
	void beginFrame(std::uintptr_t view = 0);

	//! Ends the paint of the current frame (view()): the draws of that view made before this paint stop counting
	/** Call it once per paint that called beginFrame (not once per stereo eye), after the last draw of the paint and
	    before releaseRequested(). The draw of a holder drawn in view() before this frame stops counting; so does a draw
	    ClaimExpiryFrames frames or more behind frame() (its view never paints again). An object with no counting draw
	    is hidden (shownOf). A draw with no residency frame open (a picking draw) changes no shown state.
	    \return true when the view must paint once more: an object that holds bytes became hidden here, and a holder
	    without room drew in this paint (refused bytes, or the OverBudget outcome: refused, or evicted and kept out by
	    its budget mark). Its next ask can name the hidden object. The caller asks for the paint as for settlingIn().
	**/
	bool endFrame();

	//! Whether the object of the key 'ownerId' is shown: the draw of one of its holders still counts (see endFrame)
	bool shownOf(ccGLResidencyKey::Id ownerId) const;

	std::uint64_t frame() const
	{
		return m_frame;
	}

	//! The view of the current frame (the argument of the last beginFrame)
	std::uintptr_t view() const
	{
		return m_view;
	}

	//! The epoch of view() (0 when view() was closed since its last beginFrame). A plain read, no lock
	std::uint64_t viewEpoch() const
	{
		return m_viewEpoch;
	}

	//! The epoch of an open view, 0 for a view that is not open. GUI thread, no lock (an unused-bytes callback reads it)
	/** A view opens at its first beginFrame; each opening gives a new epoch (never 0). **/
	std::uint64_t epochOf(std::uintptr_t view) const;

	//! The view closes (G2, B-3): the kind records of its paints stop counting. Call it from the destructor of the view
	/** A later beginFrame of the same value opens a new view, with a new epoch. **/
	void viewClosed(std::uintptr_t view);

	//! Whether the paint of frame() runs: between beginFrame and endFrame (true before the first beginFrame)
	/** A plain read, with no lock (GUI thread, as beginFrame and endFrame): an unused-bytes callback may call it. **/
	bool frameOpen() const
	{
		return m_frameOpen;
	}

	//! Whether the selected holders rank above every other holder
	void setFocusSelection(bool on);

	bool focusSelection() const;

	//! Marks targets, largest key first, until inUse() minus the bytes of the targets is at most limit()
	/** \return the work of the naming of the whole objects: one step per holder of each object that it names **/
	OwnerLoopWork trimToLimit();

	//! Bytes held by every holder of the owner: the object of the key 'ownerId' (readBytesOf, without its count)
	std::uint64_t bytesOf(ccGLResidencyKey::Id ownerId) const;

	//! The bytes held by every holder of the owner, and the number of holders that this read went through (#116)
	/** The one body of bytesOf. The count is the work of this call only: it is returned, never kept. It is the number
	    of holders of the owner, whatever the number of other holders (the owner index); a test asserts it.
	**/
	OwnerBytesRead readBytesOf(ccGLResidencyKey::Id ownerId) const;

	//! Names every holder of the owner that holds bytes as a target, then calls the release callback of each one now
	/** For an owner that gives back all its buffers at once (all or none). A holder without a callback keeps its request.
	    A callback may destroy reservations.
	    \return the work of the search of the holders of the owner: one step per holder of the owner
	**/
	OwnerLoopWork evictOwnerNow(ccGLResidencyKey::Id ownerId);

	//! Calls the release callback of each holder whose eviction request is still open (the end of the paint)
	/** A holder without a callback is skipped. A callback may destroy reservations. **/
	void releaseRequested();

	//! Records a rank given to an owner (bottomRank() and topRank() count it)
	void noteRank(std::int64_t rank);

	//! One more than the largest rank seen by markDrawn or noteRank; 1 when none
	std::int64_t bottomRank() const;

	//! One less than the smallest rank seen by markDrawn or noteRank; 0 when none
	std::int64_t topRank() const;

	//! Gives the rank to every holder of the owner at once (as a markDrawn would) and notes it
	/** So a rank written by the owner side (a reorder) is the rank that rankTakenByOther sees.
	    \return the work of the write: one step per holder of the owner
	**/
	OwnerLoopWork setRankOf(ccGLResidencyKey::Id ownerId, std::int64_t rank);

	//! Whether a holder of another owner, with an earlier key (a smaller name), has the rank 'rank'
	/** So of two owners with one rank, the one with the later key gives way.
	    O(1) on average: an index from rank to owners (#112 Ruling 17), not a scan of the holders.
	**/
	bool rankTakenByOther(std::int64_t rank, ccGLResidencyKey::Id ownerId) const;

	//! One row per registered holder
	std::vector<HolderInfo> snapshot() const;

	//! One entry per key of the registered holders (the fold of snapshot(); the latest outcome event wins)
	std::map<ccGLResidencyKey::Id, OwnerInfo> owners() const;

	//! Whether a later paint of the view 'view' has work left: a claim made in that view is open, or an eviction request is
	/** An eviction takes one paint and the build of the asker the next one. The view repaints while this holds
	    (ccGLWindowInterface, at the end of its paint), so a priority change reaches its final residency with no input.
	**/
	bool settlingIn(std::uintptr_t view) const;

	//! The room that a growth of 'holder' may take: room() minus the open part of the claims of more important holders
	std::uint64_t roomFor(const ccGLMemoryReservation& holder) const;

	//! Searches 'holder' in the list, with the work of the search (#260). A read: the one body of the search of remove
	/** The count is the work of this call only: it is returned, never kept. A test asserts that it does not grow with
	    the number of holders.
	**/
	HolderSearch searchOf(const ccGLMemoryReservation& holder) const;

	//! The work of the naming of the whole objects for an ask of 'growth' more bytes by 'asker', now (#116)
	/** A read: it names nothing. The body is the one of the ask (ccGLMemoryReservation::reserveFor): one step per holder
	    of each object that the ask goes through (also when the objects cannot cover the growth). 0 when the room fits.
	**/
	OwnerLoopWork targetsWorkFor(const ccGLMemoryReservation& asker, std::uint64_t growth) const;

  private:
	friend class ccGLMemoryReservation;

	//! Registers the holder (once: ccGLMemoryReservation calls it at its first use)
	void add(ccGLMemoryReservation* holder);
	//! Deregisters a registered holder
	void remove(ccGLMemoryReservation* holder);
	//! Stores the rank and the selected flag of a draw in the holder, and notes the rank
	void markDrawn(ccGLMemoryReservation& holder, std::int64_t rank, bool selected);
	//! Sets the key of a holder (the owner index and the rank index follow; a holder in no list: the key only)
	void setOwnerOf(ccGLMemoryReservation& holder, ccGLResidencyKey::Id ownerId);
	//! Sets the bytes of a holder (ccGLMemoryReservation::setBytes; the importance order follows)
	void setBytesOf(ccGLMemoryReservation& holder, std::uint64_t bytes);
	//! No rank, not selected, not shown: as a holder never drawn (ccGLMemoryReservation::setPinned)
	void clearDrawStateOf(ccGLMemoryReservation& holder);
	//! Sets the unused-bytes callback of a holder (ccGLMemoryReservation::setUnused; the importance order follows)
	void setUnusedBytesOf(ccGLMemoryReservation& holder, std::function<std::uint64_t(bool)> unusedBytes);

	// the bodies of the public functions, with m_mutex held
	void          noteRankLocked(std::int64_t rank);
	//! roomFor, as if 'freed' more bytes were given back to the budget (the unused kinds of the asker's own object)
	std::uint64_t roomForLocked(const ccGLMemoryReservation& holder, std::uint64_t freed = 0) const;

	//! One target of an asker or of the limit
	struct Target
	{
		ccGLMemoryReservation* holder;
		bool                   forHidden; //!< named only because its object is hidden (shown, it would not be a target)
		bool                   trimOnly;  //!< it gives back its unused kinds only (B-3); else all its bytes
		bool                   own;       //!< a holder of the asker's own object (only trimOnly; it is never named)
	};

	//! Whether targetsFor may name whole objects (an ask), or unused kinds only (an optional ask, B5)
	enum class TargetScope
	{
		WholeObjects,
		UnusedKindsOnly
	};

	//! The targets of the room order (see the class), and whether they cover the bytes missing
	struct Plan
	{
		std::vector<Target> targets;
		bool                covered = false;
		OwnerLoopWork       objects; //!< the steps of the loops over the holders of the whole objects (#116)
		//! the holders that can give room to the ask (#29, ccGLAskWork): the ones with an unused kind, and the ones
		//! whose object can be named whole. A count, not a walk, for the whole objects (their rank in the order). 0 for the limit.
		//! When the unused kinds cover the ask, the read stops there: only the holders with an unused kind that it reached
		std::size_t         ordered = 0;
		std::size_t         visited = 0; //!< the holders of the list that the read stepped on (ccGLAskWork)

		//! Whether every target is an unused kind of the asker's own object (and one target at least)
		bool ownOnly() const
		{
			for (const Target& t : targets)
			{
				if (!t.own)
				{
					return false;
				}
			}
			return !targets.empty();
		}
	};

	//! The one room order, with m_mutex held: 'missing' bytes for 'asker' (null: the limit, trimToLimit)
	/** The limit counts 'named' bytes first (bytes already on the way back) and skips the holders already named. A target
	    can appear twice (its unused kinds, then its whole object): the eviction releases all, the trim then finds nothing.
	**/
	Plan planLocked(const ccGLMemoryReservation* asker, std::uint64_t missing, std::uint64_t named, TargetScope scope) const;

	//! The plan of an ask of 'growth' more bytes by 'asker' (it takes m_mutex): no target when the room fits or when the
	//! targets cannot cover the growth. The one body of targetsFor and targetsWorkFor
	Plan planFor(const ccGLMemoryReservation& asker, std::uint64_t growth, TargetScope scope) const;

	//! Targets of 'asker' for 'growth' bytes, in the room order; empty when the room fits or they cannot cover the growth
	std::vector<Target> targetsFor(const ccGLMemoryReservation& asker, std::uint64_t growth, TargetScope scope) const;

	//! The bytes of the unused kinds of a holder (its callback, at most its bytes; 0 without one), with m_mutex held
	/** 'ownAsk': read for an ask of the holder's own object (ccGLKindUse::usedKinds) **/
	static std::uint64_t unusedOfLocked(const ccGLMemoryReservation& holder, bool ownAsk);
	//! Releases the unused kinds (for an own ask) of every holder of the owner now (their trim callbacks, mutex free)
	/** \return the bytes given back **/
	std::uint64_t trimUnusedOfOwnerNow(ccGLResidencyKey::Id ownerId);
	//! Reads and drops the trim request of 'holder' under m_mutex. \return whether one was open
	bool takeTrimRequest(ccGLMemoryReservation& holder);

	//! Makes each target an eviction target of 'asker' (ccGLMemoryReservation::reserveFor, Evicting)
	/** \return the ask that made the requests: the claim of the asker's reserve stands on it (ccGLClaim, #287) **/
	[[nodiscard]] std::shared_ptr<const ccGLNamingAsk> nameTargets(const ccGLMemoryReservation& asker, const std::vector<Target>& targets);

	//! Drops the eviction request of 'holder' under m_mutex (ccGLMemoryReservation::setBytes at 0 bytes)
	/** \return whether a request was open. The caller holds no lock of the residency (the mutex is not recursive);
	    no path of the residency calls setBytes.
	**/
	bool dropEvictRequestOf(ccGLMemoryReservation& holder);

	//! trimToLimit with m_mutex held
	OwnerLoopWork trimToLimitLocked();

	//! A holder of 'ownerId' named for hidden draws (shown again): each ask that named it for hidden ends, as a whole
	//! (#147): no request that the ask made stands on it now (ccGLGiveBackRequest), and the claim that stands on the ask
	//! ends (ccGLClaim, #287), not the claim of another ask of its asker's object. So the draw order does not decide: the
	//! same as when it draws first.
	//! \return whether an ask ended: the bytes that the limit counted on from its requests do not come, so markDrawn
	//! has the limit name its targets again (trimToLimitLocked), once the holder is shown
	[[nodiscard]] bool endHiddenNamingLocked(ccGLResidencyKey::Id ownerId);

	ccGLMemoryBudget                    m_budget;
	mutable std::mutex                  m_mutex; //!< guards the holder list (m_list) and the seen ranks
	//! the registered holders, with the owner index, the rank index and the focus setting (see the class)
	std::unique_ptr<ccGLHolderList>     m_list;
	std::atomic<std::uint64_t>          m_outcomeStamps{0}; //!< the last stamp given (ccGLMemoryReservation::setOutcome)
	std::uint64_t                       m_frame          = 1;
	//! between beginFrame and endFrame (true for frame 1). A draw outside it (a picking draw) changes no shown state
	bool                                m_frameOpen      = true;
	std::uintptr_t                      m_view           = 0;
	std::uint64_t                       m_viewEpoch      = 1; //!< epochOf(m_view) at its beginFrame (see viewEpoch)
	std::uint64_t                       m_lastEpoch      = 1; //!< the last epoch given to a view
	//! the open views and their epochs (G2). Written by beginFrame and viewClosed under m_mutex, on the GUI thread
	std::unordered_map<std::uintptr_t, std::uint64_t> m_viewEpochs;
	bool                                m_rankSeen       = false;
	std::int64_t                        m_smallestRank   = 0;
	std::int64_t                        m_largestRank    = 0;
};

//! The buffer kinds that the draws of one cache asked for, per view: which kinds are used now (B-3, #29)
/** Generic: a kind is a bit of an unsigned mask; the owner gives the bits.
    Each cache notes the kinds of each ask (noteAsk) before it reserves their bytes, so a kind of an ask in progress is
    always used: a trim never takes it.
    A kind is used when a draw of the cache asked for it, in one open view (owner ruling G2, 2026-11-30: "A buffer type
    counts as used if any open view drew it in its last paint. No rebuild loop."):
      - in the last ended paint of that view in which the cache drew;
      - or in the paint of that view that runs now (ccGLMemoryResidency::frameOpen).
    So two views that draw one family with different kinds keep both kinds: neither is trimmed, nothing is built again.
    No time limit: the record of a view counts until the view closes (ccGLMemoryResidency::viewClosed), however long
    it does not paint. No bound on the views either: one record per open view.
    An ask can name kinds that its draw does not use in the paint that runs ('notThisPaint': a still draw and its Moving
    kinds, R3). For an ask of the cache's own object only (usedKinds(true)) those kinds of the last ended paint are then
    unused (Task 14 review I-1: a still draw right after a stop gives its own Moving kinds first). Every other reader
    still sees them as used in this paint.
    An ask with no paint running (a picking draw) adds its kinds to the record of the view and starts no paint.
    If the memory for a new record cannot be had, the kinds join the record of another view: more kinds stay used, never
    fewer (the safe side).
    GUI thread only. usedKinds reads the residency with no lock: it may run under the residency mutex.
**/
class QCC_DB_LIB_API ccGLKindUse
{
  public:
	//! A record of no ask, read against the frames of 'residency' (it must outlive this object)
	explicit ccGLKindUse(const ccGLMemoryResidency& residency)
	    : m_residency(residency)
	{
	}

	//! A draw asks for 'kinds' now, in frame() of view() of the residency; it uses no kind of 'notThisPaint' in this paint
	void noteAsk(unsigned kinds, unsigned notThisPaint = 0);

	//! The kinds that count as used now (see the class); 'ownAsk': for an ask of the cache's own object
	unsigned usedKinds(bool ownAsk = false) const;

  private:
	//! The asks of one view
	struct ViewAsks
	{
		std::uintptr_t view    = 0;
		std::uint64_t  epoch   = 0; //!< the epoch of the view at the asks (0: an empty record; another epoch: a closed view)
		std::uint64_t  frame   = 0; //!< the frame of the last paint of the view in which the cache asked
		unsigned       asked   = 0; //!< the kinds asked in that paint
		unsigned       before  = 0; //!< the kinds asked in the paint of the view before it in which the cache asked
		unsigned       dropped = 0; //!< the kinds that the draws of that paint do not use in it (notThisPaint)
	};

	//! Whether a record is of an open view
	bool live(const ViewAsks& record) const
	{
		return record.epoch != 0 && m_residency.epochOf(record.view) == record.epoch;
	}

	//! Records of the first views (no allocation), then one more per view
	static constexpr std::size_t InlineViews = 4;

	const ccGLMemoryResidency&        m_residency;
	std::array<ViewAsks, InlineViews> m_first{};
	std::vector<ViewAsks>             m_more;
};

//! The one residency of the process: its budget covers every GPU buffer that the caches hold
/** It is never destroyed, so a reservation destroyed at the exit of the program (a static mesh) finds it alive. **/
QCC_DB_LIB_API ccGLMemoryResidency& ccGLProcessMemoryResidency();
