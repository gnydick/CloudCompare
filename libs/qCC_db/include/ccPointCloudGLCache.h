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
#include "ccGLBufferSlot.h"
#include "ccGLCacheFailureState.h"
#include "ccGLCacheList.h"
#include "ccGLMemoryBudget.h"
#include "ccGLMemoryResidency.h"
#include "qCC_db.h"

// System
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

class QOpenGLFunctions_2_1;
class ccPointCloud;
struct ccGLDrawStats;

//! Kinds of GL buffers of a point cloud
/** The vertex kinds have one entry per point, in cloud order.
    Position: 3 x PointCoordinateType. Color: 4 x GL_UNSIGNED_BYTE (RGBA).
    SF: 1 x GL_FLOAT (the local values of the displayed scalar field). NormalIndex: 1 x GL_FLOAT (the compressed normal code).
    NormalVector: 3 x PointCoordinateType (the decompressed normal, as ccPointCloud::getPointNormal gives it): the normal lines (#63).
    The visible kinds (#202) are element buffers: 1 x GL_UNSIGNED_INT per entry, the numbers of the points that a draw sends,
    in ascending order (ccCloudVisibleSequence: the points that are CCCoreLib::POINT_VISIBLE in the visibility table of the cloud).
    VisibleIndex: every visible point. VisibleStepIndex: the visible points of a stride draw of step N (N >= 2, the 'visibleStep' of 'prepare').
**/
enum class ccCloudBufferKind
{
	Position,
	Color,
	SF,
	NormalIndex,
	NormalVector,
	VisibleIndex,
	VisibleStepIndex,
	Count
};

//! Bit of a kind in the 'kindBits' mask of ccPointCloudGLCache::prepare
constexpr unsigned ccCloudBufferBit(ccCloudBufferKind k)
{
	return 1u << static_cast<unsigned>(k);
}

//! The visible kind of a draw of step 'step' (#202): VisibleIndex for a full draw (step <= 1), else VisibleStepIndex
/** The one place that maps the step of a draw to the visible kind; the draw passes the same step to 'prepare'. **/
constexpr ccCloudBufferKind ccCloudVisibleKindOf(unsigned step)
{
	return step <= 1 ? ccCloudBufferKind::VisibleIndex : ccCloudBufferKind::VisibleStepIndex;
}

//! Result of ccPointCloudGLCache::prepare
enum class ccCloudCachePrepare
{
	Ready,             //!< every asked buffer is built and fresh
	SourceCheckFailed, //!< a source of an asked kind is missing or holds less than one entry per point, or the mask has an unknown bit: nothing was built; no mark
	RebuildFailed,     //!< a build failed in this call (an allocation failure also sets the failed mark)
	Marked,            //!< the failed mark is set: nothing was tried
	BudgetRefused,     //!< the GPU memory budget refused the bytes of the cloud in this call: nothing was built, every buffer is released, the failed mark is set
	Evicting           //!< lower-ranked holders are now eviction targets (#112): nothing was built, every buffer is released, no mark; the frame draws not resident
};

