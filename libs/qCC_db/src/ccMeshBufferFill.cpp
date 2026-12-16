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

#include "../include/ccMeshBufferFill.h"

// Local
#include "../include/ccAdvancedTypes.h"
#include "../include/ccMesh.h"
#include "../include/ccNormalVectors.h"
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"
#include "../include/ccSubMesh.h"

// System
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <vector>

static_assert(sizeof(PointCoordinateType) == sizeof(float), "the position buffer holds floats");
static_assert(sizeof(CCVector3) == 3 * sizeof(PointCoordinateType), "a point is 3 coordinates");
static_assert(sizeof(ccColor::Rgba) == 4 * sizeof(ColorCompType), "an RGBA color is 4 components");
static_assert(sizeof(ccColor::Rgb) == 3 * sizeof(ColorCompType), "an RGB color is 3 components");

namespace
{
	using ccMeshBufferFill::Layout;
	using ccParallel::Mode;

	// The unit of each fill by ranges (ByRange, #305): what one unit writes, as entries of its GL buffer.
	// Each range function writes through a pointer to its unit: its stride is the unit, and so is the unit size of its fill.
	using ExpandedPositionUnit   = ccGLUnit<PointCoordinateType, 3, 3>; //!< a triangle of 'parent': 3 positions
	using ExpandedRGBAUnit       = ccGLUnit<ColorCompType, 4, 3>;       //!< a triangle of 'parent': 3 RGBA colors
	using SFColorIndexedUnit     = ccGLUnit<ColorCompType, 3, 1>;       //!< a cloud vertex: 1 RGB color
	using SFColorExpandedUnit    = ccGLUnit<ColorCompType, 3, 3>;       //!< a triangle of 'parent': 3 RGB colors
	using NormalCodeIndexedUnit  = ccGLUnit<float, 1, 1>;               //!< a cloud vertex: 1 normal code
	using NormalCodeExpandedUnit = ccGLUnit<float, 1, 3>;               //!< a triangle of 'parent': 3 normal codes
	using NormalVectorUnit       = ccGLUnit<PointCoordinateType, 3, 1>; //!< a cloud vertex: 1 normal vector
	using TexCoordUnit           = ccGLUnit<float, 2, 3>;               //!< a triangle of 'parent': 3 texture coordinates
	using TriangleIndexUnit      = ccGLUnit<unsigned, 1, 3>;            //!< a triangle entry: 3 vertex numbers
	using WireUnit               = ccGLUnit<unsigned, 1, 6>;            //!< a triangle entry: 3 edges, 2 vertex numbers each

	//! Triangles of a ccMesh or of a ccSubMesh
	struct TriangleSource
	{
		//! Mesh that holds the triangle array (nullptr: no triangle can be read)
		const ccMesh* parent = nullptr;
		//! Set for a sub-mesh: it maps a local triangle number to a global one
		const ccSubMesh* sub = nullptr;
		//! Number of triangles of the mesh or sub-mesh
		unsigned count = 0;
		//! Number of triangles of 'parent'
		unsigned parentSize = 0;

		//! Returns the global number of a triangle
		inline unsigned global(size_t t) const
		{
			return sub ? sub->getTriGlobalIndex(static_cast<unsigned>(t)) : static_cast<unsigned>(t);
		}
	};

	TriangleSource Resolve(const ccGenericMesh& mesh)
	{
		TriangleSource source;
		if (const ccSubMesh* sub = dynamic_cast<const ccSubMesh*>(&mesh))
		{
			source.sub    = sub;
			source.parent = sub->getAssociatedMesh();
		}
		else
		{
			source.parent = dynamic_cast<const ccMesh*>(&mesh);
		}
		source.count      = mesh.size();
		source.parentSize = source.parent ? source.parent->size() : 0;
		return source;
	}

	//! Calls fn(t) for each t of [0, count), block by block
	/** In parallel mode, fn runs on OpenMP threads: see ccParallel::ForBlocks.
	 **/
	template <class Fn>
	void ForEach(size_t count, Mode mode, Fn&& fn)
	{
		ccParallel::ForBlocks(
		    count,
		    ccParallel::DefaultBlockSize,
		    [&fn](size_t begin, size_t end)
		    {
			    for (size_t t = begin; t < end; ++t)
			    {
				    fn(t);
			    }
		    },
		    mode);
	}

	//! Fills 'count' values with zero (a fill with no source to read)
	template <class T>
	void FillZero(T* dst, size_t count)
	{
		std::memset(dst, 0, count * sizeof(T));
	}

	//! Largest value of a per-block scan
	struct BlockMax
	{
		unsigned value = 0;
		bool     any   = false;

		inline void add(unsigned v)
		{
			if (!any || v > value)
			{
				value = v;
				any   = true;
			}
		}
	};

