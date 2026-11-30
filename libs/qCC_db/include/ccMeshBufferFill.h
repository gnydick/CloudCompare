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
#include "ccBasicTypes.h"
#include "ccBlockBoxes.h"
#include "ccColorTypes.h"
#include "ccParallelBlocks.h"
#include "qCC_db.h"

// System
#include <vector>

class ccGenericMesh;
class ccMesh;
class ccPointCloud;
class ccScalarField;
class ccSubMesh;

//! CPU side of the mesh GPU buffers: fills, source checks and the draw ranges of the runs (no GL call)
/** A fill writes every entry of its destination. The caller sizes the destination.
    A fill reads its sources with no range check on vertex numbers and per-vertex tables:
    call CheckSources first, and fill only when it returns SourceCheck::Ok.
    In ccParallel::Mode::Parallel the fill runs on OpenMP threads (release builds with OpenMP).
**/
namespace ccMeshBufferFill
{
	//! Layout of the vertex buffers that a mesh draws from
	enum class Layout
	{
		Indexed, //!< one entry per vertex of the associated cloud, in cloud order
		Expanded //!< 3 entries per triangle of the parent ccMesh: triangle t owns 3t, 3t+1, 3t+2
	};

	//! Fills the positions of the expanded set (9 values per triangle of 'parent')
	QCC_DB_LIB_API void FillExpandedPositions(const ccMesh& parent, const ccPointCloud& cloud, PointCoordinateType* dst, ccParallel::Mode mode);
	//! Fills the RGBA colors of the expanded set (12 values per triangle of 'parent')
	QCC_DB_LIB_API void FillExpandedRGBA(const ccMesh& parent, const ccPointCloud& cloud, ColorCompType* dst, ccParallel::Mode mode);

	//! Fills the scalar field colors (3 values per entry)
	/** parent == nullptr: indexed set, one entry per cloud vertex. Otherwise: expanded set.
	    A value with no color (ccScalarField::getValueColor returns nullptr) gives ccColor::lightGreyRGB.
	**/
	QCC_DB_LIB_API void FillSFColors(const ccMesh* parent, const ccPointCloud& cloud, const ccScalarField& sf, ColorCompType* dst, ccParallel::Mode mode);
	//! Fills the per-vertex normal codes (1 value per entry: the compressed normal as a float)
	/** parent == nullptr: indexed set, one entry per cloud vertex. Otherwise: expanded set.
	 **/
	QCC_DB_LIB_API void FillVertexNormalIndexes(const ccMesh* parent, const ccPointCloud& cloud, float* dst, ccParallel::Mode mode);

	//! Fills the per-triangle normal codes of the expanded set (3 values per triangle of 'parent')
	/** A negative index, an index past the end of the normals table,
	    and a triangle past the end of the index table all give code 0.
	**/
	QCC_DB_LIB_API void FillTriNormalIndexes(const ccMesh& parent, float* dst, ccParallel::Mode mode);
	//! Fills the texture coordinates of the expanded set (6 values per triangle of 'parent')
	/** A triangle with a negative index, an index past the end of the coordinates table,
	    or no entry in the index table gets (0, 0) at its 3 corners.
	**/
	QCC_DB_LIB_API void FillTexCoords(const ccMesh& parent, float* dst, ccParallel::Mode mode);

	//! Fills the triangle index buffer of a sub-mesh (3 values per local triangle)
	/** With g = sub.getTriGlobalIndex(local):
	    Indexed: the 3 cloud vertex numbers of the parent's triangle g. Expanded: 3g, 3g+1, 3g+2.
	**/
	QCC_DB_LIB_API void FillSubMeshTriangles(const ccSubMesh& sub, Layout layout, unsigned* dst, ccParallel::Mode mode);
	//! Fills the wire index buffer of a ccMesh or a ccSubMesh (6 values per triangle: edges 1-2, 2-3, 3-1)
	/** For a ccMesh, g == t. For a ccSubMesh, g == getTriGlobalIndex(local).
	 **/
	QCC_DB_LIB_API void FillWire(const ccGenericMesh& mesh, Layout layout, unsigned* dst, ccParallel::Mode mode);

