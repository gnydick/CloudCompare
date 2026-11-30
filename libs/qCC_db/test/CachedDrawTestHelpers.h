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
#include <ccBBox.h>
#include <ccGLBufferSlot.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccLog.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccSubMesh.h>

// Local
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QMetaType>
#include <QString>

// System
#include <algorithm>
#include <cmath>
#include <memory>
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

	//! Sets the context so that drawMeOnly draws one point in 'decimStep' (level 0 of an LOD pass, no index map)
	/** decimStep = ceil(count / minLODPointCount). The second stereo pass never asks for an index map,
	    so the step is the same whatever the state of the LOD structure (its build starts on the first draw).
	**/
	inline void SetDecimation(CC_DRAW_CONTEXT& ctx, unsigned count, unsigned decimStep)
	{
		ctx.drawingFlags |= CC_LOD_ACTIVATED;
		ctx.decimateCloudOnMove = true;
		ctx.currentLODLevel     = 0;
		ctx.stereoPassIndex     = 1;
		// the smallest value that gives the step: count / minLOD lands in (decimStep - 1, decimStep]
		ctx.minLODPointCount = (count + decimStep - 1) / decimStep;
		while (static_cast<unsigned>(std::ceil(static_cast<float>(count) / ctx.minLODPointCount)) > decimStep)
		{
			++ctx.minLODPointCount;
		}
	}

	//! Counts the warnings whose text starts with a given prefix, while it lives (it is the ccLog instance then)
	class WarningCounter : public ccLog
	{
	  public:
		explicit WarningCounter(const QString& prefix)
		    : m_prefix(prefix)
		{
			ccLog::RegisterInstance(this);
		}
		~WarningCounter() override
		{
			ccLog::RegisterInstance(nullptr);
		}

		void logMessage(const Message& message) override
		{
			if ((message.level & 7) == LOG_WARNING && message.text.startsWith(m_prefix))
			{
				++count;
			}
		}

		int count = 0;

	  private:
		QString m_prefix;
	};

	//! Records every message of the log (level and text), while it lives (it is the ccLog instance then)
	/** The verbosity level of ccLog still filters the messages below it. **/
	class LogRecorder : public ccLog
	{
	  public:
		struct Entry
		{
			int     level = LOG_VERBOSE;
			QString text;
		};

		LogRecorder()
		{
			ccLog::RegisterInstance(this);
		}
		~LogRecorder() override
		{
			ccLog::RegisterInstance(nullptr);
		}

		void logMessage(const Message& message) override
		{
			entries.push_back({message.level & 7, message.text});
		}

		//! Number of messages of a level
		int countLevel(int level) const
		{
			return static_cast<int>(std::count_if(entries.begin(), entries.end(), [level](const Entry& e) { return e.level == level; }));
		}

		//! Number of messages whose text starts with a prefix (any level)
		int countPrefix(const QString& prefix) const
		{
			return static_cast<int>(std::count_if(entries.begin(), entries.end(), [&prefix](const Entry& e) { return e.text.startsWith(prefix); }));
		}

		std::vector<Entry> entries;
	};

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

	//! Buffer layout and wire state of a mesh that shows its SF
	enum class SFShape
	{
		Indexed,      //!< the SF on the indexed layout
		Expanded,     //!< the SF with the per-triangle normals (light on): the expanded layout
		WireIndexed,  //!< the SF as a wire, indexed layout
		WireExpanded, //!< the SF as a wire, with the per-triangle normals
	};

	//! Whether a shape is on the expanded layout
	inline bool IsExpanded(SFShape shape)
	{
		return shape == SFShape::Expanded || shape == SFShape::WireExpanded;
	}

	//! Whether a shape is a wire
	inline bool IsWire(SFShape shape)
	{
		return shape == SFShape::WireIndexed || shape == SFShape::WireExpanded;
	}

	//! The index kind that keeps only the triangles with no hidden SF value, for a shape
	inline ccMeshBufferKind SFIndexKind(SFShape shape)
	{
		switch (shape)
		{
		case SFShape::Indexed:
			return ccMeshBufferKind::TrianglesIndexedSF;
		case SFShape::Expanded:
			return ccMeshBufferKind::TrianglesExpandedSF;
		case SFShape::WireIndexed:
			return ccMeshBufferKind::WireIndexedSF;
		case SFShape::WireExpanded:
			return ccMeshBufferKind::WireExpandedSF;
		}
		return ccMeshBufferKind::TrianglesIndexedSF;
	}

	//! Sets the display state of the mesh for a shape (the SF shown, no PNG file)
	inline bool ApplySFShape(ccMesh& mesh, CC_DRAW_CONTEXT& ctx, SFShape shape)
	{
		if (!applyMode(mesh, ctx, IsExpanded(shape) ? Mode::TriNormals : Mode::SF))
		{
			return false;
		}
		mesh.showSF(true);
		mesh.showWired(IsWire(shape));
		mesh.setName(QString());
		return mesh.cacheLayout() == (IsExpanded(shape) ? ccMeshBufferFill::Layout::Expanded : ccMeshBufferFill::Layout::Indexed);
	}

	//! A fixed box around the drawn entity: the view of GLTestHarness::render does not follow the entity
	/** The entity is a child with no dependency: the frame never deletes it.
	    Destroy the frame before the entity.
	**/
	class FixedFrame : public ccHObject
	{
	  public:
		FixedFrame(ccHObject& entity, const ccBBox& box)
		    : ccHObject(QString()) // no name: no PNG file
		    , m_box(box)
		{
			addChild(&entity, DP_NONE);
		}

		~FixedFrame() override
		{
			detachAllChildren();
		}

		ccBBox getOwnBB(bool /*withGLFeatures*/ = false) override
		{
			return m_box;
		}

	  private:
		ccBBox m_box;
	};

	//! A box twice as large as 'box' around its center (in Z: at least 10 units on each side)
	inline ccBBox FrameAround(const ccBBox& box)
	{
		const CCVector3 center = box.getCenter();
		CCVector3       half   = box.getDiagVec() / 2;
		half.x                 = std::max(half.x * 2, static_cast<PointCoordinateType>(1));
		half.y                 = std::max(half.y * 2, static_cast<PointCoordinateType>(1));
		half.z                 = std::max(half.z * 5, static_cast<PointCoordinateType>(10));
		return ccBBox(center - half, center + half, true);
	}

	//! Number of pixels that are drawn in one image and blank in the other (the coverage differs)
	/** A pixel is blank when it equals the pixel of GLTestHarness::BlankImage (every channel).
	 **/
	inline int DifferingCoverage(const QImage& a, const QImage& b)
	{
		const QImage blank     = GLTestHarness::BlankImage();
		int          differing = 0;
		for (int y = 0; y < a.height(); ++y)
		{
			for (int x = 0; x < a.width(); ++x)
			{
				const bool aDrawn = (a.pixel(x, y) != blank.pixel(x, y));
				const bool bDrawn = (b.pixel(x, y) != blank.pixel(x, y));
				if (aDrawn != bDrawn)
				{
					++differing;
				}
			}
		}
		return differing;
	}

	//! A mesh on the same cloud with only the triangles whose 3 vertices have a color of the SF (same order)
	/** It also gets the per-triangle normals of the source mesh. The kept test is written here again,
	    apart from the code of the caches: it is the reference of the filter.
	    \return null if an allocation fails
	**/
	inline std::unique_ptr<ccMesh> KeptTrianglesMesh(ccGenericMesh& source, const ccScalarField& sf)
	{
		std::unique_ptr<ccMesh> kept = std::make_unique<ccMesh>(source.getAssociatedCloud());
		kept->setName(QString()); // no PNG file
		std::vector<unsigned> triangles;
		for (unsigned t = 0; t < source.size(); ++t)
		{
			const CCCoreLib::VerticesIndexes* tri = source.getTriangleVertIndexes(t);
			if (sf.getValueColor(tri->i1) && sf.getValueColor(tri->i2) && sf.getValueColor(tri->i3))
			{
				triangles.push_back(t);
			}
		}
		if (triangles.empty() || !kept->reserve(triangles.size()))
		{
			return nullptr;
		}
		for (unsigned t : triangles)
		{
			const CCCoreLib::VerticesIndexes* tri = source.getTriangleVertIndexes(t);
			kept->addTriangle(tri->i1, tri->i2, tri->i3);
		}
		if (source.hasTriNormals())
		{
			kept->setTriNormsTable(source.getTriNormsTable());
			if (!kept->reservePerTriangleNormalIndexes())
			{
				return nullptr;
			}
			for (unsigned t : triangles)
			{
				int i1 = -1;
				int i2 = -1;
				int i3 = -1;
				source.getTriangleNormalIndexes(t, i1, i2, i3);
				kept->addTriangleNormalIndexes(i1, i2, i3);
			}
		}
		return kept;
	}

	//! Split check of a lit cached image of a mesh with hidden SF values (owner ruling of 2026-11-26)
	/** The glBegin path and the shader light a mesh differently, so the image is checked in two parts:
	    - coverage: the drawn pixels are those of the glBegin image;
	    - colors: every pixel equals the shader image of a mesh made of the kept triangles only.
	    The kept mesh shows the same SF with grey display on: no hidden value, so no filter and the shader path.
	    Grey changes no drawn color (each vertex of a kept triangle is in the display range). The grey state is restored.
	    \param drawn the mesh of the cached image (its own box is the view of the reference)
	    \param apply sets the display state of the kept mesh, the same as the drawn mesh
	    \return empty when both parts hold, else the failure
	**/
	template <class Apply>
	QString LitSplitCheck(GLTestHarness& h, const QImage& cached, const QImage& glBeginRef, ccGenericMesh& drawn, ccScalarField& sf, Apply apply)
	{
		const int pixelCount = cached.width() * cached.height();
		const int coverage   = DifferingCoverage(cached, glBeginRef);
		if (coverage != 0)
		{
			return QString("coverage: %1 of %2 pixels differ from the glBegin image").arg(coverage).arg(pixelCount);
		}

		std::unique_ptr<ccMesh> kept = KeptTrianglesMesh(drawn, sf);
		if (!kept || !apply(*kept))
		{
			return QString("the kept mesh cannot be made");
		}
		ccPointCloud* cloud = static_cast<ccPointCloud*>(kept->getAssociatedCloud());

		const bool grey = sf.areNaNValuesShownInGrey();
		sf.showNaNValuesInGrey(true);
		bool                    filtered = true;
		ccGenericMesh::DrawPath path     = ccGenericMesh::DrawPath::None;
		QImage                  ref;
		{
			FixedFrame frame(*kept, drawn.getOwnBB());
			filtered = kept->evaluateDisplayFlags(h.context(), *cloud, false).filterHiddenSF;
			ref      = Render(h, frame, false);
			path     = kept->lastDrawPath();
		}
		sf.showNaNValuesInGrey(grey);

		if (filtered || path != ccGenericMesh::DrawPath::PerFrameShader)
		{
			return QString("the kept mesh is not drawn on the shader path with no filter");
		}
		const int colors = DifferingPixels(cached, ref);
		if (colors != 0)
		{
			return QString("colors: %1 of %2 pixels differ from the shader image of the kept triangles").arg(colors).arg(pixelCount);
		}
		return QString();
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

Q_DECLARE_METATYPE(CachedDrawTestHelpers::SFShape)
Q_DECLARE_METATYPE(MeshFixtures::SFHiding)