	//! One maximum per block, then a serial maximum over the blocks
	/** scan(t, blockMax) adds the values of element t.
	 **/
	template <class Scan>
	bool MaxOverBlocks(size_t count, Mode mode, unsigned& maxIndex, Scan&& scan)
	{
		if (count == 0)
		{
			return false;
		}

		const size_t          blockSize = ccParallel::DefaultBlockSize;
		std::vector<BlockMax> blocks((count + blockSize - 1) / blockSize);
		BlockMax*             blockData = blocks.data();

		ccParallel::ForBlocks(
		    count,
		    blockSize,
		    [&scan, blockData, blockSize](size_t begin, size_t end)
		    {
			    BlockMax local;
			    for (size_t t = begin; t < end; ++t)
			    {
				    scan(t, local);
			    }
			    blockData[begin / blockSize] = local;
		    },
		    mode);

		BlockMax total;
		for (const BlockMax& block : blocks)
		{
			if (block.any)
			{
				total.add(block.value);
			}
		}
		if (total.any)
		{
			maxIndex = total.value;
		}
		return total.any;
	}

	//! Copies the color of one scalar value (3 bytes at once)
	inline void CopySFColor(const ccScalarField* sf, unsigned vertexIndex, ColorCompType* out)
	{
		const ccColor::Rgb* color = sf->getValueColor(vertexIndex);
		std::memcpy(out, color ? color->rgb : ccColor::lightGreyRGB.rgb, 3 * sizeof(ColorCompType));
	}

	//! The 3 corners of the local triangle l: 3g, 3g+1, 3g+2 (expanded) or its 3 vertex numbers (indexed)
	/** A local number past the mesh's size gives 0, 0, 0. So does, in the indexed layout,
	    a global number past the parent's size (CheckSources reports it).
	**/
	inline void Corners(const TriangleSource& source, size_t l, bool expanded, unsigned* corner)
	{
		corner[0] = corner[1] = corner[2] = 0;
		if (l >= source.count)
		{
			return;
		}
		const unsigned g = source.global(l);
		if (expanded)
		{
			corner[0] = 3 * g;
			corner[1] = 3 * g + 1;
			corner[2] = 3 * g + 2;
		}
		else if (g < source.parentSize)
		{
			const CCCoreLib::VerticesIndexes* ti = source.parent->getTriangleVertIndexes(g);
			corner[0]                            = ti->i1;
			corner[1]                            = ti->i2;
			corner[2]                            = ti->i3;
		}
	}

	//! Fills one unit per triangle entry, for the entries [first, first + entryCount) at dst: the corners of the local triangle localOf(i)
	/** The one triangle index fill: FillSubMeshTriangles and FillKeptTriangles differ by localOf only.
	 **/
	template <class LocalOf>
	void FillTrianglesOf(const TriangleSource& source, size_t first, size_t entryCount, const LocalOf& localOf, Layout layout, TriangleIndexUnit* dst, Mode mode)
	{
		const bool expanded = (layout == Layout::Expanded);
		ForEach(entryCount, mode, [&source, &localOf, expanded, first, dst](size_t j)
		        { Corners(source, localOf(first + j), expanded, dst[j].values); });
	}

	//! Fills one unit per triangle entry, for the entries [first, first + entryCount) at dst: the edges 1-2, 2-3, 3-1 of the local triangle localOf(i)
	/** The one wire fill: FillWire and FillKeptWire differ by localOf only.
	 **/
	template <class LocalOf>
	void FillWireOf(const TriangleSource& source, size_t first, size_t entryCount, const LocalOf& localOf, Layout layout, WireUnit* dst, Mode mode)
	{
		const bool expanded = (layout == Layout::Expanded);
		ForEach(entryCount, mode, [&source, &localOf, expanded, first, dst](size_t j)
		        {
			        unsigned corner[3];
			        Corners(source, localOf(first + j), expanded, corner);
			        unsigned* out = dst[j].values;
			        out[0]        = corner[0];
			        out[1]        = corner[1];
			        out[2]        = corner[1];
			        out[3]        = corner[2];
			        out[4]        = corner[2];
			        out[5]        = corner[0]; });
	}

	//! Every local triangle, in order
	struct AllLocal
	{
		inline size_t operator()(size_t i) const
		{
			return i;
		}
	};

	//! Vertices per word of the bit array of KeptTriangles
	constexpr size_t BitsPerWord = 64;

	//! The local triangles of a kept list
	struct KeptLocal
	{
		const unsigned* kept;

		inline size_t operator()(size_t i) const
		{
			return kept[i];
		}
	};
} // namespace

namespace
{
	//! The vertices of unit u: the 3 corners of triangle u of 'parent' (a unit of 3 entries), or the vertex u (1 entry)
	template <size_t Entries>
	inline void UnitVertices(const ccMesh* parent, size_t u, unsigned* v)
	{
		if constexpr (Entries == 3)
		{
			const CCCoreLib::VerticesIndexes* ti = parent->getTriangleVertIndexes(static_cast<unsigned>(u));
			v[0]                                 = ti->i1;
			v[1]                                 = ti->i2;
			v[2]                                 = ti->i3;
		}
		else
		{
			static_assert(Entries == 1, "a unit is a triangle or a vertex");
			v[0] = static_cast<unsigned>(u);
		}
	}

