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
#include <ccColorScale.h>
#include <ccCoordinateSystem.h>
#include <ccGLBufferSlot.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccObject.h>
#include <ccPointCloud.h>
#include <ccPolyline.h>
#include <ccScalarField.h>
#include <ccSphere.h>
#include <ccSubMesh.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "StampTestHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QStringList>
#include <QTemporaryFile>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::ApplyModeToBoth;
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::FixedFrame;
	using CachedDrawTestHelpers::FrameAround;
	using CachedDrawTestHelpers::RebuildCounts;
	using CachedDrawTestHelpers::Render;
	using CachedDrawTestHelpers::ShowLikeParent;

	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;

	//! 16 full rows of quads, less the last quad: the last vertex of the cloud is not used
	/** shiftTriangleIndexes(1) then stays inside the cloud.
	 **/
	constexpr unsigned TriangleCount = 2 * MeshFixtures::GridWidth * 16 - 2;

	//! Smallest fraction of the image that the first frame must cover
	constexpr double MinDrawnFraction = 0.01;

	// the buffers that a row expects to be built by the frame after the change
	constexpr unsigned P  = ccMeshBufferBit(Kind::IdxPosition);
	constexpr unsigned C  = ccMeshBufferBit(Kind::IdxRGBA);
	constexpr unsigned S  = ccMeshBufferBit(Kind::IdxSFColor);
	constexpr unsigned N  = ccMeshBufferBit(Kind::IdxVertexNormal);
	constexpr unsigned EP = ccMeshBufferBit(Kind::ExpPosition);
	constexpr unsigned ET = ccMeshBufferBit(Kind::ExpTriNormal);
	constexpr unsigned EX = ccMeshBufferBit(Kind::ExpTexCoord);
	constexpr unsigned TI = ccMeshBufferBit(Kind::TrianglesIndexed);

	//! The entity that a row draws
	enum class Subject
	{
		Mesh,             //!< the grid mesh
		SubMesh,          //!< the sub-mesh of the grid (every third triangle)
		Sphere,           //!< a ccSphere
		CoordinateSystem, //!< a ccCoordinateSystem (planes only)
	};

	//! One change per touch site of the change stamps (Tasks 4 and 5), and the extra rows of Task 13
	enum class Change
	{
		// cloud
		CloudPointsHaveChanged,
		CloudColorsHaveChanged,
		CloudNormalsHaveChanged,
		CloudNotifyGeometryUpdate,
		CloudTranslate,
		CloudScalePositive,
		CloudScaleNegativeWithNormals,
		CloudAppend,
		CloudUnallocateNorms,
		CloudUnallocateColors,
		CloudSwapPoints,
		CloudFromFile,
		SetAssociatedCloud,
		// scalar field
		SFSetColorScale,
		SFSetColorRampSteps,
		SFComputeMinAndMax,
		SFSetMinDisplayed,
		SFSetMaxDisplayed,
		SFDisplayRange,
		SFSetSaturationStart,
		SFSetSaturationStop,
		SFSetLogScale,
		SFSetSymmetricalScale,
		SFShowNaNValuesInGrey,
		SFAlwaysShowZero,
		SFFromFile,
		DisplayedSFSwitched,
		// color scale
		ScaleUpdate,
		ScaleInsert,
		ScaleClear,
		ScaleRemove,
		ScaleSetAbsolute,
		ScaleSetRelative,
		// mesh triangles (and all three mesh stamps)
		MeshAddTriangle,
		MeshShiftTriangleIndexes,
		MeshFlipTriangles,
		MeshResize,
		MeshSwapTriangles,
		MeshMerge,
		MeshCreateNewMeshFromSelection,
		MeshFromFile,
		MeshMergeDuplicatedVertices,
		MeshNotifyMeshDataChanged,
		SphereSetDrawingPrecision,
		CoordinateSystemUpdateRepresentation,
		PrimitiveAppend,
		// per-triangle normals
		SetTriNormsTable,
		ComputeTriNormalsNewTable,
		ComputeTriNormalsExistingTable,
		GLTransformationTriNormals,
		GLTransformationVertexNormals,
		RemovePerTriangleNormalIndexes,
		ReservePerTriangleNormalIndexes,
		InvertPerTriangleNormals,
		InvertNormals,
		AddTriangleNormalIndexes,
		SetTriangleNormalIndexes,
		// texture coordinates
		SetTexCoordinatesTable,
		RemovePerTriangleTexCoordIndexes,
		ReservePerTriangleTexCoordIndexes,
		AddTriangleTexCoordIndexes,
		SetTriangleTexCoordIndexes,
		// sub-mesh
		SubMeshClear,
		SubMeshAddTriangleIndex,
		SubMeshAddTriangleIndexRange,
		SubMeshSetTriangleIndex,
		SubMeshResize,
		SubMeshCreateNewSubMeshFromSelection,
		SubMeshSetAssociatedMesh,
		SubMeshFromFile,
		SubMeshNotifyMeshDataChanged,
	};

	//! Opens the protected swapPoints of a ccPointCloud (the grid's cloud is a plain ccPointCloud)
	struct CloudAccess : public ccPointCloud
	{
		static void SwapPoints(ccPointCloud& cloud, unsigned first, unsigned second)
		{
			void (ccPointCloud::*swap)(unsigned, unsigned) = &CloudAccess::swapPoints;
			(cloud.*swap)(first, second);
		}
	};

	//! A relative color scale that no default scale resembles: black, magenta, white
	ccColorScale::Shared TestScale()
	{
		ccColorScale::Shared scale = ccColorScale::Create("freshness");
		scale->insert(ccColorScaleElement(0.0, Qt::black), false);
		scale->insert(ccColorScaleElement(0.5, Qt::magenta), false);
		scale->insert(ccColorScaleElement(1.0, Qt::white), true);
		return scale;
	}

	//! Moves the vertices of the rows 4 to 7 by half a row, with no notification
	/** \return the number of moved vertices
	 **/
	unsigned MovePointsInPlace(ccPointCloud& cloud)
	{
		unsigned moved = 0;
		for (unsigned i = 0; i < cloud.size(); ++i)
		{
			// an in-place write that no change stamp sees (the points are not const)
			CCVector3* p = const_cast<CCVector3*>(cloud.getPoint(i));
			if (p->y >= 4 && p->y < 8)
			{
				p->y += static_cast<PointCoordinateType>(0.5);
				++moved;
			}
		}
		return moved;
	}

	//! Writes white in every third color, with no notification
	void WriteColorsInPlace(ccPointCloud& cloud)
	{
		RGBAColorsTableType::Shared colors = cloud.rgbaColors();
		for (unsigned i = 0; i < cloud.size(); i += 3)
		{
			colors->setValue(i, ccColor::Rgba(255, 255, 255, 255));
		}
	}

	//! Writes other normal codes in every second normal, with no notification
	void WriteNormalsInPlace(ccPointCloud& cloud)
	{
		NormsIndexesTableType::Shared normals = cloud.normals();
		for (unsigned i = 0; i < cloud.size(); i += 2)
		{
			normals->setValue(i, static_cast<CompressedNormType>(1u + (i * 101u) % 65521u));
		}
	}

	//! Disables the vertices of a mesh and every child cloud: only the mesh is drawn
	void HideVertices(ccGenericMesh& mesh)
	{
		if (ccGenericPointCloud* vertices = mesh.getAssociatedCloud())
		{
			vertices->setEnabled(false);
		}
		for (unsigned i = 0; i < mesh.getChildrenNumber(); ++i)
		{
			ccHObject* child = mesh.getChild(i);
			if (child->isKindOf(CC_TYPES::POINT_CLOUD))
			{
				child->setEnabled(false);
			}
		}
	}

	//! Mask of the kinds whose rebuild count grew between two readings of RebuildCounts
	unsigned RebuiltKinds(const std::vector<unsigned>& before, const std::vector<unsigned>& after)
	{
		unsigned mask = 0;
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count) && k < before.size() && k < after.size(); ++k)
		{
			if (after[k] > before[k])
			{
				mask |= ccMeshBufferBit(static_cast<Kind>(k));
			}
		}
		return mask;
	}

	//! Names of the kinds of a mask (for readable failures)
	QString KindNames(unsigned mask)
	{
		static const char* const s_names[] = {"IdxPosition",
		                                      "IdxRGBA",
		                                      "IdxSFColor",
		                                      "IdxVertexNormal",
		                                      "ExpPosition",
		                                      "ExpRGBA",
		                                      "ExpSFColor",
		                                      "ExpVertexNormal",
		                                      "ExpTriNormal",
		                                      "ExpTexCoord",
		                                      "TrianglesIndexed",
		                                      "TrianglesExpanded",
		                                      "WireIndexed",
		                                      "WireExpanded",
		                                      "TrianglesIndexedKept",
		                                      "TrianglesExpandedKept",
		                                      "WireIndexedKept",
		                                      "WireExpandedKept",
		                                      "TrianglesIndexedMoving",
		                                      "TrianglesExpandedMoving",
		                                      "WireIndexedMoving",
		                                      "WireExpandedMoving"};
		static_assert(sizeof(s_names) / sizeof(s_names[0]) == static_cast<std::size_t>(Kind::Count), "one name per kind");

		QStringList names;
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
		{
			if (mask & ccMeshBufferBit(static_cast<Kind>(k)))
			{
				names << s_names[k];
			}
		}
		return names.isEmpty() ? QStringLiteral("(none)") : names.join('|');
	}

	//! A rotation of 20 degrees about the Z axis through a point
	ccGLMatrix RotationAbout(const CCVector3& center)
	{
		ccGLMatrix rotation;
		rotation.initFromParameters(static_cast<PointCoordinateType>(20.0 * M_PI / 180.0), CCVector3(0, 0, 1), CCVector3(0, 0, 0));
		rotation.setTranslation(center - rotation * center);
		return rotation;
	}

	//! Everything that one row builds. Members are destroyed in reverse order: the frame first.
	struct Scene
	{
		//! Second grid (other cloud, other parent, merged or written mesh). Outlives 'grid'.
		MeshFixtures::Grid gridB;
		//! The grid
		MeshFixtures::Grid                  grid;
		std::unique_ptr<ccSphere>           sphere;
		std::unique_ptr<ccCoordinateSystem> coordSystem;
		//! File of the round trips
		QTemporaryFile file;
		//! Index of a second scalar field of the grid's cloud
		int secondSF = -1;
		//! The fixed view around the drawn entity
		std::unique_ptr<FixedFrame> frame;

		//! The entity that the row draws
		ccGenericMesh* drawn = nullptr;
	};

	//! Fills the per-triangle normal indexes of every triangle but the last ones
	void AddTriangleNormalIndexes(ccMesh& mesh, unsigned count)
	{
		for (unsigned t = 0; t < count; ++t)
		{
			mesh.addTriangleNormalIndexes(static_cast<int>((t + 5) % MeshFixtures::TriNormalCount),
			                              static_cast<int>((t + 6) % MeshFixtures::TriNormalCount),
			                              static_cast<int>((t + 7) % MeshFixtures::TriNormalCount));
		}
	}

	//! Fills the texture coordinate indexes of the first 'count' triangles
	void AddTriangleTexCoordIndexes(ccMesh& mesh, unsigned count)
	{
		for (unsigned t = 0; t < count; ++t)
		{
			mesh.addTriangleTexCoordIndexes(static_cast<int>((t + 3) % MeshFixtures::TexCoordCount),
			                                static_cast<int>((t + 4) % MeshFixtures::TexCoordCount),
			                                static_cast<int>((t + 5) % MeshFixtures::TexCoordCount));
		}
	}
} // namespace

