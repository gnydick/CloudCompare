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
#include <ccGLDecimStep.h>
#include <ccGLRangeFill.h>
#include <ccMesh.h>
#include <ccMeshBufferFill.h>
#include <ccParallelBlocks.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>
#include <ccSubMesh.h>

// Local
#include "MeshFixtures.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

using ccMeshBufferFill::Layout;
using ccMeshBufferFill::SourceCheck;
using ccParallel::Mode;

namespace
{
	//! Two full blocks and a ragged last block
	constexpr unsigned BigTriangleCount = 65536 * 2 + 5;
	//! Size of the meshes that a test changes
	constexpr unsigned SmallTriangleCount = 50;

	using Bytes = std::vector<unsigned char>;

	//! One row per fill function and layout
	enum class FillKind
	{
		ExpandedPositions,
		ExpandedRGBA,
		SFColorsIndexed,
		SFColorsExpanded,
		VertexNormalIndexesIndexed,
		VertexNormalIndexesExpanded,
		TriNormalIndexes,
		TexCoords,
		SubMeshTrianglesIndexed,
		SubMeshTrianglesExpanded,
		WireMeshIndexed,
		WireMeshExpanded,
		WireSubMeshIndexed,
		WireSubMeshExpanded,
	};

	//! Runs 'fill' on a buffer of 'count' elements that holds 'sentinel' in every byte
	template <class T, class Fn>
	Bytes Filled(size_t count, unsigned char sentinel, Fn&& fill)
	{
		Bytes out(count * sizeof(T), sentinel);
		fill(reinterpret_cast<T*>(out.data()));
		return out;
	}

	//! Runs one fill function on a grid
	Bytes RunFill(FillKind kind, const MeshFixtures::Grid& grid, Mode mode, unsigned char sentinel)
	{
		const ccMesh&        mesh  = *grid.mesh;
		const ccPointCloud&  cloud = *grid.cloud;
		const ccScalarField& sf    = *grid.sf;
		const ccSubMesh&     sub   = *grid.sub;
		const size_t         tris  = mesh.size();
		const size_t         verts = cloud.size();

		switch (kind)
		{
		case FillKind::ExpandedPositions:
			return Filled<PointCoordinateType>(tris * 9, sentinel, [&](PointCoordinateType* dst)
			                                   { ccMeshBufferFill::FillExpandedPositions(mesh, cloud, dst, mode); });
		case FillKind::ExpandedRGBA:
			return Filled<ColorCompType>(tris * 12, sentinel, [&](ColorCompType* dst)
			                             { ccMeshBufferFill::FillExpandedRGBA(mesh, cloud, dst, mode); });
		case FillKind::SFColorsIndexed:
			return Filled<ColorCompType>(verts * 3, sentinel, [&](ColorCompType* dst)
			                             { ccMeshBufferFill::FillSFColors(nullptr, cloud, sf, dst, mode); });
		case FillKind::SFColorsExpanded:
			return Filled<ColorCompType>(tris * 9, sentinel, [&](ColorCompType* dst)
			                             { ccMeshBufferFill::FillSFColors(&mesh, cloud, sf, dst, mode); });
		case FillKind::VertexNormalIndexesIndexed:
			return Filled<float>(verts, sentinel, [&](float* dst)
			                     { ccMeshBufferFill::FillVertexNormalIndexes(nullptr, cloud, dst, mode); });
		case FillKind::VertexNormalIndexesExpanded:
			return Filled<float>(tris * 3, sentinel, [&](float* dst)
			                     { ccMeshBufferFill::FillVertexNormalIndexes(&mesh, cloud, dst, mode); });
		case FillKind::TriNormalIndexes:
			return Filled<float>(tris * 3, sentinel, [&](float* dst)
			                     { ccMeshBufferFill::FillTriNormalIndexes(mesh, dst, mode); });
		case FillKind::TexCoords:
			return Filled<float>(tris * 6, sentinel, [&](float* dst)
			                     { ccMeshBufferFill::FillTexCoords(mesh, dst, mode); });
		case FillKind::SubMeshTrianglesIndexed:
			return Filled<unsigned>(static_cast<size_t>(sub.size()) * 3, sentinel, [&](unsigned* dst)
			                        { ccMeshBufferFill::FillSubMeshTriangles(sub, Layout::Indexed, dst, mode); });
		case FillKind::SubMeshTrianglesExpanded:
			return Filled<unsigned>(static_cast<size_t>(sub.size()) * 3, sentinel, [&](unsigned* dst)
			                        { ccMeshBufferFill::FillSubMeshTriangles(sub, Layout::Expanded, dst, mode); });
		case FillKind::WireMeshIndexed:
			return Filled<unsigned>(tris * 6, sentinel, [&](unsigned* dst)
			                        { ccMeshBufferFill::FillWire(mesh, Layout::Indexed, dst, mode); });
		case FillKind::WireMeshExpanded:
			return Filled<unsigned>(tris * 6, sentinel, [&](unsigned* dst)
			                        { ccMeshBufferFill::FillWire(mesh, Layout::Expanded, dst, mode); });
		case FillKind::WireSubMeshIndexed:
			return Filled<unsigned>(static_cast<size_t>(sub.size()) * 6, sentinel, [&](unsigned* dst)
			                        { ccMeshBufferFill::FillWire(sub, Layout::Indexed, dst, mode); });
		case FillKind::WireSubMeshExpanded:
			return Filled<unsigned>(static_cast<size_t>(sub.size()) * 6, sentinel, [&](unsigned* dst)
			                        { ccMeshBufferFill::FillWire(sub, Layout::Expanded, dst, mode); });
		}
		return {};
	}

	//! One row per fill by ranges (ccMeshBufferFill::ByRange, #305): the fills of FillKind and the fills that FillKind lacks
	enum class RangeKind
	{
		Whole,                //!< the FillKind of the row
		VertexNormalVectors,  //!< FillVertexNormalVectors
		KeptTrianglesIndexed, //!< FillKeptTriangles, every other triangle
		KeptTrianglesExpanded,
		KeptWireIndexed, //!< FillKeptWire, every other triangle
		KeptWireExpanded,
	};

	//! Every other triangle of the mesh (0, 2, 4...): a kept list whose entries are not their own numbers
	std::vector<unsigned> EveryOtherTriangle(const ccMesh& mesh)
	{
		std::vector<unsigned> kept;
		for (unsigned t = 0; t < mesh.size(); t += 2)
		{
			kept.push_back(t);
		}
		return kept;
	}

	//! The whole fill of a row (one call, the whole destination) and its fill by ranges
	struct RangeCase
	{
		Bytes         whole;
		ccGLRangeFill byRange;
	};
	RangeCase MakeRangeCase(RangeKind range, FillKind kind, const MeshFixtures::Grid& grid, const std::vector<unsigned>& kept)
	{
		using namespace ccMeshBufferFill;
		const ccMesh&        mesh  = *grid.mesh;
		const ccPointCloud&  cloud = *grid.cloud;
		const ccScalarField& sf    = *grid.sf;
		const ccSubMesh&     sub   = *grid.sub;
		const Mode           mode  = Mode::Parallel;

		switch (range)
		{
		case RangeKind::VertexNormalVectors:
			return {Filled<PointCoordinateType>(cloud.size() * 3, 0x55, [&](PointCoordinateType* dst) { FillVertexNormalVectors(cloud, dst, mode); }),
			        ByRange::VertexNormalVectors(cloud, mode)};
		case RangeKind::KeptTrianglesIndexed:
		case RangeKind::KeptTrianglesExpanded:
		{
			const Layout layout = (range == RangeKind::KeptTrianglesIndexed ? Layout::Indexed : Layout::Expanded);
			return {Filled<unsigned>(kept.size() * 3, 0x55, [&](unsigned* dst) { FillKeptTriangles(mesh, kept, layout, dst, mode); }),
			        ByRange::KeptTriangles(mesh, kept, layout, mode)};
		}
		case RangeKind::KeptWireIndexed:
		case RangeKind::KeptWireExpanded:
		{
			const Layout layout = (range == RangeKind::KeptWireIndexed ? Layout::Indexed : Layout::Expanded);
			return {Filled<unsigned>(kept.size() * 6, 0x55, [&](unsigned* dst) { FillKeptWire(mesh, kept, layout, dst, mode); }),
			        ByRange::KeptWire(mesh, kept, layout, mode)};
		}
		case RangeKind::Whole:
			break;
		}

		const Bytes whole = RunFill(kind, grid, mode, 0x55);
		switch (kind)
		{
		case FillKind::ExpandedPositions:
			return {whole, ByRange::ExpandedPositions(mesh, cloud, mode)};
		case FillKind::ExpandedRGBA:
			return {whole, ByRange::ExpandedRGBA(mesh, cloud, mode)};
		case FillKind::SFColorsIndexed:
			return {whole, ByRange::SFColors(nullptr, cloud, sf, mode)};
		case FillKind::SFColorsExpanded:
			return {whole, ByRange::SFColors(&mesh, cloud, sf, mode)};
		case FillKind::VertexNormalIndexesIndexed:
			return {whole, ByRange::VertexNormalIndexes(nullptr, cloud, mode)};
		case FillKind::VertexNormalIndexesExpanded:
			return {whole, ByRange::VertexNormalIndexes(&mesh, cloud, mode)};
		case FillKind::TriNormalIndexes:
			return {whole, ByRange::TriNormalIndexes(mesh, mode)};
		case FillKind::TexCoords:
			return {whole, ByRange::TexCoords(mesh, mode)};
		case FillKind::SubMeshTrianglesIndexed:
			return {whole, ByRange::SubMeshTriangles(sub, Layout::Indexed, mode)};
		case FillKind::SubMeshTrianglesExpanded:
			return {whole, ByRange::SubMeshTriangles(sub, Layout::Expanded, mode)};
		case FillKind::WireMeshIndexed:
			return {whole, ByRange::Wire(mesh, Layout::Indexed, mode)};
		case FillKind::WireMeshExpanded:
			return {whole, ByRange::Wire(mesh, Layout::Expanded, mode)};
		case FillKind::WireSubMeshIndexed:
			return {whole, ByRange::Wire(sub, Layout::Indexed, mode)};
		case FillKind::WireSubMeshExpanded:
			return {whole, ByRange::Wire(sub, Layout::Expanded, mode)};
		}
		return {whole, ccGLRangeFill::Of<ccGLUnit<unsigned char, 1>>([](ccGLUnit<unsigned char, 1>*, std::size_t, std::size_t) {})};
	}

	//! A destination of 'bytes' bytes (all 0xAA) filled by ranges of 'pieceUnits' units, in order; 'shift' moves every
	//! range one unit up in the source (a wrong range: the positive control)
	Bytes FilledByRanges(const ccGLRangeFill& fill, std::size_t bytes, std::size_t pieceUnits, bool shift)
	{
		Bytes             out(bytes, 0xAA);
		const std::size_t unit  = fill.unitBytes();
		const std::size_t units = bytes / unit;
		for (std::size_t first = 0; first < units; first += pieceUnits)
		{
			std::size_t count = std::min(pieceUnits, units - first);
			std::size_t from  = first;
			if (shift)
			{
				count = std::min(count, units - first - 1);
				from  = first + 1;
			}
			if (count != 0)
			{
				fill(out.data() + first * unit, from, count);
			}
		}
		return out;
	}

	//! Returns the number of the first element that differs (bit by bit), or -1 when the arrays are equal
	template <class T>
	qint64 FirstMismatch(const std::vector<T>& a, const std::vector<T>& b)
	{
		if (a.size() != b.size())
		{
			return static_cast<qint64>(std::min(a.size(), b.size()));
		}
		for (size_t i = 0; i < a.size(); ++i)
		{
			if (std::memcmp(&a[i], &b[i], sizeof(T)) != 0)
			{
				return static_cast<qint64>(i);
			}
		}
		return -1;
	}

