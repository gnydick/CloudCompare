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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// Local
#include "ccBlockBoxes.h"
#include "ccChangeStamp.h"
#include "ccChunk.h"
#include "ccKeyedTable.h"
#include "ccGLBufferSlot.h"
#include "ccGLCacheFailureState.h"
#include "ccGLCacheList.h"
#include "ccGLDecimStep.h"
#include "ccGLMemoryBudget.h"
#include "ccGLMemoryResidency.h"
#include "ccMeshBufferFill.h"
#include "qCC_db.h"

// Qt
#include <QString>

// System
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <vector>

class QOpenGLFunctions_2_1;
class ccGenericMesh;
class ccMesh;
class ccMeshIndexCache;

//! Kinds of GL buffers of a mesh
/** The Idx and Exp kinds are vertex attribute buffers (ccMeshVertexCache):
    Idx kinds have one entry per vertex of the cloud, Exp kinds have 3 entries per triangle of the ccMesh.
    The other kinds are index buffers (ccMeshIndexCache), all of GL_UNSIGNED_INT.
    The kinds of one cache are next to each other: the vertex kinds first, then the index kinds.
**/
enum class ccMeshBufferKind
{
	IdxPosition,
	IdxRGBA,
	IdxSFColor,
	IdxVertexNormal,
	ExpPosition,
	ExpRGBA,
	ExpSFColor,
	ExpVertexNormal,
	ExpTriNormal,
	ExpTexCoord,
	TrianglesIndexed,
	TrianglesExpanded,
	WireIndexed,
	WireExpanded,
	//! The kept triangles: those that pass the filters of a draw (ccMeshKeepFilters; same entries as the kind without 'Kept',
	//! for the kept triangles only)
	TrianglesIndexedKept,
	TrianglesExpandedKept,
	WireIndexedKept,
	WireExpandedKept,
	//! The Moving sequence of a moving frame: every N-th triangle of the Full or the Kept sequence (#118; same entries as
	//! the kind without 'Moving', for those triangles only)
	TrianglesIndexedMoving,
	TrianglesExpandedMoving,
	WireIndexedMoving,
	WireExpandedMoving,
	Count
};

//! Bit of a kind in the 'kindBits' mask of 'prepare'
constexpr unsigned ccMeshBufferBit(ccMeshBufferKind k)
{
	return 1u << static_cast<unsigned>(k);
}

//! Number of kinds of the vertex cache (IdxPosition to ExpTexCoord)
constexpr std::size_t ccMeshVertexKindCount = static_cast<std::size_t>(ccMeshBufferKind::TrianglesIndexed);
//! Number of kinds of the index cache (TrianglesIndexed to WireExpandedMoving)
constexpr std::size_t ccMeshIndexKindCount = static_cast<std::size_t>(ccMeshBufferKind::Count) - ccMeshVertexKindCount;

//! The filters of the kept kinds (TrianglesIndexedKept to WireExpandedKept): which triangles a draw hides
/** The filters of the glBegin path (ccGenericMesh::DisplayFlags::filterHiddenSF and filterHiddenVertices).
    A triangle is kept when each filter that is on keeps its 3 vertices (ccMeshBufferFill::KeptTriangles).
**/
struct ccMeshKeepFilters
{
	//! The vertices with no color in the displayed SF are hidden
	bool hiddenSF = false;
	//! The vertices that are not CCCoreLib::POINT_VISIBLE in the visibility table of the cloud are hidden
	bool hiddenVertices = false;

	//! Whether a filter is on (the draw then uses a kept kind)
	bool any() const
	{
		return hiddenSF || hiddenVertices;
	}
};

//! The triangle sequence of a draw: the triangles that it draws, in order
/** A switch over it has no default arm: the files that switch over it include ccSwitchCoversEnum.h, which makes a
    missing case a compile error.
**/
enum class ccMeshSequence
{
	Full,  //!< every triangle of the mesh or sub-mesh
	Kept,  //!< the kept list of the draw's filters (ccMeshKeepFilters; the triangles of the kept kinds)
	Moving //!< every N-th entry of Full (no filter on) or of Kept, from entry 0 (#118; the triangles of the Moving kinds)
};

//! The sequence of a still frame: Full or Kept, never Moving (#168)
/** Its only values are Full() and Kept(): no ccMeshSequence makes one. So an index kind of a still sequence
    (ccMeshRequiredKinds::OfSequence) is never a Moving kind. It reads as its ccMeshSequence.
**/
class ccMeshStillSequence
{
  public:
	static constexpr ccMeshStillSequence Full()
	{
		return ccMeshStillSequence(ccMeshSequence::Full);
	}
	static constexpr ccMeshStillSequence Kept()
	{
		return ccMeshStillSequence(ccMeshSequence::Kept);
	}

	constexpr operator ccMeshSequence() const
	{
		return m_sequence;
	}

  private:
	constexpr explicit ccMeshStillSequence(ccMeshSequence sequence)
	    : m_sequence(sequence)
	{
	}

	ccMeshSequence m_sequence;
};

//! What selects the triangles of the sequences of a draw: the filters of Kept and the limit of Moving (#118)
struct ccMeshSequenceInputs
{
	//! The filters of the kept list
	ccMeshKeepFilters filters;
	//! The limit of the Moving sequence: N = moving.step(count of its source). None: no Moving sequence
	ccGLMovingLimit moving = ccGLMovingLimit::None();

	//! The filters alone, with no Moving sequence (implicit: a call with filters only can build no Moving kind)
	ccMeshSequenceInputs(const ccMeshKeepFilters& keep = ccMeshKeepFilters())
	    : filters(keep)
	{
	}
	ccMeshSequenceInputs(const ccMeshKeepFilters& keep, ccGLMovingLimit limit)
	    : filters(keep)
	    , moving(limit)
	{
	}

	//! The sequence of a still frame, and the source of Moving: Kept when a filter is on, else Full
	ccMeshStillSequence stillSequence() const
	{
		return filters.any() ? ccMeshStillSequence::Kept() : ccMeshStillSequence::Full();
	}
};