Q_DECLARE_METATYPE(Change)
Q_DECLARE_METATYPE(Subject)
Q_DECLARE_METATYPE(ccGenericMesh::DrawPath)

//! Each change of a source reaches the next cached frame: the cached picture equals the per-frame picture
class TestMeshCacheFreshness : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void changeShowsOnNextFrame_data();
	void changeShowsOnNextFrame();
	void getOwnBBAfterVertexMoveRebuildsNothing();
	void twoMeshesOnOneCloudBothRebuild();
	void hiddenMeshIsNotRebuilt();
	void hiddenSFChangeShowsNextFrame_data();
	void hiddenSFChangeShowsNextFrame();
	void switchToSFWithoutHiddenUsesUnfilteredKind();
	void drawDoesNotTouchVisibilityStamp_data();
	void drawDoesNotTouchVisibilityStamp();
	void hideOneMoreVertexNextFrame();
	void changeOneTriangleMaterialNextFrame();

  private:
	//! Builds the subject, sets the mode, sets the state before the first frame
	void setUp(Change change, Subject subject, Mode mode, Scene& scene, CC_DRAW_CONTEXT& ctx);
	//! Applies the change
	void apply(Change change, Scene& scene, CC_DRAW_CONTEXT& ctx);
};

void TestMeshCacheFreshness::init()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
}

void TestMeshCacheFreshness::cleanup()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
}

namespace
{
	//! Adds one row of changeShowsOnNextFrame
	/** \param rebuilt the buffers that the frame after the change builds
	    \param pictureChanges whether the picture after the change differs from the first one
	    \param firstPath the path of the first frame
	    \param drawsAfter false when the subject draws nothing after the change (an empty mesh returns before the path choice)
	**/
	void Row(const char* name,
	         Change      change,
	         Subject     subject,
	         Mode        mode,
	         unsigned    rebuilt,
	         bool        pictureChanges = true,
	         DrawPath    firstPath      = DrawPath::Cached,
	         bool        drawsAfter     = true)
	{
		QTest::newRow(name) << change << subject << mode << rebuilt << pictureChanges << firstPath << drawsAfter;
	}
} // namespace

