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
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccPointCloud.h>
#include <ccSubMesh.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <cstddef>
#include <memory>
#include <type_traits>

namespace
{
	//! A mesh of two triangles (it owns its vertices)
	std::unique_ptr<ccMesh> MakeMesh()
	{
		ccPointCloud* vertices = new ccPointCloud("vertices");
		if (!vertices->reserve(4))
		{
			delete vertices;
			return nullptr;
		}
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(1, 1, 0));
		vertices->addPoint(CCVector3(0, 1, 0));

		auto mesh = std::make_unique<ccMesh>(vertices);
		mesh->addChild(vertices);
		if (!mesh->reserve(2))
		{
			return nullptr;
		}
		mesh->addTriangle(0, 1, 2);
		mesh->addTriangle(0, 2, 3);
		return mesh;
	}

	//! Number of sub-meshes among the children of an object
	unsigned SubMeshChildren(const ccHObject& object)
	{
		unsigned count = 0;
		for (unsigned i = 0; i < object.getChildrenNumber(); ++i)
		{
			if (object.getChild(i)->isA(CC_TYPES::SUB_MESH))
			{
				++count;
			}
		}
		return count;
	}

	//! File version and flags of the test contexts (no file is read)
	constexpr short FileVersion = 55;
	constexpr int   FileFlags   = 0;
} // namespace

//! A sub-mesh always has a parent mesh (#213, owner ruling of 2026-12-02: CloudCompare cannot make one without)
class TestSubMeshParent : public QObject
{
	Q_OBJECT

  private slots:
	void noSubMeshFromAPointer();
	void factoryWithoutAFileMakesNoSubMesh();
	void aNewSubMeshHasItsMesh();
	void loadFactoryGivesAParent();
	void discardRemovesOnlyTheUnlinked();
	void discardClearsADeletedRoot();
	void discardTakesNestedSubMeshes();
	void endOfTheLoadRemovesTheUnlinked();
};

void TestSubMeshParent::noSubMeshFromAPointer()
{
	// a pointer can be null: the constructor takes a mesh, not a pointer to one
	QVERIFY(!(std::is_constructible_v<ccSubMesh, ccMesh*>));
	QVERIFY(!(std::is_constructible_v<ccSubMesh, std::nullptr_t>));
	QVERIFY(!(std::is_default_constructible_v<ccSubMesh>));
	// the same for the change of mesh
	QVERIFY(!(std::is_invocable_v<decltype(&ccSubMesh::setAssociatedMesh), ccSubMesh&, ccMesh*, bool>));
	// the checks can see a constructor and a call
	QVERIFY((std::is_constructible_v<ccSubMesh, ccMesh&>));
	QVERIFY((std::is_invocable_v<decltype(&ccSubMesh::setAssociatedMesh), ccSubMesh&, ccMesh&, bool>));
}

void TestSubMeshParent::factoryWithoutAFileMakesNoSubMesh()
{
	// the factory has no mesh to give
	std::unique_ptr<ccHObject> subMesh(ccHObject::New(CC_TYPES::SUB_MESH));
	QVERIFY(!subMesh);
	// the factory still makes the other types
	std::unique_ptr<ccHObject> cloud(ccHObject::New(CC_TYPES::POINT_CLOUD));
	QVERIFY(cloud);
}

void TestSubMeshParent::aNewSubMeshHasItsMesh()
{
	std::unique_ptr<ccMesh> mesh = MakeMesh();
	QVERIFY(mesh);
	std::unique_ptr<ccMesh> other = MakeMesh();
	QVERIFY(other);

	ccSubMesh subMesh(*mesh);
	QCOMPARE(subMesh.getAssociatedMesh(), mesh.get());
	QCOMPARE(subMesh.getAssociatedCloud(), mesh->getAssociatedCloud());

	subMesh.setAssociatedMesh(*other);
	QCOMPARE(subMesh.getAssociatedMesh(), other.get());
	QCOMPARE(subMesh.getAssociatedCloud(), other->getAssociatedCloud());
}

void TestSubMeshParent::loadFactoryGivesAParent()
{
	ccSerializableObject::LoadingContext context(FileVersion, FileFlags);
	QVERIFY(!context.subMeshLoadParent);

	std::unique_ptr<ccHObject> made(ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context));
	QVERIFY(made);
	QVERIFY(made->isA(CC_TYPES::SUB_MESH));
	ccSubMesh* subMesh = static_cast<ccSubMesh*>(made.get());
	QVERIFY(subMesh->getAssociatedMesh() != nullptr);
	QVERIFY(context.subMeshLoadParent);
	QVERIFY(context.subMeshLoadParent->holds(*subMesh));

	// its mesh, once known
	std::unique_ptr<ccMesh> mesh = MakeMesh();
	QVERIFY(mesh);
	subMesh->setAssociatedMesh(*mesh);
	QCOMPARE(subMesh->getAssociatedMesh(), mesh.get());
	QVERIFY(!context.subMeshLoadParent->holds(*subMesh));

	// the other types: as the plain factory
	std::unique_ptr<ccHObject> cloud(ccHObject::NewForLoading(CC_TYPES::POINT_CLOUD, context));
	QVERIFY(cloud && cloud->isA(CC_TYPES::POINT_CLOUD));

	// the sub-mesh goes before its mesh
	made.reset();
}