	//! The triangles [first, first + count) of 'parent', one unit (3 positions) each, at dst
	void ExpandedPositionsRange(const ccMesh& parent, const ccPointCloud& cloud, size_t first, size_t count, ExpandedPositionUnit* dst, Mode mode)
	{
		if (cloud.size() == 0)
		{
			FillZero(dst, count);
			return;
		}

		const ccMesh*    mesh   = &parent;
		const CCVector3* points = cloud.getPoint(0); // one contiguous array

		ForEach(count, mode, [mesh, points, first, dst](size_t j)
		        {
			        const CCCoreLib::VerticesIndexes* ti  = mesh->getTriangleVertIndexes(static_cast<unsigned>(first + j));
			        CCVector3*                        out = reinterpret_cast<CCVector3*>(dst[j].values);
			        out[0]                                = points[ti->i1];
			        out[1]                                = points[ti->i2];
			        out[2]                                = points[ti->i3]; });
	}

	//! The triangles [first, first + count) of 'parent', one unit (3 RGBA colors) each, at dst
	void ExpandedRGBARange(const ccMesh& parent, const ccPointCloud& cloud, size_t first, size_t count, ExpandedRGBAUnit* dst, Mode mode)
	{
		const RGBAColorsTableType::Shared table = cloud.rgbaColors(); // stays on this thread
		if (!table || table->empty())
		{
			FillZero(dst, count);
			return;
		}

		const ccMesh*        mesh   = &parent;
		const ccColor::Rgba* colors = table->data();

		ForEach(count, mode, [mesh, colors, first, dst](size_t j)
		        {
			        const CCCoreLib::VerticesIndexes* ti  = mesh->getTriangleVertIndexes(static_cast<unsigned>(first + j));
			        ColorCompType*                    out = dst[j].values;
			        std::memcpy(out, colors[ti->i1].rgba, 4 * sizeof(ColorCompType));
			        std::memcpy(out + 4, colors[ti->i2].rgba, 4 * sizeof(ColorCompType));
			        std::memcpy(out + 8, colors[ti->i3].rgba, 4 * sizeof(ColorCompType)); });
	}

	//! The units [first, first + count) of the SF colors (a unit: a triangle of 'parent', or a cloud vertex) at dst
	template <class Unit>
	void SFColorsRange(const ccMesh* parent, const ccScalarField& sf, size_t first, size_t count, Unit* dst, Mode mode)
	{
		static_assert(Unit::ValuesPerEntry == 3, "one RGB color per entry");
		const ccScalarField* field = &sf;
		if (!field->getColorScale())
		{
			// no scale: no value has a color
			for (size_t u = 0; u < count; ++u)
			{
				for (size_t k = 0; k < Unit::Entries; ++k)
				{
					std::memcpy(dst[u].values + 3 * k, ccColor::lightGreyRGB.rgb, 3 * sizeof(ColorCompType));
				}
			}
			return;
		}

		ForEach(count, mode, [parent, field, first, dst](size_t j)
		        {
			        unsigned v[Unit::Entries];
			        UnitVertices<Unit::Entries>(parent, first + j, v);
			        for (size_t k = 0; k < Unit::Entries; ++k)
			        {
				        CopySFColor(field, v[k], dst[j].values + 3 * k);
			        } });
	}

	//! The units [first, first + count) of the vertex normal codes (a unit: a triangle of 'parent', or a cloud vertex) at dst
	template <class Unit>
	void VertexNormalIndexesRange(const ccMesh* parent, const ccPointCloud& cloud, size_t first, size_t count, Unit* dst, Mode mode)
	{
		static_assert(Unit::ValuesPerEntry == 1, "one normal code per entry");
		const NormsIndexesTableType::Shared table = cloud.normals(); // stays on this thread
		if (!table || table->empty())
		{
			FillZero(dst, count);
			return;
		}

		const CompressedNormType* codes = table->data();
		ForEach(count, mode, [parent, codes, first, dst](size_t j)
		        {
			        unsigned v[Unit::Entries];
			        UnitVertices<Unit::Entries>(parent, first + j, v);
			        for (size_t k = 0; k < Unit::Entries; ++k)
			        {
				        dst[j].values[k] = static_cast<float>(codes[v[k]]);
			        } });
	}

	//! The cloud vertices [first, first + count), 3 values each, at dst (the precondition of FillVertexNormalVectors)
	void VertexNormalVectorsRange(const ccPointCloud& cloud, size_t first, size_t count, NormalVectorUnit* dst, Mode mode)
	{
		const NormsIndexesTableType::Shared table = cloud.normals(); // stays on this thread
		// the precondition (see the header): the callers check it first; release builds do not check it here
		assert(table && table->size() >= first + count);

		const CompressedNormType* codes = table->data();
		// the table of the normal vectors is made here, on this thread, before the threads read it
		const ccNormalVectors* vectors = ccNormalVectors::GetUniqueInstance();
		ForEach(count, mode, [codes, vectors, first, dst](size_t j)
		        {
			        const CCVector3&     n   = vectors->getNormal(codes[first + j]);
			        PointCoordinateType* out = dst[j].values;
			        out[0]                   = n.x;
			        out[1]                   = n.y;
			        out[2]                   = n.z; });
	}