	//! Largest vertex number of a mesh, with a plain scan (-1 for an empty mesh)
	qint64 ScanMaxVertexIndex(const ccMesh& mesh)
	{
		qint64 maxIndex = -1;
		for (unsigned t = 0; t < mesh.size(); ++t)
		{
			const CCCoreLib::VerticesIndexes* ti = mesh.getTriangleVertIndexes(t);
			for (int c = 0; c < 3; ++c)
			{
				maxIndex = std::max<qint64>(maxIndex, ti->i[c]);
			}
		}
		return maxIndex;
	}

	//! Largest vertex number of a sub-mesh, with a plain scan (-1 for an empty sub-mesh)
	qint64 ScanMaxVertexIndex(const ccSubMesh& sub)
	{
		const ccMesh* parent   = sub.getAssociatedMesh();
		qint64        maxIndex = -1;
		for (unsigned l = 0; l < sub.size(); ++l)
		{
			const CCCoreLib::VerticesIndexes* ti = parent->getTriangleVertIndexes(sub.getTriGlobalIndex(l));
			for (int c = 0; c < 3; ++c)
			{
				maxIndex = std::max<qint64>(maxIndex, ti->i[c]);
			}
		}
		return maxIndex;
	}

	//! What a source check row breaks in the complete fixture
	enum class Break
	{
		Nothing,
		ShortRGBA,
		ShortNormals,
		ShortSF,
		NoSF,
		ShortTriNormalIndexes,
		ShortTexCoordIndexes,
		VertexEqualsCloudSize,
		SubMeshTriangleEqualsParentSize,
		ParentShrinksUnderSubMesh,
		ParentVertexOutsideSubMesh,
		ShortVisibility,
		FullVisibility,
	};

	constexpr unsigned AllNeeds = ccMeshBufferFill::NeedRGBA
	                              | ccMeshBufferFill::NeedVertexNormals
	                              | ccMeshBufferFill::NeedSF
	                              | ccMeshBufferFill::NeedTriNormals
	                              | ccMeshBufferFill::NeedTexCoords
	                              | ccMeshBufferFill::NeedExpanded;

	//! Kept triangles of a mesh or a sub-mesh, with a plain serial loop over getValueColor
	std::vector<unsigned> ScanKeptTriangles(const ccGenericMesh& mesh, const ccMesh& parent, const ccSubMesh* sub, const ccScalarField& sf)
	{
		std::vector<unsigned> kept;
		for (unsigned l = 0; l < mesh.size(); ++l)
		{
			const unsigned                    g  = sub ? sub->getTriGlobalIndex(l) : l;
			const CCCoreLib::VerticesIndexes* ti = parent.getTriangleVertIndexes(g);
			if (sf.getValueColor(ti->i1) && sf.getValueColor(ti->i2) && sf.getValueColor(ti->i3))
			{
				kept.push_back(l);
			}
		}
		return kept;
	}

	//! Kept triangles of a mesh or a sub-mesh, with a plain serial loop: the test of the glBegin path, written again here
	/** A null filter is off. The visibility first (each vertex POINT_VISIBLE), then the SF (each vertex has a color).
	 **/
	std::vector<unsigned> ScanKeptTriangles(const ccGenericMesh&                             mesh,
	                                        const ccMesh&                                    parent,
	                                        const ccSubMesh*                                 sub,
	                                        const ccScalarField*                             sf,
	                                        const ccGenericPointCloud::VisibilityTableType* visibility)
	{
		std::vector<unsigned> kept;
		for (unsigned l = 0; l < mesh.size(); ++l)
		{
			const unsigned                    g  = sub ? sub->getTriGlobalIndex(l) : l;
			const CCCoreLib::VerticesIndexes* ti = parent.getTriangleVertIndexes(g);
			if (visibility
			    && ((*visibility)[ti->i1] != CCCoreLib::POINT_VISIBLE || (*visibility)[ti->i2] != CCCoreLib::POINT_VISIBLE
			        || (*visibility)[ti->i3] != CCCoreLib::POINT_VISIBLE))
			{
				continue;
			}
			if (sf && !(sf->getValueColor(ti->i1) && sf->getValueColor(ti->i2) && sf->getValueColor(ti->i3)))
			{
				continue;
			}
			kept.push_back(l);
		}
		return kept;
	}

	//! How a row of keptTrianglesSkipsHiddenVertex hides values
	enum class Hide
	{
		NaNValue,
		BelowStart,
		AboveStop,
		GreyOn,
		EveryVertex
	};

	//! Hides the values of the SF of a grid, as a row asks
	void ApplyHide(Hide hide, MeshFixtures::Grid& grid)
	{
		ccScalarField& sf    = *grid.sf;
		const unsigned count = static_cast<unsigned>(sf.size());
		if (hide == Hide::NaNValue || hide == Hide::GreyOn || hide == Hide::EveryVertex)
		{
			const unsigned step = (hide == Hide::EveryVertex ? 1 : 7);
			for (unsigned v = 0; v < count; v += step)
			{
				sf.setValue(v, std::numeric_limits<ScalarType>::quiet_NaN());
			}
		}
		sf.computeMinAndMax();
		// the values of the first and the last quarter (a grid row holds a run of values: a range cut could hide every triangle)
		// (the values of the vertices of the triangles only: a small grid uses few vertices of its cloud)
		std::vector<ScalarType> sorted;
		for (unsigned t = 0; t < grid.mesh->size(); ++t)
		{
			for (unsigned c = 0; c < 3; ++c)
			{
				const ScalarType value = sf.getValue(grid.mesh->getTriangleVertIndexes(t)->i[c]);
				if (!std::isnan(value))
				{
					sorted.push_back(value);
				}
			}
		}
		std::sort(sorted.begin(), sorted.end());
		if (sorted.empty())
		{
			sorted.push_back(0);
		}
		if (hide == Hide::BelowStart || hide == Hide::GreyOn)
		{
			sf.setMinDisplayed(sorted[sorted.size() / 4]);
		}
		if (hide == Hide::AboveStop)
		{
			sf.setMaxDisplayed(sorted[sorted.size() - 1 - sorted.size() / 4]);
		}
		sf.showNaNValuesInGrey(hide == Hide::GreyOn);
	}

	//! A small mesh, or a sub-mesh of 3 of its triangles, with one hidden triangle
	struct KeptCase
	{
		MeshFixtures::Grid         grid;
		std::unique_ptr<ccSubMesh> sub;
		//! The mesh or the sub-mesh
		const ccGenericMesh* subject = nullptr;

		//! onSubMesh false: a grid of 4 triangles, triangle 1 hidden (vertex 257 is NaN).
		//! onSubMesh true: a grid of 8 triangles, a sub-mesh of the triangles {5, 2, 7}, local triangle 1 hidden (vertex 1 is NaN).
		bool make(bool onSubMesh)
		{
			if (!MeshFixtures::MakeGrid(onSubMesh ? 8 : 4, grid))
			{
				return false;
			}
			const unsigned hiddenVertex = (onSubMesh ? 1 : 257);
			grid.sf->setValue(hiddenVertex, std::numeric_limits<ScalarType>::quiet_NaN());
			grid.sf->computeMinAndMax();
			grid.sf->showNaNValuesInGrey(false);
			if (grid.sf->getValueColor(hiddenVertex) != nullptr)
			{
				return false;
			}
			subject = grid.mesh.get();
			if (onSubMesh)
			{
				sub = std::make_unique<ccSubMesh>(*grid.mesh);
				for (unsigned g : {5u, 2u, 7u})
				{
					if (!sub->addTriangleIndex(g))
					{
						return false;
					}
				}
				subject = sub.get();
			}
			return true;
		}

		//! The vertex numbers of a global triangle
		std::vector<unsigned> vertices(unsigned g) const
		{
			const CCCoreLib::VerticesIndexes* ti = grid.mesh->getTriangleVertIndexes(g);
			return {ti->i1, ti->i2, ti->i3};
		}
	};

	//! The value one past the end of each filled buffer: a fill must not write it
	constexpr unsigned PastEndSentinel = 0xDEADBEEF;

	using Runs = std::vector<ccMeshBufferFill::Run>;

	//! Material runs of a sequence, with a plain serial loop over getTriangleMtlIndex (null sequence: every triangle)
	Runs ScanRuns(const ccGenericMesh& mesh, const std::vector<unsigned>* sequence)
	{
		Runs         runs;
		const size_t count = sequence ? sequence->size() : mesh.size();
		for (size_t i = 0; i < count; ++i)
		{
			const unsigned local    = sequence ? (*sequence)[i] : static_cast<unsigned>(i);
			const int      material = mesh.getTriangleMtlIndex(local);
			if (!runs.empty() && runs.back().material == material)
			{
				++runs.back().count;
			}
			else
			{
				runs.push_back(ccMeshBufferFill::Run{static_cast<unsigned>(i), 1u, material});
			}
		}
		return runs;
	}

	//! How a row of runsEqualBruteForce gives the materials
	enum class MaterialLayout
	{
		Blocks16,   //!< 16 materials, in blocks of triangles
		Alternating, //!< 3 materials, a new one at each triangle
		OneMaterial  //!< 1 material
	};
} // namespace

Q_DECLARE_METATYPE(FillKind)
Q_DECLARE_METATYPE(RangeKind)
Q_DECLARE_METATYPE(Break)
Q_DECLARE_METATYPE(Hide)
Q_DECLARE_METATYPE(ccMeshBufferFill::SourceCheck)
Q_DECLARE_METATYPE(MaterialLayout)
Q_DECLARE_METATYPE(std::vector<ccMeshBufferFill::Run>)
Q_DECLARE_METATYPE(std::vector<ccBlockBoxes::Range>)

class TestMeshBufferFill : public QObject
{
	Q_OBJECT

  private:
	static void AddRangeRows()
	{
		QTest::addColumn<RangeKind>("range");
		QTest::addColumn<FillKind>("kind");
		QTest::addColumn<qulonglong>("pieceUnits");

		const std::pair<const char*, FillKind> whole[] = {
		    {"expanded positions", FillKind::ExpandedPositions},
		    {"expanded RGBA", FillKind::ExpandedRGBA},
		    {"SF colors, indexed", FillKind::SFColorsIndexed},
		    {"SF colors, expanded", FillKind::SFColorsExpanded},
		    {"vertex normal indexes, indexed", FillKind::VertexNormalIndexesIndexed},
		    {"vertex normal indexes, expanded", FillKind::VertexNormalIndexesExpanded},
		    {"triangle normal indexes", FillKind::TriNormalIndexes},
		    {"texture coordinates", FillKind::TexCoords},
		    {"sub-mesh triangles, indexed", FillKind::SubMeshTrianglesIndexed},
		    {"sub-mesh triangles, expanded", FillKind::SubMeshTrianglesExpanded},
		    {"wire, mesh, indexed", FillKind::WireMeshIndexed},
		    {"wire, mesh, expanded", FillKind::WireMeshExpanded},
		    {"wire, sub-mesh, indexed", FillKind::WireSubMeshIndexed},
		    {"wire, sub-mesh, expanded", FillKind::WireSubMeshExpanded},
		};
		const std::pair<const char*, RangeKind> other[] = {
		    {"vertex normal vectors", RangeKind::VertexNormalVectors},
		    {"kept triangles, indexed", RangeKind::KeptTrianglesIndexed},
		    {"kept triangles, expanded", RangeKind::KeptTrianglesExpanded},
		    {"kept wire, indexed", RangeKind::KeptWireIndexed},
		    {"kept wire, expanded", RangeKind::KeptWireExpanded},
		};
		// 7 units: many small ranges; half a block and 3: the ranges cross the blocks of the parallel fill, and the
		// smallest set of the grid (the sub-mesh: a third of the triangles) still has more than one range
		for (qulonglong pieceUnits : {qulonglong(7), qulonglong(ccParallel::DefaultBlockSize / 2 + 3)})
		{
			for (const auto& row : whole)
			{
				QTest::newRow(qPrintable(QString("%1, ranges of %2").arg(row.first).arg(pieceUnits))) << RangeKind::Whole << row.second << pieceUnits;
			}
			for (const auto& row : other)
			{
				QTest::newRow(qPrintable(QString("%1, ranges of %2").arg(row.first).arg(pieceUnits))) << row.second << FillKind::ExpandedPositions << pieceUnits;
			}
		}
	}

