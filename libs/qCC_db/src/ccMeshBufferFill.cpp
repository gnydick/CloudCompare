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
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"
#include "../include/ccSubMesh.h"

// System
#include <cstring>
#include <vector>

static_assert(sizeof(PointCoordinateType) == sizeof(float), "the position buffer holds floats");
static_assert(sizeof(CCVector3) == 3 * sizeof(PointCoordinateType), "a point is 3 coordinates");
static_assert(sizeof(ccColor::Rgba) == 4 * sizeof(ColorCompType), "an RGBA color is 4 components");
static_assert(sizeof(ccColor::Rgb) == 3 * sizeof(ColorCompType), "an RGB color is 3 components");

namespace
{
	using ccParallel::Mode;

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
} // namespace

void ccMeshBufferFill::FillExpandedPositions(const ccMesh& parent, const ccPointCloud& cloud, PointCoordinateType* dst, ccParallel::Mode mode)
{
	const size_t triCount = parent.size();
	if (!dst || triCount == 0)
	{
		return;
	}
	if (cloud.size() == 0)
	{
		FillZero(dst, triCount * 9);
		return;
	}

	const ccMesh*    mesh   = &parent;
	const CCVector3* points = cloud.getPoint(0); // one contiguous array

	ForEach(triCount, mode, [mesh, points, dst](size_t t)
	        {
		        const CCCoreLib::VerticesIndexes* ti = mesh->getTriangleVertIndexes(static_cast<unsigned>(t));
		        CCVector3*                        out = reinterpret_cast<CCVector3*>(dst + t * 9);
		        out[0]                                = points[ti->i1];
		        out[1]                                = points[ti->i2];
		        out[2]                                = points[ti->i3]; });
}

void ccMeshBufferFill::FillExpandedRGBA(const ccMesh& parent, const ccPointCloud& cloud, ColorCompType* dst, ccParallel::Mode mode)
{
	const size_t triCount = parent.size();
	if (!dst || triCount == 0)
	{
		return;
	}
	const RGBAColorsTableType::Shared table = cloud.rgbaColors(); // stays on this thread
	if (!table || table->empty())
	{
		FillZero(dst, triCount * 12);
		return;
	}

	const ccMesh*        mesh   = &parent;
	const ccColor::Rgba* colors = table->data();

	ForEach(triCount, mode, [mesh, colors, dst](size_t t)
	        {
		        const CCCoreLib::VerticesIndexes* ti  = mesh->getTriangleVertIndexes(static_cast<unsigned>(t));
		        ColorCompType*                    out = dst + t * 12;
		        std::memcpy(out, colors[ti->i1].rgba, 4 * sizeof(ColorCompType));
		        std::memcpy(out + 4, colors[ti->i2].rgba, 4 * sizeof(ColorCompType));
		        std::memcpy(out + 8, colors[ti->i3].rgba, 4 * sizeof(ColorCompType)); });
}

void ccMeshBufferFill::FillSFColors(const ccMesh* parent, const ccPointCloud& cloud, const ccScalarField& sf, ColorCompType* dst, ccParallel::Mode mode)
{
	const size_t entryCount = parent ? static_cast<size_t>(parent->size()) * 3 : cloud.size();
	if (!dst || entryCount == 0)
	{
		return;
	}
	const ccScalarField* field = &sf;
	if (!field->getColorScale())
	{
		// no scale: no value has a color
		for (size_t e = 0; e < entryCount; ++e)
		{
			std::memcpy(dst + e * 3, ccColor::lightGreyRGB.rgb, 3 * sizeof(ColorCompType));
		}
		return;
	}

	if (parent)
	{
		ForEach(parent->size(), mode, [parent, field, dst](size_t t)
		        {
			        const CCCoreLib::VerticesIndexes* ti  = parent->getTriangleVertIndexes(static_cast<unsigned>(t));
			        ColorCompType*                    out = dst + t * 9;
			        CopySFColor(field, ti->i1, out);
			        CopySFColor(field, ti->i2, out + 3);
			        CopySFColor(field, ti->i3, out + 6); });
	}
	else
	{
		ForEach(entryCount, mode, [field, dst](size_t i)
		        { CopySFColor(field, static_cast<unsigned>(i), dst + i * 3); });
	}
}

