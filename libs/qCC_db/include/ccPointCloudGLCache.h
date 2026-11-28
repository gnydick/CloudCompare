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
#include "qCC_db.h"

// System
#include <array>
#include <cstddef>
#include <vector>

class QOpenGLFunctions_2_1;
class ccPointCloud;
struct ccGLDrawStats;

//! Kinds of GL buffers of a point cloud
/** Each buffer has one entry per point, in cloud order.
    Position: 3 x PointCoordinateType. Color: 4 x GL_UNSIGNED_BYTE (RGBA).
    SF: 1 x GL_FLOAT (the local values of the displayed scalar field). NormalIndex: 1 x GL_FLOAT (the compressed normal code).
**/
enum class ccCloudBufferKind
{
	Position,
	Color,
	SF,
	NormalIndex,
	Count
};

//! Bit of a kind in the 'kindBits' mask of ccPointCloudGLCache::prepare
constexpr unsigned ccCloudBufferBit(ccCloudBufferKind k)
{
	return 1u << static_cast<unsigned>(k);
}

//! Result of ccPointCloudGLCache::prepare
enum class ccCloudCachePrepare
{
	Ready,             //!< every asked buffer is built and fresh
	SourceCheckFailed, //!< a source of an asked kind is missing or holds less than one entry per point, or the mask has an unknown bit: nothing was built; no mark
	RebuildFailed,     //!< a build failed in this call (an allocation failure also sets the failed mark)
	Marked             //!< the failed mark is set: nothing was tried
};

//! Whole-cloud GPU buffers of one ccPointCloud: one buffer per kind, for all its points
/** Each buffer is built by the first 'prepare' that asks for it, and built again when
    the change stamp of its source, the point count or the GL share group differs.
    The stamps: Position {points}, Color {colors}, SF {the displayed SF}, NormalIndex {normals}.

    'prepare' needs a current GL context, on its thread (the GUI thread). It logs its warnings (ccLog::Warning).
    The destructor and release() need no current context and never make one current:
    the buffers are freed only through ccGLBufferSlot.

    The cache also holds the box table of the position buffer: one box per block of ccChunk::SIZE points.
    The table is built by the 'prepare' that builds the Position buffer, so it has the points stamp of that buffer.
    It is cleared with the buffers. It is empty when its build failed (std::bad_alloc: one warning per points stamp) or when the cloud has more
    points than a draw range can name (ccBlockBoxes::RangesFit): an empty table means "no culling, draw all".

    The cloud must outlive the cache object (the cloud owns it: ccPointCloud::glCache).
**/
class QCC_DB_LIB_API ccPointCloudGLCache
{
  public:
	explicit ccPointCloudGLCache(ccPointCloud& cloud);
	~ccPointCloudGLCache();

	ccPointCloudGLCache(const ccPointCloudGLCache&)            = delete;
	ccPointCloudGLCache& operator=(const ccPointCloudGLCache&) = delete;

	//! Makes the asked buffers fresh. Leaves the GL_ARRAY_BUFFER and GL_ELEMENT_ARRAY_BUFFER bindings at 0, on every path.
	/** Order: the change stamps (read before any source), the failed mark, the source checks, then the build of each stale buffer.
	    A failed check builds no buffer at all, and warns once per value of the short source's stamp and the point count.
	    An allocation failure releases every buffer, sets the failed mark with the values
	    {points, colors, normals, displayed SF, point count}, and warns once. Later calls return Marked until one value differs.
	    \param gl the GL functions of the current context
	    \param kindBits the asked buffers: a mask of ccCloudBufferBit values
	    \param stats optional record: each build adds its bytes to bytesBufferBuilds and one to the builds counter of its kind
	**/
	ccCloudCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, ccGLDrawStats* stats);

	//! Whether a 'prepare' of these kinds would try to build: the checks of 'prepare', with no build and no GL call
	/** False when the failed mark holds for the current values, or when a source check fails.
	    It warns as 'prepare' does (once per value), so it is not const: it writes the memory of the warnings.
	    A draw calls it before it frees other buffers of the cloud, so a refused cloud keeps them.
	**/
	bool canTry(unsigned kindBits);

	//! Binds the buffer of a kind (the caller resets the binding)
	/** \return false if the buffer does not exist (also for ccCloudBufferKind::Count)
	 **/
	bool bind(ccCloudBufferKind kind);

	//! Binds the buffer of a kind for a draw, after a 'prepare' that returned Ready for it
	/** A failure there is a broken cache: it warns once (until release()) and asserts in debug builds.
	    \return false if the buffer cannot be bound (the draw then draws nothing)
	**/
	bool bindForDraw(ccCloudBufferKind kind);

	//! Releases every buffer, clears the failed mark and the memory of the warnings. No GL call.
	void release();

	//! Releases every buffer, and keeps the failed mark and the memory of the warnings. No GL call.
	/** For a draw that leaves the cached path: a refused cloud neither tries again nor warns again.
	 **/
	void releaseBuffers();

	//! Number of entries of the buffer of a kind (0 if it does not exist)
	std::size_t entryCount(ccCloudBufferKind kind) const;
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

  private:
	struct Sources;
	//! Reads every change stamp, then the sources and their sizes
	Sources readSources() const;
	//! The failed mark and the source checks, in the order of 'prepare' (with its warnings). Ready: a build may start.
	ccCloudCachePrepare checks(const Sources& sources, unsigned kindBits);
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccCloudBufferKind kind, const Sources& sources);
	//! The slot of a kind (nullptr for a kind out of range)
	const ccGLBufferSlot* slotOf(ccCloudBufferKind kind) const;
	//! Builds the box table of the points that the Position buffer was just built from (an empty table on a failure)
	/** A std::bad_alloc gives one warning per points stamp (the cloud draws every block until its points change). **/
	void buildBoxes(const Sources& sources);

	ccPointCloud& m_cloud;
	std::array<ccGLBufferSlot, static_cast<std::size_t>(ccCloudBufferKind::Count)> m_slots;
	ccGLCacheFailureState m_failure;
	std::vector<ccBlockBoxes::Box> m_boxes; //!< empty whenever the Position buffer does not exist
	unsigned                       m_boxRebuilds = 0;
};