	//! Large grid. No test changes it.
	MeshFixtures::Grid m_big;

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, m_big));
		// the last block of every fill is ragged
		QVERIFY(m_big.mesh->size() % ccParallel::DefaultBlockSize != 0);
		QVERIFY(m_big.mesh->size() > 2 * ccParallel::DefaultBlockSize);
	}

	//! The fill by ranges writes the bytes of the whole fill, range by range (rebuild() of 2^32 bytes or more, #305)
	//! The entry of each fill by ranges is the entry of its GL buffer (the plans of ccMeshGLCache and ccPointCloudGLCache)
	/** rebuild() takes no byte count: entries x bytesPerEntry of the fill. The expected sizes are the GL layouts:
	    3 floats per position or normal vector, 4 bytes per RGBA color, 3 per SF color, 1 float per normal code,
	    2 floats per texture coordinate, 1 GL_UNSIGNED_INT per index; 3 entries per triangle of the expanded sets, 3 or 6 per
	    triangle of an index buffer.
	**/
	void rangeFillEntryIsBufferEntry_data()
	{
		QTest::addColumn<RangeKind>("range");
		QTest::addColumn<FillKind>("kind");
		QTest::addColumn<qulonglong>("bytesPerEntry");
		QTest::addColumn<qulonglong>("entriesPerUnit");

		const qulonglong F = sizeof(float);
		const qulonglong U = sizeof(unsigned); // GL_UNSIGNED_INT
		QTest::newRow("expanded positions") << RangeKind::Whole << FillKind::ExpandedPositions << 3 * F << qulonglong(3);
		QTest::newRow("expanded RGBA") << RangeKind::Whole << FillKind::ExpandedRGBA << qulonglong(4) << qulonglong(3);
		QTest::newRow("SF colors, indexed") << RangeKind::Whole << FillKind::SFColorsIndexed << qulonglong(3) << qulonglong(1);
		QTest::newRow("SF colors, expanded") << RangeKind::Whole << FillKind::SFColorsExpanded << qulonglong(3) << qulonglong(3);
		QTest::newRow("vertex normal indexes, indexed") << RangeKind::Whole << FillKind::VertexNormalIndexesIndexed << F << qulonglong(1);
		QTest::newRow("vertex normal indexes, expanded") << RangeKind::Whole << FillKind::VertexNormalIndexesExpanded << F << qulonglong(3);
		QTest::newRow("triangle normal indexes") << RangeKind::Whole << FillKind::TriNormalIndexes << F << qulonglong(3);
		QTest::newRow("texture coordinates") << RangeKind::Whole << FillKind::TexCoords << 2 * F << qulonglong(3);
		QTest::newRow("sub-mesh triangles, indexed") << RangeKind::Whole << FillKind::SubMeshTrianglesIndexed << U << qulonglong(3);
		QTest::newRow("sub-mesh triangles, expanded") << RangeKind::Whole << FillKind::SubMeshTrianglesExpanded << U << qulonglong(3);
		QTest::newRow("wire, mesh, indexed") << RangeKind::Whole << FillKind::WireMeshIndexed << U << qulonglong(6);
		QTest::newRow("wire, sub-mesh, expanded") << RangeKind::Whole << FillKind::WireSubMeshExpanded << U << qulonglong(6);
		QTest::newRow("vertex normal vectors") << RangeKind::VertexNormalVectors << FillKind::ExpandedPositions << 3 * F << qulonglong(1);
		QTest::newRow("kept triangles, indexed") << RangeKind::KeptTrianglesIndexed << FillKind::ExpandedPositions << U << qulonglong(3);
		QTest::newRow("kept wire, expanded") << RangeKind::KeptWireExpanded << FillKind::ExpandedPositions << U << qulonglong(6);
	}
	void rangeFillEntryIsBufferEntry()
	{
		QFETCH(RangeKind, range);
		QFETCH(FillKind, kind);
		QFETCH(qulonglong, bytesPerEntry);
		QFETCH(qulonglong, entriesPerUnit);

		const std::vector<unsigned> kept = EveryOtherTriangle(*m_big.mesh);
		const RangeCase             c    = MakeRangeCase(range, kind, m_big, kept);
		QCOMPARE(qulonglong(c.byRange.bytesPerEntry()), bytesPerEntry);
		QCOMPARE(qulonglong(c.byRange.entriesPerUnit()), entriesPerUnit);
		QCOMPARE(qulonglong(c.byRange.unitBytes()), bytesPerEntry * entriesPerUnit);
		// the whole fill writes whole entries of that size
		QCOMPARE(qulonglong(c.whole.size()) % bytesPerEntry, qulonglong(0));
	}

	void rangeFillEqualsWholeFill_data()
	{
		AddRangeRows();
	}
	void rangeFillEqualsWholeFill()
	{
		QFETCH(RangeKind, range);
		QFETCH(FillKind, kind);
		QFETCH(qulonglong, pieceUnits);

		const std::vector<unsigned> kept = EveryOtherTriangle(*m_big.mesh);
		const RangeCase             c    = MakeRangeCase(range, kind, m_big, kept);
		QVERIFY(!c.whole.empty());
		// the unit of the fill divides the whole destination: the ranges cover it exactly
		QVERIFY(c.byRange.unitBytes() > 0);
		QCOMPARE(c.whole.size() % c.byRange.unitBytes(), std::size_t(0));
		QVERIFY(c.whole.size() / c.byRange.unitBytes() > pieceUnits);

		const Bytes byRanges = FilledByRanges(c.byRange, c.whole.size(), static_cast<std::size_t>(pieceUnits), false);
		QVERIFY(std::memcmp(byRanges.data(), c.whole.data(), c.whole.size()) == 0);

		// positive control: ranges read one unit off differ (the comparison sees a wrong range)
		const Bytes shifted = FilledByRanges(c.byRange, c.whole.size(), static_cast<std::size_t>(pieceUnits), true);
		QVERIFY(std::memcmp(shifted.data(), c.whole.data(), c.whole.size()) != 0);
	}

	void parallelEqualsSerial_data()
	{
		QTest::addColumn<FillKind>("kind");

		QTest::newRow("expanded positions") << FillKind::ExpandedPositions;
		QTest::newRow("expanded RGBA") << FillKind::ExpandedRGBA;
		QTest::newRow("SF colors, indexed") << FillKind::SFColorsIndexed;
		QTest::newRow("SF colors, expanded") << FillKind::SFColorsExpanded;
		QTest::newRow("vertex normal indexes, indexed") << FillKind::VertexNormalIndexesIndexed;
		QTest::newRow("vertex normal indexes, expanded") << FillKind::VertexNormalIndexesExpanded;
		QTest::newRow("triangle normal indexes") << FillKind::TriNormalIndexes;
		QTest::newRow("texture coordinates") << FillKind::TexCoords;
		QTest::newRow("sub-mesh triangles, indexed") << FillKind::SubMeshTrianglesIndexed;
		QTest::newRow("sub-mesh triangles, expanded") << FillKind::SubMeshTrianglesExpanded;
		QTest::newRow("wire, mesh, indexed") << FillKind::WireMeshIndexed;
		QTest::newRow("wire, mesh, expanded") << FillKind::WireMeshExpanded;
		QTest::newRow("wire, sub-mesh, indexed") << FillKind::WireSubMeshIndexed;
		QTest::newRow("wire, sub-mesh, expanded") << FillKind::WireSubMeshExpanded;
	}

	void parallelEqualsSerial()
	{
		QFETCH(FillKind, kind);

		// The two buffers start with different bytes: an entry that a fill skips makes them differ.
		const Bytes parallelOut = RunFill(kind, m_big, Mode::Parallel, 0xAA);
		const Bytes serialOut   = RunFill(kind, m_big, Mode::Serial, 0x55);

		QVERIFY(!serialOut.empty());
		QCOMPARE(parallelOut.size(), serialOut.size());
		QVERIFY(std::memcmp(parallelOut.data(), serialOut.data(), serialOut.size()) == 0);
	}

	//! Each expanded fill gives the array of today's per-frame loop (ccGenericMesh::drawMeOnly, decimStep == 1)
	void expandedEqualsPerFrameReference()
	{
		const ccMesh&        mesh  = *m_big.mesh;
		const ccPointCloud&  cloud = *m_big.cloud;
		const ccScalarField& sf    = *m_big.sf;
		const unsigned       tris  = mesh.size();

		// positions
		{
			std::vector<CCVector3> expected;
			expected.reserve(static_cast<size_t>(tris) * 3);
			for (unsigned t = 0; t < tris; ++t)
			{
				const CCCoreLib::VerticesIndexes* ti = mesh.getTriangleVertIndexes(t);
				expected.push_back(*cloud.getPoint(ti->i1));
				expected.push_back(*cloud.getPoint(ti->i2));
				expected.push_back(*cloud.getPoint(ti->i3));
			}
			std::vector<CCVector3> out(expected.size());
			ccMeshBufferFill::FillExpandedPositions(mesh, cloud, out.data()->u, Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}

		// RGBA colors
		{
			const auto                 rgbaColorsTable = cloud.rgbaColors();
			std::vector<ccColor::Rgba> expected;
			expected.reserve(static_cast<size_t>(tris) * 3);
			for (unsigned t = 0; t < tris; ++t)
			{
				const CCCoreLib::VerticesIndexes* ti = mesh.getTriangleVertIndexes(t);
				expected.push_back(rgbaColorsTable->at(ti->i1));
				expected.push_back(rgbaColorsTable->at(ti->i2));
				expected.push_back(rgbaColorsTable->at(ti->i3));
			}
			std::vector<ccColor::Rgba> out(expected.size());
			ccMeshBufferFill::FillExpandedRGBA(mesh, cloud, out.data()->rgba, Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}

		// SF colors
		{
			std::vector<ccColor::Rgb> expected;
			expected.reserve(static_cast<size_t>(tris) * 3);
			for (unsigned t = 0; t < tris; ++t)
			{
				const CCCoreLib::VerticesIndexes* ti = mesh.getTriangleVertIndexes(t);
				expected.push_back(*sf.getValueColor(ti->i1));
				expected.push_back(*sf.getValueColor(ti->i2));
				expected.push_back(*sf.getValueColor(ti->i3));
			}
			std::vector<ccColor::Rgb> out(expected.size());
			ccMeshBufferFill::FillSFColors(&mesh, cloud, sf, out.data()->rgb, Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
			// the fixture has more than one SF color
			QVERIFY(expected.front() != *sf.getValueColor(cloud.size() / 2));
		}

		// vertex normal indexes
		{
			const auto         normalsIndexesTable = cloud.normals();
			std::vector<float> expected;
			expected.reserve(static_cast<size_t>(tris) * 3);
			for (unsigned t = 0; t < tris; ++t)
			{
				const CCCoreLib::VerticesIndexes* ti = mesh.getTriangleVertIndexes(t);
				expected.push_back(static_cast<float>(normalsIndexesTable->at(ti->i1)));
				expected.push_back(static_cast<float>(normalsIndexesTable->at(ti->i2)));
				expected.push_back(static_cast<float>(normalsIndexesTable->at(ti->i3)));
			}
			std::vector<float> out(expected.size());
			ccMeshBufferFill::FillVertexNormalIndexes(&mesh, cloud, out.data(), Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}

		// triangle normal indexes
		{
			std::vector<float> expected;
			expected.reserve(static_cast<size_t>(tris) * 3);
			bool hasZeroCode = false;
			for (unsigned t = 0; t < tris; ++t)
			{
				CompressedNormType nc1 = 0;
				CompressedNormType nc2 = 0;
				CompressedNormType nc3 = 0;
				mesh.getTriangleCompressedNormals(t, nc1, nc2, nc3);
				expected.push_back(static_cast<float>(nc1));
				expected.push_back(static_cast<float>(nc2));
				expected.push_back(static_cast<float>(nc3));
				hasZeroCode = hasZeroCode || nc3 == 0;
			}
			// the fixture has triangles with a normal index of -1
			QVERIFY(hasZeroCode);
			std::vector<float> out(expected.size());
			ccMeshBufferFill::FillTriNormalIndexes(mesh, out.data(), Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}

		// texture coordinates
		{
			std::vector<float> expected;
			expected.reserve(static_cast<size_t>(tris) * 6);
			bool hasMissing = false;
			for (unsigned t = 0; t < tris; ++t)
			{
				const TexCoords2D* Tx1 = nullptr;
				const TexCoords2D* Tx2 = nullptr;
				const TexCoords2D* Tx3 = nullptr;
				mesh.getTriangleTexCoordinates(t, Tx1, Tx2, Tx3);
				if (Tx1 && Tx2 && Tx3)
				{
					expected.push_back(Tx1->tx);
					expected.push_back(Tx1->ty);
					expected.push_back(Tx2->tx);
					expected.push_back(Tx2->ty);
					expected.push_back(Tx3->tx);
					expected.push_back(Tx3->ty);
				}
				else
				{
					hasMissing = true;
					expected.insert(expected.end(), 6, 0.0f);
				}
			}
			// the fixture has triangles with a texture index of -1
			QVERIFY(hasMissing);
			std::vector<float> out(expected.size());
			ccMeshBufferFill::FillTexCoords(mesh, out.data(), Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}
	}

	//! The indexed set of the per-vertex fills has one entry per cloud vertex, in cloud order
	void indexedEqualsPerVertexReference()
	{
		const ccPointCloud&  cloud = *m_big.cloud;
		const ccScalarField& sf    = *m_big.sf;
		const unsigned       verts = cloud.size();

		{
			std::vector<ccColor::Rgb> expected;
			expected.reserve(verts);
			for (unsigned i = 0; i < verts; ++i)
			{
				expected.push_back(*sf.getValueColor(i));
			}
			std::vector<ccColor::Rgb> out(expected.size());
			ccMeshBufferFill::FillSFColors(nullptr, cloud, sf, out.data()->rgb, Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}

		{
			const auto         normalsIndexesTable = cloud.normals();
			std::vector<float> expected;
			expected.reserve(verts);
			for (unsigned i = 0; i < verts; ++i)
			{
				expected.push_back(static_cast<float>(normalsIndexesTable->at(i)));
			}
			std::vector<float> out(expected.size());
			ccMeshBufferFill::FillVertexNormalIndexes(nullptr, cloud, out.data(), Mode::Parallel);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}
	}

	//! The normal vectors (#63): 3 values per vertex, equal to getPointNormal, in parallel and in serial mode
	void normalVectorsEqualPointNormals()
	{
		const ccPointCloud& cloud = *m_big.cloud;
		const unsigned      verts = cloud.size();
		QVERIFY(cloud.normals() && cloud.normals()->size() >= verts);

		std::vector<PointCoordinateType> expected;
		expected.reserve(static_cast<size_t>(verts) * 3);
		for (unsigned i = 0; i < verts; ++i)
		{
			const CCVector3& n = cloud.getPointNormal(i);
			expected.push_back(n.x);
			expected.push_back(n.y);
			expected.push_back(n.z);
		}
		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			std::vector<PointCoordinateType> out(expected.size(), static_cast<PointCoordinateType>(-7));
			ccMeshBufferFill::FillVertexNormalVectors(cloud, out.data(), mode);
			QCOMPARE(FirstMismatch(out, expected), qint64(-1));
		}
	}

	void indexedTrianglesGiveTheSameTriangleList()
	{
		const ccMesh&       mesh  = *m_big.mesh;
		const ccPointCloud& cloud = *m_big.cloud;
		const ccSubMesh&    sub   = *m_big.sub;
		const unsigned      tris  = mesh.size();

		std::vector<CCVector3> expandedPositions(static_cast<size_t>(tris) * 3);
		ccMeshBufferFill::FillExpandedPositions(mesh, cloud, expandedPositions.data()->u, Mode::Parallel);

		// ccMesh: the indexed triangle buffer is the triangle array itself (direct upload)
		static_assert(sizeof(CCCoreLib::VerticesIndexes) == 3 * sizeof(unsigned), "the triangle array is 3 unsigned per triangle");
		const unsigned* indexed = mesh.triVertIndexesData()->i;
		QVERIFY(indexed != nullptr);
		qint64 firstBad = -1;
		for (size_t e = 0; e < static_cast<size_t>(tris) * 3 && firstBad < 0; ++e)
		{
			if (indexed[e] >= cloud.size() || std::memcmp(cloud.getPoint(indexed[e]), &expandedPositions[e], sizeof(CCVector3)) != 0)
			{
				firstBad = static_cast<qint64>(e);
			}
		}
		QCOMPARE(firstBad, qint64(-1));

		// ccSubMesh: both index buffers name the same points
		const size_t          subEntries = static_cast<size_t>(sub.size()) * 3;
		std::vector<unsigned> subIndexed(subEntries);
		std::vector<unsigned> subExpanded(subEntries);
		ccMeshBufferFill::FillSubMeshTriangles(sub, Layout::Indexed, subIndexed.data(), Mode::Parallel);
		ccMeshBufferFill::FillSubMeshTriangles(sub, Layout::Expanded, subExpanded.data(), Mode::Parallel);
		QVERIFY(subEntries != 0);
		for (size_t e = 0; e < subEntries && firstBad < 0; ++e)
		{
			if (subIndexed[e] >= cloud.size()
			    || subExpanded[e] >= expandedPositions.size()
			    || std::memcmp(cloud.getPoint(subIndexed[e]), &expandedPositions[subExpanded[e]], sizeof(CCVector3)) != 0)
			{
				firstBad = static_cast<qint64>(e);
			}
		}
		QCOMPARE(firstBad, qint64(-1));
	}

	void subMeshIndexesMatchParent()
	{
		const ccMesh&    mesh = *m_big.mesh;
		const ccSubMesh& sub  = *m_big.sub;

		const size_t          subEntries = static_cast<size_t>(sub.size()) * 3;
		std::vector<unsigned> indexed(subEntries);
		std::vector<unsigned> expanded(subEntries);
		ccMeshBufferFill::FillSubMeshTriangles(sub, Layout::Indexed, indexed.data(), Mode::Parallel);
		ccMeshBufferFill::FillSubMeshTriangles(sub, Layout::Expanded, expanded.data(), Mode::Parallel);

		QVERIFY(sub.size() != 0);
		// the sub-mesh is not the whole parent: a local number is not the global one
		QVERIFY(sub.getTriGlobalIndex(sub.size() - 1) != sub.size() - 1);

		std::vector<unsigned> expectedIndexed;
		std::vector<unsigned> expectedExpanded;
		for (unsigned l = 0; l < sub.size(); ++l)
		{
			const unsigned g = sub.getTriGlobalIndex(l);
			for (unsigned c = 0; c < 3; ++c)
			{
				expectedIndexed.push_back(mesh.getTriangleVertIndexes(g)->i[c]);
				expectedExpanded.push_back(3 * g + c);
			}
		}
		QCOMPARE(FirstMismatch(indexed, expectedIndexed), qint64(-1));
		QCOMPARE(FirstMismatch(expanded, expectedExpanded), qint64(-1));
	}

	void wireHasEdges12_23_31_data()
	{
		QTest::addColumn<bool>("onSubMesh");
		QTest::addColumn<bool>("expanded");

		QTest::newRow("mesh, indexed") << false << false;
		QTest::newRow("mesh, expanded") << false << true;
		QTest::newRow("sub-mesh, indexed") << true << false;
		QTest::newRow("sub-mesh, expanded") << true << true;
	}

	void wireHasEdges12_23_31()
	{
		QFETCH(bool, onSubMesh);
		QFETCH(bool, expanded);

		const ccMesh&    mesh  = *m_big.mesh;
		const ccSubMesh& sub   = *m_big.sub;
		const unsigned   count = onSubMesh ? sub.size() : mesh.size();
		QVERIFY(count != 0);

		std::vector<unsigned> expected;
		expected.reserve(static_cast<size_t>(count) * 6);
		for (unsigned l = 0; l < count; ++l)
		{
			const unsigned g = onSubMesh ? sub.getTriGlobalIndex(l) : l;
			unsigned       corner[3];
			for (unsigned c = 0; c < 3; ++c)
			{
				corner[c] = expanded ? 3 * g + c : mesh.getTriangleVertIndexes(g)->i[c];
			}
			// edges 1-2, 2-3, 3-1
			expected.push_back(corner[0]);
			expected.push_back(corner[1]);
			expected.push_back(corner[1]);
			expected.push_back(corner[2]);
			expected.push_back(corner[2]);
			expected.push_back(corner[0]);
		}

		std::vector<unsigned>         out(expected.size());
		const ccGenericMesh&          subject = onSubMesh ? static_cast<const ccGenericMesh&>(sub) : mesh;
		const ccMeshBufferFill::Layout layout  = expanded ? Layout::Expanded : Layout::Indexed;
		ccMeshBufferFill::FillWire(subject, layout, out.data(), Mode::Parallel);
		QCOMPARE(FirstMismatch(out, expected), qint64(-1));
	}

	void badIndex_data()
	{
		QTest::addColumn<bool>("fromTableEnd");
		QTest::addColumn<int>("offset");

		QTest::newRow("index -1") << false << -1;
		QTest::newRow("index == table size") << true << 0;
		QTest::newRow("index == table size + 7") << true << 7;
	}

	void badTriNormalIndexGivesCodeZero_data()
	{
		badIndex_data();
	}

	//! A negative or too-large normal index gives code 0, and no read out of range
	void badTriNormalIndexGivesCodeZero()
	{
		QFETCH(bool, fromTableEnd);
		QFETCH(int, offset);

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		ccMesh& mesh = *grid.mesh;

		const NormsIndexesTableType::Shared table = mesh.getTriNormsTable();
		QVERIFY(table && table->size() == MeshFixtures::TriNormalCount);
		const int bad  = (fromTableEnd ? static_cast<int>(table->size()) : 0) + offset;
		const int good = 3;
		QVERIFY(bad < 0 || static_cast<size_t>(bad) >= table->size());
		QVERIFY(table->at(good) != 0);

		const unsigned allBad = 4;
		const unsigned oneBad = 6;
		mesh.setTriangleNormalIndexes(allBad, bad, bad, bad);
		mesh.setTriangleNormalIndexes(oneBad, bad, good, good);

		std::vector<float> dst(static_cast<size_t>(mesh.size()) * 3, -1.0f);
		ccMeshBufferFill::FillTriNormalIndexes(mesh, dst.data(), Mode::Parallel);

		for (unsigned c = 0; c < 3; ++c)
		{
			QCOMPARE(dst[3 * allBad + c], 0.0f);
		}
		QCOMPARE(dst[3 * oneBad + 0], 0.0f);
		QCOMPARE(dst[3 * oneBad + 1], static_cast<float>(table->at(good)));
		QCOMPARE(dst[3 * oneBad + 2], static_cast<float>(table->at(good)));
		// a triangle with good indexes keeps its codes
		QVERIFY(dst[3 * 3 + 0] != 0.0f && dst[3 * 3 + 1] != 0.0f && dst[3 * 3 + 2] != 0.0f);
	}

	void badTexCoordIndexGivesZeroZero_data()
	{
		badIndex_data();
	}

	//! A negative or too-large texture index gives (0, 0), and no read out of range
	void badTexCoordIndexGivesZeroZero()
	{
		QFETCH(bool, fromTableEnd);
		QFETCH(int, offset);

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		ccMesh& mesh = *grid.mesh;

		const TextureCoordsContainer::Shared table = mesh.getTexCoordinatesTable();
		QVERIFY(table && table->size() == MeshFixtures::TexCoordCount);
		const int bad  = (fromTableEnd ? static_cast<int>(table->size()) : 0) + offset;
		const int good = 3;
		QVERIFY(bad < 0 || static_cast<size_t>(bad) >= table->size());
		QVERIFY(table->at(good).tx != 0.0f && table->at(good).ty != 0.0f);

		const unsigned allBad = 4;
		const unsigned oneBad = 6;
		mesh.setTriangleTexCoordIndexes(allBad, bad, bad, bad);
		mesh.setTriangleTexCoordIndexes(oneBad, good, good, bad);

		std::vector<float> dst(static_cast<size_t>(mesh.size()) * 6, -1.0f);
		ccMeshBufferFill::FillTexCoords(mesh, dst.data(), Mode::Parallel);

		// As in the per-frame loop, one missing coordinate clears the 3 corners of the triangle.
		for (unsigned e = 0; e < 6; ++e)
		{
			QCOMPARE(dst[6 * allBad + e], 0.0f);
			QCOMPARE(dst[6 * oneBad + e], 0.0f);
		}
		// a triangle with good indexes keeps its coordinates
		for (unsigned e = 0; e < 6; ++e)
		{
			QVERIFY(dst[6 * 3 + e] > 0.0f);
		}
	}

	//! An index table shorter than the mesh gives code 0 and (0, 0) for the triangles past its end
	void shortIndexTableGivesZero()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		ccMesh&        mesh  = *grid.mesh;
		const unsigned tris  = mesh.size();
		const unsigned held  = tris - 3;
		const unsigned inEnd = held - 1;

		mesh.removePerTriangleNormalIndexes();
		mesh.removePerTriangleTexCoordIndexes();
		QVERIFY(mesh.reservePerTriangleNormalIndexes());
		QVERIFY(mesh.reservePerTriangleTexCoordIndexes());
		for (unsigned t = 0; t < held; ++t)
		{
			mesh.addTriangleNormalIndexes(1, 2, 3);
			mesh.addTriangleTexCoordIndexes(1, 2, 3);
		}
		QCOMPARE(mesh.triNormalIndexesCount(), held);
		QCOMPARE(mesh.texCoordIndexesCount(), held);

		std::vector<float> normalCodes(static_cast<size_t>(tris) * 3, -1.0f);
		std::vector<float> texCoords(static_cast<size_t>(tris) * 6, -1.0f);
		ccMeshBufferFill::FillTriNormalIndexes(mesh, normalCodes.data(), Mode::Parallel);
		ccMeshBufferFill::FillTexCoords(mesh, texCoords.data(), Mode::Parallel);

		for (unsigned t = held; t < tris; ++t)
		{
			for (unsigned c = 0; c < 3; ++c)
			{
				QCOMPARE(normalCodes[3 * t + c], 0.0f);
			}
			for (unsigned e = 0; e < 6; ++e)
			{
				QCOMPARE(texCoords[6 * t + e], 0.0f);
			}
		}
		QVERIFY(normalCodes[3 * inEnd] > 0.0f);
		QVERIFY(texCoords[6 * inEnd] > 0.0f);
	}

	void nullSFColorGivesLightGrey_data()
	{
		QTest::addColumn<bool>("greyDisplay");

		QTest::newRow("NaN value, grey display on") << true;
		QTest::newRow("NaN value, grey display off (null color)") << false;
	}

	void nullSFColorGivesLightGrey()
	{
		QFETCH(bool, greyDisplay);

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		const ccMesh&       mesh  = *grid.mesh;
		const ccPointCloud& cloud = *grid.cloud;
		ccScalarField&      sf    = *grid.sf;

		const unsigned nanVertex = mesh.getTriangleVertIndexes(3)->i2;
		sf.setValue(nanVertex, std::numeric_limits<ScalarType>::quiet_NaN());
		sf.computeMinAndMax();
		sf.showNaNValuesInGrey(greyDisplay);

		QVERIFY(std::isnan(sf.getValue(nanVertex)));
		if (greyDisplay)
		{
			QVERIFY(sf.getValueColor(nanVertex) != nullptr);
			QVERIFY(*sf.getValueColor(nanVertex) == ccColor::lightGreyRGB);
		}
		else
		{
			QVERIFY(sf.getValueColor(nanVertex) == nullptr);
		}

		// indexed set
		std::vector<ccColor::Rgb> indexed(cloud.size(), ccColor::Rgb(1, 2, 3));
		ccMeshBufferFill::FillSFColors(nullptr, cloud, sf, indexed.data()->rgb, Mode::Parallel);
		QVERIFY(indexed[nanVertex] == ccColor::lightGreyRGB);

		// expanded set
		std::vector<ccColor::Rgb> expanded(static_cast<size_t>(mesh.size()) * 3, ccColor::Rgb(1, 2, 3));
		ccMeshBufferFill::FillSFColors(&mesh, cloud, sf, expanded.data()->rgb, Mode::Parallel);
		unsigned nanCorners   = 0;
		unsigned greyCorners  = 0;
		unsigned otherCorners = 0;
		for (unsigned t = 0; t < mesh.size(); ++t)
		{
			for (unsigned c = 0; c < 3; ++c)
			{
				const unsigned v = mesh.getTriangleVertIndexes(t)->i[c];
				if (v == nanVertex)
				{
					++nanCorners;
					greyCorners += (expanded[3 * t + c] == ccColor::lightGreyRGB ? 1 : 0);
				}
				else
				{
					const ccColor::Rgb* color = sf.getValueColor(v);
					otherCorners += (color && expanded[3 * t + c] == *color ? 1 : 0);
				}
			}
		}
		QVERIFY(nanCorners != 0);
		QCOMPARE(greyCorners, nanCorners);
		// every other corner keeps the color of its value
		QCOMPARE(otherCorners, mesh.size() * 3 - nanCorners);
	}

	void sourceChecks_data()
	{
		QTest::addColumn<Break>("what");
		QTest::addColumn<bool>("onSubMesh");
		QTest::addColumn<unsigned>("needs");
		QTest::addColumn<SourceCheck>("expected");

		using namespace ccMeshBufferFill;
		QTest::newRow("short RGBA table") << Break::ShortRGBA << false << unsigned(NeedRGBA) << SourceCheck::ShortColors;
		QTest::newRow("short normals table") << Break::ShortNormals << false << unsigned(NeedVertexNormals) << SourceCheck::ShortNormals;
		QTest::newRow("short SF") << Break::ShortSF << false << unsigned(NeedSF) << SourceCheck::ShortSF;
		QTest::newRow("no SF") << Break::NoSF << false << unsigned(NeedSF) << SourceCheck::ShortSF;
		QTest::newRow("short m_triNormalIndexes") << Break::ShortTriNormalIndexes << false << unsigned(NeedTriNormals | NeedExpanded) << SourceCheck::ShortTriNormalIndexes;
		QTest::newRow("short m_texCoordIndexes") << Break::ShortTexCoordIndexes << false << unsigned(NeedTexCoords | NeedExpanded) << SourceCheck::ShortTexCoordIndexes;
		QTest::newRow("triangle vertex == cloud size") << Break::VertexEqualsCloudSize << false << 0u << SourceCheck::VertexOutOfRange;
		QTest::newRow("sub-mesh g == parent size") << Break::SubMeshTriangleEqualsParentSize << true << 0u << SourceCheck::SubMeshTriangleOutOfRange;
		QTest::newRow("parent shrinks under a sub-mesh") << Break::ParentShrinksUnderSubMesh << true << AllNeeds << SourceCheck::SubMeshTriangleOutOfRange;
		QTest::newRow("complete fixture, mesh") << Break::Nothing << false << AllNeeds << SourceCheck::Ok;
		QTest::newRow("complete fixture, sub-mesh") << Break::Nothing << true << AllNeeds << SourceCheck::Ok;
		// the expanded set covers the parent: a bad triangle outside the sub-mesh fails the expanded check only
		QTest::newRow("parent vertex out of range outside the sub-mesh, expanded") << Break::ParentVertexOutsideSubMesh << true << unsigned(NeedExpanded) << SourceCheck::VertexOutOfRange;
		QTest::newRow("parent vertex out of range outside the sub-mesh, indexed") << Break::ParentVertexOutsideSubMesh << true << unsigned(NeedRGBA | NeedVertexNormals | NeedSF) << SourceCheck::Ok;
		// a source that no buffer needs is not checked
		QTest::newRow("short RGBA table, not needed") << Break::ShortRGBA << false << unsigned(NeedVertexNormals | NeedSF) << SourceCheck::Ok;
		// the vertex filter reads one visibility entry per cloud vertex
		QTest::newRow("no visibility table") << Break::Nothing << false << unsigned(NeedVisibility) << SourceCheck::ShortVisibility;
		QTest::newRow("short visibility table") << Break::ShortVisibility << false << unsigned(NeedVisibility) << SourceCheck::ShortVisibility;
		QTest::newRow("full visibility table") << Break::FullVisibility << false << unsigned(NeedVisibility) << SourceCheck::Ok;
		QTest::newRow("short visibility table, not needed") << Break::ShortVisibility << false << AllNeeds << SourceCheck::Ok;
	}

	void sourceChecks()
	{
		QFETCH(Break, what);
		QFETCH(bool, onSubMesh);
		QFETCH(unsigned, needs);
		QFETCH(SourceCheck, expected);

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		ccMesh&       mesh  = *grid.mesh;
		ccPointCloud& cloud = *grid.cloud;
		ccSubMesh&    sub   = *grid.sub;

		const ccScalarField* sf = grid.sf;
		ccScalarField        shortSF("short");

		switch (what)
		{
		case Break::Nothing:
			break;
		case Break::ShortRGBA:
			cloud.rgbaColors()->resize(cloud.size() - 1);
			break;
		case Break::ShortNormals:
			cloud.normals()->resize(cloud.size() - 1);
			break;
		case Break::ShortSF:
			QVERIFY(shortSF.resizeSafe(cloud.size() - 1));
			sf = &shortSF;
			break;
		case Break::NoSF:
			sf = nullptr;
			break;
		case Break::ShortTriNormalIndexes:
			mesh.removePerTriangleNormalIndexes();
			QVERIFY(mesh.reservePerTriangleNormalIndexes());
			for (unsigned t = 0; t + 1 < mesh.size(); ++t)
			{
				mesh.addTriangleNormalIndexes(0, 1, 2);
			}
			QCOMPARE(mesh.triNormalIndexesCount(), mesh.size() - 1);
			break;
		case Break::ShortTexCoordIndexes:
			mesh.removePerTriangleTexCoordIndexes();
			QVERIFY(mesh.reservePerTriangleTexCoordIndexes());
			for (unsigned t = 0; t + 1 < mesh.size(); ++t)
			{
				mesh.addTriangleTexCoordIndexes(0, 1, 2);
			}
			QCOMPARE(mesh.texCoordIndexesCount(), mesh.size() - 1);
			break;
		case Break::VertexEqualsCloudSize:
			mesh.getTriangleVertIndexes(7)->i3 = cloud.size();
			break;
		case Break::SubMeshTriangleEqualsParentSize:
			QVERIFY(sub.addTriangleIndex(mesh.size()));
			break;
		case Break::ParentShrinksUnderSubMesh:
			QVERIFY(sub.getTriGlobalIndex(sub.size() - 1) >= mesh.size() - 5);
			QVERIFY(mesh.resize(mesh.size() - 5));
			break;
		case Break::ParentVertexOutsideSubMesh:
			// triangle 7 is not in the sub-mesh (every third triangle)
			QVERIFY(7 % 3 != 0);
			mesh.getTriangleVertIndexes(7)->i3 = cloud.size();
			break;
		case Break::ShortVisibility:
			QVERIFY(cloud.resetVisibilityArray());
			cloud.getTheVisibilityArray().resize(cloud.size() - 1);
			break;
		case Break::FullVisibility:
			QVERIFY(cloud.resetVisibilityArray());
			break;
		}

		const ccGenericMesh& subject = onSubMesh ? static_cast<const ccGenericMesh&>(sub) : mesh;

		unsigned maxVertexIndex    = 0;
		unsigned maxGlobalTriangle = 0;
		QVERIFY(ccMeshBufferFill::MaxVertexIndex(subject, maxVertexIndex, Mode::Parallel));
		if (onSubMesh)
		{
			QVERIFY(ccMeshBufferFill::MaxGlobalTriangleIndex(sub, maxGlobalTriangle, Mode::Parallel));
		}
		const ccMeshBufferFill::ParentMaxVertex parentMax = ccMeshBufferFill::MaxParentVertexIndex(mesh, Mode::Parallel);
		QVERIFY(parentMax.any);
		if (!onSubMesh)
		{
			// for a ccMesh, one scan gives both numbers
			QCOMPARE(parentMax.value, maxVertexIndex);
		}
		if (what == Break::ParentVertexOutsideSubMesh)
		{
			// the sub-mesh's own largest number is in range: only the parent's is not
			QVERIFY(maxVertexIndex < cloud.size());
			QCOMPARE(parentMax.value, cloud.size());
		}
		if (what == Break::ParentShrinksUnderSubMesh)
		{
			// the scan of the vertex numbers skips the triangles that the parent lost
			QVERIFY(maxGlobalTriangle >= mesh.size());
			QVERIFY(maxVertexIndex < cloud.size());
		}

		QCOMPARE(ccMeshBufferFill::CheckSources(subject, cloud, sf, needs, maxVertexIndex, parentMax, maxGlobalTriangle), expected);

		// a default parent maximum never passes the expanded check of a mesh with triangles
		if (expected == SourceCheck::Ok && (needs & ccMeshBufferFill::NeedExpanded))
		{
			QCOMPARE(ccMeshBufferFill::CheckSources(subject, cloud, sf, needs, maxVertexIndex, ccMeshBufferFill::ParentMaxVertex(), maxGlobalTriangle),
			         SourceCheck::VertexOutOfRange);
		}
	}

	void keptTrianglesSkipsHiddenVertex_data()
	{
		QTest::addColumn<Hide>("hide");
		QTest::addColumn<bool>("onSubMesh");

		for (bool onSubMesh : {false, true})
		{
			const char* const owner = (onSubMesh ? "sub-mesh" : "mesh");
			QTest::addRow("NaN value, %s", owner) << Hide::NaNValue << onSubMesh;
			QTest::addRow("value below start, %s", owner) << Hide::BelowStart << onSubMesh;
			QTest::addRow("value above stop, %s", owner) << Hide::AboveStop << onSubMesh;
			QTest::addRow("grey on, %s", owner) << Hide::GreyOn << onSubMesh;
			QTest::addRow("every vertex hidden, %s", owner) << Hide::EveryVertex << onSubMesh;
		}
	}

	void keptTrianglesSkipsHiddenVertex()
	{
		QFETCH(Hide, hide);
		QFETCH(bool, onSubMesh);

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		ApplyHide(hide, grid);

		const ccGenericMesh&        subject  = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
		const std::vector<unsigned> expected = ScanKeptTriangles(subject, *grid.mesh, onSubMesh ? grid.sub.get() : nullptr, *grid.sf);
		QVERIFY(subject.size() != 0);

		// the row hides what it says
		switch (hide)
		{
		case Hide::GreyOn:
			QCOMPARE(expected.size(), static_cast<size_t>(subject.size()));
			break;
		case Hide::EveryVertex:
			QVERIFY(expected.empty());
			break;
		default:
			QVERIFY(!expected.empty());
			QVERIFY(expected.size() < subject.size());
			break;
		}

		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			// the output is replaced, not appended to
			std::vector<unsigned> kept{1234u, 5678u};
			ccMeshBufferFill::KeptTriangles(subject, grid.sf, nullptr, kept, mode);
			QCOMPARE(kept, expected);
		}
	}

	void keptTrianglesParallelEqualsSerial()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		ApplyHide(Hide::BelowStart, grid);
		QVERIFY(grid.mesh->size() > 2 * ccParallel::DefaultBlockSize);
		QVERIFY(grid.cloud->size() > ccParallel::DefaultBlockSize);

		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh&  subject = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			std::vector<unsigned> parallelKept;
			std::vector<unsigned> serialKept;
			ccMeshBufferFill::KeptTriangles(subject, grid.sf, nullptr, parallelKept, Mode::Parallel);
			ccMeshBufferFill::KeptTriangles(subject, grid.sf, nullptr, serialKept, Mode::Serial);
			QVERIFY(!serialKept.empty());
			QVERIFY(serialKept.size() < subject.size());
			QCOMPARE(parallelKept, serialKept);
			QCOMPARE(serialKept, ScanKeptTriangles(subject, *grid.mesh, onSubMesh ? grid.sub.get() : nullptr, *grid.sf));
		}
	}

	//! The vertex filter alone: 30 % of the vertices hidden; the list equals a plain loop; serial equals parallel (#7)
	void keptHiddenVerticesEqualsBruteForce()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		QVERIFY(MeshFixtures::HideVertices(grid, 0.3));
		QVERIFY(grid.mesh->size() > 2 * ccParallel::DefaultBlockSize);
		QVERIFY(grid.cloud->size() > ccParallel::DefaultBlockSize);
		const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(*grid.cloud).getTheVisibilityArray();

		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh&        subject  = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			const std::vector<unsigned> expected = ScanKeptTriangles(subject, *grid.mesh, onSubMesh ? grid.sub.get() : nullptr, nullptr, &visibility);
			// the filter hides some triangles, not all
			QVERIFY(!expected.empty());
			QVERIFY(expected.size() < subject.size());

			for (Mode mode : {Mode::Parallel, Mode::Serial})
			{
				// the output is replaced, not appended to
				std::vector<unsigned> kept{1234u, 5678u};
				ccMeshBufferFill::KeptTriangles(subject, nullptr, &visibility, kept, mode);
				QCOMPARE(kept, expected);
			}
		}
	}

	//! Both filters: the list holds the triangles that pass both (hidden SF values and hidden vertices, #7)
	void keptBothFiltersEqualsBruteForce()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		ApplyHide(Hide::BelowStart, grid);
		QVERIFY(MeshFixtures::HideVertices(grid, 0.3));
		const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(*grid.cloud).getTheVisibilityArray();

		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh&        subject = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			const ccSubMesh*            sub     = onSubMesh ? grid.sub.get() : nullptr;
			const std::vector<unsigned> both    = ScanKeptTriangles(subject, *grid.mesh, sub, grid.sf, &visibility);
			const std::vector<unsigned> sfOnly  = ScanKeptTriangles(subject, *grid.mesh, sub, grid.sf, nullptr);
			const std::vector<unsigned> visOnly = ScanKeptTriangles(subject, *grid.mesh, sub, nullptr, &visibility);
			// each filter hides triangles that the other one keeps: the test sees both
			QVERIFY(!both.empty());
			QVERIFY(both.size() < sfOnly.size());
			QVERIFY(both.size() < visOnly.size());

			for (Mode mode : {Mode::Parallel, Mode::Serial})
			{
				std::vector<unsigned> kept;
				ccMeshBufferFill::KeptTriangles(subject, grid.sf, &visibility, kept, mode);
				QCOMPARE(kept, both);
			}
		}
	}

	//! Every vertex hidden: no triangle is kept
	void everyVertexHiddenKeepsNone()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		QVERIFY(MeshFixtures::HideVertices(grid, 1.0));
		const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(*grid.cloud).getTheVisibilityArray();

		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh& subject = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			QVERIFY(subject.size() != 0);
			for (Mode mode : {Mode::Parallel, Mode::Serial})
			{
				std::vector<unsigned> kept{1234u};
				ccMeshBufferFill::KeptTriangles(subject, nullptr, &visibility, kept, mode);
				QVERIFY(kept.empty());
			}
		}
	}

	//! Both filters off: every triangle is kept, in order
	void noFilterKeepsEveryTriangle()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh&  subject = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			std::vector<unsigned> expected(subject.size());
			for (unsigned l = 0; l < subject.size(); ++l)
			{
				expected[l] = l;
			}
			std::vector<unsigned> kept;
			ccMeshBufferFill::KeptTriangles(subject, nullptr, nullptr, kept, Mode::Parallel);
			QCOMPARE(kept, expected);
		}
	}

	void fillKeptTrianglesIndexedAndExpanded_data()
	{
		QTest::addColumn<bool>("onSubMesh");
		QTest::addColumn<std::vector<unsigned>>("expectedKept");
		QTest::addColumn<std::vector<unsigned>>("expectedIndexed");
		QTest::addColumn<std::vector<unsigned>>("expectedExpanded");

		// triangles 0 to 3: (0,1,258) (0,258,257) (1,2,259) (1,259,258)
		QTest::newRow("mesh, triangle 1 hidden") << false << std::vector<unsigned>{0, 2, 3}
		                                          << std::vector<unsigned>{0, 1, 258, 1, 2, 259, 1, 259, 258}
		                                          << std::vector<unsigned>{0, 1, 2, 6, 7, 8, 9, 10, 11};
		// global triangles 5 (2,260,259), 2 (1,2,259), 7 (3,261,260)
		QTest::newRow("sub-mesh {5, 2, 7}, local triangle 1 hidden") << true << std::vector<unsigned>{0, 2}
		                                                              << std::vector<unsigned>{2, 260, 259, 3, 261, 260}
		                                                              << std::vector<unsigned>{15, 16, 17, 21, 22, 23};
	}

	void fillKeptTrianglesIndexedAndExpanded()
	{
		QFETCH(bool, onSubMesh);
		QFETCH(std::vector<unsigned>, expectedKept);
		QFETCH(std::vector<unsigned>, expectedIndexed);
		QFETCH(std::vector<unsigned>, expectedExpanded);

		KeptCase kc;
		QVERIFY(kc.make(onSubMesh));
		// the fixture has the triangles that the rows name
		if (onSubMesh)
		{
			QCOMPARE(kc.vertices(5), (std::vector<unsigned>{2, 260, 259}));
			QCOMPARE(kc.vertices(2), (std::vector<unsigned>{1, 2, 259}));
			QCOMPARE(kc.vertices(7), (std::vector<unsigned>{3, 261, 260}));
		}
		else
		{
			QCOMPARE(kc.vertices(0), (std::vector<unsigned>{0, 1, 258}));
			QCOMPARE(kc.vertices(1), (std::vector<unsigned>{0, 258, 257}));
			QCOMPARE(kc.vertices(2), (std::vector<unsigned>{1, 2, 259}));
			QCOMPARE(kc.vertices(3), (std::vector<unsigned>{1, 259, 258}));
		}

		std::vector<unsigned> kept;
		ccMeshBufferFill::KeptTriangles(*kc.subject, kc.grid.sf, nullptr, kept, Mode::Parallel);
		QCOMPARE(kept, expectedKept);

		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			std::vector<unsigned> indexed(3 * kept.size() + 1, PastEndSentinel);
			std::vector<unsigned> expanded(3 * kept.size() + 1, PastEndSentinel);
			ccMeshBufferFill::FillKeptTriangles(*kc.subject, kept, Layout::Indexed, indexed.data(), mode);
			ccMeshBufferFill::FillKeptTriangles(*kc.subject, kept, Layout::Expanded, expanded.data(), mode);
			QCOMPARE(indexed.back(), PastEndSentinel);
			QCOMPARE(expanded.back(), PastEndSentinel);
			indexed.pop_back();
			expanded.pop_back();
			QCOMPARE(indexed, expectedIndexed);
			QCOMPARE(expanded, expectedExpanded);
		}
	}

	void fillKeptWire_data()
	{
		QTest::addColumn<bool>("onSubMesh");
		QTest::addColumn<std::vector<unsigned>>("expectedIndexed");
		QTest::addColumn<std::vector<unsigned>>("expectedExpanded");

		// edges 1-2, 2-3, 3-1 of the kept triangles of fillKeptTrianglesIndexedAndExpanded
		QTest::newRow("mesh, triangle 1 hidden") << false
		                                          << std::vector<unsigned>{0, 1, 1, 258, 258, 0, 1, 2, 2, 259, 259, 1, 1, 259, 259, 258, 258, 1}
		                                          << std::vector<unsigned>{0, 1, 1, 2, 2, 0, 6, 7, 7, 8, 8, 6, 9, 10, 10, 11, 11, 9};
		QTest::newRow("sub-mesh {5, 2, 7}, local triangle 1 hidden") << true
		                                                              << std::vector<unsigned>{2, 260, 260, 259, 259, 2, 3, 261, 261, 260, 260, 3}
		                                                              << std::vector<unsigned>{15, 16, 16, 17, 17, 15, 21, 22, 22, 23, 23, 21};
	}

	void fillKeptWire()
	{
		QFETCH(bool, onSubMesh);
		QFETCH(std::vector<unsigned>, expectedIndexed);
		QFETCH(std::vector<unsigned>, expectedExpanded);

		KeptCase kc;
		QVERIFY(kc.make(onSubMesh));
		std::vector<unsigned> kept;
		ccMeshBufferFill::KeptTriangles(*kc.subject, kc.grid.sf, nullptr, kept, Mode::Parallel);
		QCOMPARE(kept.size(), onSubMesh ? size_t(2) : size_t(3));

		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			std::vector<unsigned> indexed(6 * kept.size() + 1, PastEndSentinel);
			std::vector<unsigned> expanded(6 * kept.size() + 1, PastEndSentinel);
			ccMeshBufferFill::FillKeptWire(*kc.subject, kept, Layout::Indexed, indexed.data(), mode);
			ccMeshBufferFill::FillKeptWire(*kc.subject, kept, Layout::Expanded, expanded.data(), mode);
			QCOMPARE(indexed.back(), PastEndSentinel);
			QCOMPARE(expanded.back(), PastEndSentinel);
			indexed.pop_back();
			expanded.pop_back();
			QCOMPARE(indexed, expectedIndexed);
			QCOMPARE(expanded, expectedExpanded);
		}
	}

	void maxVertexIndexMatchesScan_data()
	{
		QTest::addColumn<bool>("parallel");

		QTest::newRow("parallel") << true;
		QTest::newRow("serial") << false;
	}

	void maxVertexIndexMatchesScan()
	{
		QFETCH(bool, parallel);
		const Mode mode = parallel ? Mode::Parallel : Mode::Serial;

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		ccMesh&    mesh = *grid.mesh;
		ccSubMesh& sub  = *grid.sub;

		// the grid: the largest number is in the last block
		unsigned maxIndex = 0;
		QVERIFY(ccMeshBufferFill::MaxVertexIndex(mesh, maxIndex, mode));
		QCOMPARE(qint64(maxIndex), ScanMaxVertexIndex(mesh));
		maxIndex = 0;
		QVERIFY(ccMeshBufferFill::MaxVertexIndex(sub, maxIndex, mode));
		QCOMPARE(qint64(maxIndex), ScanMaxVertexIndex(sub));

		// the largest number in the first block, in a triangle that the sub-mesh does not hold
		const unsigned top = grid.cloud->size() + 1000;
		mesh.getTriangleVertIndexes(1000)->i2 = top;
		QVERIFY(1000 % 3 != 0);
		QVERIFY(ccMeshBufferFill::MaxVertexIndex(mesh, maxIndex, mode));
		QCOMPARE(maxIndex, top);
		QCOMPARE(qint64(maxIndex), ScanMaxVertexIndex(mesh));
		QVERIFY(ccMeshBufferFill::MaxVertexIndex(sub, maxIndex, mode));
		QVERIFY(maxIndex != top);
		QCOMPARE(qint64(maxIndex), ScanMaxVertexIndex(sub));

		// the largest number in the middle block, in a triangle of the sub-mesh
		const unsigned inSub = 65536 + 3 * 100 - 1;
		QVERIFY(inSub % 3 == 0);
		mesh.getTriangleVertIndexes(inSub)->i1 = top + 1;
		QVERIFY(ccMeshBufferFill::MaxVertexIndex(sub, maxIndex, mode));
		QCOMPARE(maxIndex, top + 1);

		// global triangle numbers
		unsigned maxTriangle = 0;
		QVERIFY(ccMeshBufferFill::MaxGlobalTriangleIndex(sub, maxTriangle, mode));
		QCOMPARE(maxTriangle, sub.getTriGlobalIndex(sub.size() - 1));
		QVERIFY(sub.size() > 30000);
		sub.setTriangleIndex(30000, mesh.size() + 9);
		QVERIFY(ccMeshBufferFill::MaxGlobalTriangleIndex(sub, maxTriangle, mode));
		QCOMPARE(maxTriangle, mesh.size() + 9);

		// empty meshes
		MeshFixtures::Grid empty;
		QVERIFY(MeshFixtures::MakeGrid(0, empty));
		QCOMPARE(empty.mesh->size(), 0u);
		QCOMPARE(empty.sub->size(), 0u);
		unsigned untouched = 123;
		QVERIFY(!ccMeshBufferFill::MaxVertexIndex(*empty.mesh, untouched, mode));
		QVERIFY(!ccMeshBufferFill::MaxVertexIndex(*empty.sub, untouched, mode));
		QVERIFY(!ccMeshBufferFill::MaxGlobalTriangleIndex(*empty.sub, untouched, mode));
		QVERIFY(!ccMeshBufferFill::MaxParentVertexIndex(*empty.mesh, mode).any);
		QCOMPARE(untouched, 123u);
	}

	void runsEqualBruteForce_data()
	{
		QTest::addColumn<MaterialLayout>("layout");

		QTest::newRow("blocks of 16") << MaterialLayout::Blocks16;
		QTest::newRow("alternating") << MaterialLayout::Alternating;
		QTest::newRow("one material") << MaterialLayout::OneMaterial;
	}

	//! The runs of every triangle: serial equals parallel equals a plain loop (#9)
	void runsEqualBruteForce()
	{
		QFETCH(MaterialLayout, layout);

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		switch (layout)
		{
		case MaterialLayout::Blocks16:
			QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 16, false));
			break;
		case MaterialLayout::Alternating:
			QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 3, true));
			break;
		case MaterialLayout::OneMaterial:
			QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 1, false));
			break;
		}

		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh& subject  = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			const Runs           expected = ScanRuns(subject, nullptr);
			// the plain loop finds the layout of the row
			switch (layout)
			{
			case MaterialLayout::Blocks16:
				QCOMPARE(expected.size(), size_t(16));
				break;
			case MaterialLayout::Alternating:
				// the sub-mesh holds every third triangle: one material only
				QCOMPARE(expected.size(), onSubMesh ? size_t(1) : static_cast<size_t>(subject.size()));
				break;
			case MaterialLayout::OneMaterial:
				QCOMPARE(expected.size(), size_t(1));
				break;
			}

			for (Mode mode : {Mode::Parallel, Mode::Serial})
			{
				// the output is replaced, not appended to
				Runs runs{ccMeshBufferFill::Run{7u, 7u, 7}};
				ccMeshBufferFill::MaterialRuns(subject, nullptr, runs, mode);
				QVERIFY(runs == expected);
			}
		}
	}

	//! A material index below 0 is a value as any other: 0,0,-1,-1,1 gives 3 runs (#9)
	void negativeIndexIsARun()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(5, grid));
		ccMesh& mesh = *grid.mesh;
		QCOMPARE(mesh.size(), 5u);
		QVERIFY(mesh.reservePerTriangleMtlIndexes());
		for (int material : {0, 0, -1, -1, 1})
		{
			mesh.addTriangleMtlIndex(material);
		}

		const Runs expected{{0u, 2u, 0}, {2u, 2u, -1}, {4u, 1u, 1}};
		QVERIFY(ScanRuns(mesh, nullptr) == expected);
		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			Runs runs;
			ccMeshBufferFill::MaterialRuns(mesh, nullptr, runs, mode);
			QVERIFY(runs == expected);
		}
	}

	//! A triangle with no entry in the material table gives -1: no table, or a short table (#9)
	void noMaterialEntryGivesMinusOne()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(5, grid));
		ccMesh& mesh = *grid.mesh;
		QVERIFY(!mesh.hasPerTriangleMtlIndexes());

		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			Runs runs;
			ccMeshBufferFill::MaterialRuns(mesh, nullptr, runs, mode);
			QVERIFY(runs == (Runs{{0u, 5u, -1}}));
		}

		// 3 entries for 5 triangles; a kept entry past the mesh's size gives -1 too
		QVERIFY(mesh.reservePerTriangleMtlIndexes());
		for (int material : {2, 2, 4})
		{
			mesh.addTriangleMtlIndex(material);
		}
		const std::vector<unsigned> sequence{0u, 2u, 3u, 4u, 99u};
		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			Runs runs;
			ccMeshBufferFill::MaterialRuns(mesh, nullptr, runs, mode);
			QVERIFY(runs == (Runs{{0u, 2u, 2}, {2u, 1u, 4}, {3u, 2u, -1}}));
			ccMeshBufferFill::MaterialRuns(mesh, &sequence, runs, mode);
			QVERIFY(runs == (Runs{{0u, 1u, 2}, {1u, 1u, 4}, {2u, 3u, -1}}));
		}
	}

	//! The runs of a kept list equal a plain loop over the kept triangles; serial equals parallel (#9)
	void runsOfKeptSequence()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 16, false));
		// a small share: the kept list of the mesh still crosses a block
		QVERIFY(MeshFixtures::HideVertices(grid, 0.05));
		const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(*grid.cloud).getTheVisibilityArray();

		for (bool onSubMesh : {false, true})
		{
			const ccGenericMesh&  subject = onSubMesh ? static_cast<const ccGenericMesh&>(*grid.sub) : *grid.mesh;
			std::vector<unsigned> kept;
			ccMeshBufferFill::KeptTriangles(subject, nullptr, &visibility, kept, Mode::Serial);
			// the filter hides some triangles, not all; the kept list crosses a block
			QVERIFY(!kept.empty());
			QVERIFY(kept.size() < subject.size());
			if (!onSubMesh)
			{
				QVERIFY(kept.size() > ccParallel::DefaultBlockSize);
			}

			const Runs expected = ScanRuns(subject, &kept);
			QVERIFY(expected.size() > 1);
			// the runs count the positions of the kept list, not the triangle numbers
			QCOMPARE(static_cast<size_t>(expected.back().first + expected.back().count), kept.size());

			for (Mode mode : {Mode::Parallel, Mode::Serial})
			{
				Runs runs;
				ccMeshBufferFill::MaterialRuns(subject, &kept, runs, mode);
				QVERIFY(runs == expected);
			}
		}
	}

	//! An empty sequence gives no run: an empty kept list, and a mesh with no triangle (#9)
	void emptySequenceHasNoRuns()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeTexturedGrid(SmallTriangleCount, 2, grid));
		MeshFixtures::Grid empty;
		QVERIFY(MeshFixtures::MakeGrid(0, empty));

		const std::vector<unsigned> none;
		for (Mode mode : {Mode::Parallel, Mode::Serial})
		{
			Runs runs{ccMeshBufferFill::Run{1u, 1u, 1}};
			ccMeshBufferFill::MaterialRuns(*grid.mesh, &none, runs, mode);
			QVERIFY(runs.empty());

			runs = Runs{ccMeshBufferFill::Run{1u, 1u, 1}};
			ccMeshBufferFill::MaterialRuns(*grid.sub, &none, runs, mode);
			QVERIFY(runs.empty());

			runs = Runs{ccMeshBufferFill::Run{1u, 1u, 1}};
			ccMeshBufferFill::MaterialRuns(*empty.mesh, nullptr, runs, mode);
			QVERIFY(runs.empty());

			runs = Runs{ccMeshBufferFill::Run{1u, 1u, 1}};
			ccMeshBufferFill::MaterialRuns(*empty.sub, nullptr, runs, mode);
			QVERIFY(runs.empty());
		}
	}

	void cutAtRunsKeepsTriangleSet_data()
	{
		using Range = ccBlockBoxes::Range;
		QTest::addColumn<Runs>("runs");
		QTest::addColumn<std::vector<Range>>("ranges");
		const Runs three{{0u, 10u, 0}, {10u, 5u, 1}, {15u, 20u, 2}};
		QTest::newRow("no range") << three << std::vector<Range>{};
		QTest::newRow("no run") << Runs{} << std::vector<Range>{{0, 5}};
		QTest::newRow("one range, the whole sequence") << three << std::vector<Range>{{0, 35}};
		QTest::newRow("one range across every border") << three << std::vector<Range>{{3, 30}};
		QTest::newRow("a range inside one run") << three << std::vector<Range>{{16, 4}};
		QTest::newRow("ranges that skip a run") << three << std::vector<Range>{{0, 4}, {20, 3}, {30, 5}};
		QTest::newRow("ranges at the run borders") << three << std::vector<Range>{{9, 1}, {10, 1}, {14, 2}};
		QTest::newRow("a range past the sequence end") << three << std::vector<Range>{{33, 10}, {50, 5}};
		QTest::newRow("negative and empty ranges") << three << std::vector<Range>{{-4, 6}, {5, 0}, {7, -2}, {12, 1}};
		QTest::newRow("a run with a negative material") << Runs{{0u, 4u, -1}, {4u, 4u, 3}} << std::vector<Range>{{2, 4}};
	}

	//! The cut ranges hold the triangles that are both in a run and in a range, in sequence order, each with its run's material (#19)
	void cutAtRunsKeepsTriangleSet()
	{
		using Range = ccBlockBoxes::Range;
		QFETCH(Runs, runs);
		QFETCH(std::vector<Range>, ranges);

		// brute force: every position in sequence order, with the material of its run, kept when a range holds it
		std::vector<std::pair<long long, int>> expected;
		for (const ccMeshBufferFill::Run& run : runs)
		{
			for (long long p = run.first; p < static_cast<long long>(run.first) + run.count; ++p)
			{
				for (const Range& range : ranges)
				{
					if (range.count > 0 && p >= range.first && p < static_cast<long long>(range.first) + range.count)
					{
						expected.emplace_back(p, run.material);
						break;
					}
				}
			}
		}

		// the calls of the cut, decoded: 3 entries per triangle (the arrays name entries; the offsets are bytes of GLuint)
		ccMeshBufferFill::RunCuts cuts;
		cuts.set(std::vector<Range>{{0, 50}, {60, 7}}, 3); // replaced
		cuts.set(ranges, 3);

		std::vector<std::pair<long long, int>> got;
		std::size_t                            runIndex = 0;
		bool                                   inOrder  = true;
		cuts.forEachRun(runs.data(),
		                runs.size(),
		                [&](const ccMeshBufferFill::RunCuts::Call& call)
		                {
			                inOrder = inOrder && call.rangeCount > 0;
			                // the call belongs to one run, after the run of the call before
			                const long long callFirst = call.firsts[0] / 3;
			                while (runIndex < runs.size() && runs[runIndex].first + runs[runIndex].count <= static_cast<unsigned>(callFirst))
			                {
				                ++runIndex;
			                }
			                inOrder                         = inOrder && runIndex < runs.size();
			                const ccMeshBufferFill::Run run = runIndex < runs.size() ? runs[runIndex] : ccMeshBufferFill::Run{0u, 0u, 0};
			                inOrder                         = inOrder && call.material == run.material;
			                std::uint64_t triangles         = 0;
			                for (GLsizei i = 0; i < call.rangeCount; ++i)
			                {
				                const long long first = call.firsts[i] / 3;
				                const long long count = call.counts[i] / 3;
				                inOrder = inOrder && count > 0 && call.firsts[i] % 3 == 0 && call.counts[i] % 3 == 0;
				                inOrder = inOrder && reinterpret_cast<std::uintptr_t>(call.offsets[i]) == static_cast<std::uintptr_t>(first) * 3 * sizeof(GLuint);
				                inOrder = inOrder && first >= static_cast<long long>(run.first) && first + count <= static_cast<long long>(run.first) + run.count;
				                for (long long p = first; p < first + count; ++p)
				                {
					                got.emplace_back(p, call.material);
				                }
				                triangles += static_cast<std::uint64_t>(count);
			                }
			                inOrder = inOrder && triangles == call.triangles;
			                ++runIndex;
		                });
		QVERIFY(inOrder);
		QVERIFY(got == expected);
	}

	//! The ranges of the visible blocks of a mesh with 16 materials, cut at its runs: the same triangles, in order (#19)
	void cutAtRunsOfAMesh()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(BigTriangleCount, grid));
		QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 16, false));
		Runs runs;
		ccMeshBufferFill::MaterialRuns(*grid.mesh, nullptr, runs, Mode::Parallel);
		QCOMPARE(runs.size(), std::size_t(16));

		// blocks 0 and 2 of 3 (block 2 is short): two ranges
		std::vector<char>                visible{1, 0, 1};
		std::vector<ccBlockBoxes::Range> ranges;
		ccBlockBoxes::MergeVisible(visible, 65536, BigTriangleCount, ranges);
		QCOMPARE(ranges.size(), std::size_t(2));

		ccMeshBufferFill::RunCuts cuts;
		cuts.set(ranges, 3);
		std::vector<unsigned> got;
		bool                  materials = true;
		std::size_t           calls     = 0;
		cuts.forEachRun(runs.data(),
		                runs.size(),
		                [&](const ccMeshBufferFill::RunCuts::Call& call)
		                {
			                ++calls;
			                for (GLsizei i = 0; i < call.rangeCount; ++i)
			                {
				                for (GLint p = call.firsts[i] / 3; p < (call.firsts[i] + call.counts[i]) / 3; ++p)
				                {
					                materials = materials && call.material == grid.mesh->getTriangleMtlIndex(static_cast<unsigned>(p));
					                got.push_back(static_cast<unsigned>(p));
				                }
			                }
		                });
		QVERIFY(materials);
		std::vector<unsigned> expected;
		for (unsigned t = 0; t < BigTriangleCount; ++t)
		{
			if (t < 65536 || t >= 2 * 65536)
			{
				expected.push_back(t);
			}
		}
		QVERIFY(got == expected);
		// the runs in block 1 only are not sent: fewer calls than runs
		QVERIFY(calls < runs.size());
	}

	//! I-1 of #19: the cuts reuse their storage from one frame to the next (no allocation per frame); a run with no
	//! drawn position makes no call
	void runCutsReuseTheirStorage()
	{
		using Range = ccBlockBoxes::Range;
		// one run per triangle (as the bench scene materialsAlt): 1,000,000 runs
		Runs runs;
		for (unsigned t = 0; t < 1000000; ++t)
		{
			runs.push_back(ccMeshBufferFill::Run{t, 1u, static_cast<int>(t % 2)});
		}
		ccMeshBufferFill::RunCuts cuts;
		const GLsizei*            firstFrame = nullptr;
		for (int frame = 0; frame < 3; ++frame)
		{
			// frame 0: 3 ranges; then 2 (fewer): the arrays stay where they are
			cuts.set(frame == 0 ? std::vector<Range>{{10, 2}, {500000, 3}, {999990, 10}} : std::vector<Range>{{20, 1}, {999999, 1}}, 3);
			std::size_t    calls   = 0;
			const GLsizei* storage = nullptr;
			cuts.forEachRun(runs.data(),
			                runs.size(),
			                [&](const ccMeshBufferFill::RunCuts::Call& call)
			                {
				                ++calls;
				                storage = call.counts;
			                });
			// one call per drawn triangle (each one is a run): 2 + 3 + 10, then 1 + 1
			QCOMPARE(calls, std::size_t(frame == 0 ? 15 : 2));
			if (frame == 0)
			{
				firstFrame = storage;
			}
			else
			{
				QCOMPARE(storage, firstFrame);
			}
		}
	}

	//! The Moving sequence is every N-th entry of its source, from entry 0 (#118): Full (no list) and Kept (a list)
	void strideIsEveryNth()
	{
		// a plain loop is the reference, apart from the code under test
		const std::vector<unsigned> kept{3, 4, 9, 10, 11, 20, 21, 40, 41, 42, 43};
		for (unsigned step : {0u, 1u, 2u, 3u, 4u, 10u, 11u, 12u, 1000u})
		{
			for (std::size_t count : {std::size_t(0), std::size_t(1), std::size_t(7), std::size_t(11), std::size_t(12)})
			{
				const unsigned n = std::max(step, 1u);
				// Full: the local numbers 0 to count - 1
				std::vector<unsigned> full;
				for (std::size_t i = 0; i < count; i += n)
				{
					full.push_back(static_cast<unsigned>(i));
				}
				std::vector<unsigned> out{77u, 78u}; // replaced
				ccMeshBufferFill::StrideTriangles(count, nullptr, step, out);
				QCOMPARE(out, full);

				// Kept: the entries of the list; a count past its size reads the list only
				std::vector<unsigned> fromList;
				for (std::size_t i = 0; i < std::min(count, kept.size()); i += n)
				{
					fromList.push_back(kept[i]);
				}
				out = {77u};
				ccMeshBufferFill::StrideTriangles(count, &kept, step, out);
				QCOMPARE(out, fromList);
			}
		}
	}

	//! N = ccGLDecimStepExact(count, limit): the Moving sequence holds ceil(count / N) triangles, at or below the limit
	void strideCountAtOrBelowLimit()
	{
		for (unsigned count : {1u, 2u, 99u, 100u, 101u, 65536u, 200001u})
		{
			for (unsigned limit : {1u, 2u, 3u, 50u, 100u, 65535u, 100000u, 4000000000u})
			{
				const unsigned        n = ccGLMovingLimit::Of(limit).step(count);
				std::vector<unsigned> out;
				ccMeshBufferFill::StrideTriangles(count, nullptr, n, out);
				QCOMPARE(n, ccGLDecimStepExact(count, limit));
				QCOMPARE(out.size(), static_cast<std::size_t>((static_cast<std::uint64_t>(count) + n - 1) / n));
				QVERIFY2(out.size() <= limit, qPrintable(QString("count %1, limit %2: %3 entries").arg(count).arg(limit).arg(out.size())));
				// the largest stride that stays at or below the limit: one step less would pass it
				QVERIFY(n == 1 || (static_cast<std::uint64_t>(count) + (n - 1) - 1) / (n - 1) > limit);
			}
		}
		// no limit: every triangle
		QCOMPARE(ccGLMovingLimit::None().step(65536u), 1u);
		QVERIFY(!ccGLMovingLimit::None().any());
		QVERIFY(ccGLMovingLimit::Of(0).any());
	}
};

QTEST_MAIN(TestMeshBufferFill)
#include "TestMeshBufferFill.moc"
