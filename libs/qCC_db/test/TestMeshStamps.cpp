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
#include <ccCoordinateSystem.h>
#include <ccMesh.h>
#include <ccObject.h>
#include <ccPointCloud.h>
#include <ccSphere.h>
#include <ccSubMesh.h>

// Local
#include "StampTestHelpers.h"

// Qt
#include <QObject>
#include <QTemporaryFile>
#include <QTest>

// System
#include <cstdint>
#include <memory>
#include <vector>

namespace
{
	//! Mesh that owns its vertices
	/** 6 vertices: vertex 4 duplicates vertex 0, vertex 5 is not used.
	    2 triangles: (0,1,2) and (4,3,2).
	    Per-triangle normals (one per triangle) and texture coordinates (3, shared).
	**/
	std::unique_ptr<ccMesh> MakeMesh(const QString& name)
	{
		ccPointCloud* vertices = new ccPointCloud(name + ".vertices");
		auto          mesh     = std::make_unique<ccMesh>(vertices);
		mesh->setName(name);
		mesh->addChild(vertices);
		return mesh;
	}

	//! Fills a mesh made by MakeMesh
	/** \return false if an allocation fails (the caller asserts it)
	 **/
	bool FillMesh(ccMesh& mesh)
	{
		ccPointCloud* vertices = static_cast<ccPointCloud*>(mesh.getAssociatedCloud());
		if (!vertices || !vertices->reserve(6))
		{
			return false;
		}
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(0, 1, 0));
		vertices->addPoint(CCVector3(1, 1, 0));
		vertices->addPoint(CCVector3(0, 0, 0)); // duplicate of vertex 0
		vertices->addPoint(CCVector3(2, 2, 0)); // not used by a triangle

		if (!mesh.reserve(2))
		{
			return false;
		}
		mesh.addTriangle(0, 1, 2);
		mesh.addTriangle(4, 3, 2);

		if (!mesh.computePerTriangleNormals())
		{
			return false;
		}

		TextureCoordsContainer::Shared texCoords = std::make_shared<TextureCoordsContainer>();
		if (!texCoords->reserveSafe(3))
		{
			return false;
		}
		texCoords->emplace_back(TexCoords2D(0, 0));
		texCoords->emplace_back(TexCoords2D(1, 0));
		texCoords->emplace_back(TexCoords2D(0, 1));
		mesh.setTexCoordinatesTable(texCoords);
		if (!mesh.reservePerTriangleTexCoordIndexes())
		{
			return false;
		}
		mesh.addTriangleTexCoordIndexes(0, 1, 2);
		mesh.addTriangleTexCoordIndexes(0, 1, 2);

		return mesh.size() == 2 && mesh.hasTriNormals() && mesh.hasPerTriangleTexCoordIndexes();
	}

	enum class MeshAction
	{
		// triangles
		AddTriangle,
		ShiftTriangleIndexes,
		FlipTriangles,
		// all three
		Resize,
		SwapTriangles,
		Merge,
		CreateNewMeshFromSelection,
		FromFile,
		MergeDuplicatedVertices,
		SetDrawingPrecision,
		CoordinateSystemUpdate,
		PrimitiveAppend,
		NotifyMeshDataChanged,
		// triangle normals
		SetTriNormsTable,
		ComputeTriNormalsNewTable,
		ComputeTriNormalsExistingTable,
		TransformTriNormals,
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
		// none
		NotifyGeometryUpdate,
		RefreshBB,
		GetOwnBB,
		SetAssociatedCloud,
	};

	enum class SubMeshAction
	{
		Clear,
		AddTriangleIndex,
		AddTriangleIndexRange,
		SetTriangleIndex,
		Resize,
		CreateNewSubMeshFromSelection,
		SetAssociatedMesh,
		FromFile,
		NotifyMeshDataChanged,
	};

	enum class MaterialAction
	{
		SetTriangleMtlIndex,
		ResetHasUniqueMaterial,
		SetTriangleMtlIndexesTable,
		SwapTriangles,
		CreateNewMeshFromSelection,
		AddTriangle,
	};
} // namespace

