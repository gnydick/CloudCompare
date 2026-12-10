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

// A mesh that replaces its vertices does not use the vertices it deleted (#128).

// qCC_db
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// Local
#include "FreedObjectTrap.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <cstddef>
#include <memory>

#if FREED_OBJECT_TRAP_AVAILABLE
namespace
{
	using TrappedCloud = FreedObjectTrap::Trapped<ccPointCloud>;

	//! 6 vertices: vertex 4 duplicates vertex 0, vertex 5 is not used by a triangle
	TrappedCloud* MakeVertices()
	{
		TrappedCloud* vertices = new TrappedCloud("vertices");
		if (!vertices->reserve(6))
		{
			delete vertices;
			return nullptr;
		}
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(0, 1, 0));
		vertices->addPoint(CCVector3(1, 1, 0));
		vertices->addPoint(CCVector3(0, 0, 0)); // duplicate of vertex 0
		vertices->addPoint(CCVector3(2, 2, 0));
		return vertices;
	}

	//! 2 triangles on the vertices of MakeVertices: (0,1,2) and (4,3,2)
	std::unique_ptr<ccMesh> MakeMesh(ccPointCloud* vertices)
	{
		auto mesh = std::make_unique<ccMesh>(vertices);
		if (!mesh->reserve(2))
		{
			return nullptr;
		}
		mesh->addTriangle(0, 1, 2);
		mesh->addTriangle(4, 3, 2);
		return mesh;
	}
} // namespace
#endif

class TestMeshVerticesSwap : public QObject
{
	Q_OBJECT

	// each slot is declared on every platform (moc does not evaluate FREED_OBJECT_TRAP_AVAILABLE): its body is guarded
  private Q_SLOTS:
	//! Positive control: the trap sees a call on a deleted object, and names the method
	void trapReportsUseOfDeletedObject()
	{
#if !FREED_OBJECT_TRAP_AVAILABLE
		QSKIP("the trap for deleted objects needs Windows, MSVC and x64: no use of a deleted object can be seen here");
#else
		ccPointCloud  other("other");
		TrappedCloud* cloud = new TrappedCloud("deleted");

		const std::size_t freedBefore = FreedObjectTrap::FreedCount();
		delete cloud;
		QCOMPARE(FreedObjectTrap::FreedCount(), freedBefore + 1);

		// the call of the crash of #128, made on purpose
		const FreedObjectTrap::Report report = FreedObjectTrap::Run([&]()
		                                                            { cloud->removeDependencyFlag(&other, ccHObject::DP_NOTIFY_OTHER_ON_DELETE); });
		QVERIFY(report.usedFreedObject);
		QVERIFY2(report.where.find("ccHObject::removeDependencyFlag") != std::string::npos, report.where.c_str());
#endif
	}

	//! Control: the trap says nothing about the same call on an object that is alive
	void trapIsQuietOnLiveObject()
	{
#if !FREED_OBJECT_TRAP_AVAILABLE
		QSKIP("the trap for deleted objects needs Windows, MSVC and x64: no use of a deleted object can be seen here");
#else
		ccPointCloud                  other("other");
		std::unique_ptr<TrappedCloud> cloud(new TrappedCloud("alive"));

		const FreedObjectTrap::Report report = FreedObjectTrap::Run([&]()
		                                                            { cloud->removeDependencyFlag(&other, ccHObject::DP_NOTIFY_OTHER_ON_DELETE); });
		QVERIFY2(!report.usedFreedObject, report.where.c_str());
		QVERIFY(report.where.empty());
#endif
	}

	void mergeDuplicatedVertices_data()
	{
		QTest::addColumn<bool>("verticesAreChild");

		// the mesh owns its vertices: it deletes them when it replaces them
		QTest::newRow("the vertices are a child of the mesh") << true;
		// the mesh does not own its vertices: it leaves them alone
		QTest::newRow("the vertices are not a child of the mesh") << false;
	}

	//! mergeDuplicatedVertices replaces the vertices of the mesh, and does not use the old ones once they are deleted
	void mergeDuplicatedVertices()
	{
#if !FREED_OBJECT_TRAP_AVAILABLE
		QSKIP("the trap for deleted objects needs Windows, MSVC and x64: no use of a deleted object can be seen here");
#else
		QFETCH(bool, verticesAreChild);

		TrappedCloud* oldVertices = MakeVertices();
		QVERIFY(oldVertices);
		std::unique_ptr<ccMesh> mesh = MakeMesh(oldVertices);
		QVERIFY(mesh);
		if (verticesAreChild)
		{
			QVERIFY(mesh->addChild(oldVertices));
		}

		const std::size_t freedBefore = FreedObjectTrap::FreedCount();

		bool                          merged = false;
		const FreedObjectTrap::Report report = FreedObjectTrap::Run([&]()
		                                                            { merged = mesh->mergeDuplicatedVertices(); });
		if (report.usedFreedObject)
		{
			// the call stopped in the middle: the mesh is not used again, not even deleted
			(void)mesh.release();
			QFAIL(("the mesh used its vertices after it deleted them, at:" + report.where).c_str());
		}
		QVERIFY(merged);

		// 6 vertices, one duplicate
		ccGenericPointCloud* newVertices = mesh->getAssociatedCloud();
		QVERIFY(newVertices);
		QVERIFY(newVertices != static_cast<ccGenericPointCloud*>(oldVertices));
		QCOMPARE(newVertices->size(), 5u);
		// vertices 0 and 4 are now one vertex
		QCOMPARE(mesh->getTriangleVertIndexes(1)->i1, mesh->getTriangleVertIndexes(0)->i1);

		if (verticesAreChild)
		{
			// the old vertices went with their place in the tree, the new ones took it
			QCOMPARE(FreedObjectTrap::FreedCount(), freedBefore + 1);
			QVERIFY(mesh->getChildIndex(newVertices) >= 0);
		}
		else
		{
			QCOMPARE(FreedObjectTrap::FreedCount(), freedBefore);
			QCOMPARE(mesh->getChildIndex(newVertices), -1);
			// nobody owns the two clouds: the mesh goes first (it still tells the old vertices of its end)
			mesh.reset();
			delete newVertices;
			delete oldVertices;
		}
#endif
	}
};

QTEST_MAIN(TestMeshVerticesSwap)
#include "TestMeshVerticesSwap.moc"