//! The index kind that draws a sequence: its triangles (3 entries each) or its wire (6), in a layout
/** The one map from a sequence to its kinds (a ccMesh draws its Full expanded triangles with no index kind: glDrawArrays).
    ccMeshGLCache.cpp checks at compile time that it maps the sequences one-to-one onto the index kinds.
**/
constexpr ccMeshBufferKind ccMeshIndexKind(ccMeshSequence sequence, bool wire, ccMeshBufferFill::Layout layout)
{
	const bool expanded = (layout == ccMeshBufferFill::Layout::Expanded);
	switch (sequence)
	{
	case ccMeshSequence::Full:
		return wire ? (expanded ? ccMeshBufferKind::WireExpanded : ccMeshBufferKind::WireIndexed)
		            : (expanded ? ccMeshBufferKind::TrianglesExpanded : ccMeshBufferKind::TrianglesIndexed);
	case ccMeshSequence::Kept:
		return wire ? (expanded ? ccMeshBufferKind::WireExpandedKept : ccMeshBufferKind::WireIndexedKept)
		            : (expanded ? ccMeshBufferKind::TrianglesExpandedKept : ccMeshBufferKind::TrianglesIndexedKept);
	case ccMeshSequence::Moving:
		return wire ? (expanded ? ccMeshBufferKind::WireExpandedMoving : ccMeshBufferKind::WireIndexedMoving)
		            : (expanded ? ccMeshBufferKind::TrianglesExpandedMoving : ccMeshBufferKind::TrianglesIndexedMoving);
	}
	// a value outside the enum
	return ccMeshBufferKind::Count;
}

//! The optional kinds of the index cache (B5, #118): the Moving kinds, as a mask of ccMeshBufferBit values
/** A buffer of an optional kind takes the room of the GPU memory budget only: its ask never makes another object give
    way (#168). The mask comes from the one map of the sequences to the kinds (ccMeshIndexKind).
**/
constexpr unsigned ccMeshOptionalKindBits = ccMeshBufferBit(ccMeshIndexKind(ccMeshSequence::Moving, false, ccMeshBufferFill::Layout::Indexed))
                                            | ccMeshBufferBit(ccMeshIndexKind(ccMeshSequence::Moving, false, ccMeshBufferFill::Layout::Expanded))
                                            | ccMeshBufferBit(ccMeshIndexKind(ccMeshSequence::Moving, true, ccMeshBufferFill::Layout::Indexed))
                                            | ccMeshBufferBit(ccMeshIndexKind(ccMeshSequence::Moving, true, ccMeshBufferFill::Layout::Expanded));

//! The kinds that a draw must have: a set of kinds with no optional kind (#168)
/** The asks of ccMeshIndexCache that can evict (peakBytes for the reserve of the draw, and 'prepare') take this type.
    No number makes one, and no optional kind: a set comes from kinds given by name (Of: an optional kind does not
    compile), from a still sequence (OfSequence), or from two sets (operator|). So an ask for an optional buffer that
    can evict cannot be written.
**/
class ccMeshRequiredKinds
{
  public:
	//! No kind
	constexpr ccMeshRequiredKinds() = default;

	//! The kinds 'Kinds'. An optional kind does not compile
	template <ccMeshBufferKind... Kinds>
	static constexpr ccMeshRequiredKinds Of()
	{
		static_assert(((static_cast<unsigned>(Kinds) < static_cast<unsigned>(ccMeshBufferKind::Count)) && ...), "each kind exists");
		static_assert((((ccMeshBufferBit(Kinds) & ccMeshOptionalKindBits) == 0) && ...),
		              "an optional kind is not a required kind (#168): a Moving kind is built from a ccMeshOptionalHold only");
		return ccMeshRequiredKinds((ccMeshBufferBit(Kinds) | ... | 0u));
	}

	//! The index kind that draws a still sequence (ccMeshIndexKind)
	static constexpr ccMeshRequiredKinds OfSequence(ccMeshStillSequence sequence, bool wire, ccMeshBufferFill::Layout layout)
	{
		return ccMeshRequiredKinds(ccMeshBufferBit(ccMeshIndexKind(sequence, wire, layout)));
	}

	constexpr ccMeshRequiredKinds operator|(ccMeshRequiredKinds other) const
	{
		return ccMeshRequiredKinds(m_bits | other.m_bits);
	}

	//! The mask of ccMeshBufferBit values (no bit of ccMeshOptionalKindBits)
	constexpr unsigned bits() const
	{
		return m_bits;
	}

  private:
	constexpr explicit ccMeshRequiredKinds(unsigned bits)
	    : m_bits(bits)
	{
	}

	unsigned m_bits = 0;
};
static_assert(((ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Full(), false, ccMeshBufferFill::Layout::Indexed)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Full(), false, ccMeshBufferFill::Layout::Expanded)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Full(), true, ccMeshBufferFill::Layout::Indexed)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Full(), true, ccMeshBufferFill::Layout::Expanded)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Kept(), false, ccMeshBufferFill::Layout::Indexed)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Kept(), false, ccMeshBufferFill::Layout::Expanded)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Kept(), true, ccMeshBufferFill::Layout::Indexed)
                | ccMeshRequiredKinds::OfSequence(ccMeshStillSequence::Kept(), true, ccMeshBufferFill::Layout::Expanded))
                   .bits()
               & ccMeshOptionalKindBits)
                  == 0,
              "no kind of a still sequence is an optional kind");

//! Optional kinds of a draw (B5, #118): the Moving kind of a wire flag and a layout (#168)
/** ccMeshIndexCache::reserveOptional takes them. They are no ccMeshRequiredKinds, and no operator joins the two. **/
class ccMeshOptionalKinds
{
  public:
	//! The index kind that draws the Moving sequence (ccMeshIndexKind)
	static constexpr ccMeshOptionalKinds OfMoving(bool wire, ccMeshBufferFill::Layout layout)
	{
		return ccMeshOptionalKinds(ccMeshBufferBit(ccMeshIndexKind(ccMeshSequence::Moving, wire, layout)));
	}