//! Whole-cloud GPU buffers of one ccPointCloud: one buffer per kind, for all its points
/** A buffer holds every point, also above the count of one GL draw call (2,147,483,647 points, #212): GL sizes a buffer
    in bytes (64-bit), and the draws of the cloud split their calls (ccGLDrawSplit).

    Each buffer is built by the first 'prepare' that asks for it, and built again when
    the change stamp of its source, the point count or the GL share group differs.
    The stamps: Position {points}, Color {colors}, SF {the values of the displayed SF}, NormalIndex {normals}, NormalVector {normals},
    VisibleIndex {visibility, point count, 1}, VisibleStepIndex {visibility, point count, step}.
    The SF buffer holds the raw values, so its stamp is ccScalarField::valuesStamp (#227): a change of a display parameter
    of the SF (display range, saturation, color scale...) builds no buffer. The display program reads these at each draw.

    Visible kinds (#202, as the kept kinds of the mesh cache, #7): the sequence of each one (its index list and the start of each
    block of ccChunk::SIZE points in it, ccCloudVisibleSequence) is made in 'prepare' when its buffer is not fresh, before the reserve,
    and the index list is freed after the upload. The block starts stay with their stamps: the draw reads them (visibleBlockStarts).
    A change of the visibility table builds the visible kinds only. A sequence of 0 points gives an empty slot (no GL buffer).

    'prepare' needs a current GL context, on its thread (the GUI thread). It logs its warnings (ccLog::Warning).
    The destructor and release() need no current context and never make one current:
    the buffers are freed only through ccGLBufferSlot.

    The cache also holds the box table of the position buffer: one box per block of ccChunk::SIZE points.
    The table is built by the 'prepare' that builds the Position buffer, so it has the points stamp of that buffer.
    It is cleared with the buffers. It is empty when its build failed (std::bad_alloc: one warning per points stamp) or when the cloud has more
    points than a draw range can name (ccBlockBoxes::RangesFit): an empty table means "no culling, draw all".

    GPU memory budget (#71, #112): the cache holds a reservation of ccGLProcessMemoryResidency(). Outside 'prepare' it holds
    exactly byteCount() bytes. A 'prepare' that builds reserves first the bytes at the peak of its builds
    (ccGLMemoryReservation::reserveFor, the rank rule of the residency):
    the bytes held after it, plus the old copy of each stale buffer that it builds again (that copy lives until its new one is built).
    A refused reserve builds nothing, releases every buffer and sets the failed mark: the cloud is resident
    with all its points or with none ("not resident"). One log line per mark names the cloud, the bytes asked,
    the budget and the bytes in use.
    An Evicting reserve builds nothing and releases every buffer, with no mark and no log line: the targets give back
    their bytes in this frame, and the next draw tries again.
    A mark of the budget clears when a stamp value differs (as every mark), and when the reservation can fit
    the bytes of the cloud (ccGLMemoryReservation::canFit: room, or lower-ranked targets): the next 'prepare' tries again.
    An eviction request of the residency (a higher-ranked asker, or ccGLMemoryResidency::trimToLimit after a lower limit)
    is served by evictIfRequested() at the next draw of the cloud.
    Unused kinds (B-3, #29): each 'prepare' and canTry notes its kinds as asked (ccGLKindUse) before it reserves. The buffers
    of the kinds that no draw uses (for example NormalIndex after the normals are hidden, NormalVector after the normal lines are hidden) stay while the budget has room;
    the reservation reports and releases them (setUnused) before any whole object gives way.

    The cloud must outlive the cache object (the cloud owns it: ccPointCloud::glCache).
**/
class QCC_DB_LIB_API ccPointCloudGLCache
{
  public:
	//! \param seat the seat of the store: ccGLCacheList::Listed<ccPointCloudGLCache> is the only way to an object
	ccPointCloudGLCache(ccGLCacheList::Seat seat, ccPointCloud& cloud);
	virtual ~ccPointCloudGLCache();

	ccPointCloudGLCache(const ccPointCloudGLCache&)            = delete;
	ccPointCloudGLCache& operator=(const ccPointCloudGLCache&) = delete;