void TestSubMeshParent::discardRemovesOnlyTheUnlinked()
{
	ccHObject               group("group");
	std::unique_ptr<ccMesh> owned = MakeMesh();
	QVERIFY(owned);
	ccMesh* mesh = owned.release();

	ccSerializableObject::LoadingContext context(FileVersion, FileFlags);
	ccSubMesh*                           linked   = static_cast<ccSubMesh*>(ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context));
	ccSubMesh*                           unlinked = static_cast<ccSubMesh*>(ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context));
	QVERIFY(linked && unlinked);
	// the linked one is a child of its mesh (the mesh deletes it), the other one is a child of the group
	mesh->addChild(linked);
	group.addChild(mesh);
	group.addChild(unlinked);
	QCOMPARE(SubMeshChildren(group), 1u);
	QCOMPARE(SubMeshChildren(*mesh), 1u);

	linked->setAssociatedMesh(*mesh);

	ccHObject* root = &group;
	QCOMPARE(context.subMeshLoadParent->discardUnlinked(root), 1u);
	QCOMPARE(root, &group);
	QCOMPARE(SubMeshChildren(group), 0u);
	QCOMPARE(group.getChildrenNumber(), 1u);
	QCOMPARE(SubMeshChildren(*mesh), 1u);
	QCOMPARE(linked->getAssociatedMesh(), mesh);

	// nothing is left to remove
	QCOMPARE(context.subMeshLoadParent->discardUnlinked(root), 0u);
	QCOMPARE(SubMeshChildren(*mesh), 1u);
}

void TestSubMeshParent::discardClearsADeletedRoot()
{
	ccSerializableObject::LoadingContext context(FileVersion, FileFlags);
	ccHObject*                           root = ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context);
	QVERIFY(root);

	QCOMPARE(context.subMeshLoadParent->discardUnlinked(root), 1u);
	QVERIFY(root == nullptr);
}

void TestSubMeshParent::discardTakesNestedSubMeshes()
{
	ccHObject                            group("group");
	ccSerializableObject::LoadingContext context(FileVersion, FileFlags);
	ccHObject*                           outer = ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context);
	ccHObject*                           inner = ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context);
	QVERIFY(outer && inner);
	outer->addChild(inner);
	group.addChild(outer);

	// the outer one takes the inner one with it: one or two removals, and none is left
	ccHObject*     root      = &group;
	const unsigned discarded = context.subMeshLoadParent->discardUnlinked(root);
	QVERIFY(discarded >= 1u && discarded <= 2u);
	QCOMPARE(group.getChildrenNumber(), 0u);
	QCOMPARE(context.subMeshLoadParent->discardUnlinked(root), 0u);
}

void TestSubMeshParent::endOfTheLoadRemovesTheUnlinked()
{
	ccHObject               group("group");
	std::unique_ptr<ccMesh> owned = MakeMesh();
	QVERIFY(owned);
	ccMesh* mesh = owned.release();

	{
		ccSerializableObject::LoadingContext context(FileVersion, FileFlags);
		ccSubMesh*                           linked   = static_cast<ccSubMesh*>(ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context));
		ccSubMesh*                           unlinked = static_cast<ccSubMesh*>(ccHObject::NewForLoading(CC_TYPES::SUB_MESH, context));
		QVERIFY(linked && unlinked);
		mesh->addChild(linked);
		group.addChild(mesh);
		group.addChild(unlinked);
		linked->setAssociatedMesh(*mesh);
		QCOMPARE(SubMeshChildren(group), 1u);
		QCOMPARE(SubMeshChildren(*mesh), 1u);
		// the reader does not call discardUnlinked
	}

	// the end of the context removed the sub-mesh with no mesh, and kept the other one
	QCOMPARE(SubMeshChildren(group), 0u);
	QCOMPARE(SubMeshChildren(*mesh), 1u);
	QCOMPARE(static_cast<ccSubMesh*>(mesh->getChild(1))->getAssociatedMesh(), mesh);
}

QTEST_MAIN(TestSubMeshParent)
#include "TestSubMeshParent.moc"
