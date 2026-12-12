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
#include "ccGLBufferSlot.h"
#include "ccGLCacheFailureState.h"
#include "ccGLCacheList.h"
#include "ccGLDisplayList.h"
#include "ccGLMemoryBudget.h"
#include "ccGLMemoryResidency.h"
#include "ccOctreeDisplayStamps.h"
#include "qCC_db.h"

// System
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class QOpenGLContext;
class QOpenGLContextGroup;
class QOpenGLFunctions_2_1;
class QOpenGLShaderProgram;
class ccOctree;
class ccOctreeFrustumIntersector;
class ccPointCloud;
struct ccGLDrawStats;

//! Kinds of GL buffers of the display of an octree (#176)
/** Every kind but CubeCorners has its entries in the order of the cells of the displayed level.
    WireLines: 24 x 3 GL_FLOAT per cell (the 12 edges of its box, as GL_LINES).
    WireColors: 24 x 4 GL_UNSIGNED_BYTE per cell (the color of its place in the frustum of the intersector, for each vertex of WireLines).
    GravityCenters: 3 GL_FLOAT per cell (the center of gravity of its points).
    CellColors: 4 GL_UNSIGNED_BYTE per cell (the average color of its points, or the color of its mean SF value; alpha 255).
    CellNormals: 3 GL_FLOAT per cell (the average normal of its points).
    CubeCorners: 36 x 3 GL_FLOAT in all (the 12 triangles of one ccBox of the size of a cell, around the origin).
    CubeCenters: 3 GL_FLOAT per cell (the center of its box).
    CubeNormals: 3 GL_FLOAT per cell (the average normal, through the compressed normal code, as a ccBox draws it).
**/
enum class ccOctreeBufferKind
{
	WireLines,
	WireColors,
	GravityCenters,
	CellColors,
	CellNormals,
	CubeCorners,
	CubeCenters,
	CubeNormals,
	Count
};

//! GPU buffers of the display of one ccOctree, and its cached draws (#176)
/** The public surface draws only: each draw makes its buffers fresh first, in the same call. No function binds
    a buffer for a caller, so no caller can draw a buffer that was not checked in that call.

    A buffer is built by the first draw that needs it, and built again when the organization of the octree
    (ccOctree::structureStamp), the displayed level, the change stamp of its source in the cloud (points, colors,
    normals, displayed SF) or the GL share group differs. A draw that changes nothing builds nothing.
    The buffers of the other display modes are released by each draw.

    A draw that returns false drew nothing: the caller draws on the old path (display list or glBegin).
    False when a build fails (one warning; a failed mark stops the later tries until a stamp, the level or the asked
    buffers differ), and for the cubes also with no instancing (ccGLInstancing), with no shader program, or when a
    cell has no SF color (the old path then keeps the color of the cell before it).
    Such a draw leaves no buffer, but when the budget refuses it (below) and when a cell has no SF color: the buffers
    of the cubes then stay fresh, with their bytes in the reservation, so the later draws build nothing while no source
    changes, and neither does an entity picking draw (#252). Each end of a draw goes through conclude(): the caller
    releases nothing after a draw.
    Each draw takes the display list of the old path that it takes the place of (ccGLDisplayListTakeover): a draw
    that is made frees that list in conclude() (#272), so the takeover and the release of the list are one step.

    Each draw needs a current GL context, on its thread, and leaves the GL_ARRAY_BUFFER binding, the client array
    state and the program binding as it found them (0, disabled, none).
    The destructor and release() need no current context: the buffers are freed only through ccGLBufferSlot.
    GPU memory budget (owner ruling 2026-12-03, "part of the cloud"): the cache holds a reservation of
    ccGLProcessMemoryResidency() with the key (ccHObject::glResidencyKey) and the rank of the cloud, so its bytes are in the row of the cloud and
    it is evicted with the cloud (a whole object). Outside a draw it holds exactly byteCount() bytes. A draw that builds
    reserves first the bytes at the peak of its builds. Refused: nothing is built, and the failed mark is set (one log
    line) until the reservation can fit the bytes. The asked buffers that are fresh stay: their bytes are in the
    reservation, and a draw that asks for them alone (an entity picking draw asks for fewer buffers than the shown draw)
    builds nothing (#244). Every other buffer is released. Evicting: nothing is built, every buffer is released, no mark;
    the next draw tries again.

    The octree and the cloud must outlive the cache (the octree owns it).
**/
class QCC_DB_LIB_API ccOctreeGLCache
{
  public:
	//! \param seat the seat of the store: ccGLCacheList::Listed<ccOctreeGLCache> is the only way to an object
	ccOctreeGLCache(ccGLCacheList::Seat seat, ccOctree& octree, ccPointCloud& cloud);
	virtual ~ccOctreeGLCache();

