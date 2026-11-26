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
#include "ccGLBufferSlot.h"
#include "ccMeshBufferFill.h"
#include "qCC_db.h"

// Qt
#include <QString>

// System
#include <array>
#include <cstddef>
#include <cstdint>
#include <new>
#include <vector>

class QOpenGLFunctions_2_1;
class ccGenericMesh;
class ccMesh;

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
	//! The kept triangles of a SF with hidden values (same entries as the kind without 'SF', for the kept triangles only)
	TrianglesIndexedSF,
	TrianglesExpandedSF,
	WireIndexedSF,
	WireExpandedSF,
	Count
};

//! Bit of a kind in the 'kindBits' mask of 'prepare'
constexpr unsigned ccMeshBufferBit(ccMeshBufferKind k)
{
	return 1u << static_cast<unsigned>(k);
}

//! Number of kinds of the vertex cache (IdxPosition to ExpTexCoord)
constexpr std::size_t ccMeshVertexKindCount = static_cast<std::size_t>(ccMeshBufferKind::TrianglesIndexed);
//! Number of kinds of the index cache (TrianglesIndexed to WireExpandedSF)
constexpr std::size_t ccMeshIndexKindCount = static_cast<std::size_t>(ccMeshBufferKind::Count) - ccMeshVertexKindCount;

//! Result of ccMeshVertexCache::prepare and ccMeshIndexCache::prepare
enum class ccMeshCachePrepare
{
	Ready,             //!< every asked buffer is built and fresh
	SourceCheckFailed, //!< the request cannot be served from the sources (see below): nothing was built; no mark
	RebuildFailed,     //!< a build failed in this call (an allocation failure also sets the failed mark)
	Marked             //!< the failed mark is set: nothing was tried
};
// SourceCheckFailed: a source is too short, an index is out of range, the vertices are not a ccPointCloud,
// or the mask asks for a buffer that this cache object does not hold.

//! Failed mark of one cache object, and the memory of its warnings
/** Generic: it holds values only. The cache gives it the stamp values to keep.
 **/
class ccMeshCacheFailureState
{
  public:
	//! Stamp values (unused entries are 0)
	using Values = std::array<std::uint64_t, 6>;

	//! Sets the mark, with the stamp values seen at the failure
	inline void setMark(const Values& values)
	{
		m_marked     = true;
		m_markValues = values;
	}

	//! Whether the mark is set. A mark whose stored values differ from 'current' is cleared first.
	inline bool isMarked(const Values& current)
	{
		if (m_marked && m_markValues != current)
		{
			m_marked = false;
		}
		return m_marked;
	}

	//! Whether a warning is due for this failure: true once per value of 'values', for each code
	/** One entry is kept per code: two causes that fail in turn do not hide each other.
	 **/
	inline bool warningIsDue(int code, const Values& values)
	{
		for (Warned& warned : m_warned)
		{
			if (warned.code == code)
			{
				if (warned.values == values)
				{
					return false;
				}
				warned.values = values;
				return true;
			}
		}
		try
		{
			m_warned.push_back(Warned{code, values});
		}
		catch (const std::bad_alloc&)
		{
			// not remembered: the warning comes again
		}
		return true;
	}

	//! Clears the mark and the memory of the warnings
	inline void clear()
	{
		m_marked = false;
		m_warned.clear();
	}

  private:
	struct Warned
	{
		int    code;
		Values values;
	};

	bool   m_marked = false;
	Values m_markValues{};
	//! Empty until the first failure
	std::vector<Warned> m_warned;
};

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
**/
template <ccMeshBufferKind First, std::size_t SlotCount>
class ccMeshCacheCore
{
	static_assert(SlotCount != 0 && static_cast<std::size_t>(First) + SlotCount <= static_cast<std::size_t>(ccMeshBufferKind::Count),
	              "the kinds First to First + SlotCount - 1 exist");

  public:
	using Values = ccMeshCacheFailureState::Values;

	//! Mask of the kinds that this object holds
	unsigned heldKinds() const;

	//! The slot of a kind
	/** For a kind that this object does not hold: a spare slot that the build loop never builds.
	 **/
	ccGLBufferSlot& slot(ccMeshBufferKind kind);

	//! See ccMeshCacheFailureState::isMarked
	bool isMarked(const Values& current);
	//! See ccMeshCacheFailureState::warningIsDue
	bool warningIsDue(int code, const Values& values);

	//! Builds each asked slot that is not fresh
	/** An allocation failure releases every slot, sets the mark with markValues, and gives a warning.
	    A failed unmap gives one warning until releaseAll(). Both return RebuildFailed.
	    \param owner the mesh that the warning names
	    \param kindBits the asked kinds (all held by this object)
	    \param plan gives the plan of a kind: ccMeshBufferPlan(ccMeshBufferKind)
	    \param build builds the slot of a kind from its plan: ccGLBufferSlot::Result(ccGLBufferSlot&, ccMeshBufferKind, const ccMeshBufferPlan&)
	    The two callables are template parameters: a call allocates nothing.
	**/
	template <class PlanFn, class BuildFn>
	ccMeshCachePrepare buildStale(const ccGenericMesh& owner, unsigned kindBits, const Values& markValues, const PlanFn& plan, const BuildFn& build, QString& warning);

