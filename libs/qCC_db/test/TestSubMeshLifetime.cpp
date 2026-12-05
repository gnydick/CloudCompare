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
#include <cstring>
#include <functional>
#include <vector>

namespace
{
	//! Number of destructor calls of the test objects (reset by each test)
	int s_destroyedMeshes    = 0;
	int s_destroyedSubMeshes = 0;

	//! Two memory slots at known addresses: slot 0 is below slot 1
	/** The objects of a test go here, so that the test chooses the address order of a mesh and of its sub-mesh
	    (ccHObject sorts its dependencies by address). The memory of a deleted object is filled with 0xDD: a later
	    access through a pointer to that object fails at once (a virtual call reads an address that is not valid).
	**/
	class Slots
	{
	  public:
		static constexpr size_t SlotSize = 16384;

		//! The slot of the next 'new' of a slot object
		static void Next(int slot)
		{
			s_next = slot;
		}

		static void* Take(size_t size)
		{
			if (size > SlotSize || s_next < 0 || s_next > 1)
			{
				qFatal("TestSubMeshLifetime: no slot for this object");
			}
			void* memory = s_memory[s_next];
			s_next       = -1;
			return memory;
		}

		static void Poison(void* memory)
		{
			std::memset(memory, 0xDD, SlotSize);
		}

	  private:
		alignas(std::max_align_t) static inline unsigned char s_memory[2][SlotSize]{};
		static inline int                                     s_next = -1;
	};

	//! A mesh that counts its destruction
	class CountedMesh : public ccMesh
	{
	  public:
		using ccMesh::ccMesh;
		~CountedMesh() override
		{
			++s_destroyedMeshes;
		}
	};

	//! A sub-mesh that counts its destruction
	class CountedSubMesh : public ccSubMesh
	{
	  public:
		using ccSubMesh::ccSubMesh;
		~CountedSubMesh() override
		{
			++s_destroyedSubMeshes;
		}
	};

	//! A counted mesh in a slot
	class SlotMesh : public CountedMesh
	{
	  public:
		using CountedMesh::CountedMesh;
		static void* operator new(size_t size)
		{
			return Slots::Take(size);
		}
		static void operator delete(void* memory)
		{
			Slots::Poison(memory);
		}
	};

	//! A counted sub-mesh in a slot
	class SlotSubMesh : public CountedSubMesh
	{
	  public:
		using CountedSubMesh::CountedSubMesh;
		static void* operator new(size_t size)
		{
			return Slots::Take(size);
		}
		static void operator delete(void* memory)
		{
			Slots::Poison(memory);
		}
	};

	//! The vertices of a mesh of two triangles
	ccPointCloud* MakeVertices()
	{
		ccPointCloud* vertices = new ccPointCloud("vertices");
		if (!vertices->reserve(4))
		{
			qFatal("TestSubMeshLifetime: not enough memory");
		}
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(1, 1, 0));
		vertices->addPoint(CCVector3(0, 1, 0));
		return vertices;
	}

	//! A mesh of two triangles (it owns its vertices); the caller owns it
	template <class Mesh>
	Mesh* MakeMesh()
	{
		ccPointCloud* vertices = MakeVertices();
		Mesh*         mesh     = new Mesh(vertices);
		mesh->addChild(vertices);
		if (!mesh->reserve(2))
		{
			qFatal("TestSubMeshLifetime: not enough memory");
		}
		mesh->addTriangle(0, 1, 2);
		mesh->addTriangle(0, 2, 3);
		return mesh;
	}

	void ResetCounts()
	{
		s_destroyedMeshes    = 0;
		s_destroyedSubMeshes = 0;
	}
} // namespace

//! The mesh of a sub-mesh lives as long as the sub-mesh (#219, owner ruling of 2026-12-05: a mesh deletes its sub-meshes with it)
class TestSubMeshLifetime : public QObject
{
	Q_OBJECT

  private slots:
	void init()
	{
		ResetCounts();
	}

	void theCountersSeeADeletion();
	void aSubMeshDeletedFirstLeavesItsMesh();
	void aChildSubMeshGoesWithItsMesh();
	void aSubMeshThatIsNotAChildGoesWithItsMesh();
	void aSubMeshUnderAnotherParentGoesWithItsMesh();
	void aDetachedSubMeshStillGoesWithItsMesh();
	void aSubMeshGoesWithItsNewMeshOnly();
	void nestedSubMeshesGoOnce();
	void siblingsUnderAGroup_data();
	void siblingsUnderAGroup();
	void aMeshListsItsSubMeshes();
	void theSubMeshesDeletedFromOutside();
};