void TestMeshCacheFreshness::changeShowsOnNextFrame_data()
{
	QTest::addColumn<Change>("change");
	QTest::addColumn<Subject>("subject");
	QTest::addColumn<Mode>("mode");
	QTest::addColumn<unsigned>("rebuilt");
	QTest::addColumn<bool>("pictureChanges");
	QTest::addColumn<DrawPath>("firstPath");
	QTest::addColumn<bool>("drawsAfter");

	const Subject M = Subject::Mesh;
	const Subject B = Subject::SubMesh;

	// cloud (Task 4). The indexed layout reads the cloud only: no index buffer is built again.
	Row("cloud pointsHaveChanged (vertex move, indexed layout)", Change::CloudPointsHaveChanged, M, Mode::RGB, P);
	// expanded layout (triangle normals): only the positions read the points; the triangle normals do not
	Row("cloud pointsHaveChanged (vertex move, expanded layout)", Change::CloudPointsHaveChanged, M, Mode::TriNormals, EP);
	Row("cloud colorsHaveChanged", Change::CloudColorsHaveChanged, M, Mode::RGB, C);
	Row("cloud normalsHaveChanged", Change::CloudNormalsHaveChanged, M, Mode::VertexNormals, N);
	Row("cloud notifyGeometryUpdate", Change::CloudNotifyGeometryUpdate, M, Mode::RGB, P);
	Row("cloud translate", Change::CloudTranslate, M, Mode::RGB, P);
	Row("cloud scale positive factors", Change::CloudScalePositive, M, Mode::RGB, P);
	Row("cloud scale negative factor with normals", Change::CloudScaleNegativeWithNormals, M, Mode::VertexNormals, P | N);
	// the appended points are used by no triangle: the picture stays
	Row("cloud append", Change::CloudAppend, M, Mode::RGB, P | C, false);
	// with no normals there is no light: only the positions are drawn
	Row("cloud unallocateNorms", Change::CloudUnallocateNorms, M, Mode::VertexNormals, P);
	Row("cloud unallocateColors", Change::CloudUnallocateColors, M, Mode::RGB, P);
	Row("cloud swapPoints", Change::CloudSwapPoints, M, Mode::RGB, P | C);
	Row("cloud fromFile round trip", Change::CloudFromFile, M, Mode::RGB, P | C);
	Row("setAssociatedCloud(other cloud)", Change::SetAssociatedCloud, M, Mode::RGB, P | C);

	// scalar field (Task 4): the SF color buffer only
	Row("sf setColorScale (color scale replaced)", Change::SFSetColorScale, M, Mode::SF, S);
	Row("sf setColorRampSteps", Change::SFSetColorRampSteps, M, Mode::SF, S);
	Row("sf computeMinAndMax (after in-place value writes)", Change::SFComputeMinAndMax, M, Mode::SF, S);
	Row("sf setMinDisplayed", Change::SFSetMinDisplayed, M, Mode::SF, S);
	Row("sf setMaxDisplayed", Change::SFSetMaxDisplayed, M, Mode::SF, S);
	Row("SF display range", Change::SFDisplayRange, M, Mode::SF, S);
	Row("sf setSaturationStart", Change::SFSetSaturationStart, M, Mode::SF, S);
	Row("sf setSaturationStop", Change::SFSetSaturationStop, M, Mode::SF, S);
	Row("sf setLogScale", Change::SFSetLogScale, M, Mode::SF, S);
	Row("sf setSymmetricalScale", Change::SFSetSymmetricalScale, M, Mode::SF, S);
	// the first frame draws the kept triangles of the hidden values (SF kind); grey values draw every triangle (first build of the unfiltered kind)
	Row("sf showNaNValuesInGrey (hidden values become grey)", Change::SFShowNaNValuesInGrey, M, Mode::SF, S | TI);
	// 'always show zero' is read by the color scale legend only
	Row("sf alwaysShowZero", Change::SFAlwaysShowZero, M, Mode::SF, S, false);
	Row("sf fromFile round trip", Change::SFFromFile, M, Mode::SF, S);
	Row("displayed SF switched", Change::DisplayedSFSwitched, M, Mode::SF, S);

	// color scale (Task 4), on a relative scale of the test
	Row("relative color scale edited in place, then update()", Change::ScaleUpdate, M, Mode::SF, S);
	Row("color scale insert", Change::ScaleInsert, M, Mode::SF, S);
	// a cleared scale keeps its last color table until the next update: the picture stays
	// (passes in release only: getColorByRelativePos asserts m_updated, which clear() resets)
	Row("color scale clear", Change::ScaleClear, M, Mode::SF, S, false);
	Row("color scale remove", Change::ScaleRemove, M, Mode::SF, S);
	// the scalar field reads the scale bounds when the scale is set (setColorScale): the picture stays
	Row("color scale setAbsolute", Change::ScaleSetAbsolute, M, Mode::SF, S, false);
	Row("color scale setRelative", Change::ScaleSetRelative, M, Mode::SF, S, false);

	// mesh triangles (Task 5). Indexed layout: the index buffer only.
	Row("mesh addTriangle", Change::MeshAddTriangle, M, Mode::RGB, TI);
	Row("mesh shiftTriangleIndexes", Change::MeshShiftTriangleIndexes, M, Mode::RGB, TI);
	// flipTriangles swaps the vertices of each triangle, not its per-triangle normal indexes:
	// each corner gets another normal. Expanded layout: positions and triangle normals.
	Row("mesh flipTriangles", Change::MeshFlipTriangles, M, Mode::TriNormals, EP | ET);
	// all three mesh stamps. Expanded layout (texture): no index buffer for a ccMesh.
	Row("mesh resize", Change::MeshResize, M, Mode::Texture, EP | EX);
	// every per-triangle table is swapped with the triangles: the picture stays
	Row("mesh swapTriangles", Change::MeshSwapTriangles, M, Mode::Texture, EP | EX, false);
	Row("mesh merge", Change::MeshMerge, M, Mode::RGB, P | C | TI);
	Row("mesh createNewMeshFromSelection (with removal)", Change::MeshCreateNewMeshFromSelection, M, Mode::RGB, P | C | TI);
	Row("mesh fromFile round trip", Change::MeshFromFile, M, Mode::RGB, TI);
	Row("mesh mergeDuplicatedVertices", Change::MeshMergeDuplicatedVertices, M, Mode::RGB, P | C | TI);
	Row("notifyMeshDataChanged after an in-place triangle write", Change::MeshNotifyMeshDataChanged, M, Mode::RGB, TI);
	Row("primitive setDrawingPrecision (ccSphere)", Change::SphereSetDrawingPrecision, Subject::Sphere, Mode::VertexNormals, P | N | TI);
	Row("coordinate system updateRepresentation", Change::CoordinateSystemUpdateRepresentation, Subject::CoordinateSystem, Mode::RGB, P | C | TI);
	Row("primitive operator+=", Change::PrimitiveAppend, Subject::Sphere, Mode::VertexNormals, P | N | TI);

	// per-triangle normals (Task 5). Expanded layout: positions and triangle normals.
	Row("setTriNormsTable", Change::SetTriNormsTable, M, Mode::TriNormals, ET);
	// from the indexed layout (vertex normals) to the expanded layout: first build
	Row("computePerTriangleNormals (new table)", Change::ComputeTriNormalsNewTable, M, Mode::TriNormals, EP | ET);
	Row("computePerTriangleNormals (existing table)", Change::ComputeTriNormalsExistingTable, M, Mode::TriNormals, ET);
	Row("applyGLTransformation_recursive (triangle normals)", Change::GLTransformationTriNormals, M, Mode::TriNormals, EP | ET);
	// positions and vertex normals; no index buffer
	Row("applyGLTransformation_recursive (vertex normals)", Change::GLTransformationVertexNormals, M, Mode::VertexNormals, P | N);
	// to the indexed layout (vertex normals): first build
	Row("removePerTriangleNormalIndexes", Change::RemovePerTriangleNormalIndexes, M, Mode::TriNormals, P | N | TI);
	// from the indexed layout: the reserved table is filled, then the expanded layout is drawn (first build)
	Row("reservePerTriangleNormalIndexes (then filled)", Change::ReservePerTriangleNormalIndexes, M, Mode::TriNormals, EP | ET);
	Row("invertPerTriangleNormals", Change::InvertPerTriangleNormals, M, Mode::TriNormals, ET);
	Row("invertNormals", Change::InvertNormals, M, Mode::TriNormals, ET);
	// the last index makes the table complete: from the indexed layout to the expanded layout
	Row("addTriangleNormalIndexes (last triangle)", Change::AddTriangleNormalIndexes, M, Mode::TriNormals, EP | ET);
	Row("setTriangleNormalIndexes", Change::SetTriangleNormalIndexes, M, Mode::TriNormals, ET);

	// texture coordinates (Task 5). Expanded layout: positions and texture coordinates.
	Row("setTexCoordinatesTable", Change::SetTexCoordinatesTable, M, Mode::Texture, EX);
	// no texture: the material color on the indexed layout (first build)
	Row("removePerTriangleTexCoordIndexes", Change::RemovePerTriangleTexCoordIndexes, M, Mode::Texture, P | TI);
	Row("reservePerTriangleTexCoordIndexes (then filled)", Change::ReservePerTriangleTexCoordIndexes, M, Mode::Texture, EP | EX);
	Row("addTriangleTexCoordIndexes (last triangle)", Change::AddTriangleTexCoordIndexes, M, Mode::Texture, EP | EX);
	Row("setTriangleTexCoordIndexes", Change::SetTriangleTexCoordIndexes, M, Mode::Texture, EX);

	// sub-mesh (Task 5): the index buffer of the sub-mesh only
	// an empty sub-mesh returns before the path choice: nothing is drawn, nothing is built
	Row("sub-mesh clear", Change::SubMeshClear, B, Mode::RGB, 0, true, DrawPath::Cached, false);
	Row("sub-mesh addTriangleIndex(unsigned)", Change::SubMeshAddTriangleIndex, B, Mode::RGB, TI);
	Row("sub-mesh addTriangleIndex(unsigned, unsigned)", Change::SubMeshAddTriangleIndexRange, B, Mode::RGB, TI);
	Row("sub-mesh setTriangleIndex", Change::SubMeshSetTriangleIndex, B, Mode::RGB, TI);
	Row("sub-mesh resize", Change::SubMeshResize, B, Mode::RGB, TI);
	Row("sub-mesh createNewSubMeshFromSelection (with removal)", Change::SubMeshCreateNewSubMeshFromSelection, B, Mode::RGB, TI);
	// the vertex buffers of the new parent are built for the first time
	Row("sub-mesh setAssociatedMesh", Change::SubMeshSetAssociatedMesh, B, Mode::RGB, P | C | TI);
	Row("sub-mesh fromFile round trip", Change::SubMeshFromFile, B, Mode::RGB, TI);
	Row("sub-mesh notifyMeshDataChanged after an in-place parent triangle write", Change::SubMeshNotifyMeshDataChanged, B, Mode::RGB, TI);
}