	//! The one end of an allocation failure: releases every slot, sets the mark with markValues, and warns
	/** \return RebuildFailed
	 **/
	ccMeshCachePrepare allocationFailed(const ccGenericMesh& owner, const Values& markValues, const QString& reason, QString& warning);

	//! Releases every buffer. Also clears the failed mark and the memory of the warnings.
	void releaseAll();

  private:
	//! Releases every buffer (the failed mark stays)
	void releaseSlots();

	std::array<ccGLBufferSlot, SlotCount> m_slots;
	//! Never built: see slot()
	ccGLBufferSlot          m_spare;
	ccMeshCacheFailureState m_failure;
};

//! Vertex attribute buffers of one ccMesh (the mesh and its sub-meshes draw from them)
/** Each buffer is built by the first 'prepare' that asks for it, and built again when
    a change stamp of one of its sources, its entry count or the GL share group differs.

    'prepare' needs a current GL context, on its thread. It logs nothing.
    The destructor and releaseAll() need no current context and never make one current.

    The owner must outlive the cache object.
**/
class QCC_DB_LIB_API ccMeshVertexCache
{
  public:
	explicit ccMeshVertexCache(ccMesh& owner);
	~ccMeshVertexCache();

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

  private:
	struct Sources;
	//! Reads the sources and every change stamp (before any read of the source data)
	Sources readSources() const;
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccGLBufferSlot& target, ccMeshBufferKind kind, const Sources& sources, const ccMeshBufferPlan& plan);

	ccMesh&                                m_owner;
	ccMeshCacheCore<ccMeshBufferKind::IdxPosition, ccMeshVertexKindCount> m_core;
};

//! Index buffers of one ccMesh or of one ccSubMesh
/** A ccMesh has no TrianglesExpanded buffer: it draws its expanded set with glDrawArrays.
    The dependencies of a sub-mesh: TrianglesIndexed and WireIndexed read the parent's triangles
    and the sub-mesh's triangle numbers; TrianglesExpanded and WireExpanded read the triangle numbers only.

    The SF kinds (TrianglesIndexedSF to WireExpandedSF) hold the kept triangles only (see ccMeshBufferFill::KeptTriangles)
    of the cloud's displayed SF at prepare time. A ccMesh holds all four, also TrianglesExpandedSF.
    They are built from one kept list that the cache keeps with the stamps it was made for:
    the triangles, the sub-mesh, the SF and its color scale. Each SF kind depends on those four stamps.
    A kept list of 0 triangles gives empty slots (ccGLBufferSlot::makeEmpty): fresh, 0 entries, no GL buffer.

    The same rules as ccMeshVertexCache hold for the GL context and for the life of the owner.
**/
class QCC_DB_LIB_API ccMeshIndexCache
{
  public:
	explicit ccMeshIndexCache(ccGenericMesh& owner);
	~ccMeshIndexCache();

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
	    With a SF kind: the cloud has a displayed SF, with at least one value per vertex.
	    A failed check builds no buffer at all. A mask with a kind of the vertex cache,
	    or with TrianglesExpanded for a ccMesh owner, is a failed check.
	    With a SF kind, the kept list is made again first when one of its stamps differs
	    (a failed allocation of the list is an allocation failure: RebuildFailed and the failed mark).
	    \param gl the GL functions of the current context
	    \param kindBits the asked buffers: a mask of ccMeshBufferBit values of index kinds
	    \param warning text to log (empty when there is nothing new to say): the mesh name and the reason
	**/
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, QString& warning);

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

	//! Releases every buffer and the kept list. Also clears the failed mark.
	void releaseAll();

  private:
	struct Sources;
	//! Reads the owner's kind, its parent, the displayed SF and the change stamps (before any read of the triangles)
	Sources readSources() const;
	//! Computes the largest indexes again if a stamp differs from the stored ones
	void updateMaxIndexes(const Sources& sources);
	//! Makes the kept list again if a stamp differs from the stored ones (needs a displayed SF)
	/** \return false when an allocation fails (then no list is stored)
	 **/
	bool updateKeptList(const Sources& sources);
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccGLBufferSlot& target, ccMeshBufferKind kind, const Sources& sources, const ccMeshBufferPlan& plan);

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

	//! Kept triangles of the SF kinds, and the stamp values they were made for
	struct KeptList
	{
		bool                  valid          = false;
		std::uint64_t         trianglesStamp = 0;
		std::uint64_t         subMeshStamp   = 0;
		std::uint64_t         sfStamp        = 0;
		std::uint64_t         scaleStamp     = 0;
		std::vector<unsigned> triangles;
	};
	KeptList m_kept;
};
