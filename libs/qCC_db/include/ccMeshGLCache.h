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
#include <cstdint>

class QOpenGLFunctions_2_1;
class ccGenericMesh;
class ccMesh;

//! Kinds of GL buffers of a mesh
/** The Idx and Exp kinds are vertex attribute buffers (ccMeshVertexCache):
    Idx kinds have one entry per vertex of the cloud, Exp kinds have 3 entries per triangle of the ccMesh.
    The other kinds are index buffers (ccMeshIndexCache), all of GL_UNSIGNED_INT.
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
	Count
};

//! Bit of a kind in the 'kindBits' mask of 'prepare'
inline unsigned ccMeshBufferBit(ccMeshBufferKind k)
{
	return 1u << static_cast<unsigned>(k);
}

//! Result of ccMeshVertexCache::prepare and ccMeshIndexCache::prepare
enum class ccMeshCachePrepare
{
	Ready,             //!< every asked buffer is built and fresh
	SourceCheckFailed, //!< a source is too short or an index is out of range: nothing was built; no mark
	RebuildFailed,     //!< a build failed in this call (an allocation failure also sets the failed mark)
	Marked             //!< the failed mark is set: nothing was tried
};

//! Failed mark of one cache object, and the memory of its last warning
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

	//! Whether a warning is due for this failure: true once per (code, values)
	inline bool warningIsDue(int code, const Values& values)
	{
		if (m_warned && m_warnCode == code && m_warnValues == values)
		{
			return false;
		}
		m_warned     = true;
		m_warnCode   = code;
		m_warnValues = values;
		return true;
	}

	//! Clears the mark and the memory of the last warning
	inline void clear()
	{
		m_marked = false;
		m_warned = false;
	}

  private:
	bool   m_marked = false;
	Values m_markValues{};
	bool   m_warned   = false;
	int    m_warnCode = 0;
	Values m_warnValues{};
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
	    A failed check builds no buffer at all.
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
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccMeshBufferKind kind, const Sources& sources, const ccGLBufferSlot::Stamps& stamps, std::size_t entryCount);
	//! Releases every buffer (the failed mark stays)
	void releaseSlots();

	ccMesh&                                                                      m_owner;
	std::array<ccGLBufferSlot, static_cast<std::size_t>(ccMeshBufferKind::Count)> m_slots;
	ccMeshCacheFailureState                                                      m_failure;
	//! A failed unmap was reported (one warning until a build works again)
	bool m_unmapWarned;
};

//! Index buffers of one ccMesh or of one ccSubMesh
/** A ccMesh has no TrianglesExpanded buffer: it draws its expanded set with glDrawArrays.
    The dependencies of a sub-mesh: TrianglesIndexed and WireIndexed read the parent's triangles
    and the sub-mesh's triangle numbers; TrianglesExpanded and WireExpanded read the triangle numbers only.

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

	//! Releases every buffer. Also clears the failed mark.
	void releaseAll();

  private:
	struct Sources;
	//! Reads the owner's kind, its parent and the change stamps (before any read of the triangles)
	Sources readSources() const;
	//! Computes the largest indexes again if a stamp differs from the stored ones
	void updateMaxIndexes(const Sources& sources);
	//! Builds one buffer
	ccGLBufferSlot::Result build(QOpenGLFunctions_2_1* gl, ccMeshBufferKind kind, const Sources& sources, const ccGLBufferSlot::Stamps& stamps, std::size_t entryCount);
	//! Releases every buffer (the failed mark stays)
	void releaseSlots();

	ccGenericMesh&                                                               m_owner;
	std::array<ccGLBufferSlot, static_cast<std::size_t>(ccMeshBufferKind::Count)> m_slots;
	ccMeshCacheFailureState                                                      m_failure;
	bool                                                                         m_unmapWarned;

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
};