void TestMeshCacheFreshness::setUp(Change change, Subject subject, Mode mode, Scene& scene, CC_DRAW_CONTEXT& ctx)
{
	MeshFixtures::Grid& grid = scene.grid;

	switch (subject)
	{
	case Subject::Mesh:
	case Subject::SubMesh:
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		break;
	case Subject::Sphere:
		scene.sphere = std::make_unique<ccSphere>(static_cast<PointCoordinateType>(1), nullptr, QString(), 8u);
		QVERIFY(scene.sphere->size() != 0);
		break;
	case Subject::CoordinateSystem:
		scene.coordSystem = std::make_unique<ccCoordinateSystem>(nullptr);
		QCOMPARE(scene.coordSystem->size(), 6u);
		scene.coordSystem->showAxisLines(false);
		break;
	}

	// the second grid: a different color pattern, so a switch to it shows
	switch (change)
	{
	case Change::CloudFromFile:
	case Change::SetAssociatedCloud:
	case Change::MeshMerge:
	case Change::SubMeshSetAssociatedMesh:
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, scene.gridB));
		WriteColorsInPlace(*scene.gridB.cloud);
		scene.gridB.cloud->colorsHaveChanged();
		QVERIFY(applyMode(*scene.gridB.mesh, ctx, Mode::RGB));
		break;
	case Change::MeshFromFile:
		// half the triangles: the same vertex numbers, inside the grid's cloud
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount / 2, scene.gridB));
		QVERIFY(applyMode(*scene.gridB.mesh, ctx, Mode::RGB));
		break;
	default:
		break;
	}

	// the mode
	switch (subject)
	{
	case Subject::Mesh:
		QVERIFY(applyMode(*grid.mesh, ctx, mode));
		grid.mesh->setName(QString());
		scene.drawn = grid.mesh.get();
		break;
	case Subject::SubMesh:
		QVERIFY(ApplyModeToBoth(grid, *grid.sub, ctx, mode));
		scene.drawn = grid.sub.get();
		break;
	case Subject::Sphere:
		QVERIFY(applyMode(*scene.sphere, ctx, mode));
		QVERIFY(scene.sphere->getAssociatedCloud()->hasNormals());
		scene.drawn = scene.sphere.get();
		break;
	case Subject::CoordinateSystem:
		QVERIFY(applyMode(*scene.coordSystem, ctx, mode));
		QVERIFY(scene.coordSystem->getAssociatedCloud()->hasColors());
		scene.drawn = scene.coordSystem.get();
		break;
	}

	ccMesh* mesh = grid.mesh.get();

	// the state before the first frame
	switch (change)
	{
	case Change::SFComputeMinAndMax:
		QVERIFY(grid.sf);
		break;
	case Change::SFShowNaNValuesInGrey:
		grid.sf->setMinDisplayed(300);
		grid.sf->showNaNValuesInGrey(false);
		QVERIFY(grid.sf->mayHaveHiddenValues());
		break;
	case Change::DisplayedSFSwitched:
	{
		scene.secondSF = grid.cloud->addScalarField("grid.sf2");
		QVERIFY(scene.secondSF > 0);
		ccScalarField* sf2 = grid.cloud->getCCScalarField(scene.secondSF).get();
		QVERIFY(sf2);
		for (unsigned i = 0; i < sf2->size(); ++i)
		{
			sf2->setValue(i, static_cast<ScalarType>((i * 7u) % 13u));
		}
		sf2->computeMinAndMax();
		grid.cloud->setCurrentDisplayedScalarField(0);
		QCOMPARE(grid.cloud->getCurrentDisplayedScalarField().get(), grid.sf);
		break;
	}
	case Change::ScaleUpdate:
	case Change::ScaleInsert:
	case Change::ScaleClear:
	case Change::ScaleRemove:
	case Change::ScaleSetAbsolute:
		grid.sf->setColorScale(TestScale());
		QVERIFY(grid.sf->getColorScale()->isRelative());
		break;
	case Change::ScaleSetRelative:
	{
		ccColorScale::Shared scale = TestScale();
		scale->setAbsolute(0.0, 300.0);
		grid.sf->setColorScale(scale);
		QVERIFY(!grid.sf->getColorScale()->isRelative());
		break;
	}
	case Change::MeshMergeDuplicatedVertices:
		// row 5 lands on row 4: the triangles between them are flat, and the colors of row 5 are kept apart
		for (unsigned x = 0; x <= MeshFixtures::GridWidth; ++x)
		{
			const unsigned row4                       = 4 * (MeshFixtures::GridWidth + 1) + x;
			const unsigned row5                       = 5 * (MeshFixtures::GridWidth + 1) + x;
			*const_cast<CCVector3*>(grid.cloud->getPoint(row5)) = *grid.cloud->getPoint(row4);
		}
		grid.cloud->pointsHaveChanged();
		break;
	case Change::ComputeTriNormalsNewTable:
		mesh->clearTriNormals();
		QVERIFY(!mesh->hasTriNormals());
		break;
	case Change::ComputeTriNormalsExistingTable:
	{
		QVERIFY(mesh->computePerTriangleNormals());
		NormsIndexesTableType::Shared table = mesh->getTriNormsTable();
		QVERIFY(table && table->size() >= mesh->size());
		// other normals, then a notification: the first frame shows them
		for (unsigned i = 0; i < table->size(); ++i)
		{
			table->setValue(i, static_cast<CompressedNormType>(1u + (i * 4099u) % 65521u));
		}
		mesh->notifyMeshDataChanged();
		break;
	}
	case Change::ReservePerTriangleNormalIndexes:
		mesh->removePerTriangleNormalIndexes();
		QVERIFY(!mesh->hasTriNormals());
		break;
	case Change::AddTriangleNormalIndexes:
		mesh->removePerTriangleNormalIndexes();
		QVERIFY(mesh->reservePerTriangleNormalIndexes());
		AddTriangleNormalIndexes(*mesh, mesh->size() - 1);
		QVERIFY(!mesh->hasTriNormals());
		break;
	case Change::ReservePerTriangleTexCoordIndexes:
		mesh->removePerTriangleTexCoordIndexes();
		QVERIFY(!mesh->hasTextures());
		break;
	case Change::AddTriangleTexCoordIndexes:
		mesh->removePerTriangleTexCoordIndexes();
		QVERIFY(mesh->reservePerTriangleTexCoordIndexes());
		AddTriangleTexCoordIndexes(*mesh, mesh->size() - 1);
		QVERIFY(!mesh->hasTextures());
		break;
	default:
		break;
	}

	// the fixed view, around the subject as it is before the change
	ccGenericMesh& drawn = *scene.drawn;
	scene.frame          = std::make_unique<FixedFrame>(drawn, FrameAround(drawn.getOwnBB()));
	HideVertices(drawn);
}