	ccOctreeGLCache(const ccOctreeGLCache&)            = delete;
	ccOctreeGLCache& operator=(const ccOctreeGLCache&) = delete;

	//! Draws the boxes of the cells of 'level' as lines
	/** With no intersector: one glDrawArrays call, with the current GL color.
	    With an intersector, the picture of the old path: a cell outside the frustum is green with the current line width,
	    a cell inside is magenta and an intersecting cell is blue, both with line width 2. The cells are drawn in their
	    order: one glDrawArrays call per run of cells of equal line width (owner ruling 2026-12-03).
	    \param intersector the frustum intersector of the octree, or nullptr
	    \param intersectorStamp a value that differs after each change of the result of the intersector (read with it only)
	    \return false when nothing was drawn (see the class)
	**/
	bool drawWire(QOpenGLFunctions_2_1* gl, int level, const ccOctreeFrustumIntersector* intersector, std::uint64_t intersectorStamp, ccGLDrawStats* stats, const ccGLDisplayListTakeover& takeover);

	//! Draws one point per cell of 'level' (its center of gravity), in one glDrawArrays call, with the fixed pipeline
	/** \param color None: the current GL color; else one color per cell (the color array)
	    \param withNormals one normal per cell (the caller sets the light)
	    \return false when nothing was drawn (see the class)
	**/
	bool drawPoints(QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool withNormals, ccGLDrawStats* stats, const ccGLDisplayListTakeover& takeover);

	//! Draws one cube per cell of 'level', in one instanced call, with the cube program
	/** The program gives the colors of the fixed pipeline for the GL state of the call: the lights, the light model
	    and the materials when 'lit'; the current GL color with no light and no cell color.
	    \param context the current context
	    \param color None: the diffuse material (lit) or the current GL color; else one color per cell
	    \param lit one normal per cell, and the light equation of the fixed pipeline
	    \return false when nothing was drawn (see the class)
	**/
	bool drawCubes(QOpenGLContext* context, QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool lit, ccGLDrawStats* stats, const ccGLDisplayListTakeover& takeover);

	//! Releases every buffer and the program, clears the failed mark and the memory of the warnings. No GL call.
	void release();
	//! Releases every buffer, and keeps the program, the failed mark and the memory of the warnings. No GL call.
	/** For a caller that draws the shown octree with no call of a draw of this class (the GPU copies are off). **/
	void releaseBuffers();

	//! Sum of the byte counts of the built buffers
	std::size_t byteCount() const;
	//! Number of successful builds of the buffer of a kind (kept across release())
	unsigned rebuildCount(ccOctreeBufferKind kind) const;
	//! Sum of rebuildCount over the kinds
	unsigned totalRebuildCount() const;

  protected:
	// The store of ccGLCacheList::Listed (the "Refresh GPU cache" command, #273): only the list calls these
	//! release()
	void releaseListed();
	//! byteCount()
	std::size_t listedBytes() const;
	//! The octree. Not the cloud: the release of the GPU memory of a cloud ("Reset all VBOs") keeps the scope of
	//! upstream, which left the display of the octree as it was
	ccGLCacheList::Owner listedOwner() const;

  private:
	struct Sources;
	struct Fill;