	//! The mask of ccMeshBufferBit values (bits of ccMeshOptionalKindBits only)
	constexpr unsigned bits() const
	{
		return m_bits;
	}

  private:
	constexpr explicit ccMeshOptionalKinds(unsigned bits)
	    : m_bits(bits)
	{
	}

	unsigned m_bits;
};

//! The room that optional kinds got (B5, #118): the only way to a build of an optional kind (#168)
/** Only ccMeshIndexCache::reserveOptional makes one, when the kinds fit the room of the budget with no eviction.
    ccMeshIndexCache::prepare takes it as an rvalue, and it has no copy: a hold is made for one build, in the draw of
    its reserve. The language does not stop a second build from a hold that was moved from, or a build after the cache
    gave bytes back: the build of a hold asks for the room only (ccMeshCacheCore::buildStale), so it never evicts.
    It keeps the kinds and the inputs of its reserve: the build reads the same ones.
**/
class ccMeshOptionalHold
{
  public:
	ccMeshOptionalHold(ccMeshOptionalHold&&)            = default;
	ccMeshOptionalHold& operator=(ccMeshOptionalHold&&) = default;

	ccMeshOptionalHold(const ccMeshOptionalHold&)            = delete;
	ccMeshOptionalHold& operator=(const ccMeshOptionalHold&) = delete;

  private:
	friend class ccMeshIndexCache;

	ccMeshOptionalHold(unsigned kindBits, const ccMeshSequenceInputs& inputs)
	    : m_kindBits(kindBits)
	    , m_inputs(inputs)
	{
	}

	unsigned             m_kindBits; //!< the required kinds and the optional kinds of the reserve
	ccMeshSequenceInputs m_inputs;
};

//! Triangles per block of a draw sequence: the unit of mesh culling (#19). Block b holds the triangles
//! b * ccMeshBlockTriangles to (b + 1) * ccMeshBlockTriangles - 1 of the sequence, in sequence order.
constexpr std::size_t ccMeshBlockTriangles = ccChunk::SIZE;

//! Result of ccMeshVertexCache::prepare and ccMeshIndexCache::prepare
enum class ccMeshCachePrepare
{
	Ready,             //!< every asked buffer is built and fresh
	SourceCheckFailed, //!< the request cannot be served from the sources (see below): nothing was built; no mark
	RebuildFailed,     //!< a build failed in this call (an allocation failure also sets the failed mark)
	Marked,            //!< the failed mark is set: nothing was tried
	BudgetRefused      //!< the GPU memory budget gave no room in this call (#112): nothing was built, every slot of this cache object is released, no mark
};
// BudgetRefused: the reserve was Refused (one log line per refusal episode) or Evicting (no log line).
// The next 'prepare' asks the budget again.
// SourceCheckFailed: a source is too short, an index is out of range, the vertices are not a ccPointCloud,
// or the mask asks for a buffer that this cache object does not hold.

//! What one buffer is built from
struct ccMeshBufferPlan
{
	ccGLBufferSlot::Stamps stamps{};
	std::size_t            entryCount    = 0;
	std::size_t            bytesPerEntry = 0;
};

//! Slots, failed mark and build loop of one cache object (the part that the two caches share)
/** It holds SlotCount slots, for the kinds First to First + SlotCount - 1.
    The range is part of the type: a range that passes the end of the kinds does not compile.
    The member functions are defined in ccMeshGLCache.cpp, for the two caches. No other file can call them.

    GPU memory budget (#112): the core holds a reservation of ccGLProcessMemoryResidency().
    Outside buildStale its bytes are the byte counts of the built slots (each one entryCount * bytesPerEntry of its plan).
    The slots change only in this class, and each change ends with the reservation set again.

    Unused kinds (B-3, #29): every peak of a set of kinds (peakBytes, buildStale) notes those kinds as asked (ccGLKindUse)
    before any reserve: the one route from kinds to the bytes of an ask. So a kind of an ask in progress is never unused.
    The reservation reports the bytes of the built slots of the unused kinds and releases them (setUnused): they stay
    while the budget has room, and they go before any whole object when an asker needs room.
**/
template <ccMeshBufferKind First, std::size_t SlotCount>
class ccMeshCacheCore
{
	static_assert(SlotCount != 0 && static_cast<std::size_t>(First) + SlotCount <= static_cast<std::size_t>(ccMeshBufferKind::Count),
	              "the kinds First to First + SlotCount - 1 exist");

  public:
	using Values = ccGLCacheFailureState::Values;

	//! A core with no buffer, a holder of ccGLProcessMemoryResidency() for the object of 'key' (it registers at its first draw)
	/** \param seat the seat of the cache that holds the core: its slots are slots of that store **/
	ccMeshCacheCore(ccGLCacheList::Seat seat, const ccGLResidencyKey& key);

	//! The bytes of the built slots in the budget
	ccGLMemoryReservation& reservation()
	{
		return m_reservation;
	}

	const ccGLMemoryReservation& reservation() const
	{
		return m_reservation;
	}

	//! Mask of the kinds that this object holds
	unsigned heldKinds() const;

	//! The slot of a kind
	/** For a kind that this object does not hold: a spare slot that the build loop never builds.
	 **/
	ccGLBufferSlot& slot(ccMeshBufferKind kind);

	//! See ccGLCacheFailureState::isMarked
	bool isMarked(const Values& current);
	//! See ccGLCacheFailureState::warningIsDue
	bool warningIsDue(int code, const Values& values);