void TestMeshCacheFreshness::apply(Change change, Scene& scene, CC_DRAW_CONTEXT& ctx)
{
	MeshFixtures::Grid& grid  = scene.grid;
	ccMesh*             mesh  = grid.mesh.get();
	ccPointCloud*       cloud = grid.cloud;
	ccScalarField*      sf    = grid.sf;

	switch (change)
	{
	// cloud
	case Change::CloudPointsHaveChanged:
		QVERIFY(MovePointsInPlace(*cloud) != 0);
		cloud->pointsHaveChanged();
		break;
	case Change::CloudColorsHaveChanged:
		WriteColorsInPlace(*cloud);
		cloud->colorsHaveChanged();
		break;
	case Change::CloudNormalsHaveChanged:
		WriteNormalsInPlace(*cloud);
		cloud->normalsHaveChanged();
		break;
	case Change::CloudNotifyGeometryUpdate:
		QVERIFY(MovePointsInPlace(*cloud) != 0);
		// public in ccHObject
		static_cast<ccHObject*>(cloud)->notifyGeometryUpdate();
		break;
	case Change::CloudTranslate:
		cloud->translate(CCVector3(20, 2, 0));
		break;
	case Change::CloudScalePositive:
		cloud->scale(static_cast<PointCoordinateType>(1.25), static_cast<PointCoordinateType>(1.5), 1);
		break;
	case Change::CloudScaleNegativeWithNormals:
		QVERIFY(cloud->hasNormals());
		cloud->scale(-1, 1, 1, mesh->getOwnBB().getCenter());
		break;
	case Change::CloudAppend:
	{
		ccPointCloud added("added");
		QVERIFY(StampTestHelpers::FillCloud(added));
		const unsigned sizeBefore = cloud->size();
		cloud->append(&added, sizeBefore);
		QCOMPARE(cloud->size(), sizeBefore + 4u);
		break;
	}
	case Change::CloudUnallocateNorms:
		cloud->unallocateNorms();
		QVERIFY(!cloud->hasNormals());
		break;
	case Change::CloudUnallocateColors:
		cloud->unallocateColors();
		QVERIFY(!cloud->hasColors());
		break;
	case Change::CloudSwapPoints:
	{
		// vertex 0 (bottom left) and a vertex of the top row: both are used
		const unsigned far = 16 * (MeshFixtures::GridWidth + 1) + 200;
		CloudAccess::SwapPoints(*cloud, 0, far);
		QCOMPARE(cloud->getPoint(0)->x, static_cast<PointCoordinateType>(200));
		break;
	}
	case Change::CloudFromFile:
	{
		QVERIFY(scene.file.open());
		QVERIFY(scene.gridB.cloud->toFile(scene.file, StampTestHelpers::FileVersion()));
		QVERIFY(scene.file.seek(0));
		QCOMPARE(ccObject::ReadClassIDFromFile(scene.file, StampTestHelpers::FileVersion()), cloud->getClassID());
		ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
		QVERIFY(cloud->fromFile(scene.file, context));
		QCOMPARE(cloud->size(), scene.gridB.cloud->size());
		break;
	}
	case Change::SetAssociatedCloud:
		mesh->setAssociatedCloud(scene.gridB.cloud);
		QCOMPARE(mesh->getAssociatedCloud(), static_cast<ccGenericPointCloud*>(scene.gridB.cloud));
		break;

	// scalar field
	case Change::SFSetColorScale:
	{
		ccColorScale::Shared scale = TestScale();
		QVERIFY(sf->getColorScale() != scale);
		sf->setColorScale(scale);
		break;
	}
	case Change::SFSetColorRampSteps:
		sf->setColorRampSteps(4);
		QCOMPARE(sf->getColorRampSteps(), 4u);
		break;
	case Change::SFComputeMinAndMax:
		// values written in place: the scalar field learns of them by computeMinAndMax
		for (unsigned i = 0; i < sf->size(); ++i)
		{
			sf->setValue(i, static_cast<ScalarType>(3000u + (i * 17u) % 211u));
		}
		sf->computeMinAndMax();
		break;
	case Change::SFSetMinDisplayed:
		sf->setMinDisplayed(300);
		break;
	case Change::SFSetMaxDisplayed:
		sf->setMaxDisplayed(700);
		break;
	case Change::SFDisplayRange:
		sf->setMinDisplayed(200);
		sf->setMaxDisplayed(800);
		break;
	case Change::SFSetSaturationStart:
		sf->setSaturationStart(500);
		break;
	case Change::SFSetSaturationStop:
		sf->setSaturationStop(300);
		break;
	case Change::SFSetLogScale:
		QVERIFY(!sf->logScale());
		sf->setLogScale(true);
		break;
	case Change::SFSetSymmetricalScale:
		QVERIFY(!sf->symmetricalScale());
		sf->setSymmetricalScale(true);
		break;
	case Change::SFShowNaNValuesInGrey:
		sf->showNaNValuesInGrey(true);
		QVERIFY(!sf->mayHaveHiddenValues());
		break;
	case Change::SFAlwaysShowZero:
		sf->alwaysShowZero(true);
		break;
	case Change::SFFromFile:
	{
		ccScalarField other(*sf);
		for (unsigned i = 0; i < other.size(); ++i)
		{
			other.setValue(i, static_cast<ScalarType>((i * 29u) % 1009u));
		}
		other.computeMinAndMax();
		QVERIFY(scene.file.open());
		QVERIFY(other.toFile(scene.file, StampTestHelpers::FileVersion()));
		QVERIFY(scene.file.seek(0));
		ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
		QVERIFY(sf->fromFile(scene.file, context));
		QCOMPARE(sf->size(), other.size());
		break;
	}
	case Change::DisplayedSFSwitched:
		cloud->setCurrentDisplayedScalarField(scene.secondSF);
		QVERIFY(cloud->getCurrentDisplayedScalarField().get() != sf);
		break;

	// color scale
	case Change::ScaleUpdate:
	{
		ccColorScale::Shared scale = sf->getColorScale();
		scale->step(1).setColor(Qt::cyan);
		scale->update();
		break;
	}
	case Change::ScaleInsert:
		sf->getColorScale()->insert(ccColorScaleElement(0.25, Qt::yellow), true);
		QCOMPARE(sf->getColorScale()->stepCount(), 4);
		break;
	case Change::ScaleClear:
		sf->getColorScale()->clear();
		QCOMPARE(sf->getColorScale()->stepCount(), 0);
		break;
	case Change::ScaleRemove:
		sf->getColorScale()->remove(1, true);
		QCOMPARE(sf->getColorScale()->stepCount(), 2);
		break;
	case Change::ScaleSetAbsolute:
		sf->getColorScale()->setAbsolute(0.0, 300.0);
		QVERIFY(!sf->getColorScale()->isRelative());
		break;
	case Change::ScaleSetRelative:
		sf->getColorScale()->setRelative();
		QVERIFY(sf->getColorScale()->isRelative());
		break;

	// mesh triangles
	case Change::MeshAddTriangle:
	{
		// three vertices at height 2 (the middle of the heights) over the whole grid
		const unsigned topLeft = 16 * (MeshFixtures::GridWidth + 1) + 4;
		QCOMPARE(cloud->getPoint(1)->z, static_cast<PointCoordinateType>(2));
		QCOMPARE(cloud->getPoint(251)->z, static_cast<PointCoordinateType>(2));
		QCOMPARE(cloud->getPoint(topLeft)->z, static_cast<PointCoordinateType>(2));
		mesh->addTriangle(1, 251, topLeft);
		QCOMPARE(mesh->size(), TriangleCount + 1);
		break;
	}
	case Change::MeshShiftTriangleIndexes:
	{
		unsigned maxVertex = 0;
		QVERIFY(mesh->indexCache().maxVertexIndex(maxVertex));
		QVERIFY(maxVertex + 1 < cloud->size());
		mesh->shiftTriangleIndexes(1);
		break;
	}
	case Change::MeshFlipTriangles:
		mesh->flipTriangles();
		break;
	case Change::MeshResize:
		QVERIFY(mesh->resize(TriangleCount / 2));
		QCOMPARE(mesh->size(), TriangleCount / 2);
		QVERIFY(mesh->hasTextures());
		break;
	case Change::MeshSwapTriangles:
		mesh->swapTriangles(0, TriangleCount - 1);
		break;
	case Change::MeshMerge:
	{
		scene.gridB.cloud->translate(CCVector3(64, 4, static_cast<PointCoordinateType>(0.5)));
		const unsigned vertexCount = cloud->size();
		QVERIFY(mesh->merge(scene.gridB.mesh.get(), false));
		QCOMPARE(mesh->size(), 2 * TriangleCount);
		QCOMPARE(mesh->getAssociatedCloud()->size(), 2 * vertexCount);
		break;
	}
	case Change::MeshCreateNewMeshFromSelection:
	{
		// the triangles with all three vertices right of x = 128 move to the new mesh
		QVERIFY(cloud->resetVisibilityArray());
		for (unsigned i = 0; i < cloud->size(); ++i)
		{
			if (cloud->getPoint(i)->x < 128)
			{
				cloud->getTheVisibilityArray()[i] = CCCoreLib::POINT_HIDDEN;
			}
		}
		std::unique_ptr<ccMesh> part(mesh->createNewMeshFromSelection(true));
		QVERIFY(part);
		QVERIFY(part->size() != 0);
		QCOMPARE(mesh->size() + part->size(), TriangleCount);
		QVERIFY(!cloud->isVisibilityTableInstantiated());
		break;
	}
	case Change::MeshFromFile:
	{
		QVERIFY(scene.file.open());
		QVERIFY(scene.gridB.mesh->toFile(scene.file, StampTestHelpers::FileVersion()));
		QVERIFY(scene.file.seek(0));
		QCOMPARE(ccObject::ReadClassIDFromFile(scene.file, StampTestHelpers::FileVersion()), mesh->getClassID());
		ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
		QVERIFY(mesh->fromFile(scene.file, context));
		QCOMPARE(mesh->size(), TriangleCount / 2);
		// the file holds the display state of the other mesh, and its cloud as a new child
		QCOMPARE(mesh->getAssociatedCloud(), static_cast<ccGenericPointCloud*>(cloud));
		QVERIFY(applyMode(*mesh, ctx, Mode::RGB));
		mesh->setName(QString());
		break;
	}
	case Change::MeshMergeDuplicatedVertices:
	{
		const unsigned vertexCount = cloud->size();
		QVERIFY(mesh->mergeDuplicatedVertices());
		// the mesh has a new cloud: 'cloud' is deleted
		QVERIFY(mesh->getAssociatedCloud());
		QVERIFY(mesh->getAssociatedCloud()->size() < vertexCount);
		grid.cloud = nullptr;
		grid.sf    = nullptr;
		break;
	}
	case Change::MeshNotifyMeshDataChanged:
		for (unsigned t = 0; t < mesh->size(); ++t)
		{
			CCCoreLib::VerticesIndexes* tri = mesh->getTriangleVertIndexes(t);
			++tri->i1;
			++tri->i2;
			++tri->i3;
		}
		mesh->notifyMeshDataChanged();
		break;
	case Change::SphereSetDrawingPrecision:
	{
		const unsigned sizeBefore = scene.sphere->size();
		QVERIFY(scene.sphere->setDrawingPrecision(scene.sphere->getDrawingPrecision() * 2));
		QVERIFY(scene.sphere->size() > sizeBefore);
		break;
	}
	case Change::CoordinateSystemUpdateRepresentation:
		// setDisplayScale calls updateRepresentation
		scene.coordSystem->setDisplayScale(scene.coordSystem->getDisplayScale() * 2);
		QCOMPARE(scene.coordSystem->size(), 6u);
		break;
	case Change::PrimitiveAppend:
	{
		const unsigned sizeBefore = scene.sphere->size();
		ccGLMatrix     shift;
		shift.setTranslation(CCVector3(static_cast<PointCoordinateType>(1.2), 0, 0));
		ccSphere other(static_cast<PointCoordinateType>(0.5), &shift, QString(), 8u);
		*scene.sphere += other;
		QCOMPARE(scene.sphere->size(), sizeBefore + other.size());
		break;
	}

	// per-triangle normals
	case Change::SetTriNormsTable:
	{
		NormsIndexesTableType::Shared table = std::make_shared<NormsIndexesTableType>();
		QVERIFY(table->reserveSafe(MeshFixtures::TriNormalCount));
		for (unsigned i = 0; i < MeshFixtures::TriNormalCount; ++i)
		{
			table->emplace_back(static_cast<CompressedNormType>(20000u + i * 7u));
		}
		mesh->setTriNormsTable(table);
		QCOMPARE(mesh->getTriNormsTable(), table);
		QVERIFY(mesh->hasTriNormals());
		break;
	}
	case Change::ComputeTriNormalsNewTable:
		QVERIFY(mesh->computePerTriangleNormals());
		QVERIFY(mesh->hasTriNormals());
		break;
	case Change::ComputeTriNormalsExistingTable:
	{
		NormsIndexesTableType::Shared table = mesh->getTriNormsTable();
		QVERIFY(mesh->computePerTriangleNormals());
		QCOMPARE(mesh->getTriNormsTable(), table);
		break;
	}
	case Change::GLTransformationTriNormals:
	case Change::GLTransformationVertexNormals:
		mesh->setGLTransformation(RotationAbout(mesh->getOwnBB().getCenter()));
		mesh->applyGLTransformation_recursive();
		break;
	case Change::RemovePerTriangleNormalIndexes:
		mesh->removePerTriangleNormalIndexes();
		QVERIFY(!mesh->hasTriNormals());
		break;
	case Change::ReservePerTriangleNormalIndexes:
		QVERIFY(mesh->reservePerTriangleNormalIndexes());
		AddTriangleNormalIndexes(*mesh, mesh->size());
		QVERIFY(mesh->hasTriNormals());
		break;
	case Change::InvertPerTriangleNormals:
		mesh->invertPerTriangleNormals();
		break;
	case Change::InvertNormals:
		mesh->invertNormals();
		break;
	case Change::AddTriangleNormalIndexes:
		mesh->addTriangleNormalIndexes(0, 1, 2);
		QVERIFY(mesh->hasTriNormals());
		break;
	case Change::SetTriangleNormalIndexes:
		for (unsigned t = 0; t < mesh->size(); ++t)
		{
			mesh->setTriangleNormalIndexes(t,
			                               static_cast<int>((t + 5) % MeshFixtures::TriNormalCount),
			                               static_cast<int>((t + 6) % MeshFixtures::TriNormalCount),
			                               static_cast<int>((t + 7) % MeshFixtures::TriNormalCount));
		}
		break;

	// texture coordinates
	case Change::SetTexCoordinatesTable:
	{
		TextureCoordsContainer::Shared table = std::make_shared<TextureCoordsContainer>();
		QVERIFY(table->reserveSafe(MeshFixtures::TexCoordCount));
		for (unsigned i = 0; i < MeshFixtures::TexCoordCount; ++i)
		{
			table->emplace_back(TexCoords2D(0.1f + static_cast<float>(i) * 0.37f, 0.9f - static_cast<float>(i) * 0.21f));
		}
		mesh->setTexCoordinatesTable(table);
		QCOMPARE(mesh->getTexCoordinatesTable(), table);
		QVERIFY(mesh->hasTextures());
		break;
	}
	case Change::RemovePerTriangleTexCoordIndexes:
		mesh->removePerTriangleTexCoordIndexes();
		QVERIFY(!mesh->hasTextures());
		break;
	case Change::ReservePerTriangleTexCoordIndexes:
		QVERIFY(mesh->reservePerTriangleTexCoordIndexes());
		AddTriangleTexCoordIndexes(*mesh, mesh->size());
		QVERIFY(mesh->hasTextures());
		break;
	case Change::AddTriangleTexCoordIndexes:
		mesh->addTriangleTexCoordIndexes(0, 1, 2);
		QVERIFY(mesh->hasTextures());
		break;
	case Change::SetTriangleTexCoordIndexes:
		for (unsigned t = 0; t < mesh->size(); ++t)
		{
			mesh->setTriangleTexCoordIndexes(t,
			                                 static_cast<int>((t + 3) % MeshFixtures::TexCoordCount),
			                                 static_cast<int>((t + 4) % MeshFixtures::TexCoordCount),
			                                 static_cast<int>((t + 5) % MeshFixtures::TexCoordCount));
		}
		break;

	// sub-mesh
	case Change::SubMeshClear:
		grid.sub->clear(false);
		QCOMPARE(grid.sub->size(), 0u);
		break;
	case Change::SubMeshAddTriangleIndex:
	{
		const unsigned sizeBefore = grid.sub->size();
		for (unsigned t = 1; t < TriangleCount; t += 3)
		{
			QVERIFY(grid.sub->addTriangleIndex(t));
		}
		QVERIFY(grid.sub->size() > sizeBefore);
		break;
	}
	case Change::SubMeshAddTriangleIndexRange:
	{
		const unsigned sizeBefore = grid.sub->size();
		QVERIFY(grid.sub->addTriangleIndex(1, TriangleCount / 2));
		QCOMPARE(grid.sub->size(), sizeBefore + TriangleCount / 2 - 1);
		break;
	}
	case Change::SubMeshSetTriangleIndex:
		for (unsigned i = 0; i < grid.sub->size(); ++i)
		{
			grid.sub->setTriangleIndex(i, grid.sub->getTriGlobalIndex(i) + 1);
		}
		break;
	case Change::SubMeshResize:
		QVERIFY(grid.sub->resize(grid.sub->size() / 2));
		break;
	case Change::SubMeshCreateNewSubMeshFromSelection:
	{
		// the first half goes to the new sub-mesh. One entry per triangle of the parent:
		// the triangle number in the new sub-mesh's mesh (here the same mesh), or -1.
		const unsigned   sizeBefore = grid.sub->size();
		const unsigned   half       = sizeBefore / 2;
		std::vector<int> selected(mesh->size(), -1);
		for (unsigned i = 0; i < half; ++i)
		{
			const unsigned globalIndex = grid.sub->getTriGlobalIndex(i);
			selected[globalIndex]      = static_cast<int>(globalIndex);
		}
		std::unique_ptr<ccSubMesh> part(grid.sub->createNewSubMeshFromSelection(true, selected));
		QVERIFY(part);
		QCOMPARE(part->size(), half);
		QCOMPARE(grid.sub->size(), sizeBefore - half);
		break;
	}
	case Change::SubMeshSetAssociatedMesh:
		grid.sub->setAssociatedMesh(*scene.gridB.mesh);
		QCOMPARE(grid.sub->getAssociatedMesh(), scene.gridB.mesh.get());
		break;
	case Change::SubMeshFromFile:
	{
		// the triangles 1, 4, 7...
		ccSubMesh other(*mesh);
		for (unsigned t = 1; t < TriangleCount; t += 3)
		{
			QVERIFY(other.addTriangleIndex(t));
		}
		QVERIFY(scene.file.open());
		QVERIFY(other.toFile(scene.file, StampTestHelpers::FileVersion()));
		QVERIFY(scene.file.seek(0));
		QCOMPARE(ccObject::ReadClassIDFromFile(scene.file, StampTestHelpers::FileVersion()), grid.sub->getClassID());
		ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
		QVERIFY(grid.sub->fromFile(scene.file, context));
		QCOMPARE(grid.sub->size(), other.size());
		QCOMPARE(grid.sub->getAssociatedMesh(), mesh);
		// the file holds the display state of the other sub-mesh
		ShowLikeParent(*grid.sub, *mesh);
		break;
	}
	case Change::SubMeshNotifyMeshDataChanged:
		// the parent's triangles of the sub-mesh are written in place: only the sub-mesh is told
		for (unsigned i = 0; i < grid.sub->size(); ++i)
		{
			CCCoreLib::VerticesIndexes* tri = mesh->getTriangleVertIndexes(grid.sub->getTriGlobalIndex(i));
			++tri->i1;
			++tri->i2;
			++tri->i3;
		}
		grid.sub->notifyMeshDataChanged();
		break;
	}

	HideVertices(*scene.drawn);
}