	//! How a draw ended. No conversion to bool: conclude() is its one reader, so each end of a draw names what its buffers become
	enum class DrawEnd
	{
		Drawn,       //!< the buffers were fresh, and the draw calls were made
		Settled,     //!< nothing drawn: 'prepare' or 'fail' left the buffers as the class says (the budget, the failed mark, a failed build, a cell with no SF color)
		NoCachedForm //!< nothing drawn, for a reason that 'prepare' does not see: no buffer stays
	};
	//! The one end of every public draw: releases every buffer for NoCachedForm, and frees the display list of
	//! 'takeover' for Drawn (in the current context of 'gl')
	/** \return whether the draw calls were made **/
	bool conclude(DrawEnd end, QOpenGLFunctions_2_1* gl, const ccGLDisplayListTakeover& takeover);
	//! The body of drawWire
	DrawEnd wire(QOpenGLFunctions_2_1* gl, int level, const ccOctreeFrustumIntersector* intersector, std::uint64_t intersectorStamp, ccGLDrawStats* stats);
	//! The body of drawPoints
	DrawEnd points(QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool withNormals, ccGLDrawStats* stats);
	//! The body of drawCubes
	DrawEnd cubes(QOpenGLContext* context, QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool lit, ccGLDrawStats* stats);

	//! Reads every change stamp (before any source)
	Sources readSources(int level, ccOctreeCellColor color) const;
	//! Makes the buffers of 'kindBits' fresh, and releases the buffers that 'modeBits' does not hold
	/** \return false when a buffer of 'kindBits' is not fresh on return (the buffers are then as the class says: DrawEnd::Settled) **/
	bool prepare(QOpenGLFunctions_2_1* gl, const Sources& sources, unsigned kindBits, unsigned modeBits, ccGLDrawStats* stats);
	//! Releases every buffer and sets the failed mark for these sources and kinds
	void fail(const Sources& sources, unsigned kindBits);
	//! The failed mark for these values; a mark of the budget is cleared when the reservation can fit its bytes
	bool markHolds(const ccGLCacheFailureState::Values& values);
	//! Releases every buffer when the residency asks for the bytes (the cloud is evicted). No GL call.
	void evictIfRequested();
	//! Makes the reservation byteCount()
	void settleReservation();
	//! Releases every buffer but those of 'keptBits', and makes the reservation byteCount(). No GL call.
	void releaseAllBut(unsigned keptBits);

	//! Cells of equal line width that follow each other in the WireLines buffer
	struct WireRun
	{
		GLint   first; //!< first vertex
		GLsizei count; //!< vertex count
		bool    thick; //!< line width 2 (inside or intersecting the frustum); else the current width
	};
	//! The cube program of the current share group (nullptr: it cannot be made; one warning)
	QOpenGLShaderProgram* cubeProgram(QOpenGLContext* context);

	ccOctree&     m_octree;
	ccPointCloud& m_cloud;
	std::array<ccGLBufferSlot, static_cast<std::size_t>(ccOctreeBufferKind::Count)> m_slots;
	ccGLCacheFailureState m_failure;
	//! The bytes of the buffers in the budget, with the key and the rank of the cloud (given back by releaseAllBut and by the destructor)
	ccGLMemoryReservation m_reservation;
	//! Bytes that clear a mark of the budget when the reservation can fit them (0: no mark of the budget)
	std::uint64_t m_refusedBytes = 0;
	//! Whether a cell of the CellColors buffer has no SF color (written by each build of that buffer, cleared with it)
	bool m_colorsHaveGaps = false;
	//! The runs of the WireColors buffer (written by each build of that buffer, cleared with it)
	std::vector<WireRun> m_wireRuns;
	std::unique_ptr<QOpenGLShaderProgram> m_program;
	//! Share group of the context that made m_program (compared, never dereferenced)
	const QOpenGLContextGroup* m_programGroup = nullptr;
	//! The program could not be made in m_programGroup (no new try in that group)
	bool m_programFailed = false;
};