	//! Local numbers of the triangles that pass the filters (ascending order): the triangles that the glBegin path draws
	/** A ccMesh gives t; a ccSubMesh gives its local triangle numbers. 'kept' is replaced.
	    A null filter is off. A triangle is kept when each filter that is on keeps its 3 vertices
	    (in the order of the glBegin path: the visibility first, then the SF):
	    - 'visibility': the vertex is CCCoreLib::POINT_VISIBLE. A vertex number not below visibility->size() is not kept.
	    - 'sf': the vertex has a color in 'sf'. A vertex with no value (a number not below sf->size()) has no color.
	      A SF with no color scale gives no color to any value (as FillSFColors): nothing is kept.
	    With both filters off, every triangle is kept.
	    A global triangle number of a sub-mesh past the parent's size is not kept.
	    Two passes: one shown bit per vertex, then per-block kept counts, a prefix sum and a write per block.
	    \param visibility the visibility table of the cloud (ccGenericPointCloud::VisibilityTableType)
	    \throws std::bad_alloc when a work array or 'kept' cannot be allocated
	**/
	QCC_DB_LIB_API void KeptTriangles(const ccGenericMesh&              mesh,
	                                  const ccScalarField*              sf,
	                                  const std::vector<unsigned char>* visibility,
	                                  std::vector<unsigned>&            kept,
	                                  ccParallel::Mode                  mode);
	//! Fills the triangle index buffer of the kept triangles (3 values per entry of 'kept')
	/** With g = t for a ccMesh, g = getTriGlobalIndex(local) for a ccSubMesh:
	    Indexed: the 3 cloud vertex numbers of the triangle g. Expanded: 3g, 3g+1, 3g+2.
	    An entry of 'kept' that is not a local triangle number gives an empty triangle (0, 0, 0).
	**/
	QCC_DB_LIB_API void FillKeptTriangles(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, unsigned* dst, ccParallel::Mode mode);
	//! Fills the wire index buffer of the kept triangles (6 values per entry of 'kept', as FillWire)
	QCC_DB_LIB_API void FillKeptWire(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, unsigned* dst, ccParallel::Mode mode);

	//! A range of a draw sequence whose triangles have one material index
	struct Run
	{
		//! Position of the first triangle in the sequence
		unsigned first;
		//! Number of triangles (never 0)
		unsigned count;
		//! The material index of the triangles (below 0: no material)
		int material;

		bool operator==(const Run& other) const
		{
			return first == other.first && count == other.count && material == other.material;
		}
	};

	//! The material runs of a draw sequence: one run per maximal range of equal material indexes
	/** 'runs' is replaced. The runs are in sequence order; each one starts where the one before ends;
	    together they cover the whole sequence. An empty sequence gives no run.
	    The sequence holds local triangle numbers: a null sequence is every triangle in order (Full),
	    else the entries of 'sequence' (a kept list, see KeptTriangles).
	    The material index of the local triangle l is the entry g of the parent's table
	    (g = l for a ccMesh, g = getTriGlobalIndex(l) for a ccSubMesh): getTriangleMtlIndex.
	    An index below 0 is a value as any other. A triangle with no entry gives -1:
	    no table, g not below the table's size, or l not below the mesh's size.
	    Two passes: the run starts of each block and a prefix sum, then a write per block.
	    \throws std::bad_alloc when a work array or 'runs' cannot be allocated
	**/
	QCC_DB_LIB_API void MaterialRuns(const ccGenericMesh& mesh, const std::vector<unsigned>* sequence, std::vector<Run>& runs, ccParallel::Mode mode);

	//! The draw ranges of one run: the triangles of the run that a draw sends, with the material of the run
	struct RunRanges
	{
		//! The material index of the run (below 0: no material)
		int material;
		//! Ranges of positions in the sequence (in triangles), ascending, each one inside the run, never empty
		std::vector<ccBlockBoxes::Range> ranges;
	};

	//! The triangles of 'ranges', cut at the borders of 'runs': one entry per run that holds one of them, in sequence order
	/** 'runs': the runs of a sequence (MaterialRuns): in sequence order, each one starting where the one before ends.
	    'ranges': positions in the sequence (in triangles), ascending, no two overlapping (ccBlockBoxes::Selection::ranges).
	    'out' is replaced. It holds the positions that are both in a run and in a range, each one once, in sequence order:
	    the entries follow the runs, the ranges of an entry follow the positions. No entry has no range; no range is empty.
	    A range with a negative 'count' holds no position; no run holds a negative position. No range names a position at or above the largest GLint
	    (ccBlockBoxes::RangesFit: a draw sequence never has one).
	    	hrows std::bad_alloc when 'out' cannot be allocated
	**/
	QCC_DB_LIB_API void CutAtRuns(const std::vector<Run>& runs, const std::vector<ccBlockBoxes::Range>& ranges, std::vector<RunRanges>& out);