Q_DECLARE_METATYPE(MeshAction)
Q_DECLARE_METATYPE(SubMeshAction)
Q_DECLARE_METATYPE(MaterialAction)

class TestMeshStamps : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void mesh_data()
	{
		QTest::addColumn<MeshAction>("action");
		QTest::addColumn<bool>("triangles");
		QTest::addColumn<bool>("triNormals");
		QTest::addColumn<bool>("texCoords");

		// triangles stamp only
		QTest::newRow("addTriangle") << MeshAction::AddTriangle << true << false << false;
		QTest::newRow("shiftTriangleIndexes") << MeshAction::ShiftTriangleIndexes << true << false << false;
		QTest::newRow("flipTriangles") << MeshAction::FlipTriangles << true << false << false;
		// all three stamps
		QTest::newRow("resize") << MeshAction::Resize << true << true << true;
		QTest::newRow("swapTriangles") << MeshAction::SwapTriangles << true << true << true;
		QTest::newRow("merge") << MeshAction::Merge << true << true << true;
		QTest::newRow("createNewMeshFromSelection (with removal)") << MeshAction::CreateNewMeshFromSelection << true << true << true;
		QTest::newRow("mesh fromFile round trip") << MeshAction::FromFile << true << true << true;
		QTest::newRow("mergeDuplicatedVertices") << MeshAction::MergeDuplicatedVertices << true << true << true;
		QTest::newRow("sphere setDrawingPrecision") << MeshAction::SetDrawingPrecision << true << true << true;
		QTest::newRow("coordinate system updateRepresentation") << MeshAction::CoordinateSystemUpdate << true << true << true;
		QTest::newRow("primitive operator+=") << MeshAction::PrimitiveAppend << true << true << true;
		QTest::newRow("notifyMeshDataChanged") << MeshAction::NotifyMeshDataChanged << true << true << true;
		// triangle-normals stamp only
		QTest::newRow("setTriNormsTable") << MeshAction::SetTriNormsTable << false << true << false;
		QTest::newRow("computePerTriangleNormals (new table)") << MeshAction::ComputeTriNormalsNewTable << false << true << false;
		QTest::newRow("computePerTriangleNormals (existing table)") << MeshAction::ComputeTriNormalsExistingTable << false << true << false;
		QTest::newRow("transformTriNormals (applyGLTransformation_recursive)") << MeshAction::TransformTriNormals << false << true << false;
		QTest::newRow("removePerTriangleNormalIndexes") << MeshAction::RemovePerTriangleNormalIndexes << false << true << false;
		QTest::newRow("reservePerTriangleNormalIndexes") << MeshAction::ReservePerTriangleNormalIndexes << false << true << false;
		QTest::newRow("invertPerTriangleNormals") << MeshAction::InvertPerTriangleNormals << false << true << false;
		QTest::newRow("invertNormals") << MeshAction::InvertNormals << false << true << false;
		QTest::newRow("addTriangleNormalIndexes") << MeshAction::AddTriangleNormalIndexes << false << true << false;
		QTest::newRow("setTriangleNormalIndexes") << MeshAction::SetTriangleNormalIndexes << false << true << false;
		// texture-coordinates stamp only
		QTest::newRow("setTexCoordinatesTable") << MeshAction::SetTexCoordinatesTable << false << false << true;
		QTest::newRow("removePerTriangleTexCoordIndexes") << MeshAction::RemovePerTriangleTexCoordIndexes << false << false << true;
		QTest::newRow("reservePerTriangleTexCoordIndexes") << MeshAction::ReservePerTriangleTexCoordIndexes << false << false << true;
		QTest::newRow("addTriangleTexCoordIndexes") << MeshAction::AddTriangleTexCoordIndexes << false << false << true;
		QTest::newRow("setTriangleTexCoordIndexes") << MeshAction::SetTriangleTexCoordIndexes << false << false << true;
		// no stamp
		QTest::newRow("notifyGeometryUpdate") << MeshAction::NotifyGeometryUpdate << false << false << false;
		QTest::newRow("refreshBB") << MeshAction::RefreshBB << false << false << false;
		QTest::newRow("getOwnBB") << MeshAction::GetOwnBB << false << false << false;
		QTest::newRow("setAssociatedCloud") << MeshAction::SetAssociatedCloud << false << false << false;
	}

	void mesh()
	{
		QFETCH(MeshAction, action);
		QFETCH(bool, triangles);
		QFETCH(bool, triNormals);
		QFETCH(bool, texCoords);

		// outlives the mesh that points to it (setAssociatedCloud row)
		ccPointCloud otherCloud("other");

		std::unique_ptr<ccMesh> mesh = MakeMesh("mesh");
		QVERIFY(FillMesh(*mesh));
		auto target = std::make_unique<ccMesh>(nullptr);

		std::unique_ptr<ccSphere>           sphere;
		std::unique_ptr<ccCoordinateSystem> coordSystem;

		// preconditions set before the first stamp read
		QTemporaryFile file;
		switch (action)
		{
		case MeshAction::FromFile:
			// the round trip writes 'mesh' and reads it into 'target'
			QVERIFY(file.open());
			QVERIFY(mesh->toFile(file, StampTestHelpers::FileVersion()));
			QVERIFY(file.seek(0));
			QCOMPARE(ccObject::ReadClassIDFromFile(file, StampTestHelpers::FileVersion()), mesh->getClassID());
			break;
		case MeshAction::SetDrawingPrecision:
		case MeshAction::PrimitiveAppend:
			sphere = std::make_unique<ccSphere>(static_cast<PointCoordinateType>(1));
			QVERIFY(sphere->size() != 0);
			break;
		case MeshAction::CoordinateSystemUpdate:
			coordSystem = std::make_unique<ccCoordinateSystem>(nullptr);
			QCOMPARE(coordSystem->size(), 6u);
			break;
		case MeshAction::ComputeTriNormalsNewTable:
		case MeshAction::ReservePerTriangleNormalIndexes:
			mesh->clearTriNormals();
			QVERIFY(!mesh->getTriNormsTable());
			QVERIFY(!mesh->arePerTriangleNormalsEnabled());
			break;
		case MeshAction::ReservePerTriangleTexCoordIndexes:
			mesh->removePerTriangleTexCoordIndexes();
			QVERIFY(!mesh->hasPerTriangleTexCoordIndexes());
			break;
		case MeshAction::CreateNewMeshFromSelection:
		{
			// triangle (0,1,2) is selected, triangle (4,3,2) is not
			ccGenericPointCloud* vertices = mesh->getAssociatedCloud();
			QVERIFY(vertices->resetVisibilityArray());
			vertices->getTheVisibilityArray()[3] = CCCoreLib::POINT_HIDDEN;
			vertices->getTheVisibilityArray()[4] = CCCoreLib::POINT_HIDDEN;
			break;
		}
		default:
			break;
		}

		ccMesh* subject = mesh.get();
		if (action == MeshAction::FromFile)
		{
			subject = target.get();
		}
		else if (sphere)
		{
			subject = sphere.get();
		}
		else if (coordSystem)
		{
			subject = coordSystem.get();
		}

		const std::uint64_t trianglesBefore  = subject->trianglesStamp().current();
		const std::uint64_t triNormalsBefore = subject->triNormalsStamp().current();
		const std::uint64_t texCoordsBefore  = subject->texCoordsStamp().current();

		switch (action)
		{
		case MeshAction::AddTriangle:
			mesh->addTriangle(0, 2, 3);
			QCOMPARE(mesh->size(), 3u);
			break;
		case MeshAction::ShiftTriangleIndexes:
			mesh->shiftTriangleIndexes(1);
			QCOMPARE(mesh->getTriangleVertIndexes(0)->i1, 1u);
			break;
		case MeshAction::FlipTriangles:
			mesh->flipTriangles();
			QCOMPARE(mesh->getTriangleVertIndexes(0)->i2, 2u);
			break;
		case MeshAction::Resize:
			QVERIFY(mesh->resize(1));
			QCOMPARE(mesh->size(), 1u);
			break;
		case MeshAction::SwapTriangles:
			mesh->swapTriangles(0, 1);
			QCOMPARE(mesh->getTriangleVertIndexes(0)->i1, 4u);
			break;
		case MeshAction::Merge:
		{
			std::unique_ptr<ccMesh> added = MakeMesh("added");
			QVERIFY(FillMesh(*added));
			QVERIFY(mesh->merge(added.get(), false));
			QCOMPARE(mesh->size(), 4u);
			break;
		}
		case MeshAction::CreateNewMeshFromSelection:
		{
			std::unique_ptr<ccMesh> part(mesh->createNewMeshFromSelection(true));
			QVERIFY(part);
			QVERIFY(part.get() != mesh.get());
			QCOMPARE(part->size(), 1u);
			QCOMPARE(mesh->size(), 1u);
			break;
		}
		case MeshAction::FromFile:
		{
			ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
			QVERIFY(target->fromFile(file, context));
			QCOMPARE(target->size(), 2u);
			break;
		}
		case MeshAction::MergeDuplicatedVertices:
			QVERIFY(mesh->mergeDuplicatedVertices());
			QCOMPARE(mesh->getAssociatedCloud()->size(), 5u);
			// vertices 0 and 4 are now one vertex
			QCOMPARE(mesh->getTriangleVertIndexes(1)->i1, mesh->getTriangleVertIndexes(0)->i1);
			break;
		case MeshAction::SetDrawingPrecision:
		{
			const unsigned sizeBefore = sphere->size();
			QVERIFY(sphere->setDrawingPrecision(sphere->getDrawingPrecision() * 2));
			QVERIFY(sphere->size() > sizeBefore);
			break;
		}
		case MeshAction::CoordinateSystemUpdate:
			QVERIFY(coordSystem->updateRepresentation());
			QCOMPARE(coordSystem->size(), 6u);
			break;
		case MeshAction::PrimitiveAppend:
		{
			const unsigned sizeBefore = sphere->size();
			ccSphere       other(static_cast<PointCoordinateType>(1));
			*sphere += other;
			QCOMPARE(sphere->size(), sizeBefore + other.size());
			break;
		}
		case MeshAction::NotifyMeshDataChanged:
			mesh->notifyMeshDataChanged();
			break;
		case MeshAction::SetTriNormsTable:
		{
			NormsIndexesTableType::Shared table = std::make_shared<NormsIndexesTableType>();
			QVERIFY(table != mesh->getTriNormsTable());
			mesh->setTriNormsTable(table);
			QCOMPARE(mesh->getTriNormsTable(), table);
			break;
		}
		case MeshAction::ComputeTriNormalsNewTable:
			QVERIFY(mesh->computePerTriangleNormals());
			QVERIFY(mesh->hasTriNormals());
			break;
		case MeshAction::ComputeTriNormalsExistingTable:
		{
			NormsIndexesTableType::Shared table = mesh->getTriNormsTable();
			QVERIFY(table);
			QVERIFY(table->size() >= mesh->size());
			QVERIFY(mesh->computePerTriangleNormals());
			QCOMPARE(mesh->getTriNormsTable(), table);
			break;
		}
		case MeshAction::TransformTriNormals:
		{
			const CompressedNormType normBefore = mesh->getTriNormsTable()->getValue(0);
			ccGLMatrix               rotation;
			rotation.initFromParameters(static_cast<PointCoordinateType>(1.5707963267948966), CCVector3(1, 0, 0), CCVector3(0, 0, 0));
			mesh->setGLTransformation(rotation);
			mesh->applyGLTransformation_recursive();
			QVERIFY(mesh->getTriNormsTable()->getValue(0) != normBefore);
			break;
		}
		case MeshAction::RemovePerTriangleNormalIndexes:
			QVERIFY(mesh->arePerTriangleNormalsEnabled());
			mesh->removePerTriangleNormalIndexes();
			QVERIFY(!mesh->arePerTriangleNormalsEnabled());
			break;
		case MeshAction::ReservePerTriangleNormalIndexes:
			QVERIFY(mesh->reservePerTriangleNormalIndexes());
			QVERIFY(mesh->arePerTriangleNormalsEnabled());
			break;
		case MeshAction::InvertPerTriangleNormals:
		{
			const CompressedNormType normBefore = mesh->getTriNormsTable()->getValue(0);
			mesh->invertPerTriangleNormals();
			QVERIFY(mesh->getTriNormsTable()->getValue(0) != normBefore);
			break;
		}
		case MeshAction::InvertNormals:
		{
			const CompressedNormType normBefore = mesh->getTriNormsTable()->getValue(0);
			mesh->invertNormals();
			QVERIFY(mesh->getTriNormsTable()->getValue(0) != normBefore);
			break;
		}
		case MeshAction::AddTriangleNormalIndexes:
			QVERIFY(mesh->arePerTriangleNormalsEnabled());
			mesh->addTriangleNormalIndexes(0, 0, 0);
			break;
		case MeshAction::SetTriangleNormalIndexes:
		{
			mesh->setTriangleNormalIndexes(1, 0, 0, 0);
			int i1 = -1, i2 = -1, i3 = -1;
			mesh->getTriangleNormalIndexes(1, i1, i2, i3);
			QCOMPARE(i1, 0);
			break;
		}
		case MeshAction::SetTexCoordinatesTable:
		{
			TextureCoordsContainer::Shared table = std::make_shared<TextureCoordsContainer>();
			QVERIFY(table != mesh->getTexCoordinatesTable());
			mesh->setTexCoordinatesTable(table);
			QCOMPARE(mesh->getTexCoordinatesTable(), table);
			break;
		}
		case MeshAction::RemovePerTriangleTexCoordIndexes:
			QVERIFY(mesh->hasPerTriangleTexCoordIndexes());
			mesh->removePerTriangleTexCoordIndexes();
			QVERIFY(!mesh->hasPerTriangleTexCoordIndexes());
			break;
		case MeshAction::ReservePerTriangleTexCoordIndexes:
			QVERIFY(mesh->reservePerTriangleTexCoordIndexes());
			QVERIFY(mesh->hasPerTriangleTexCoordIndexes());
			break;
		case MeshAction::AddTriangleTexCoordIndexes:
			QVERIFY(mesh->hasPerTriangleTexCoordIndexes());
			mesh->addTriangleTexCoordIndexes(2, 1, 0);
			break;
		case MeshAction::SetTriangleTexCoordIndexes:
		{
			mesh->setTriangleTexCoordIndexes(1, 2, 1, 0);
			int i1 = -1, i2 = -1, i3 = -1;
			mesh->getTriangleTexCoordinatesIndexes(1, i1, i2, i3);
			QCOMPARE(i1, 2);
			break;
		}
		case MeshAction::NotifyGeometryUpdate:
			mesh->notifyGeometryUpdate();
			break;
		case MeshAction::RefreshBB:
			mesh->refreshBB();
			QVERIFY(mesh->getOwnBB().isValid());
			break;
		case MeshAction::GetOwnBB:
			QVERIFY(mesh->getOwnBB().isValid());
			break;
		case MeshAction::SetAssociatedCloud:
			mesh->setAssociatedCloud(&otherCloud);
			QCOMPARE(mesh->getAssociatedCloud(), static_cast<ccGenericPointCloud*>(&otherCloud));
			break;
		}

		QCOMPARE(subject->trianglesStamp().current() != trianglesBefore, triangles);
		QCOMPARE(subject->triNormalsStamp().current() != triNormalsBefore, triNormals);
		QCOMPARE(subject->texCoordsStamp().current() != texCoordsBefore, texCoords);

		// no dangling cloud in the mesh destructor
		if (action == MeshAction::SetAssociatedCloud)
		{
			mesh->setAssociatedCloud(nullptr);
		}
	}

	void subMesh_data()
	{
		QTest::addColumn<SubMeshAction>("action");

		QTest::newRow("clear") << SubMeshAction::Clear;
		QTest::newRow("addTriangleIndex(unsigned)") << SubMeshAction::AddTriangleIndex;
		QTest::newRow("addTriangleIndex(unsigned, unsigned)") << SubMeshAction::AddTriangleIndexRange;
		QTest::newRow("setTriangleIndex") << SubMeshAction::SetTriangleIndex;
		QTest::newRow("resize") << SubMeshAction::Resize;
		QTest::newRow("createNewSubMeshFromSelection (with removal, source)") << SubMeshAction::CreateNewSubMeshFromSelection;
		QTest::newRow("setAssociatedMesh") << SubMeshAction::SetAssociatedMesh;
		QTest::newRow("sub-mesh fromFile round trip") << SubMeshAction::FromFile;
		QTest::newRow("notifyMeshDataChanged") << SubMeshAction::NotifyMeshDataChanged;
	}

	void subMesh()
	{
		QFETCH(SubMeshAction, action);

		std::unique_ptr<ccMesh> mesh = MakeMesh("mesh");
		QVERIFY(FillMesh(*mesh));
		std::unique_ptr<ccMesh> otherMesh = MakeMesh("other");
		QVERIFY(FillMesh(*otherMesh));

		// the sub-meshes go before the meshes they point to
		auto subMesh = std::make_unique<ccSubMesh>(mesh.get());
		QVERIFY(subMesh->reserve(2));
		QVERIFY(subMesh->addTriangleIndex(0, 2));
		QCOMPARE(subMesh->size(), 2u);
		auto target = std::make_unique<ccSubMesh>(nullptr);

		// the round trip writes 'subMesh' and reads it into 'target'
		QTemporaryFile file;
		if (action == SubMeshAction::FromFile)
		{
			QVERIFY(file.open());
			QVERIFY(subMesh->toFile(file, StampTestHelpers::FileVersion()));
			QVERIFY(file.seek(0));
			QCOMPARE(ccObject::ReadClassIDFromFile(file, StampTestHelpers::FileVersion()), subMesh->getClassID());
		}
		ccSubMesh* subject = (action == SubMeshAction::FromFile ? target.get() : subMesh.get());

		const std::uint64_t before = subject->subMeshStamp().current();

		switch (action)
		{
		case SubMeshAction::Clear:
			subMesh->clear(false);
			QCOMPARE(subMesh->size(), 0u);
			break;
		case SubMeshAction::AddTriangleIndex:
			QVERIFY(subMesh->addTriangleIndex(1));
			QCOMPARE(subMesh->size(), 3u);
			break;
		case SubMeshAction::AddTriangleIndexRange:
			QVERIFY(subMesh->addTriangleIndex(0, 2));
			QCOMPARE(subMesh->size(), 4u);
			break;
		case SubMeshAction::SetTriangleIndex:
			subMesh->setTriangleIndex(0, 1);
			QCOMPARE(subMesh->getTriGlobalIndex(0), 1u);
			break;
		case SubMeshAction::Resize:
			QVERIFY(subMesh->resize(1));
			QCOMPARE(subMesh->size(), 1u);
			break;
		case SubMeshAction::CreateNewSubMeshFromSelection:
		{
			// triangle 0 goes to the new sub-mesh, triangle 1 stays
			const std::vector<int>     selected{0, -1};
			std::unique_ptr<ccSubMesh> part(subMesh->createNewSubMeshFromSelection(true, selected));
			QVERIFY(part);
			QCOMPARE(part->size(), 1u);
			QCOMPARE(subMesh->size(), 1u);
			break;
		}
		case SubMeshAction::SetAssociatedMesh:
			subMesh->setAssociatedMesh(otherMesh.get());
			QCOMPARE(subMesh->getAssociatedMesh(), otherMesh.get());
			break;
		case SubMeshAction::FromFile:
		{
			ccSerializableObject::LoadingContext context(StampTestHelpers::FileVersion(), StampTestHelpers::FileFlags());
			QVERIFY(target->fromFile(file, context));
			QCOMPARE(target->size(), 2u);
			break;
		}
		case SubMeshAction::NotifyMeshDataChanged:
			subMesh->notifyMeshDataChanged();
			break;
		}

		QVERIFY(subject->subMeshStamp().current() != before);
	}

	void materialIndexWritersTouchStamp_data()
	{
		QTest::addColumn<MaterialAction>("action");
		QTest::addColumn<bool>("touched");

		QTest::newRow("setTriangleMtlIndex (through resetHasUniqueMaterial)") << MaterialAction::SetTriangleMtlIndex << true;
		QTest::newRow("resetHasUniqueMaterial (a write through the shared table)") << MaterialAction::ResetHasUniqueMaterial << true;
		QTest::newRow("setTriangleMtlIndexesTable") << MaterialAction::SetTriangleMtlIndexesTable << true;
		QTest::newRow("swapTriangles") << MaterialAction::SwapTriangles << true;
		QTest::newRow("createNewMeshFromSelection (with removal)") << MaterialAction::CreateNewMeshFromSelection << true;
		// control: a write of the triangles only
		QTest::newRow("addTriangle") << MaterialAction::AddTriangle << false;
	}

	//! Each writer of the material indexes touches materialIndexStamp (#9)
	void materialIndexWritersTouchStamp()
	{
		QFETCH(MaterialAction, action);
		QFETCH(bool, touched);

		std::unique_ptr<ccMesh> mesh = MakeMesh("mesh");
		QVERIFY(FillMesh(*mesh));
		QVERIFY(mesh->reservePerTriangleMtlIndexes());
		mesh->addTriangleMtlIndex(0);
		mesh->addTriangleMtlIndex(1);
		QVERIFY(mesh->hasPerTriangleMtlIndexes());

		if (action == MaterialAction::CreateNewMeshFromSelection)
		{
			// triangle (0,1,2) is selected, triangle (4,3,2) is not
			ccGenericPointCloud* vertices = mesh->getAssociatedCloud();
			QVERIFY(vertices->resetVisibilityArray());
			vertices->getTheVisibilityArray()[3] = CCCoreLib::POINT_HIDDEN;
			vertices->getTheVisibilityArray()[4] = CCCoreLib::POINT_HIDDEN;
		}

		const std::uint64_t before = mesh->materialIndexStamp().current();

		switch (action)
		{
		case MaterialAction::SetTriangleMtlIndex:
			mesh->setTriangleMtlIndex(1, 5);
			QCOMPARE(mesh->getTriangleMtlIndex(1), 5);
			break;
		case MaterialAction::ResetHasUniqueMaterial:
			// the protocol of a writer that holds the shared table: write, then resetHasUniqueMaterial
			mesh->getTriangleMtlIndexesTable()->setValue(0, 3);
			mesh->resetHasUniqueMaterial();
			break;
		case MaterialAction::SetTriangleMtlIndexesTable:
		{
			auto table = std::make_shared<ccMesh::triangleMaterialIndexesSet>();
			QVERIFY(table->reserveSafe(2));
			table->emplace_back(1);
			table->emplace_back(0);
			mesh->setTriangleMtlIndexesTable(table);
			QCOMPARE(mesh->getTriangleMtlIndex(0), 1);
			break;
		}
		case MaterialAction::SwapTriangles:
			mesh->swapTriangles(0, 1);
			QCOMPARE(mesh->getTriangleMtlIndex(0), 1);
			break;
		case MaterialAction::CreateNewMeshFromSelection:
		{
			std::unique_ptr<ccMesh> part(mesh->createNewMeshFromSelection(true));
			QVERIFY(part);
			QCOMPARE(mesh->size(), 1u);
			// the triangle that stays (4,3,2) had material 1; it moved to slot 0
			QCOMPARE(mesh->getTriangleMtlIndex(0), 1);
			break;
		}
		case MaterialAction::AddTriangle:
			mesh->addTriangle(0, 2, 3);
			QCOMPARE(mesh->size(), 3u);
			break;
		}

		QCOMPARE(mesh->materialIndexStamp().current() != before, touched);
	}

	void twoNewMeshesDiffer()
	{
		ccMesh a(nullptr);
		ccMesh b(nullptr);
		QVERIFY(a.trianglesStamp().current() != b.trianglesStamp().current());
		QVERIFY(a.triNormalsStamp().current() != b.triNormalsStamp().current());
		QVERIFY(a.texCoordsStamp().current() != b.texCoordsStamp().current());
		QVERIFY(a.materialIndexStamp().current() != b.materialIndexStamp().current());

		ccSubMesh subA(nullptr);
		ccSubMesh subB(nullptr);
		QVERIFY(subA.subMeshStamp().current() != subB.subMeshStamp().current());
	}
};

QTEST_MAIN(TestMeshStamps)
#include "TestMeshStamps.moc"