	//! The triangles [first, first + count) of 'parent', 3 normal codes each, at dst
	void TriNormalIndexesRange(const ccMesh& parent, size_t first, size_t count, NormalCodeExpandedUnit* dst, Mode mode)
	{
		const NormsIndexesTableType::Shared table      = parent.getTriNormsTable(); // stays on this thread
		const CompressedNormType*           codes      = table ? table->data() : nullptr;
		const size_t                        codeCount  = table ? table->size() : 0;
		const size_t                        indexCount = parent.triNormalIndexesCount();
		const ccMesh*                       mesh       = &parent;

		ForEach(count, mode, [mesh, codes, codeCount, indexCount, first, dst](size_t j)
		        {
			        const size_t t   = first + j;
			        float*       out = dst[j].values;
			        int          index[3]{-1, -1, -1};
			        if (t < indexCount)
			        {
				        mesh->getTriangleNormalIndexes(static_cast<unsigned>(t), index[0], index[1], index[2]);
			        }
			        for (int c = 0; c < 3; ++c)
			        {
				        const bool valid = index[c] >= 0 && static_cast<size_t>(index[c]) < codeCount;
				        out[c]           = valid ? static_cast<float>(codes[index[c]]) : 0.0f;
			        } });
	}

	//! The triangles [first, first + count) of 'parent', 6 texture coordinates each, at dst
	void TexCoordsRange(const ccMesh& parent, size_t first, size_t count, TexCoordUnit* dst, Mode mode)
	{
		const TextureCoordsContainer::Shared table      = parent.getTexCoordinatesTable(); // stays on this thread
		const TexCoords2D*                   coords     = table ? table->data() : nullptr;
		const size_t                         coordCount = table ? table->size() : 0;
		const size_t                         indexCount = parent.texCoordIndexesCount();
		const ccMesh*                        mesh       = &parent;

		ForEach(count, mode, [mesh, coords, coordCount, indexCount, first, dst](size_t j)
		        {
			        const size_t t   = first + j;
			        float*       out = dst[j].values;
			        int          index[3]{-1, -1, -1};
			        if (t < indexCount)
			        {
				        mesh->getTriangleTexCoordinatesIndexes(static_cast<unsigned>(t), index[0], index[1], index[2]);
			        }
			        bool valid = true;
			        for (int c = 0; c < 3; ++c)
			        {
				        valid = valid && index[c] >= 0 && static_cast<size_t>(index[c]) < coordCount;
			        }
			        // as in the per-frame loop: one missing coordinate clears the 3 corners
			        for (int c = 0; c < 3; ++c)
			        {
				        out[2 * c]     = valid ? coords[index[c]].tx : 0.0f;
				        out[2 * c + 1] = valid ? coords[index[c]].ty : 0.0f;
			        } });
	}
} // namespace

// Each whole fill is its fill by ranges, in one range: the same unit and the same writes

void ccMeshBufferFill::FillExpandedPositions(const ccMesh& parent, const ccPointCloud& cloud, PointCoordinateType* dst, ccParallel::Mode mode)
{
	if (dst && parent.size() != 0)
	{
		ByRange::ExpandedPositions(parent, cloud, mode)(dst, 0, parent.size());
	}
}

void ccMeshBufferFill::FillExpandedRGBA(const ccMesh& parent, const ccPointCloud& cloud, ColorCompType* dst, ccParallel::Mode mode)
{
	if (dst && parent.size() != 0)
	{
		ByRange::ExpandedRGBA(parent, cloud, mode)(dst, 0, parent.size());
	}
}

void ccMeshBufferFill::FillSFColors(const ccMesh* parent, const ccPointCloud& cloud, const ccScalarField& sf, ColorCompType* dst, ccParallel::Mode mode)
{
	const size_t units = parent ? parent->size() : cloud.size();
	if (dst && units != 0)
	{
		ByRange::SFColors(parent, cloud, sf, mode)(dst, 0, units);
	}
}

void ccMeshBufferFill::FillVertexNormalIndexes(const ccMesh* parent, const ccPointCloud& cloud, float* dst, ccParallel::Mode mode)
{
	const size_t units = parent ? parent->size() : cloud.size();
	if (dst && units != 0)
	{
		ByRange::VertexNormalIndexes(parent, cloud, mode)(dst, 0, units);
	}
}

void ccMeshBufferFill::FillVertexNormalVectors(const ccPointCloud& cloud, PointCoordinateType* dst, ccParallel::Mode mode)
{
	if (dst && cloud.size() != 0)
	{
		ByRange::VertexNormalVectors(cloud, mode)(dst, 0, cloud.size());
	}
}

void ccMeshBufferFill::FillTriNormalIndexes(const ccMesh& parent, float* dst, ccParallel::Mode mode)
{
	if (dst && parent.size() != 0)
	{
		ByRange::TriNormalIndexes(parent, mode)(dst, 0, parent.size());
	}
}

