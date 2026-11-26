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

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccSubMesh.h>

// Local
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QString>

// System
#include <vector>

//! Helpers shared by the tests of the cached draw (rebuild counts, draws, sub-mesh display state)
namespace CachedDrawTestHelpers
{
	//! Rebuild count of each buffer of the index cache of a mesh or of a sub-mesh, in the order of the kinds
	inline std::vector<unsigned> IndexRebuildCounts(ccGenericMesh& mesh)
	{
		std::vector<unsigned> counts;
		for (unsigned k = static_cast<unsigned>(ccMeshVertexKindCount); k < static_cast<unsigned>(ccMeshBufferKind::Count); ++k)
		{
			counts.push_back(mesh.indexCache().slot(static_cast<ccMeshBufferKind>(k)).rebuildCount());
		}
		return counts;
	}

	//! Rebuild count of each buffer of the vertex cache that a mesh draws from, in the order of the kinds
	/** For a sub-mesh: the vertex cache of its parent. All 0 when there is no vertex cache.
	 **/
	inline std::vector<unsigned> VertexRebuildCounts(ccGenericMesh& mesh)
	{
		std::vector<unsigned> counts;
		ccMeshVertexCache*    vertexCache = mesh.vertexCacheForDraw();
		for (unsigned k = 0; k < static_cast<unsigned>(ccMeshVertexKindCount); ++k)
		{
			counts.push_back(vertexCache ? vertexCache->slot(static_cast<ccMeshBufferKind>(k)).rebuildCount() : 0u);
		}
		return counts;
	}

	//! Rebuild count of each buffer that a mesh draws from (vertex kinds, then index kinds), one entry per kind
	inline std::vector<unsigned> RebuildCounts(ccGenericMesh& mesh)
	{
		std::vector<unsigned>       counts  = VertexRebuildCounts(mesh);
		const std::vector<unsigned> indexes = IndexRebuildCounts(mesh);
		counts.insert(counts.end(), indexes.begin(), indexes.end());
		return counts;
	}

	//! Sum of the rebuild counts
	inline unsigned Total(const std::vector<unsigned>& counts)
	{
		unsigned total = 0;
		for (unsigned count : counts)
		{
			total += count;
		}
		return total;
	}

	//! Draws one entity with the GPU caches switched on or off
	inline QImage Render(GLTestHarness& h, ccHObject& entity, bool cacheEnabled)
	{
		ccGenericMesh::SetGLCacheEnabled(cacheEnabled);
		return h.render(entity);
	}

	//! Number of pixels that differ between two images of the same size
	inline int DifferingPixels(const QImage& a, const QImage& b)
	{
		int differing = 0;
		for (int y = 0; y < a.height(); ++y)
		{
			for (int x = 0; x < a.width(); ++x)
			{
				if (a.pixel(x, y) != b.pixel(x, y))
				{
					++differing;
				}
			}
		}
		return differing;
	}

	//! Gives the sub-mesh the display state that 'applyMode' gave to its parent
	/** The clip planes and the GL transformation of the parent are not copied.
	 **/
	inline void ShowLikeParent(ccSubMesh& sub, const ccMesh& parent)
	{
		sub.setEnabled(true);
		sub.setVisible(true);
		sub.showColors(parent.colorsShown());
		sub.showSF(parent.sfShown());
		sub.showNormals(parent.normalsShown()); // also sets the per-triangle flag
		sub.showTriNorms(parent.triNormsShown());
		sub.showMaterials(parent.materialsShown());
		sub.showWired(parent.isShownAsWire());
		sub.enableStippling(parent.stipplingEnabled());
		sub.setTempColor(parent.getTempColor(), parent.isColorOverridden());
		sub.setName(QString()); // no PNG file
	}

	//! Sets the mode on the parent and on the sub-mesh
	inline bool ApplyModeToBoth(MeshFixtures::Grid& grid, ccSubMesh& sub, CC_DRAW_CONTEXT& ctx, Mode mode, bool wire = false)
	{
		if (!applyMode(*grid.mesh, ctx, mode))
		{
			return false;
		}
		grid.mesh->setName(QString()); // no PNG file
		if (wire)
		{
			grid.mesh->showWired(true);
		}
		ShowLikeParent(sub, *grid.mesh);
		return true;
	}
} // namespace CachedDrawTestHelpers