void TestMeshCacheFreshness::changeShowsOnNextFrame()
{
	QFETCH(Change, change);
	QFETCH(Subject, subject);
	QFETCH(Mode, mode);
	QFETCH(unsigned, rebuilt);
	QFETCH(bool, pictureChanges);
	QFETCH(DrawPath, firstPath);
	QFETCH(bool, drawsAfter);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// destroyed before the harness
	Scene scene;
	setUp(change, subject, mode, scene, h.context());
	if (QTest::currentTestFailed())
		return;
	QVERIFY(scene.drawn && scene.frame);
	ccGenericMesh& drawn = *scene.drawn;

	// first frame: the caches are built and fresh
	const QImage first = Render(h, *scene.frame, true);
	QVERIFY(!first.isNull());
	QCOMPARE(drawn.lastDrawPath(), firstPath);
	const double drawn1 = GLTestHarness::DrawnFraction(first);
	QVERIFY2(drawn1 > MinDrawnFraction, qPrintable(QString::number(drawn1)));

	apply(change, scene, h.context());
	if (QTest::currentTestFailed())
		return;

	// the next cached frame
	const std::vector<unsigned> before = RebuildCounts(drawn);
	const QImage                cached = Render(h, *scene.frame, true);
	const std::vector<unsigned> after  = RebuildCounts(drawn);
	QVERIFY(!cached.isNull());
	if (drawsAfter)
	{
		QCOMPARE(drawn.lastDrawPath(), DrawPath::Cached);
	}
	else
	{
		QCOMPARE(GLTestHarness::DrawnFraction(cached), 0.0);
	}

	// the per-frame path reads the sources directly: it is the reference
	const QImage perFrame = Render(h, *scene.frame, false);
	QVERIFY(!perFrame.isNull());
	if (drawsAfter)
	{
		QCOMPARE(drawn.lastDrawPath(), DrawPath::PerFrameShader);
	}

	const int stale = DifferingPixels(cached, perFrame);
	QVERIFY2(stale == 0, qPrintable(QString("cached frame: %1 of %2 pixels differ from the per-frame frame").arg(stale).arg(cached.width() * cached.height())));
	QVERIFY2((perFrame != first) == pictureChanges,
	         qPrintable(QString("%1 of %2 pixels differ from the first frame").arg(DifferingPixels(perFrame, first)).arg(first.width() * first.height())));

	QCOMPARE(KindNames(RebuiltKinds(before, after)), KindNames(rebuilt));
}