	//! Largest cloud vertex number used by the mesh's triangles. False when the mesh is empty.
	/** For a ccMesh, the result is also the largest vertex number that a fill of its expanded set reads.
	    An index cache computes it once per change of the triangles, and gives it to CheckSources.
	    For a ccSubMesh, a global triangle number past the parent's size is skipped (see MaxGlobalTriangleIndex).
	    It is also false for a ccSubMesh with no parent, or with every global triangle number past the parent's size.
	    maxIndex keeps its value when the result is false.
	**/
	QCC_DB_LIB_API bool MaxVertexIndex(const ccGenericMesh& mesh, unsigned& maxIndex, ccParallel::Mode mode);

	//! Largest cloud vertex number over all the triangles of a parent mesh
	/** A fill of the expanded set reads every triangle of the parent, also for a draw of a sub-mesh.
	    CheckSources takes this type for its expanded check, so the maximum of a sub-mesh cannot stand in for it.
	**/
	struct ParentMaxVertex
	{
		//! The largest vertex number (valid when 'any' is true)
		unsigned value = 0;
		//! False when the parent has no triangle (and for a default value)
		bool any = false;
	};

	//! Largest cloud vertex number used by all the triangles of 'parent'
	/** For a ccMesh, 'value' is also the result of MaxVertexIndex: one scan gives both.
	 **/
	QCC_DB_LIB_API ParentMaxVertex MaxParentVertexIndex(const ccMesh& parent, ccParallel::Mode mode);
	//! Largest global triangle number of a sub-mesh. False when the sub-mesh is empty.
	QCC_DB_LIB_API bool MaxGlobalTriangleIndex(const ccSubMesh& sub, unsigned& maxIndex, ccParallel::Mode mode);

	//! Sources that the buffers of one draw read (bit mask)
	enum Need : unsigned
	{
		NeedRGBA          = 1,
		NeedVertexNormals = 2,
		NeedSF            = 4,
		NeedTriNormals    = 8,
		NeedTexCoords     = 16,
		NeedExpanded      = 32,
		NeedVisibility    = 64
	};

	//! Result of CheckSources
	enum class SourceCheck
	{
		Ok,
		ShortColors,               //!< the RGBA table holds less than one entry per cloud vertex
		ShortNormals,              //!< the normals table holds less than one entry per cloud vertex
		ShortSF,                   //!< the scalar field holds less than one value per cloud vertex
		ShortVisibility,           //!< the visibility table of the cloud holds less than one entry per cloud vertex
		ShortTriNormalIndexes,     //!< less than one triplet of normal indexes per triangle of the parent
		ShortTexCoordIndexes,      //!< less than one triplet of texture indexes per triangle of the parent
		SubMeshTriangleOutOfRange, //!< a global triangle number is not below the parent's size
		VertexOutOfRange           //!< a vertex number is not below the cloud's size
	};

	//! Checks the size of the sources that the fills read, and the range of the indexes
	/** O(1). maxVertexIndex, parentMax and maxGlobalTriangle come from the functions above.
	    With NeedExpanded, the vertex range check uses parentMax: a parent with triangles and
	    a parentMax that is not below the cloud's size (or has 'any' false) gives VertexOutOfRange.
	    \param mesh a ccMesh or a ccSubMesh
	    \param cloud the associated cloud
	    \param sf the displayed scalar field (read with NeedSF only)
	    With NeedVisibility, the visibility table of the cloud is read (through a const reference: no stamp is touched).
	    \param needs a mask of Need values
	    \param maxVertexIndex the largest vertex number of the mesh or sub-mesh itself (not read for an empty mesh)
	    \param parentMax the largest vertex number of the parent mesh (read with NeedExpanded only)
	    \param maxGlobalTriangle the largest global triangle number (read for a sub-mesh with triangles only)
	**/
	QCC_DB_LIB_API SourceCheck CheckSources(const ccGenericMesh&  mesh,
	                                        const ccPointCloud&   cloud,
	                                        const ccScalarField* sf,
	                                        unsigned              needs,
	                                        unsigned              maxVertexIndex,
	                                        const ParentMaxVertex& parentMax,
	                                        unsigned              maxGlobalTriangle);
} // namespace ccMeshBufferFill