void ccMeshBufferFill::FillVertexNormalIndexes(const ccMesh* parent, const ccPointCloud& cloud, float* dst, ccParallel::Mode mode)
{
	const size_t entryCount = parent ? static_cast<size_t>(parent->size()) * 3 : cloud.size();
	if (!dst || entryCount == 0)
	{
		return;
	}
	const NormsIndexesTableType::Shared table = cloud.normals(); // stays on this thread
	if (!table || table->empty())
	{
		FillZero(dst, entryCount);
		return;
	}

	const CompressedNormType* codes = table->data();

	if (parent)
	{
		ForEach(parent->size(), mode, [parent, codes, dst](size_t t)
		        {
			        const CCCoreLib::VerticesIndexes* ti  = parent->getTriangleVertIndexes(static_cast<unsigned>(t));
			        float*                            out = dst + t * 3;
			        out[0]                                = static_cast<float>(codes[ti->i1]);
			        out[1]                                = static_cast<float>(codes[ti->i2]);
			        out[2]                                = static_cast<float>(codes[ti->i3]); });
	}
	else
	{
		ForEach(entryCount, mode, [codes, dst](size_t i)
		        { dst[i] = static_cast<float>(codes[i]); });
	}
}

void ccMeshBufferFill::FillTriNormalIndexes(const ccMesh& parent, float* dst, ccParallel::Mode mode)
{
	const size_t triCount = parent.size();
	if (!dst || triCount == 0)
	{
		return;
	}

	const NormsIndexesTableType::Shared table      = parent.getTriNormsTable(); // stays on this thread
	const CompressedNormType*           codes      = table ? table->data() : nullptr;
	const size_t                        codeCount  = table ? table->size() : 0;
	const size_t                        indexCount = parent.triNormalIndexesCount();
	const ccMesh*                       mesh       = &parent;

	ForEach(triCount, mode, [mesh, codes, codeCount, indexCount, dst](size_t t)
	        {
		        float* out = dst + t * 3;
		        int    index[3]{-1, -1, -1};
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

void ccMeshBufferFill::FillTexCoords(const ccMesh& parent, float* dst, ccParallel::Mode mode)
{
	const size_t triCount = parent.size();
	if (!dst || triCount == 0)
	{
		return;
	}

	const TextureCoordsContainer::Shared table      = parent.getTexCoordinatesTable(); // stays on this thread
	const TexCoords2D*                   coords     = table ? table->data() : nullptr;
	const size_t                         coordCount = table ? table->size() : 0;
	const size_t                         indexCount = parent.texCoordIndexesCount();
	const ccMesh*                        mesh       = &parent;

	ForEach(triCount, mode, [mesh, coords, coordCount, indexCount, dst](size_t t)
	        {
		        float* out = dst + t * 6;
		        int    index[3]{-1, -1, -1};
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

void ccMeshBufferFill::FillSubMeshTriangles(const ccSubMesh& sub, Layout layout, unsigned* dst, ccParallel::Mode mode)
{
	const TriangleSource source = Resolve(sub);
	if (!dst || source.count == 0)
	{
		return;
	}

	if (layout == Layout::Expanded)
	{
		ForEach(source.count, mode, [source, dst](size_t l)
		        {
			        const unsigned g   = source.global(l);
			        unsigned*      out = dst + l * 3;
			        out[0]             = 3 * g;
			        out[1]             = 3 * g + 1;
			        out[2]             = 3 * g + 2; });
		return;
	}

	ForEach(source.count, mode, [source, dst](size_t l)
	        {
		        const unsigned g   = source.global(l);
		        unsigned*      out = dst + l * 3;
		        if (g < source.parentSize)
		        {
			        const CCCoreLib::VerticesIndexes* ti = source.parent->getTriangleVertIndexes(g);
			        out[0]                               = ti->i1;
			        out[1]                               = ti->i2;
			        out[2]                               = ti->i3;
		        }
		        else
		        {
			        // no such triangle in the parent (CheckSources reports it): an empty triangle
			        out[0] = out[1] = out[2] = 0;
		        } });
}

void ccMeshBufferFill::FillWire(const ccGenericMesh& mesh, Layout layout, unsigned* dst, ccParallel::Mode mode)
{
	const TriangleSource source = Resolve(mesh);
	if (!dst || source.count == 0)
	{
		return;
	}

	const bool expanded = (layout == Layout::Expanded);

	ForEach(source.count, mode, [source, expanded, dst](size_t t)
	        {
		        const unsigned g = source.global(t);
		        unsigned       corner[3]{0, 0, 0};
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
		        // edges 1-2, 2-3, 3-1
		        unsigned* out = dst + t * 6;
		        out[0]        = corner[0];
		        out[1]        = corner[1];
		        out[2]        = corner[1];
		        out[3]        = corner[2];
		        out[4]        = corner[2];
		        out[5]        = corner[0]; });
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