void TestMeshCacheFreshness::getOwnBBAfterVertexMoveRebuildsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());
	FixedFrame frame(*grid.mesh, FrameAround(grid.mesh->getOwnBB()));

	const QImage first = Render(h, frame, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	QVERIFY(MovePointsInPlace(*grid.cloud) != 0);
	grid.cloud->pointsHaveChanged();
	const std::vector<unsigned> beforeMove = RebuildCounts(*grid.mesh);
	const QImage                moved      = Render(h, frame, true);
	const std::vector<unsigned> afterMove  = RebuildCounts(*grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(KindNames(RebuiltKinds(beforeMove, afterMove)), KindNames(P));
	QVERIFY(moved != first);

	// the box of the mesh is computed again: no source changes
	grid.mesh->refreshBB();
	QVERIFY(grid.mesh->getOwnBB().isValid());
	const QImage again = Render(h, frame, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(RebuildCounts(*grid.mesh), afterMove);
	QVERIFY(again == moved);
}

void TestMeshCacheFreshness::twoMeshesOnOneCloudBothRebuild()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	// a second mesh on the same cloud, with the same triangles (destroyed before the grid)
	auto second = std::make_unique<ccMesh>(grid.cloud);
	QVERIFY(second->reserve(grid.mesh->size()));
	for (unsigned t = 0; t < grid.mesh->size(); ++t)
	{
		const CCCoreLib::VerticesIndexes* tri = grid.mesh->getTriangleVertIndexes(t);
		second->addTriangle(tri->i1, tri->i2, tri->i3);
	}
	QVERIFY(applyMode(*second, h.context(), Mode::RGB));
	second->setName(QString());

	const QImage firstA = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const QImage firstB = Render(h, *second, true);
	QCOMPARE(second->lastDrawPath(), DrawPath::Cached);
	QVERIFY(firstA == firstB);

	WriteColorsInPlace(*grid.cloud);
	grid.cloud->colorsHaveChanged();

	const std::vector<unsigned> beforeA = RebuildCounts(*grid.mesh);
	const std::vector<unsigned> beforeB = RebuildCounts(*second);
	const QImage                cachedA = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const QImage cachedB = Render(h, *second, true);
	QCOMPARE(second->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(KindNames(RebuiltKinds(beforeA, RebuildCounts(*grid.mesh))), KindNames(C));
	QCOMPARE(KindNames(RebuiltKinds(beforeB, RebuildCounts(*second))), KindNames(C));

	const QImage perFrameA = Render(h, *grid.mesh, false);
	const QImage perFrameB = Render(h, *second, false);
	QCOMPARE(DifferingPixels(cachedA, perFrameA), 0);
	QCOMPARE(DifferingPixels(cachedB, perFrameB), 0);
	QVERIFY(cachedA != firstA);
	QVERIFY(cachedB != firstB);
}

void TestMeshCacheFreshness::hiddenMeshIsNotRebuilt()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const QImage first = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);

	// a hidden mesh is not drawn: its caches stay as they are
	grid.mesh->setVisible(false);
	WriteColorsInPlace(*grid.cloud);
	grid.cloud->colorsHaveChanged();
	const QImage hidden = Render(h, *grid.mesh, true);
	QCOMPARE(GLTestHarness::DrawnFraction(hidden), 0.0);
	QCOMPARE(RebuildCounts(*grid.mesh), counts);

	// shown again: the next frame builds the color buffer and shows the change
	grid.mesh->setVisible(true);
	const QImage shown = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(KindNames(RebuiltKinds(counts, RebuildCounts(*grid.mesh))), KindNames(C));
	const QImage perFrame = Render(h, *grid.mesh, false);
	QCOMPARE(DifferingPixels(shown, perFrame), 0);
	QVERIFY(shown != first);
}

namespace
{
	//! One change of the displayed SF of a mesh with hidden values
	enum class HiddenSFChange
	{
		SetMinDisplayed,
		SetMaxDisplayed,
		GreyOn,
		GreyOff,
		ScaleUpdate,
		DisplayedSFSwitched,
	};

	//! Adds a second SF to the cloud of the grid, with values from 0 to 12 (grey display on)
	/** \return the index of the SF, or -1
	 **/
	int AddSecondSF(MeshFixtures::Grid& grid)
	{
		const int      index = grid.cloud->addScalarField("grid.sf2");
		ccScalarField* sf2   = (index < 0 ? nullptr : grid.cloud->getCCScalarField(index).get());
		if (!sf2)
		{
			return -1;
		}
		for (unsigned i = 0; i < sf2->size(); ++i)
		{
			sf2->setValue(i, static_cast<ScalarType>((i * 7u) % 13u));
		}
		sf2->computeMinAndMax();
		return index;
	}

	//! The value at a fraction of the range of a SF
	ScalarType AtFraction(const ccScalarField& sf, ScalarType fraction)
	{
		return sf.displayRange().min() + (sf.displayRange().max() - sf.displayRange().min()) * fraction;
	}
} // namespace

Q_DECLARE_METATYPE(HiddenSFChange)

void TestMeshCacheFreshness::hiddenSFChangeShowsNextFrame_data()
{
	QTest::addColumn<HiddenSFChange>("change");
	QTest::newRow("setMinDisplayed") << HiddenSFChange::SetMinDisplayed;
	QTest::newRow("setMaxDisplayed") << HiddenSFChange::SetMaxDisplayed;
	QTest::newRow("showNaNValuesInGrey(true)") << HiddenSFChange::GreyOn;
	QTest::newRow("showNaNValuesInGrey(false)") << HiddenSFChange::GreyOff;
	QTest::newRow("color scale update()") << HiddenSFChange::ScaleUpdate;
	QTest::newRow("switch of displayed SF") << HiddenSFChange::DisplayedSFSwitched;
}

void TestMeshCacheFreshness::hiddenSFChangeShowsNextFrame()
{
	QFETCH(HiddenSFChange, change);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::SF));
	grid.mesh->setName(QString());
	ccScalarField& sf = *grid.sf;

	// the state before the first frame: values below the middle are hidden (grey for the GreyOff row)
	int secondSF = -1;
	switch (change)
	{
	case HiddenSFChange::GreyOff:
		sf.setMinDisplayed(AtFraction(sf, 0.5f));
		QVERIFY(!sf.mayHaveHiddenValues());
		break;
	case HiddenSFChange::ScaleUpdate:
		sf.setColorScale(TestScale());
		QVERIFY(MeshFixtures::HideSFValues(grid, MeshFixtures::SFHiding::BelowStart));
		break;
	case HiddenSFChange::DisplayedSFSwitched:
	{
		QVERIFY(MeshFixtures::HideSFValues(grid, MeshFixtures::SFHiding::BelowStart));
		secondSF = AddSecondSF(grid);
		QVERIFY(secondSF > 0);
		ccScalarField* sf2 = grid.cloud->getCCScalarField(secondSF).get();
		sf2->showNaNValuesInGrey(false);
		sf2->setMinDisplayed(6);
		QVERIFY(sf2->mayHaveHiddenValues());
		grid.cloud->setCurrentDisplayedScalarField(grid.cloud->getScalarFieldIndexByName("grid.sf"));
		QCOMPARE(grid.cloud->getCurrentDisplayedScalarField().get(), &sf);
		break;
	}
	default:
		QVERIFY(MeshFixtures::HideSFValues(grid, MeshFixtures::SFHiding::BelowStart));
		break;
	}

	const QImage first = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const double drawn = GLTestHarness::DrawnFraction(first);
	QVERIFY2(drawn > MinDrawnFraction, qPrintable(QString::number(drawn)));

	switch (change)
	{
	case HiddenSFChange::SetMinDisplayed:
		sf.setMinDisplayed(AtFraction(sf, 0.75f));
		break;
	case HiddenSFChange::SetMaxDisplayed:
		sf.setMaxDisplayed(AtFraction(sf, 0.75f));
		break;
	case HiddenSFChange::GreyOn:
		sf.showNaNValuesInGrey(true);
		break;
	case HiddenSFChange::GreyOff:
		sf.showNaNValuesInGrey(false);
		break;
	case HiddenSFChange::ScaleUpdate:
	{
		ccColorScale::Shared scale = sf.getColorScale();
		scale->step(1).setColor(Qt::cyan);
		scale->update();
		break;
	}
	case HiddenSFChange::DisplayedSFSwitched:
		grid.cloud->setCurrentDisplayedScalarField(secondSF);
		break;
	}
	const bool hiddenAfter = grid.cloud->getCurrentDisplayedScalarField()->mayHaveHiddenValues();
	QCOMPARE(hiddenAfter, change != HiddenSFChange::GreyOn);

	// the next cached frame
	const QImage cached = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	// the reference: the same mesh with the cache switched off (the glBegin path when values are hidden)
	const QImage ref = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), hiddenAfter ? DrawPath::Fallback : DrawPath::PerFrameShader);

	const int stale = DifferingPixels(cached, ref);
	QVERIFY2(stale == 0, qPrintable(QString("cached frame: %1 of %2 pixels differ from the reference").arg(stale).arg(cached.width() * cached.height())));
	QVERIFY2(ref != first, qPrintable("the change does not show in the reference"));
}