void ccMeshBufferFill::FillTexCoords(const ccMesh& parent, float* dst, ccParallel::Mode mode)
{
	if (dst && parent.size() != 0)
	{
		ByRange::TexCoords(parent, mode)(dst, 0, parent.size());
	}
}

void ccMeshBufferFill::FillSubMeshTriangles(const ccSubMesh& sub, Layout layout, unsigned* dst, ccParallel::Mode mode)
{
	if (dst && sub.size() != 0)
	{
		ByRange::SubMeshTriangles(sub, layout, mode)(dst, 0, sub.size());
	}
}

void ccMeshBufferFill::FillWire(const ccGenericMesh& mesh, Layout layout, unsigned* dst, ccParallel::Mode mode)
{
	if (dst && mesh.size() != 0)
	{
		ByRange::Wire(mesh, layout, mode)(dst, 0, mesh.size());
	}
}

void ccMeshBufferFill::KeptTriangles(const ccGenericMesh&              mesh,
                                     const ccScalarField*              sf,
                                     const std::vector<unsigned char>* visibility,
                                     std::vector<unsigned>&            kept,
                                     ccParallel::Mode                  mode)
{
	kept.clear();
	const TriangleSource source = Resolve(mesh);
	if (source.count == 0 || !source.parent || (sf && !sf->getColorScale()))
	{
		// no triangle, or no value with a color (see FillSFColors)
		return;
	}

	// the vertices that the filters can keep: those of the shortest table of a filter that is on
	const bool anyFilter   = (sf || visibility);
	size_t     vertexCount = 0;
	if (sf && visibility)
	{
		vertexCount = std::min(static_cast<size_t>(sf->size()), visibility->size());
	}
	else if (sf)
	{
		vertexCount = sf->size();
	}
	else if (visibility)
	{
		vertexCount = visibility->size();
	}

	// pass 1: one bit per vertex, set when each filter that is on keeps it (a block of vertices writes whole words only)
	static_assert(ccParallel::DefaultBlockSize % BitsPerWord == 0, "two blocks of vertices never write the same word");
	std::vector<std::uint64_t> shownBits((vertexCount + BitsPerWord - 1) / BitsPerWord, 0);
	std::uint64_t*             words  = shownBits.data();
	const unsigned char*       states = visibility ? visibility->data() : nullptr;
	ccParallel::ForBlocks(
	    vertexCount,
	    ccParallel::DefaultBlockSize,
	    [words, sf, states](size_t begin, size_t end)
	    {
		    for (size_t v = begin; v < end; ++v)
		    {
			    // the order of the glBegin path: the visibility first, then the SF color
			    const bool visible = !states || states[v] == CCCoreLib::POINT_VISIBLE;
			    if (visible && (!sf || sf->getValueColor(static_cast<unsigned>(v))))
			    {
				    words[v / BitsPerWord] |= (std::uint64_t(1) << (v % BitsPerWord));
			    }
		    }
	    },
	    mode);

	const auto shown = [anyFilter, words, vertexCount](unsigned v)
	{
		return !anyFilter || (v < vertexCount && ((words[v / BitsPerWord] >> (v % BitsPerWord)) & 1u) != 0);
	};
	const auto isKept = [&source, &shown](size_t l)
	{
		const unsigned g = source.global(l);
		if (g >= source.parentSize)
		{
			return false;
		}
		const CCCoreLib::VerticesIndexes* ti = source.parent->getTriangleVertIndexes(g);
		return shown(ti->i1) && shown(ti->i2) && shown(ti->i3);
	};

	// pass 2: the kept count of each block, a prefix sum (the write offset of each block), then the write
	const size_t        blockSize = ccParallel::DefaultBlockSize;
	std::vector<size_t> offsets((source.count + blockSize - 1) / blockSize + 1, 0);
	size_t*             offsetData = offsets.data();
	ccParallel::ForBlocks(
	    source.count,
	    blockSize,
	    [&isKept, offsetData, blockSize](size_t begin, size_t end)
	    {
		    size_t n = 0;
		    for (size_t l = begin; l < end; ++l)
		    {
			    n += (isKept(l) ? 1 : 0);
		    }
		    offsetData[begin / blockSize + 1] = n;
	    },
	    mode);
	for (size_t b = 1; b < offsets.size(); ++b)
	{
		offsets[b] += offsets[b - 1];
	}

	kept.resize(offsets.back());
	unsigned* out = kept.data();
	ccParallel::ForBlocks(
	    source.count,
	    blockSize,
	    [&isKept, offsetData, blockSize, out](size_t begin, size_t end)
	    {
		    size_t o = offsetData[begin / blockSize];
		    for (size_t l = begin; l < end; ++l)
		    {
			    if (isKept(l))
			    {
				    out[o++] = static_cast<unsigned>(l);
			    }
		    }
	    },
	    mode);
}

void ccMeshBufferFill::FillKeptTriangles(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, unsigned* dst, ccParallel::Mode mode)
{
	if (dst && !kept.empty())
	{
		ByRange::KeptTriangles(mesh, kept, layout, mode)(dst, 0, kept.size());
	}
}