	//! Builds each asked slot that is not fresh
	/** First the budget: when the bytes at the peak of the builds are more than the bytes held, it reserves them.
	    The kinds give the ask (#168, the one place): with no optional kind (ccMeshOptionalKindBits),
	    ccGLMemoryReservation::reserveFor, which can evict. With an optional kind, ccGLMemoryReservation::reserveOptional:
	    the room only, no eviction target; with no room it builds nothing, releases every slot and returns
	    BudgetRefused, with no warning. The peak: the bytes held after the call, plus the old copy of each stale slot
	    that it builds again (that copy lives until its new one is built). A reserve that is not Taken builds nothing,
	    releases every slot and returns BudgetRefused (no mark). A Refused reserve gives one warning per refusal episode
	    (until a reserve is Taken, or releaseAll()); an Evicting one gives none.
	    Every exit after the reserve sets the reservation to the bytes of the built slots.
	    An allocation failure releases every slot, sets the mark with markValues, and gives a warning.
	    A failed unmap gives one warning until releaseAll(). Both return RebuildFailed.
	    \param owner the mesh that the warning names
	    \param kindBits the asked kinds (all held by this object)
	    \param plan gives the plan of a kind: ccMeshBufferPlan(ccMeshBufferKind)
	    \param build builds the slot of a kind from its plan: ccGLBufferSlot::Result(ccGLBufferSlot&, ccMeshBufferKind, const ccMeshBufferPlan&)
	    The two callables are template parameters: a call allocates nothing.
	**/
	//! The bytes at the peak of the builds of a buildStale call with these kinds (no build, no GL call)
	/** It notes the kinds as asked now (B-3): a draw computes the peak of its kinds before it reserves them.
	    'notThisPaint': kinds that the draw does not use in this paint (ccGLKindUse::noteAsk; a still draw: Moving).
	**/
	template <class PlanFn>
	std::uint64_t peakBytes(unsigned kindBits, const PlanFn& plan, unsigned notThisPaint = 0);

	template <class PlanFn, class BuildFn>
	ccMeshCachePrepare buildStale(const ccGenericMesh& owner, unsigned kindBits, const Values& markValues, const PlanFn& plan, const BuildFn& build, QString& warning);

	//! The one end of an allocation failure: releases every slot, sets the mark with markValues, and warns
	/** \return RebuildFailed
	 **/
	ccMeshCachePrepare allocationFailed(const ccGenericMesh& owner, const Values& markValues, const QString& reason, QString& warning);

	//! Releases every buffer and gives back its bytes. Also clears the failed mark, the memory of the warnings and the refusal episode.
	void releaseAll();
	//! Releases every buffer and gives back its bytes (the failed mark stays)
	void releaseSlots();
	//! Sum of the byte counts of the built slots
	std::uint64_t slotBytes() const;

  private:
	//! Sets the reservation to the bytes of the built slots (a shrink: the reserve of buildStale covered the peak)
	void settleReservation();
	//! B-3: the bytes of the built slots of the kinds that no draw uses now (ccGLKindUse::usedKinds). No lock, no GL call
	std::uint64_t unusedBytes(bool ownAsk) const;
	//! B-3: releases the built slots of the unused kinds, then settles the reservation (a shrink). No GL call
	void trimUnused(bool ownAsk);
	//! The plans of the asked kinds (in 'plans'), and the bytes at the peak of their builds
	template <class PlanFn>
	std::uint64_t planAll(unsigned kindBits, const PlanFn& plan, std::array<ccMeshBufferPlan, SlotCount>& plans) const;

	std::array<ccGLBufferSlot, SlotCount> m_slots;
	//! Never built: see slot()
	ccGLBufferSlot          m_spare;
	ccGLCacheFailureState m_failure;
	//! The kinds that the draws asked for, per view (B-3); declared before the reservation, whose callbacks read it
	ccGLKindUse m_use;
	//! The bytes of the built slots in the budget (given back by releaseSlots and by the destructor)
	ccGLMemoryReservation m_reservation;
	//! Whether the refusal episode has its log line (cleared by a Taken reserve and by releaseAll)
	bool m_refusalLogged = false;
};

//! Vertex attribute buffers of one ccMesh (the mesh and its sub-meshes draw from them)
/** Each buffer is built by the first 'prepare' that asks for it, and built again when
    a change stamp of one of its sources, its entry count or the GL share group differs.

    'prepare' needs a current GL context, on its thread. It logs nothing.
    The destructor and releaseAll() need no current context and never make one current.

    GPU memory budget (#112): the bytes of the buffers are a holder of ccGLProcessMemoryResidency() (see ccMeshCacheCore).
    A ccMesh and its sub-meshes are one object: every cache of the family is a holder of the key of the ccMesh (ccHObject::glResidencyKey, #267), with its rank.
    A draw reserves once for the object (reserveForDraw), before any build. The vertex cache (one per family)
    keeps the budget mark of the family: after a Refused reserve the family asks again only when its bytes can fit.

    The owner must outlive the cache object.
**/
class QCC_DB_LIB_API ccMeshVertexCache
{
  public:
	//! \param seat the seat of the store: ccGLCacheList::Listed<ccMeshVertexCache> is the only way to an object
	ccMeshVertexCache(ccGLCacheList::Seat seat, ccMesh& owner);
	virtual ~ccMeshVertexCache();

	ccMeshVertexCache(const ccMeshVertexCache&)            = delete;
	ccMeshVertexCache& operator=(const ccMeshVertexCache&) = delete;

	//! Whether the failed mark is set
	/** Clears a failed mark whose stored stamp values differ from the current ones.
	    The stored values: the three stamps of the cloud and the three stamps of the mesh.
	**/
	bool failed();