void TestSubMeshLifetime::theCountersSeeADeletion()
{
	// positive control: the observer of the other tests counts a deletion by hand
	CountedMesh* mesh = MakeMesh<CountedMesh>();
	delete new CountedSubMesh(*mesh);
	QCOMPARE(s_destroyedSubMeshes, 1);
	QCOMPARE(s_destroyedMeshes, 0);
	delete mesh;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::aSubMeshDeletedFirstLeavesItsMesh()
{
	// the order of the tests of #213
	CountedMesh*    mesh    = MakeMesh<CountedMesh>();
	CountedSubMesh* subMesh = new CountedSubMesh(*mesh);
	QVERIFY(subMesh->addTriangleIndex(0, 2));

	delete subMesh;
	QCOMPARE(s_destroyedSubMeshes, 1);
	QCOMPARE(s_destroyedMeshes, 0);
	QCOMPARE(mesh->size(), 2u);

	// the mesh does not delete it a second time
	delete mesh;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::aChildSubMeshGoesWithItsMesh()
{
	CountedMesh* mesh = MakeMesh<CountedMesh>();
	mesh->addChild(new CountedSubMesh(*mesh));

	delete mesh;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::aSubMeshThatIsNotAChildGoesWithItsMesh()
{
	CountedMesh* mesh = MakeMesh<CountedMesh>();
	new CountedSubMesh(*mesh); // no parent: its mesh is its one owner

	delete mesh;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::aSubMeshUnderAnotherParentGoesWithItsMesh()
{
	ccHObject    group("group");
	CountedMesh* mesh = MakeMesh<CountedMesh>();
	group.addChild(new CountedSubMesh(*mesh));
	QCOMPARE(group.getChildrenNumber(), 1u);

	delete mesh;
	QCOMPARE(s_destroyedSubMeshes, 1);
	// the group does not keep a pointer to the deleted sub-mesh
	QCOMPARE(group.getChildrenNumber(), 0u);
}

void TestSubMeshLifetime::aDetachedSubMeshStillGoesWithItsMesh()
{
	// detachChild removes every dependency flag between the two objects: the mesh still deletes its sub-mesh
	CountedMesh*    mesh    = MakeMesh<CountedMesh>();
	CountedSubMesh* subMesh = new CountedSubMesh(*mesh);
	mesh->addChild(subMesh);
	mesh->detachChild(subMesh);
	QCOMPARE(subMesh->getAssociatedMesh(), mesh);
	QCOMPARE(s_destroyedSubMeshes, 0);

	delete mesh;
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::aSubMeshGoesWithItsNewMeshOnly()
{
	CountedMesh*    first   = MakeMesh<CountedMesh>();
	CountedMesh*    second  = MakeMesh<CountedMesh>();
	CountedSubMesh* subMesh = new CountedSubMesh(*first);
	subMesh->setAssociatedMesh(*second);

	delete first;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 0);
	QCOMPARE(subMesh->getAssociatedMesh(), second);

	delete second;
	QCOMPARE(s_destroyedMeshes, 2);
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::nestedSubMeshesGoOnce()
{
	// a sub-mesh under another sub-mesh of the same mesh: the outer one takes the inner one with it
	CountedMesh*    mesh  = MakeMesh<CountedMesh>();
	CountedSubMesh* outer = new CountedSubMesh(*mesh);
	outer->addChild(new CountedSubMesh(*mesh));
	CountedSubMesh* other = new CountedSubMesh(*mesh);
	other->addChild(new CountedSubMesh(*mesh));
	Q_UNUSED(outer);
	Q_UNUSED(other);

	delete mesh;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 4);
}

void TestSubMeshLifetime::siblingsUnderAGroup_data()
{
	QTest::addColumn<int>("meshSlot");
	// a group deletes its children in the order of their addresses
	QTest::newRow("the sub-mesh is deleted first") << 1;
	QTest::newRow("the mesh is deleted first") << 0;
}

void TestSubMeshLifetime::siblingsUnderAGroup()
{
	// a BIN file can hold a sub-mesh beside its mesh (BinFilter.cpp, HandleSubMesh)
	QFETCH(int, meshSlot);

	ccHObject* group = new ccHObject("group");

	Slots::Next(meshSlot);
	SlotMesh* mesh = MakeMesh<SlotMesh>();
	Slots::Next(1 - meshSlot);
	SlotSubMesh* subMesh = new SlotSubMesh(*mesh);
	// the control of the order: the addresses that the group compares
	const bool meshIsFirst = std::less<ccHObject*>()(mesh, subMesh);
	QCOMPARE(meshIsFirst, meshSlot == 0);

	group->addChild(subMesh);
	group->addChild(mesh);

	// a use of a deleted object stops the test here (its memory holds 0xDD)
	delete group;
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 1);
}

void TestSubMeshLifetime::aMeshListsItsSubMeshes()
{
	CountedMesh* first  = MakeMesh<CountedMesh>();
	CountedMesh* second = MakeMesh<CountedMesh>();
	QVERIFY(first->subMeshes().all().empty());

	// a child of the mesh or not: the list is the same
	CountedSubMesh* child = new CountedSubMesh(*first);
	first->addChild(child);
	CountedSubMesh* apart = new CountedSubMesh(*first);
	QCOMPARE(first->subMeshes().all(), (std::vector<ccSubMesh*>{child, apart}));

	// each sub-mesh is in the list of its mesh, and of no other mesh
	apart->setAssociatedMesh(*second);
	QCOMPARE(first->subMeshes().all(), (std::vector<ccSubMesh*>{child}));
	QCOMPARE(second->subMeshes().all(), (std::vector<ccSubMesh*>{apart}));
	apart->setAssociatedMesh(*second);
	QCOMPARE(second->subMeshes().all(), (std::vector<ccSubMesh*>{apart}));

	// a deleted sub-mesh leaves the list
	delete apart;
	QVERIFY(second->subMeshes().all().empty());
	first->removeChild(child);
	QVERIFY(first->subMeshes().all().empty());
	QCOMPARE(s_destroyedSubMeshes, 2);

	delete first;
	delete second;
	QCOMPARE(s_destroyedSubMeshes, 2);
}

void TestSubMeshLifetime::theSubMeshesDeletedFromOutside()
{
	// what a view of the tree removes before it deletes an object (ccDBRoot::removeRowOf)
	ccHObject    root("root");
	ccHObject*   folder = new ccHObject("folder");
	CountedMesh* mesh   = MakeMesh<CountedMesh>();
	root.addChild(folder);
	folder->addChild(mesh);

	CountedSubMesh* inside = new CountedSubMesh(*mesh);
	mesh->addChild(inside);
	CountedSubMesh* apart = new CountedSubMesh(*mesh);
	root.addChild(apart);

	const std::vector<ccSubMesh*> onlyApart{apart};
	QCOMPARE(ccSubMesh::DeletedWithFromOutside(*mesh), onlyApart);
	QCOMPARE(ccSubMesh::DeletedWithFromOutside(*folder), onlyApart);
	// the sub-tree of the root holds it
	QVERIFY(ccSubMesh::DeletedWithFromOutside(root).empty());
	QVERIFY(ccSubMesh::DeletedWithFromOutside(*apart).empty());
	QVERIFY(ccSubMesh::DeletedWithFromOutside(*inside).empty());

	// a mesh that the folder does not delete keeps its sub-meshes
	folder->removeDependencyFlag(mesh, ccHObject::DP_DELETE_OTHER);
	QVERIFY(ccSubMesh::DeletedWithFromOutside(*folder).empty());
	QCOMPARE(ccSubMesh::DeletedWithFromOutside(*mesh), onlyApart);
	folder->addDependency(mesh, ccHObject::DP_PARENT_OF_OTHER);
	QCOMPARE(ccSubMesh::DeletedWithFromOutside(*folder), onlyApart);

	// the folder goes: the root keeps no pointer to the sub-mesh
	root.removeChild(folder);
	QCOMPARE(s_destroyedMeshes, 1);
	QCOMPARE(s_destroyedSubMeshes, 2);
	QCOMPARE(root.getChildrenNumber(), 0u);
}

QTEST_MAIN(TestSubMeshLifetime)
#include "TestSubMeshLifetime.moc"
