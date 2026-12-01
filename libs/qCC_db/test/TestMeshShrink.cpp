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

//! ccMesh::shrinkToFit releases the capacity above the size of the triangle tables (#SHRINK)
/** resize() alone keeps the capacity of a std::vector: before the fix, shrinkToFit released nothing.
    The texture-coordinate and normal index tables have no public getter, so only the vertex-index and material tables
    are checked here; the four tables go through one helper (ShrinkTable in ccMesh.cpp).
**/

// qCC_db
#include <ccMesh.h>
#include <ccPointCloud.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <memory>

class TestMeshShrink : public QObject
{
	Q_OBJECT

  private slots:
	void shrinkReleasesCapacity()
	{
		ccPointCloud* vertices = new ccPointCloud("vertices");
		vertices->reserve(3);
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(0, 1, 0));
		auto mesh = std::make_unique<ccMesh>(vertices);
		mesh->addChild(vertices);

		const unsigned count = 100000;
		QVERIFY(mesh->reserve(2 * count));
		QVERIFY(mesh->reservePerTriangleMtlIndexes());
		for (unsigned i = 0; i < count; ++i)
		{
			mesh->addTriangle(0, 1, 2);
			mesh->addTriangleMtlIndex(static_cast<int>(i % 3));
		}
		// positive control: unused capacity exists before the shrink
		QVERIFY(mesh->capacity() > mesh->size());
		QVERIFY(mesh->getTriangleMtlIndexesTable()->capacity() > mesh->getTriangleMtlIndexesTable()->size());

		mesh->shrinkToFit();
		QCOMPARE(mesh->size(), count);
		QCOMPARE(mesh->capacity(), mesh->size());
		QCOMPARE(mesh->getTriangleMtlIndexesTable()->capacity(), mesh->getTriangleMtlIndexesTable()->size());
		QCOMPARE(mesh->getTriangleMtlIndexesTable()->size(), static_cast<size_t>(count));
		QCOMPARE(mesh->getTriangleMtlIndex(count - 1), static_cast<int>((count - 1) % 3));
	}
};

QTEST_MAIN(TestMeshShrink)
#include "TestMeshShrink.moc"