	//! Makes the asked buffers fresh. Leaves the GL_ARRAY_BUFFER and GL_ELEMENT_ARRAY_BUFFER bindings at 0.
	/** Order: the failed mark, the change stamps, the source checks, then the build of each stale buffer.
	    A failed check builds no buffer at all. A mask with a kind of the index cache is a failed check.
	    An allocation failure sets the failed mark and releases every buffer of this cache object.
	    The vertex number check uses parentMax for every kind: a draw of a sub-mesh is refused
	    when a triangle of the parent that the sub-mesh does not use has a bad vertex number.
	    \param gl the GL functions of the current context
	    \param kindBits the asked buffers: a mask of ccMeshBufferBit values of Idx and Exp kinds
	    \param parentMax the largest vertex number of the owner's triangles: ccMeshIndexCache::parentMaxVertex() of the owner's index cache
	    \param warning text to log (empty when there is nothing new to say): the mesh name and the reason
	**/
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, QString& warning);

	//! The buffer of a kind (never built for a kind of the index cache)
	ccGLBufferSlot& slot(ccMeshBufferKind kind);

	//! Releases every buffer. Also clears the failed mark.
	void releaseAll();

	//! Stores a draw in the residency: the rank of the ccMesh (smaller = more important) and the selected flag
	/** A draw of the mesh or of one of its sub-meshes calls it before evictIfRequested() and 'prepare'. **/
	void markDrawn(std::int64_t rank, bool selected);
	//! Releases every buffer (releaseAll) when the residency asks the cache to give back its bytes. No GL call.
	/** It is also the release callback of the reservation (ccGLMemoryResidency::releaseRequested).
	    The budget mark of the family takes the bytes that the family held: the family asks again when they can fit,
	    so no mesh of the family builds alone in a room that cannot hold the whole family.
	    \return true when it released
	**/
	bool evictIfRequested();
	//! Bytes reserved in the budget (the bytes of the built buffers, outside 'prepare')
	std::uint64_t reservedBytes() const;

	//! The checks of 'prepare' and the bytes at the peak of its builds, with no build and no GL call
	/** \param peak the bytes that this cache holds during the builds of 'prepare' (set when the result is Ready)
	    \return Ready, or the result of a failed check (as 'prepare': SourceCheckFailed or Marked)
	**/
	ccMeshCachePrepare peakBytes(unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, std::uint64_t& peak, QString& warning);

	//! Whether the budget mark of the family holds: a Refused reserve or an eviction, whose bytes cannot fit yet
	/** The mark clears here when the vertex holder can fit the bytes of the family that were refused (room, or lower targets).
	    A draw asks it before any other work of the cached path: a refused family builds nothing.
	**/
	bool budgetMarkHolds();

	//! One reserve for the draw of the family: this vertex cache at vertexPeak, the index cache of the draw at indexPeak
	/** Taken: Ready, each cache holds its peak; its 'prepare' then asks nothing more.
	    Evicting or Refused: BudgetRefused; every holder of the family gives back its bytes now (all or none).
	    Refused also sets the budget mark (the bytes the family held plus the growth asked) and logs one line per episode
	    in 'warning'. Evicting logs nothing.
	**/
	ccMeshCachePrepare reserveForDraw(ccMeshIndexCache& indexes, std::uint64_t vertexPeak, std::uint64_t indexPeak, QString& warning);

	//! A 'prepare' of the draw failed after a Taken reserveForDraw: every holder of the family gives back its bytes now
	/** All or none (#71). The two caches of the draw release their buffers and keep their failed marks;
	    the residency releases every other holder of the family. The budget mark does not change: a failed build is not
	    a budget event.
	**/
	void releaseFamilyAfterBuildFailure(ccMeshIndexCache& indexes);

	//! A draw of one member of the family on the cached path: 'memberId' (its unique ID) at the residency frame 'frame'
	void noteCachedDraw(unsigned memberId, std::uint64_t frame);

	//! A draw of the member 'memberId' on the per-frame path (no GPU buffer: no shader, a failed normal LUT or VBO...)
	/** The member draws from RAM and holds no byte of its own: its index cache ('indexes') gives back its buffers and
	    notes the outcome NoFastPath (ccGLMemoryReservation::markNoFastPath, the panel reason "No fast path", #112).
	    The vertex cache is shared by the family. Another member that drew on the cached path in the last
	    ccGLMemoryResidency::ClaimExpiryFrames frames keeps it, and with it the residency of the members on the cached
	    path (all or none for them; no rebuild at each frame for a family with one slow member, Task 8 fix round 2).
	    Else no member uses it: every holder of the family gives back its bytes, as releaseFamilyAfterBuildFailure, and
	    the vertex cache notes NoFastPath too. No rebuild in this frame; the family builds again on the cached path.
	**/
	void releaseFamilyForSlowPath(ccMeshIndexCache& indexes, unsigned memberId, std::uint64_t frame);

  protected:
	// The store of ccGLCacheList::Listed (the "Refresh GPU cache" command, #273): only the list calls these
	//! releaseAll()
	void releaseListed();
	//! Sum of the byte counts of the built buffers
	std::size_t listedBytes() const;
	//! The ccMesh
	ccGLCacheList::Owner listedOwner() const;

  private:
	//! The body of releaseFamilyAfterBuildFailure and releaseFamilyForSlowPath
	void releaseFamily(ccMeshIndexCache& indexes);

	struct Sources;
	//! Reads the sources and every change stamp (before any read of the source data)
	Sources readSources() const;
	//! The checks of 'prepare' (the failed mark, the kinds, the cloud, the sources): Ready when a build may start
	ccMeshCachePrepare checks(const Sources& sources, unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, QString& warning);
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccGLBufferSlot& target, ccMeshBufferKind kind, const Sources& sources, const ccMeshBufferPlan& plan);

	ccMesh&                                m_owner;
	ccMeshCacheCore<ccMeshBufferKind::IdxPosition, ccMeshVertexKindCount> m_core;
	//! The index caches of the family note their release in the budget mark of the family (noteFamilyReleased)
	friend class ccMeshIndexCache;
	//! Raises the budget mark to the bytes the family held before a release by the residency
	void noteFamilyReleased(std::uint64_t familyBytes);

	//! The budget mark of the family: the bytes refused, or held before an eviction (0: no mark)
	std::uint64_t m_budgetMark = 0;
	//! The member that drew from this cache on the cached path last (0: none since the last release of the family)
	unsigned m_lastCachedMember = 0;
	//! The residency frame of that draw
	std::uint64_t m_lastCachedFrame = 0;
	//! Whether the refusal episode of the family has its log line (cleared by a Taken reserve)
	bool m_budgetRefusalLogged = false;
};