	//! Makes the asked buffers fresh. Leaves the GL_ARRAY_BUFFER and GL_ELEMENT_ARRAY_BUFFER bindings at 0, on every path.
	/** Order: the change stamps (read before any source), the failed mark, the source checks,
	    the reserve of the bytes at the peak of the builds (BudgetRefused or Evicting: nothing built), then the build of each stale buffer.
	    A failed check builds no buffer at all, and warns once per value of the short source's stamp and the point count.
	    An allocation failure releases every buffer, sets the failed mark with the values
	    {points, colors, normals, values of the displayed SF, point count}, and warns once. Later calls return Marked until one value differs.
	    \param gl the GL functions of the current context
	    \param kindBits the asked buffers: a mask of ccCloudBufferBit values
	    \param stats optional record: each build adds its bytes to bytesBufferBuilds and one to the builds counter of its kind
	    \param visibleStep the step of VisibleStepIndex (read with that kind only; a step below 2 fails its check)
	**/
	ccCloudCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, ccGLDrawStats* stats, unsigned visibleStep = 1);

	//! Whether a 'prepare' of these kinds would try to build: the checks of 'prepare', with no build and no GL call
	/** False when the failed mark holds for the current values, or when a source check fails.
	    It warns as 'prepare' does (once per value), so it is not const: it writes the memory of the warnings.
	    A draw calls it before it frees other buffers of the cloud, so a refused cloud keeps them.
	**/
	bool canTry(unsigned kindBits, unsigned visibleStep = 1);

	//! Binds the buffer of a kind (the caller resets the binding)
	/** \return false if the buffer does not exist (also for ccCloudBufferKind::Count)
	 **/
	bool bind(ccCloudBufferKind kind);

	//! Binds the buffer of a kind for a draw, after a 'prepare' that returned Ready for it
	/** A failure there is a broken cache: it warns once (until release()) and asserts in debug builds.
	    \return false if the buffer cannot be bound (the draw then draws nothing)
	**/
	bool bindForDraw(ccCloudBufferKind kind);

	//! Whether the failed mark holds for the current values (the cloud is not resident). No GL call.
	/** A mark of the budget that the reservation can now fit is cleared here, as in 'prepare'.
	 **/
	bool hasFailedMark();

	//! Sets the owner ID of the reservation to the current unique ID of the cloud (see ccGLMemoryReservation::setOwnerId)
	void setOwnerId(std::uint64_t ownerId)
	{
		m_reservation.setOwnerId(ownerId);
	}

	//! Stores the draw of the cloud in the residency: its rank (smaller = more important) and its selected flag
	/** A draw calls it first, before evictIfRequested(), canTry() and 'prepare' (the order key of the cloud uses them). **/
	void markDrawn(std::int64_t rank, bool selected)
	{
		m_reservation.markDrawn(rank, selected);
	}

	//! Releases every buffer when the residency asks the cache to give back its bytes. No GL call.
	/** It sets the failed mark of the budget (no log line): the cloud draws not resident and tries again
	    when the reservation can fit its bytes (the retry rule of the mark).
	    A draw calls it on each frame, also on a frame that does not call 'prepare' (an LOD pass).
	    It is also the release callback of the reservation (ccGLMemoryResidency::releaseRequested, the end of the paint).
	    \return true when it released (the cloud is not resident in this frame)
	**/
	bool evictIfRequested();

	//! Bytes reserved in the budget (byteCount() outside 'prepare')
	std::uint64_t reservedBytes() const
	{
		return m_reservation.bytes();
	}

	//! Releases every buffer, clears the failed mark and the memory of the warnings. No GL call.
	void release();

	//! Releases every buffer, and keeps the failed mark and the memory of the warnings. No GL call.
	/** For a draw that leaves the cached path: a refused cloud neither tries again nor warns again.
	 **/
	void releaseBuffers();

	//! Number of entries of the buffer of a kind (0 if it does not exist)
	std::size_t entryCount(ccCloudBufferKind kind) const;
	//! The start of each block of ccChunk::SIZE points in the buffer of a visible kind, and its end (blockCount + 1 entries)
	/** Valid after a 'prepare' that returned Ready for the kind: entry b is the number of sent points before block b.
	    Empty for any other kind, or when no sequence was made.
	**/
	const std::vector<std::size_t>& visibleBlockStarts(ccCloudBufferKind kind) const;
	//! Sum of the byte counts of the built buffers
	std::size_t byteCount() const;
	//! The box table of the position buffer (empty: no table, nothing may be culled)
	const std::vector<ccBlockBoxes::Box>& blockBoxes() const
	{
		return m_boxes;
	}
	//! Number of successful builds of the box table (kept across release())
	unsigned boxRebuildCount() const
	{
		return m_boxRebuilds;
	}
	//! Number of successful builds of the buffer of a kind (kept across release())
	unsigned rebuildCount(ccCloudBufferKind kind) const;

  protected:
	// The store of ccGLCacheList::Listed (the "Refresh GPU cache" command, #273): only the list calls these
	//! release()
	void releaseListed();
	//! byteCount()
	std::size_t listedBytes() const;
	//! The cloud
	ccGLCacheList::Owner listedOwner() const;

  private:
	struct Sources;
	//! The sequence of a visible kind: its key (the stamps of its buffer), its block starts, and the index list until the upload
	struct VisibleSequence
	{
		ccGLBufferSlot::Stamps   key{};       //!< the stamps that the block starts were made for (all 0: none made)
		std::vector<std::size_t> blockStarts; //!< blockCount + 1 entries (empty: none made)
		std::vector<unsigned>    indexes;     //!< the index list, from its making to its upload ('prepare' only)
	};

	//! Reads every change stamp, then the sources and their sizes
	Sources readSources() const;
	//! The failed mark and the source checks, in the order of 'prepare' (with its warnings). Ready: a build may start.
	ccCloudCachePrepare checks(const Sources& sources, unsigned kindBits);
	//! Makes the sequence of each asked visible kind whose buffer is not fresh (before the reserve: its count is its size)
	/** \return false on std::bad_alloc (no sequence is kept for that kind) **/
	bool updateVisibleSequences(const Sources& sources, unsigned kindBits);
	//! Number of entries of the buffer of a kind for these sources (a visible kind: its sequence, made first)
	std::size_t entryCountFor(ccCloudBufferKind kind, const Sources& sources) const;
	//! The sequence of a visible kind (nullptr for another kind)
	VisibleSequence*       visibleSequence(ccCloudBufferKind kind);
	const VisibleSequence* visibleSequence(ccCloudBufferKind kind) const;
	//! The failed mark for the current values; a mark of the budget is cleared when the budget has room for the cloud
	bool markHolds(const Sources& sources);
	//! Releases every buffer, sets the failed mark of the budget and logs its line
	/** \param retryBytes the bytes that a build from no buffer needs (the room that clears the mark)
	    \param askedBytes the bytes that were asked (logged)
	**/
	void refuseByBudget(const Sources& sources, std::uint64_t retryBytes, std::uint64_t askedBytes);
	//! Makes the reservation byteCount() (the end of every 'prepare' that reserved)
	void settleReservation();
	//! B-3: the bytes of the built buffers of the kinds that no draw uses now. No lock, no GL call
	std::uint64_t unusedBytes(bool ownAsk) const;
	//! B-3: releases the buffers of the unused kinds (the box table with Position), then settles the reservation. No GL call
	void trimUnused(bool ownAsk);
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccCloudBufferKind kind, const Sources& sources);
	//! The slot of a kind (nullptr for a kind out of range)
	const ccGLBufferSlot* slotOf(ccCloudBufferKind kind) const;
	//! Builds the box table of the points that the Position buffer was just built from (an empty table on a failure)
	/** A std::bad_alloc gives one warning per points stamp (the cloud draws every block until its points change). **/
	void buildBoxes(const Sources& sources);

	ccPointCloud& m_cloud;
	//! No limit on the entry count (#212): the draws of the cloud split their calls (ccGLDrawSplit)
	std::array<ccGLSplitDrawBufferSlot, static_cast<std::size_t>(ccCloudBufferKind::Count)> m_slots;
	ccGLCacheFailureState m_failure;
	//! The kinds that the draws asked for, per view (B-3); declared before the reservation, whose callbacks read it
	ccGLKindUse m_use;
	//! The bytes of the buffers in the budget (given back by releaseBuffers and by the destructor)
	ccGLMemoryReservation m_reservation;
	//! Bytes that clear a mark of the budget when the reservation can fit them (0: no mark of the budget)
	std::uint64_t m_refusedBytes = 0;
	std::vector<ccBlockBoxes::Box> m_boxes; //!< empty whenever the Position buffer does not exist
	//! The sequences of VisibleIndex and VisibleStepIndex (#202)
	std::array<VisibleSequence, 2> m_visible;
	unsigned                       m_boxRebuilds = 0;
};