void TestMeshCacheFreshness::switchToSFWithoutHiddenUsesUnfilteredKind()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::SF));
	grid.mesh->setName(QString());
	QVERIFY(MeshFixtures::HideSFValues(grid, MeshFixtures::SFHiding::BelowStart));
	const int firstSF  = grid.cloud->getScalarFieldIndexByName("grid.sf");
	const int secondSF = AddSecondSF(grid);
	QVERIFY(secondSF > 0);
	QVERIFY(!grid.cloud->getCCScalarField(secondSF)->mayHaveHiddenValues());
	ccMeshIndexCache& indexes = grid.mesh->indexCache();

	// the SF without hidden values: the unfiltered kind
	grid.cloud->setCurrentDisplayedScalarField(secondSF);
	const QImage unfiltered = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(indexes.slot(Kind::TrianglesIndexed).rebuildCount(), 1u);
	QCOMPARE(indexes.slot(Kind::TrianglesIndexedKept).rebuildCount(), 0u);

	// the SF with hidden values: the SF kind
	grid.cloud->setCurrentDisplayedScalarField(firstSF);
	const QImage filtered = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(indexes.slot(Kind::TrianglesIndexedKept).rebuildCount(), 1u);
	QVERIFY(filtered != unfiltered);

	// back to the SF without hidden values: the unfiltered kind is drawn, and not built again
	grid.cloud->setCurrentDisplayedScalarField(secondSF);
	const std::vector<unsigned> counts = RebuildCounts(*grid.mesh);
	const QImage                again  = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(indexes.slot(Kind::TrianglesIndexed).rebuildCount(), 1u);
	QCOMPARE(KindNames(RebuiltKinds(counts, RebuildCounts(*grid.mesh))), KindNames(S));
	QVERIFY(again == unfiltered);

	const QImage ref = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(DifferingPixels(again, ref), 0);
}

namespace
{
	//! The entity that drawDoesNotTouchVisibilityStamp draws
	enum class VisibilityReader
	{
		Mesh,
		SubMesh,
		Polyline,
	};
} // namespace

Q_DECLARE_METATYPE(VisibilityReader)

void TestMeshCacheFreshness::drawDoesNotTouchVisibilityStamp_data()
{
	QTest::addColumn<VisibilityReader>("reader");
	QTest::newRow("mesh") << VisibilityReader::Mesh;
	QTest::newRow("sub-mesh") << VisibilityReader::SubMesh;
	QTest::newRow("polyline") << VisibilityReader::Polyline;
}

//! A draw only reads the visibility table: two frames leave its stamp as it was (a touch would rebuild the cache each frame)
void TestMeshCacheFreshness::drawDoesNotTouchVisibilityStamp()
{
	QFETCH(VisibilityReader, reader);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::HideVertices(grid, 0.25));
	grid.mesh->setName(QString()); // no PNG file
	HideVertices(*grid.mesh);

	// declared after the grid: destroyed before its vertices
	ccPolyline polyline(grid.cloud);
	QVERIFY(polyline.reserve(grid.cloud->size()));
	for (unsigned i = 0; i < grid.cloud->size(); ++i)
	{
		QVERIFY(polyline.addPointIndex(i));
	}
	polyline.setVisible(true);

	ccHObject* entity = nullptr;
	switch (reader)
	{
	case VisibilityReader::Mesh:
		entity = grid.mesh.get();
		break;
	case VisibilityReader::SubMesh:
		entity = grid.sub.get();
		break;
	case VisibilityReader::Polyline:
		entity = &polyline;
		break;
	}
	QVERIFY(entity);

	const std::uint64_t before = grid.cloud->visibilityStamp().current();
	for (int frame = 0; frame < 2; ++frame)
	{
		const QImage image = RenderWithViewRule(h, *entity);
		QVERIFY(!image.isNull());
		const double drawn = GLTestHarness::DrawnFraction(image);
		QVERIFY2(drawn > MinDrawnFraction, qPrintable(QString::number(drawn)));
	}
	QCOMPARE(grid.cloud->visibilityStamp().current(), before);
}

//! T4: one more hidden vertex shows in the next cached frame: the glBegin coverage, the colors of a fresh build (#7)
void TestMeshCacheFreshness::hideOneMoreVertexNextFrame()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	// the SF colors, with no hidden value
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::SF));
	grid.mesh->setName(QString()); // no PNG file
	QVERIFY(MeshFixtures::HideSFValues(grid, MeshFixtures::SFHiding::None));
	QVERIFY(MeshFixtures::HideVertices(grid, 0.25));

	const QImage first = RenderWithViewRule(h, *grid.mesh);
	QVERIFY(!first.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const double drawn = GLTestHarness::DrawnFraction(first);
	QVERIFY2(drawn > MinDrawnFraction, qPrintable(QString::number(drawn)));
	const std::size_t keptBefore = grid.mesh->indexCache().keptTriangleCount();

	// the change: one more vertex hidden, a vertex of a kept triangle in the middle of the mesh
	const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(*grid.cloud).getTheVisibilityArray();
	unsigned                                        vertex     = grid.cloud->size();
	for (unsigned t = grid.mesh->size() / 2; t < grid.mesh->size(); ++t)
	{
		const CCCoreLib::VerticesIndexes* tri = grid.mesh->getTriangleVertIndexes(t);
		if (visibility[tri->i1] == CCCoreLib::POINT_VISIBLE && visibility[tri->i2] == CCCoreLib::POINT_VISIBLE
		    && visibility[tri->i3] == CCCoreLib::POINT_VISIBLE)
		{
			vertex = tri->i1;
			break;
		}
	}
	QVERIFY(vertex < grid.cloud->size());
	grid.cloud->getTheVisibilityArray()[vertex] = CCCoreLib::POINT_HIDDEN; // a non-const access counts as a write

	// the next cached frame
	const QImage cached = RenderWithViewRule(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(grid.mesh->indexCache().keptTriangleCount() < keptBefore);

	// the references: the glBegin picture (its coverage), and the cache built again from nothing (its colors).
	// On this flat grid the glBegin colors differ from the shader colors by 1 in a pixel, also before the change.
	h.context().drawingFlags |= CC_NO_SHADER;
	const QImage ref = RenderWithViewRule(h, *grid.mesh);
	h.context().drawingFlags &= ~CC_NO_SHADER;
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const QImage rebuilt = CachedDrawTestHelpers::ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	const int coverage = CachedDrawTestHelpers::DifferingCoverage(cached, ref);
	QVERIFY2(coverage == 0, qPrintable(QString("cached frame: %1 of %2 pixels differ from the glBegin coverage").arg(coverage).arg(cached.width() * cached.height())));
	const int stale = DifferingPixels(cached, rebuilt);
	QVERIFY2(stale == 0, qPrintable(QString("cached frame: %1 of %2 pixels differ from a fresh build").arg(stale).arg(cached.width() * cached.height())));
	QVERIFY2(CachedDrawTestHelpers::DifferingCoverage(ref, first) != 0, qPrintable("the change does not show in the reference"));
}

//! T4: the material of one triangle changes; the next cached frame shows it (#9: the run table follows the material stamp)
void TestMeshCacheFreshness::changeOneTriangleMaterialNextFrame()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(TriangleCount, 2, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture)); // keeps the 2 textured materials, light off
	grid.mesh->setName(QString()); // no PNG file

	const QImage first = RenderWithViewRule(h, *grid.mesh);
	QVERIFY(!first.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY2(GLTestHarness::DrawnFraction(first) > MinDrawnFraction, qPrintable(QString::number(GLTestHarness::DrawnFraction(first))));
	const std::vector<unsigned> builds = CachedDrawTestHelpers::RebuildCounts(*grid.mesh);

	// the change: one triangle in the middle of the first material's block takes the second material
	const unsigned triangle = TriangleCount / 4;
	QCOMPARE(grid.mesh->getTriangleMtlIndex(triangle), 0);
	grid.mesh->setTriangleMtlIndex(triangle, 1);

	// the next cached frame: no GPU buffer is built again (the run table is a CPU table)
	const QImage cached = RenderWithViewRule(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(CachedDrawTestHelpers::RebuildCounts(*grid.mesh), builds);

	// the references: the glBegin picture (R1, light off), and the cache built again from nothing
	h.context().drawingFlags |= CC_NO_SHADER;
	const QImage ref = RenderWithViewRule(h, *grid.mesh);
	h.context().drawingFlags &= ~CC_NO_SHADER;
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	const QImage rebuilt = CachedDrawTestHelpers::ReleaseAndRedraw(h, *grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	const int differing = DifferingPixels(cached, ref);
	QVERIFY2(differing == 0, qPrintable(QString("cached frame: %1 of %2 pixels differ from the glBegin picture").arg(differing).arg(cached.width() * cached.height())));
	QVERIFY(rebuilt == cached);
	QVERIFY2(DifferingPixels(ref, first) != 0, qPrintable("the change does not show in the reference"));
}

QTEST_MAIN(TestMeshCacheFreshness)
#include "TestMeshCacheFreshness.moc"