//! Index buffers of one ccMesh or of one ccSubMesh
/** A ccMesh has no TrianglesExpanded buffer: it draws its expanded set with glDrawArrays.
    The dependencies of a sub-mesh: TrianglesIndexed and WireIndexed read the parent's triangles
    and the sub-mesh's triangle numbers; TrianglesExpanded and WireExpanded read the triangle numbers only.

    The kept kinds (TrianglesIndexedKept to WireExpandedKept) hold the kept triangles only (see ccMeshBufferFill::KeptTriangles)
    for the filters of the draw (ccMeshKeepFilters) at prepare time. A ccMesh holds all four, also TrianglesExpandedKept.
    They are built from one kept list that the cache keeps with the filters and the stamps it was made for:
    the triangles, the sub-mesh, the SF, its color scale and the visibility table of the cloud.
    A new list takes a new identity value; each kept kind is stamped with the identity of its list,
    so a kept buffer is fresh only for the list that it was built from.
    A kept list of 0 triangles gives empty slots (ccGLBufferSlot::makeEmpty): fresh, 0 entries, no GL buffer.

    The Moving kinds (TrianglesIndexedMoving to WireExpandedMoving, #118) hold the Moving list: every N-th entry of the source
    sequence (ccMeshSequenceInputs::stillSequence: Kept when a filter is on, else Full), N = inputs.moving.step(source count).
    The list is kept with the source, its key (the stamps of Full, or the identity of the kept list) and N. A new list takes
    a new identity value, which stamps the Moving kinds and keys their tables: a Moving buffer is fresh only for the source
    and the N that it was built from. A ccMesh holds all four, also TrianglesExpandedMoving.

    The same rules as ccMeshVertexCache hold for the GL context and for the life of the owner.
    GPU memory budget (#112): the holder belongs to the family of the owner: the key (ccHObject::glResidencyKey) and the rank of the ccMesh.
**/
class QCC_DB_LIB_API ccMeshIndexCache
{
  public:
	//! \param seat the seat of the store: ccGLCacheList::Listed<ccMeshIndexCache> is the only way to an object
	ccMeshIndexCache(ccGLCacheList::Seat seat, ccGenericMesh& owner);
	virtual ~ccMeshIndexCache();

	ccMeshIndexCache(const ccMeshIndexCache&)            = delete;
	ccMeshIndexCache& operator=(const ccMeshIndexCache&) = delete;

	//! Whether the failed mark is set
	/** Clears a failed mark whose stored stamp values differ from the current ones.
	    The stored values: the triangles stamp of the ccMesh and, for a sub-mesh, the sub-mesh stamp.
	**/
	bool failed();

