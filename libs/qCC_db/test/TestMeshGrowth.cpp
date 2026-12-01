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

//! Growth and shrink of the triangle tables of a mesh (#190)
/** reserveMore grows the tables geometrically: filling a mesh one triangle at a time reallocates them a number of
    times that grows with the logarithm of the size. (TestMeshShrink checks that shrinkToFit releases the rest.)
    The fallback of reserveMore (the room asked for, when the larger capacity does not fit) is not tested: it needs a
    real allocation failure, and ccArray has no injection point for one.
**/

// qCC_db
#include <ccMesh.h>
#include <ccPointCloud.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <memory>

namespace
{
	//! A mesh with material indexes, as the OBJ loader makes it (128 triangles reserved first)
	std::unique_ptr<ccMesh> NewMesh()
	{
		ccPointCloud* vertices = new ccPointCloud("vertices");
		vertices->reserve(3);
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(0, 1, 0));
		auto mesh = std::make_unique<ccMesh>(vertices);
		mesh->addChild(vertices);
		mesh->reserve(128);
		mesh->reservePerTriangleMtlIndexes();
		return mesh;
	}

	//! Adds 'count' triangles one at a time, growing with 'grow'; gives the number of capacity changes
	template <class Grow>
	unsigned Fill(ccMesh& mesh, unsigned count, Grow grow)
	{
		unsigned changes  = 0;
		unsigned capacity = mesh.capacity();
		for (unsigned i = 0; i < count; ++i)
		{
			if (!grow(mesh))
			{
				return 0;
			}
			if (mesh.capacity() != capacity)
			{
				++changes;
				capacity = mesh.capacity();
				// the per-triangle tables grow with the vertex indexes
				if (mesh.getTriangleMtlIndexesTable()->capacity() < capacity)
				{
					return 0;
				}
			}
			mesh.addTriangle(0, 1, 2);
			mesh.addTriangleMtlIndex(static_cast<int>(i % 3));
		}
		return changes;
	}
} // namespace

class TestMeshGrowth : public QObject
{
	Q_OBJECT

  private slots:
	// a million triangles added one at a time: few reallocations
	void geometricGrowth()
	{
		const unsigned count   = 1000000;
		auto           mesh    = NewMesh();
		const unsigned changes = Fill(*mesh, count, [](ccMesh& m)
		                              { return m.reserveMore(1); });
		QCOMPARE(mesh->size(), count);
		// 128 * 1.5^k >= 1,000,000 for k = 23
		QVERIFY2(changes > 0 && changes <= 25, qPrintable(QString("%1 reallocations").arg(changes)));

		// positive control: the fixed step of the OBJ loader before #190 reallocates every 4096 triangles
		auto           fixed        = NewMesh();
		const unsigned fixedChanges = Fill(*fixed, count, [](ccMesh& m)
		                                   { return m.size() < m.capacity() || m.reserve(m.size() + 4096); });
		QVERIFY2(fixedChanges > 200, qPrintable(QString("%1 reallocations").arg(fixedChanges)));
		qInfo("1,000,000 triangles: %u reallocations (fixed step of 4096: %u)", changes, fixedChanges);
	}

	// a reservation for several triangles at once covers them all
	void reserveMoreCoversCount()
	{
		auto mesh = NewMesh();
		QVERIFY(mesh->reserveMore(1000));
		QVERIFY(mesh->capacity() >= 1000);
		QVERIFY(mesh->getTriangleMtlIndexesTable()->capacity() >= 1000);
		const unsigned capacity = mesh->capacity();
		QVERIFY(mesh->reserveMore(capacity)); // nothing added yet: room for 'capacity' triangles already
		QCOMPARE(mesh->capacity(), capacity);
	}
};

QTEST_MAIN(TestMeshGrowth)
#include "TestMeshGrowth.moc"