void ccMeshBufferFill::FillKeptWire(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, unsigned* dst, ccParallel::Mode mode)
{
	if (dst && !kept.empty())
	{
		ByRange::KeptWire(mesh, kept, layout, mode)(dst, 0, kept.size());
	}
}

ccGLRangeFill ccMeshBufferFill::ByRange::ExpandedPositions(const ccMesh& parent, const ccPointCloud& cloud, ccParallel::Mode mode)
{
	const ccMesh*       mesh = &parent;
	const ccPointCloud* c    = &cloud;
	return ccGLRangeFill::Of<ExpandedPositionUnit>([mesh, c, mode](ExpandedPositionUnit* dst, size_t first, size_t count)
	                                               { ExpandedPositionsRange(*mesh, *c, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::ExpandedRGBA(const ccMesh& parent, const ccPointCloud& cloud, ccParallel::Mode mode)
{
	const ccMesh*       mesh = &parent;
	const ccPointCloud* c    = &cloud;
	return ccGLRangeFill::Of<ExpandedRGBAUnit>([mesh, c, mode](ExpandedRGBAUnit* dst, size_t first, size_t count)
	                                           { ExpandedRGBARange(*mesh, *c, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::SFColors(const ccMesh* parent, const ccPointCloud& cloud, const ccScalarField& sf, ccParallel::Mode mode)
{
	static_cast<void>(cloud); // the indexed set reads the SF only (one value per cloud vertex)
	const ccScalarField* field = &sf;
	if (parent)
	{
		return ccGLRangeFill::Of<SFColorExpandedUnit>([parent, field, mode](SFColorExpandedUnit* dst, size_t first, size_t count)
		                                              { SFColorsRange(parent, *field, first, count, dst, mode); });
	}
	return ccGLRangeFill::Of<SFColorIndexedUnit>([field, mode](SFColorIndexedUnit* dst, size_t first, size_t count)
	                                             { SFColorsRange(nullptr, *field, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::VertexNormalIndexes(const ccMesh* parent, const ccPointCloud& cloud, ccParallel::Mode mode)
{
	const ccPointCloud* c = &cloud;
	if (parent)
	{
		return ccGLRangeFill::Of<NormalCodeExpandedUnit>([parent, c, mode](NormalCodeExpandedUnit* dst, size_t first, size_t count)
		                                                 { VertexNormalIndexesRange(parent, *c, first, count, dst, mode); });
	}
	return ccGLRangeFill::Of<NormalCodeIndexedUnit>([c, mode](NormalCodeIndexedUnit* dst, size_t first, size_t count)
	                                                { VertexNormalIndexesRange(nullptr, *c, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::VertexNormalVectors(const ccPointCloud& cloud, ccParallel::Mode mode)
{
	const ccPointCloud* c = &cloud;
	return ccGLRangeFill::Of<NormalVectorUnit>([c, mode](NormalVectorUnit* dst, size_t first, size_t count) { VertexNormalVectorsRange(*c, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::TriNormalIndexes(const ccMesh& parent, ccParallel::Mode mode)
{
	const ccMesh* mesh = &parent;
	return ccGLRangeFill::Of<NormalCodeExpandedUnit>([mesh, mode](NormalCodeExpandedUnit* dst, size_t first, size_t count)
	                                                 { TriNormalIndexesRange(*mesh, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::TexCoords(const ccMesh& parent, ccParallel::Mode mode)
{
	const ccMesh* mesh = &parent;
	return ccGLRangeFill::Of<TexCoordUnit>([mesh, mode](TexCoordUnit* dst, size_t first, size_t count) { TexCoordsRange(*mesh, first, count, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::SubMeshTriangles(const ccSubMesh& sub, Layout layout, ccParallel::Mode mode)
{
	const ccSubMesh* s = &sub;
	return ccGLRangeFill::Of<TriangleIndexUnit>([s, layout, mode](TriangleIndexUnit* dst, size_t first, size_t count)
	                                            { FillTrianglesOf(Resolve(*s), first, count, AllLocal{}, layout, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::Wire(const ccGenericMesh& mesh, Layout layout, ccParallel::Mode mode)
{
	const ccGenericMesh* m = &mesh;
	return ccGLRangeFill::Of<WireUnit>([m, layout, mode](WireUnit* dst, size_t first, size_t count)
	                                   { FillWireOf(Resolve(*m), first, count, AllLocal{}, layout, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::KeptTriangles(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, ccParallel::Mode mode)
{
	const ccGenericMesh*         m    = &mesh;
	const std::vector<unsigned>* list = &kept;
	return ccGLRangeFill::Of<TriangleIndexUnit>([m, list, layout, mode](TriangleIndexUnit* dst, size_t first, size_t count)
	                                            { FillTrianglesOf(Resolve(*m), first, count, KeptLocal{list->data()}, layout, dst, mode); });
}

ccGLRangeFill ccMeshBufferFill::ByRange::KeptWire(const ccGenericMesh& mesh, const std::vector<unsigned>& kept, Layout layout, ccParallel::Mode mode)
{
	const ccGenericMesh*         m    = &mesh;
	const std::vector<unsigned>* list = &kept;
	return ccGLRangeFill::Of<WireUnit>([m, list, layout, mode](WireUnit* dst, size_t first, size_t count)
	                                   { FillWireOf(Resolve(*m), first, count, KeptLocal{list->data()}, layout, dst, mode); });
}

void ccMeshBufferFill::StrideTriangles(std::size_t sourceCount, const std::vector<unsigned>* source, unsigned step, std::vector<unsigned>& out)
{
	const std::size_t n     = std::max(step, 1u);
	const std::size_t count = source ? std::min(sourceCount, source->size()) : sourceCount;
	// ceil(count / n) entries; entry e is source entry e * n (at most count - 1: no product wraps)
	const std::size_t size = (count == 0) ? 0 : (count - 1) / n + 1;
	out.clear();
	out.resize(size);
	for (std::size_t e = 0; e < size; ++e)
	{
		out[e] = source ? (*source)[e * n] : static_cast<unsigned>(e * n);
	}
}

void ccMeshBufferFill::MaterialRuns(const ccGenericMesh& mesh, const std::vector<unsigned>* sequence, std::vector<Run>& runs, ccParallel::Mode mode)
{
	runs.clear();
	const TriangleSource source = Resolve(mesh);
	const size_t         count  = sequence ? sequence->size() : source.count;
	if (count == 0)
	{
		return;
	}

	// the table of the ccMesh that holds the triangles (the shared pointer stays on this thread)
	const ccMesh::triangleMaterialIndexesSet::Shared table      = source.parent ? source.parent->getTriangleMtlIndexesTable() : nullptr;
	const int*                                       indexes    = table ? table->data() : nullptr;
	const size_t                                     indexCount = table ? table->size() : 0;
	const unsigned*                                  entries    = sequence ? sequence->data() : nullptr;

	// the material index at position i of the sequence (-1: no entry)
	const auto materialAt = [&source, entries, indexes, indexCount](size_t i) -> int
	{
		const size_t l = entries ? entries[i] : i;
		if (l >= source.count)
		{
			return -1;
		}
		const unsigned g = source.global(l);
		return g < indexCount ? indexes[g] : -1;
	};
	// whether a run starts at position i (the first position, or a new material index)
	const auto startsRun = [&materialAt](size_t i)
	{
		return i == 0 || materialAt(i) != materialAt(i - 1);
	};

	// pass 1: the run starts of each block, a prefix sum (the write offset of each block)
	const size_t        blockSize = ccParallel::DefaultBlockSize;
	std::vector<size_t> offsets((count + blockSize - 1) / blockSize + 1, 0);
	size_t*             offsetData = offsets.data();
	ccParallel::ForBlocks(
	    count,
	    blockSize,
	    [&startsRun, offsetData, blockSize](size_t begin, size_t end)
	    {
		    size_t n = 0;
		    for (size_t i = begin; i < end; ++i)
		    {
			    n += (startsRun(i) ? 1 : 0);
		    }
		    offsetData[begin / blockSize + 1] = n;
	    },
	    mode);
	for (size_t b = 1; b < offsets.size(); ++b)
	{
		offsets[b] += offsets[b - 1];
	}

	// pass 2: the start and the material of each run, then its count (up to the next start)
	runs.resize(offsets.back());
	Run* out = runs.data();
	ccParallel::ForBlocks(
	    count,
	    blockSize,
	    [&startsRun, &materialAt, offsetData, blockSize, out](size_t begin, size_t end)
	    {
		    size_t o = offsetData[begin / blockSize];
		    for (size_t i = begin; i < end; ++i)
		    {
			    if (startsRun(i))
			    {
				    out[o++] = Run{static_cast<unsigned>(i), 0u, materialAt(i)};
			    }
		    }
	    },
	    mode);
	const size_t runCount = runs.size();
	ccParallel::ForBlocks(
	    runCount,
	    blockSize,
	    [out, runCount, count](size_t begin, size_t end)
	    {
		    for (size_t r = begin; r < end; ++r)
		    {
			    const size_t next = (r + 1 < runCount) ? out[r + 1].first : count;
			    out[r].count      = static_cast<unsigned>(next - out[r].first);
		    }
	    },
	    mode);
}

void ccMeshBufferFill::RunCuts::set(const ccBlockBoxes::Selection& blocks, std::size_t blockSize, std::size_t sequenceTriangles, unsigned entries)
{
	try
	{
		// positive, ascending, not overlapping (MergeVisible); the storage of the last set is reused
		blocks.ranges(blockSize, sequenceTriangles, m_ranges);
		sizeCallArrays(entries);
	}
	catch (const std::bad_alloc&)
	{
		m_ranges.clear();
		throw;
	}
}

void ccMeshBufferFill::RunCuts::set(const std::vector<ccBlockBoxes::Range>& ranges, unsigned entries)
{
	try
	{
		m_ranges.clear();
		for (const ccBlockBoxes::Range& range : ranges)
		{
			// the part of the range in [0, the largest GLint)
			const std::int64_t first = std::max<std::int64_t>(range.first, 0);
			const std::int64_t end   = std::min<std::int64_t>(static_cast<std::int64_t>(range.first) + std::max<GLsizei>(range.count, 0),
                                                         std::numeric_limits<GLint>::max());
			if (first < end)
			{
				m_ranges.push_back(ccBlockBoxes::Range{static_cast<GLint>(first), static_cast<GLsizei>(end - first)});
			}
		}
		sizeCallArrays(entries);
	}
	catch (const std::bad_alloc&)
	{
		m_ranges.clear();
		throw;
	}
}

void ccMeshBufferFill::RunCuts::sizeCallArrays(unsigned entries)
{
	m_entries = entries;
	// a resize within the capacity allocates nothing
	m_counts.resize(m_ranges.size());
	m_firsts.resize(m_ranges.size());
	m_offsets.resize(m_ranges.size());
}

bool ccMeshBufferFill::MaxVertexIndex(const ccGenericMesh& mesh, unsigned& maxIndex, ccParallel::Mode mode)
{
	const TriangleSource source = Resolve(mesh);
	if (!source.parent)
	{
		return false;
	}

	return MaxOverBlocks(source.count, mode, maxIndex, [source](size_t t, BlockMax& blockMax)
	                     {
		                     const unsigned g = source.global(t);
		                     if (g < source.parentSize)
		                     {
			                     const CCCoreLib::VerticesIndexes* ti = source.parent->getTriangleVertIndexes(g);
			                     blockMax.add(ti->i1);
			                     blockMax.add(ti->i2);
			                     blockMax.add(ti->i3);
		                     } });
}

ccMeshBufferFill::ParentMaxVertex ccMeshBufferFill::MaxParentVertexIndex(const ccMesh& parent, ccParallel::Mode mode)
{
	ParentMaxVertex result;
	result.any = MaxVertexIndex(parent, result.value, mode);
	return result;
}

bool ccMeshBufferFill::MaxGlobalTriangleIndex(const ccSubMesh& sub, unsigned& maxIndex, ccParallel::Mode mode)
{
	const ccSubMesh* subMesh = &sub;
	return MaxOverBlocks(sub.size(), mode, maxIndex, [subMesh](size_t l, BlockMax& blockMax)
	                     { blockMax.add(subMesh->getTriGlobalIndex(static_cast<unsigned>(l))); });
}

ccMeshBufferFill::SourceCheck ccMeshBufferFill::CheckSources(const ccGenericMesh&  mesh,
                                                             const ccPointCloud&   cloud,
                                                             const ccScalarField* sf,
                                                             unsigned              needs,
                                                             unsigned              maxVertexIndex,
                                                             const ParentMaxVertex& parentMax,
                                                             unsigned              maxGlobalTriangle)
{
	const TriangleSource source    = Resolve(mesh);
	const unsigned       cloudSize = cloud.size();

	if (source.count != 0)
	{
		// index ranges
		if (source.sub && (!source.parent || maxGlobalTriangle >= source.parentSize))
		{
			return SourceCheck::SubMeshTriangleOutOfRange;
		}
		if (maxVertexIndex >= cloudSize)
		{
			return SourceCheck::VertexOutOfRange;
		}
	}

	// the expanded set covers every triangle of the parent, also for a draw of a sub-mesh
	if ((needs & NeedExpanded) && source.parentSize != 0)
	{
		if (!parentMax.any || parentMax.value >= cloudSize)
		{
			return SourceCheck::VertexOutOfRange;
		}
	}

	// per-vertex tables: one entry per cloud vertex
	if (needs & NeedRGBA)
	{
		const RGBAColorsTableType::Shared colors = cloud.rgbaColors();
		if (!colors || colors->size() < cloudSize)
		{
			return SourceCheck::ShortColors;
		}
	}
	if (needs & NeedVertexNormals)
	{
		const NormsIndexesTableType::Shared normals = cloud.normals();
		if (!normals || normals->size() < cloudSize)
		{
			return SourceCheck::ShortNormals;
		}
	}
	if (needs & NeedSF)
	{
		if (!sf || sf->size() < cloudSize)
		{
			return SourceCheck::ShortSF;
		}
	}
	if (needs & NeedVisibility)
	{
		// const: a read must not touch the visibility stamp
		if (cloud.getTheVisibilityArray().size() < cloudSize)
		{
			return SourceCheck::ShortVisibility;
		}
	}

	// per-triangle index tables: one entry per triangle of the parent (the expanded set covers the parent)
	if (needs & NeedTriNormals)
	{
		if (!source.parent || source.parent->triNormalIndexesCount() < source.parentSize)
		{
			return SourceCheck::ShortTriNormalIndexes;
		}
	}
	if (needs & NeedTexCoords)
	{
		if (!source.parent || source.parent->texCoordIndexesCount() < source.parentSize)
		{
			return SourceCheck::ShortTexCoordIndexes;
		}
	}

	return SourceCheck::Ok;
}