	//! Makes the asked buffers fresh. Leaves the GL_ARRAY_BUFFER and GL_ELEMENT_ARRAY_BUFFER bindings at 0.
	/** The checks: each vertex number of the owner is below the cloud's size,
	    and each global triangle number of a sub-mesh is below the parent's size.
	    With a kept kind and the SF filter: the cloud has a displayed SF, with at least one value per vertex.
	    With a kept kind and the vertex filter: the visibility table of the cloud has one entry per vertex.
	    A failed check builds no buffer at all. A mask with a kind of the vertex cache,
	    or with TrianglesExpanded for a ccMesh owner, is a failed check.
	    With a kept kind, the kept list is made again first when its filters or one of its stamps differ
	    (a failed allocation of the list is an allocation failure: RebuildFailed and the failed mark).
	    This ask can evict (the rank rule of the budget): it takes required kinds only, never a Moving kind (#168).
	    \param gl the GL functions of the current context
	    \param kinds the asked buffers: index kinds
	    \param inputs the filters of the kept kinds
	    \param warning text to log (empty when there is nothing new to say): the mesh name and the reason
	**/
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, ccMeshRequiredKinds kinds, const ccMeshSequenceInputs& inputs, QString& warning);

	//! Makes the buffers of a hold fresh: its required kinds and its optional kinds (the Moving kinds, B5), with its inputs
	/** As the 'prepare' of required kinds, with the checks of the source of the Moving kinds (those of a kept kind when a
	    filter is on); then the Moving list is made again when its source, the key of the source or N differ (a failed
	    allocation: as for the kept list).
	    This ask never evicts (#168): the hold says that the cache holds the peak, so the build asks the budget for nothing.
	    If the cache gave bytes back since the reserve, the build asks for the room only
	    (ccGLMemoryReservation::reserveOptional); with no room: BudgetRefused, nothing is built, every slot is released.
	    \param hold the hold of reserveOptional of this cache, as an rvalue
	**/
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, ccMeshOptionalHold&& hold, QString& warning);

	//! The buffer of a kind (never built for a kind of the vertex cache)
	ccGLBufferSlot& slot(ccMeshBufferKind kind);

	//! Largest cloud vertex number of the owner's triangles. False when there is none.
	/** Recomputed when the triangles stamp (and the sub-mesh stamp) changes.
	 **/
	bool maxVertexIndex(unsigned& maxIndex);
	//! Largest global triangle number (sub-mesh only: false for a ccMesh, and for an empty sub-mesh)
	bool maxGlobalTriangle(unsigned& maxIndex);
	//! The value that ccMeshVertexCache::prepare takes, when the owner is a ccMesh
	/** For a sub-mesh the result has 'any' false: ask the index cache of the parent.
	 **/
	ccMeshBufferFill::ParentMaxVertex parentMaxVertex();

	//! Number of triangles of the stored kept list (0 when none was made)
	std::size_t keptTriangleCount() const;

	//! The step N of the Moving sequence of these inputs: inputs.moving.step(count of its source), with no build. No GL call.
	/** The source is inputs.stillSequence(); for Kept, the kept list is made again first, as 'runs' does.
	    1 when inputs.moving has no limit, and when the source has no sequence (an allocation fails, or a filter that is on
	    has no source): a draw then sends its still sequence.
	**/
	unsigned movingStep(const ccMeshSequenceInputs& inputs);

	//! The material runs of a draw sequence (ccMeshBufferFill::MaterialRuns), made on demand. No GL call.
	/** The table is made again when a value that it was made for differs.
	    Full: the triangles stamp, the sub-mesh stamp and the materialIndexStamp of the ccMesh that holds the table.
	    Kept: the identity of the kept list and that materialIndexStamp. The kept list is first made again
	    as 'prepare' does (its filters or one of its stamps differ), so the runs and the kept buffers read one list.
	    Moving: the identity of the Moving list (made again first, as 'prepare' does) and that materialIndexStamp.
	    \param inputs the filters of the kept list (read with Kept, and with Moving when a filter is on) and the Moving limit
	    \return the runs, valid until the next call of runs or releaseAll of this cache.
	    Null when an allocation fails, for Kept (and Moving from Kept) when a filter that is on has no source (no displayed SF),
	    and for Moving with no limit.
	**/
	const std::vector<ccMeshBufferFill::Run>* runs(ccMeshSequence sequence, const ccMeshSequenceInputs& inputs);

	//! The boxes of the blocks of a draw sequence (ccBlockBoxes::ComputeTriangles, blocks of ccMeshBlockTriangles), made on demand. No GL call.
	/** The box of a block holds the cloud vertices of its triangles: the vertex numbers of the TrianglesIndexed fill.
	    The key of the table: Full: the triangles stamp, the sub-mesh stamp and the points stamp of the cloud.
	    Kept: the identity of the kept list (made again first, as 'runs' does) and the points stamp.
	    Moving: the identity of the Moving list (made again first, as 'runs' does) and the points stamp. The box of a Moving
	    block holds the vertices of the Moving triangles of the block only (the triangles that the Moving draw sends).
	    A table is given only for the key of this call (never a stale one). It is made only for a settled key
	    (ccSettledKeyedTable): while the key changes at each call (points that move at each frame), no box is scanned
	    and the result is null; the first call with the key of the call before makes it (#19).
	    \param inputs as for 'runs'
	    \return the boxes, valid until the next call of blockBoxes or releaseAll of this cache.
	    Null when the key is not settled; when an allocation fails; when the vertices are not a ccPointCloud; when the index check of 'prepare' fails
	    (a vertex number not below the cloud's size, a global triangle number not below the parent's size);
	    when ccBlockBoxes::RangesFit is false for the 3 index entries per triangle of the sequence;
	    for Kept (and Moving from Kept) when a filter that is on has no source (no displayed SF); and for Moving with no limit.
	**/
	const std::vector<ccBlockBoxes::Box>* blockBoxes(ccMeshSequence sequence, const ccMeshSequenceInputs& inputs);

	//! Holds the bytes of a 'prepare' of these kinds only when they fit the room now (B5, #118): the optional kinds
	/** The checks and the peak of peakBytes for 'required' and 'optional' together, then
	    ccGLMemoryReservation::reserveOptional of this cache: no whole object is
	    named and no claim is made (the unused kinds of the family go first; those of other objects can be named, B-3).
	    Call it after the reserve of the draw (ccMeshVertexCache::reserveForDraw) was Taken.
	    A hold: the cache holds the peak; the 'prepare' of the hold then asks the budget for nothing. It is the only way
	    to a build of an optional kind (#168). No hold: nothing changed (the draw leaves the optional kinds out).
	    A failed check gives no hold, and so does a Moving kind with no limit (inputs.moving).
	    \param required the still kinds of the draw, which the build of the hold makes fresh too
	    \param optional the Moving kinds of the draw
	**/
	[[nodiscard]] std::optional<ccMeshOptionalHold> reserveOptional(ccMeshRequiredKinds required, ccMeshOptionalKinds optional, const ccMeshSequenceInputs& inputs);

	//! Releases every buffer, the kept list, the Moving list, the run tables and the box tables. Also clears the failed mark.
	void releaseAll();

	//! The reservation joins the object of the ccMesh of the family: its key (ccHObject::glResidencyKey, #267)
	/** A draw calls it: the mesh of a sub-mesh can change. The index cache of a ccMesh has that key from its construction. **/
	void joinFamily(const ccGLResidencyKey& familyKey);
	//! Stores a draw in the residency: the rank of the ccMesh of the family (smaller = more important) and the selected flag
	/** A draw of the owner calls it before evictIfRequested() and 'prepare'. **/
	void markDrawn(std::int64_t rank, bool selected);
	//! Releases every buffer and the kept list (releaseAll) when the residency asks the cache to give back its bytes. No GL call.
	/** It is also the release callback of the reservation (ccGLMemoryResidency::releaseRequested).
	    The vertex cache of the family (if it exists) notes the bytes that the family held (its budget mark).
	    \return true when it released
	**/
	bool evictIfRequested();
	//! Bytes reserved in the budget (the bytes of the built buffers, outside 'prepare')
	std::uint64_t reservedBytes() const;

	//! The checks of 'prepare' (with the kept list of the kept kinds) and the bytes at the peak of its builds, with no build and no GL call
	/** A draw gives the peak to the reserve of the family (ccMeshVertexCache::reserveForDraw), which can evict: required
	    kinds only (#168). No function gives the bytes of an optional kind to a caller.
	    \param peak the bytes that this cache holds during the builds of 'prepare' (set when the result is Ready)
	    \return Ready, or the result of 'prepare' for a failed check or a failed kept list
	**/
	ccMeshCachePrepare peakBytes(ccMeshRequiredKinds kinds, const ccMeshSequenceInputs& inputs, std::uint64_t& peak, QString& warning);

  protected:
	// The store of ccGLCacheList::Listed (the "Refresh GPU cache" command, #273): only the list calls these
	//! releaseAll()
	void releaseListed();
	//! Sum of the byte counts of the built buffers
	std::size_t listedBytes() const;
	//! The mesh or the sub-mesh
	ccGLCacheList::Owner listedOwner() const;

  private:
	//! The vertex cache reserves the bytes of the family through the reservation of this cache (reserveForDraw)
	friend class ccMeshVertexCache;

	struct Sources;
	//! Reads the owner's kind, its parent, the displayed SF, the visibility table and the change stamps (before any read of the triangles)
	Sources readSources() const;
	//! The one body of the two 'prepare' functions: the checks, then the builds of the core (which chooses the ask from the kinds)
	ccMeshCachePrepare prepareKinds(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshSequenceInputs& inputs, QString& warning);
	//! The checks of 'prepare', the kept list of the kept kinds and the Moving list of the Moving kinds: Ready when a build may start
	/** A mask with a Moving kind comes with inputs that have a Moving limit: reserveOptional gives no hold without one. **/
	ccMeshCachePrepare checks(const Sources& sources, unsigned kindBits, const ccMeshSequenceInputs& inputs, QString& warning);
	//! Computes the largest indexes again if a stamp differs from the stored ones
	void updateMaxIndexes(const Sources& sources);
	//! Makes the kept list again if its filters or a stamp differ from the stored ones
	/** Needs a displayed SF with the SF filter, and a full visibility table with the vertex filter (the checks come first).
	    \return false when an allocation fails (then no list is stored)
	 **/
	bool updateKeptList(const Sources& sources, const ccMeshKeepFilters& filters);
	//! Makes the Moving list again if its source, the key of the source or N differ from the stored ones
	/** \return false when the source has no sequence, inputs.moving has no limit, or an allocation fails (then no list is stored)
	 **/
	bool updateMovingList(const Sources& sources, const ccMeshSequenceInputs& inputs);
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccGLBufferSlot& target, ccMeshBufferKind kind, const Sources& sources, const ccMeshBufferPlan& plan);

	//! The triangles of a draw sequence and the values that stand for them
	struct SequenceRef
	{
		bool                         valid     = false;   //!< false: no sequence (an allocation failed, or a filter that is on has no source)
		const std::vector<unsigned>* triangles = nullptr; //!< the kept or Moving list (null: every triangle of the owner)
		std::size_t                  count     = 0;       //!< the number of triangles of the sequence
		//! Full: the triangles stamp and the sub-mesh stamp. Kept: the identity of the kept list, and 0.
		//! Moving: the identity of the Moving list, and 0.
		std::uint64_t key[2]{0, 0};
	};
	//! The one route from (sequence, inputs) to its triangles, for every table and list of a sequence (runs, boxes, Moving)
	/** Kept: the kept list is made again first, as 'prepare' does (its filters or one of its stamps differ).
	    Moving: the Moving list is made again first, as 'prepare' does (updateMovingList).
	**/
	SequenceRef resolveSequence(const Sources& sources, ccMeshSequence sequence, const ccMeshSequenceInputs& inputs);
	//! The run table and the box table of a sequence (one of each per sequence)
	struct SequenceTables;
	SequenceTables& tablesOf(ccMeshSequence sequence);

	ccGenericMesh&                        m_owner;
	ccMeshCacheCore<ccMeshBufferKind::TrianglesIndexed, ccMeshIndexKindCount> m_core;

	//! Largest indexes, and the stamp values they were computed for
	struct MaxIndexes
	{
		bool          valid          = false;
		std::uint64_t trianglesStamp = 0;
		std::uint64_t subMeshStamp   = 0;
		bool          hasVertex      = false;
		unsigned      vertex         = 0;
		bool          hasTriangle    = false;
		unsigned      triangle       = 0;
	};
	MaxIndexes m_max;

	//! Kept triangles of the kept kinds, and the filters and stamp values they were made for
	struct KeptList
	{
		//! A value of the process sequence of the change stamps, new for each list: the stamp of the kept kinds
		/** Two lists never share it, so a kept buffer cannot be fresh for a list that it was not built from. **/
		std::uint64_t         identity        = ccNextChangeStampValue();
		bool                  valid           = false;
		ccMeshKeepFilters     filters;
		std::uint64_t         trianglesStamp  = 0;
		std::uint64_t         subMeshStamp    = 0;
		std::uint64_t         sfStamp         = 0;
		std::uint64_t         scaleStamp      = 0;
		std::uint64_t         visibilityStamp = 0;
		std::vector<unsigned> triangles;
	};
	KeptList m_kept;

	//! The Moving list of the Moving kinds (#118), and the source and N it was made for
	struct MovingList
	{
		//! A value of the process sequence of the change stamps, new for each list: the stamp of the Moving kinds
		/** It stands for the source, its key and N: a Moving buffer cannot be fresh for a list that it was not built from. **/
		std::uint64_t         identity = ccNextChangeStampValue();
		bool                  valid    = false;
		ccMeshSequence        source   = ccMeshSequence::Full;
		std::uint64_t         sourceKey[2]{0, 0}; //!< SequenceRef::key of the source
		unsigned              step = 1;            //!< N
		std::vector<unsigned> triangles;
	};
	MovingList m_moving;

	//! The key of the tables of a sequence: the 2 values of the sequence, then the stamp of the table's other source
	using TableKey = std::array<std::uint64_t, 3>;
	//! The material runs of one sequence. Key: the key of the sequence, then the materialIndexStamp of the ccMesh
	//! that holds the table (0 when there is none).
	using RunTable = ccKeyedTable<std::vector<ccMeshBufferFill::Run>, TableKey>;
	//! The block boxes of one sequence. Key: the key of the sequence, then the points stamp of the cloud. Made for a settled key only.
	using BoxTable = ccSettledKeyedTable<std::vector<ccBlockBoxes::Box>, TableKey>;
	struct SequenceTables
	{
		RunTable runs;
		BoxTable boxes;
	};
	SequenceTables m_fullTables;
	SequenceTables m_keptTables;
	SequenceTables m_movingTables;
};
