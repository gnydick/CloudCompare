// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

//! The growth of the triangle tables of the mesh during an OBJ load (#190): few steps, not one per 4096 triangles
/** TestMeshGrowth checks ccMesh::reserveMore alone; it cannot see which rule the loader uses. These tests can:
    - the count that the load returns (ObjLoadWork::meshTableGrowths): the times the capacity of the triangle tables
      changed at the loader's request for more room. Every platform. It sees a return to a fixed step at a counted
      site. It does not see a growth that goes around the counted helper of the loader.
    - the heap allocations of 1 MB or more of the whole load (TestHeapCount.h). Windows only. It sees those too.
    The file has 3 vertices and no material, normal or texture: the vertex indexes are the only table that grows.
    The tessellation site of the loader (faces of 5 vertices or more) needs CGAL: not reached by these tests.
    No time is read.
**/

// qCoreIO
#include <ObjFilter.h>

// qCC_db
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// qCC_db tests
#include "TestHeapCount.h"

// qCC_io
#include <FileIOFilter.h>

// Qt
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cstdint>
#include <cstdlib>

namespace
{
	//! Triangles that the loader reserves before it reads the file
	constexpr unsigned FirstCapacity = 128;

	//! Triangles of the large file
	constexpr unsigned Count = 1000000;

	//! Most growth steps from 'from' to 'to' triangles for a table that grows by half at least at each step
	constexpr std::uint64_t GeometricSteps(std::uint64_t from, std::uint64_t to)
	{
		std::uint64_t steps = 0;
		for (std::uint64_t capacity = from; capacity < to; capacity += capacity / 2)
		{
			++steps;
		}
		return steps;
	}

	//! Most growth steps allowed for the large file: 23, from arithmetic (128 * 1.5^23 >= 1,000,000)
	constexpr std::uint64_t MaxSteps = GeometricSteps(FirstCapacity, Count);
	static_assert(MaxSteps == 23, "128 * 1.5^k >= 1,000,000 for k = 23");

	//! Bytes of one triangle in the table of vertex indexes
	constexpr std::uint64_t TriangleBytes = 3 * sizeof(unsigned);
	//! A 'large' allocation of the heap counter
	constexpr std::uint64_t LargeBytes = 1u << 20;
	//! Most allocations of 1 MB or more allowed for the large file: the growth steps that reach 1 MB (7),
	//! and as many again for the rest of the load (the blocks of the reader, the shrink at the end)
	constexpr std::uint64_t MaxLargeAllocations = 2 * (MaxSteps - GeometricSteps(FirstCapacity, LargeBytes / TriangleBytes + 1) + 1);
	static_assert(MaxLargeAllocations == 14, "7 growth steps of 1 MB or more, twice");

	//! Writes an OBJ file of 3 vertices and 'count' triangles
	bool WriteTriangles(const QString& filename, unsigned count)
	{
		QByteArray text;
		text.reserve(8 * static_cast<qsizetype>(count) + 64);
		text += "v 0 0 0\nv 1 0 0\nv 0 1 0\n";
		for (unsigned i = 0; i < count; ++i)
		{
			text += "f 1 2 3\n";
		}
		QFile file(filename);
		return file.open(QFile::WriteOnly) && file.write(text) == text.size();
	}

	//! Load parameters with no dialog; they point at 'shift' and 'shiftEnabled'
	FileIOFilter::LoadParameters QuietParameters(CCVector3d& shift, bool& shiftEnabled)
	{
		FileIOFilter::LoadParameters params;
		params.alwaysDisplayLoadDialog  = false;
		params.shiftHandlingMode        = ccGlobalShiftManager::Mode::NO_DIALOG;
		params._coordinatesShiftEnabled = &shiftEnabled;
		params._coordinatesShift        = &shift;
		params.parentWidget             = nullptr;
		return params;
	}

	//! The file was read: one mesh of 'count' triangles, with no capacity left over (the load ends with shrinkToFit)
	void VerifyMesh(ccHObject& container, unsigned count)
	{
		ccHObject::Container meshes;
		container.filterChildren(meshes, true, CC_TYPES::MESH, true);
		QCOMPARE(meshes.size(), std::size_t(1));
		ccMesh* mesh = static_cast<ccMesh*>(meshes.front());
		QCOMPARE(mesh->size(), count);
		QCOMPARE(mesh->capacity(), count);
	}
} // namespace

class TestObjMeshGrowth : public QObject
{
	Q_OBJECT

  private slots:
	void workCountsTheGrowthSteps_data()
	{
		QTest::addColumn<unsigned>("triangles");
		QTest::addColumn<quint64>("growths");

		// the loader reserves 128 triangles first: no growth up to 128, one growth for the 129th
		// (one step covers 129 with a growth by half, 192, and with a fixed step of 4096)
		QTest::newRow("128 triangles: no growth") << FirstCapacity << quint64(0);
		QTest::newRow("129 triangles: 1 growth") << FirstCapacity + 1 << quint64(1);
	}

	//! Control: the count is 0 when the tables do not grow, and sees the growth when they do
	void workCountsTheGrowthSteps()
	{
		QFETCH(unsigned, triangles);
		QFETCH(quint64, growths);

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = QDir(dir.path()).filePath("few.obj");
		QVERIFY(WriteTriangles(filename, triangles));

		ObjFilter                    filter;
		ccHObject                    container;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		FileIOFilter::LoadParameters params       = QuietParameters(shift, shiftEnabled);

		const ObjLoadResult result = filter.loadFileCounted(filename, container, params);

		QCOMPARE(result.error, CC_FERR_NO_ERROR);
		VerifyMesh(container, triangles);
		if (QTest::currentTestFailed())
		{
			return;
		}
		QCOMPARE(result.work.meshTableGrowths, growths);
	}

	//! A million triangles read from an OBJ file: the triangle tables grow in 23 steps at most, not every 4096 triangles
	void loadGrowsTheTriangleTablesInFewSteps()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = QDir(dir.path()).filePath("triangles.obj");
		QVERIFY(WriteTriangles(filename, Count));

		ObjFilter                    filter;
		ccHObject                    container;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		FileIOFilter::LoadParameters params       = QuietParameters(shift, shiftEnabled);

		const ObjLoadResult result = filter.loadFileCounted(filename, container, params);

		// positive control: the file was read, and its tables did grow (the count is checked by workCountsTheGrowthSteps)
		QCOMPARE(result.error, CC_FERR_NO_ERROR);
		VerifyMesh(container, Count);
		if (QTest::currentTestFailed())
		{
			return;
		}
		QVERIFY2(result.work.meshTableGrowths > 0, "the load counted no growth of the triangle tables");

		qInfo("OBJ load of %u triangles: %llu growth steps of the triangle tables",
		      Count,
		      static_cast<unsigned long long>(result.work.meshTableGrowths));
		QVERIFY2(result.work.meshTableGrowths <= MaxSteps,
		         qPrintable(QString("the triangle tables grew %1 times for %2 triangles (limit %3): they grow by a fixed step")
		                        .arg(result.work.meshTableGrowths)
		                        .arg(Count)
		                        .arg(MaxSteps)));
	}

	//! Control (Windows): the heap counter sees the allocations of 1 MB or more, and only those as large
	void heapCounterSeesLargeAllocations()
	{
#if TEST_HEAP_COUNT_AVAILABLE
		QVERIFY2(TestHeap::Install(), "no HeapAlloc import entry in ucrtbase.dll");
		TestHeap::Scope scope(LargeBytes);
		void*           little = std::malloc(1000);
		void*           large  = std::malloc(4u << 20);
		large                  = std::realloc(large, 8u << 20);
		scope.stop();
		std::free(little);
		std::free(large);
		QVERIFY2(scope.calls() >= 3, qPrintable(QString("%1 allocations counted").arg(scope.calls())));
		QCOMPARE(scope.largeCalls(), std::uint64_t(2));
#else
		QSKIP("The heap allocation counter is for Windows only: the allocations are not counted on this platform");
#endif
	}

	//! (Windows) A million triangles read from an OBJ file: few heap allocations of 1 MB or more
	void loadMakesFewLargeAllocations()
	{
#if TEST_HEAP_COUNT_AVAILABLE
		QVERIFY2(TestHeap::Install(), "no HeapAlloc import entry in ucrtbase.dll");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = QDir(dir.path()).filePath("triangles.obj");
		QVERIFY(WriteTriangles(filename, Count));

		ObjFilter                    filter;
		ccHObject                    container;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		FileIOFilter::LoadParameters params       = QuietParameters(shift, shiftEnabled);

		TestHeap::Scope     scope(LargeBytes);
		const CC_FILE_ERROR result = filter.loadFile(filename, container, params);
		scope.stop();
		const std::uint64_t large = scope.largeCalls();

		// positive control: the file was read, and the table of 12 MB was seen (the counter is checked by
		// heapCounterSeesLargeAllocations)
		QCOMPARE(result, CC_FERR_NO_ERROR);
		VerifyMesh(container, Count);
		if (QTest::currentTestFailed())
		{
			return;
		}
		QVERIFY2(large > 0, "the heap counter saw no allocation of 1 MB or more");

		qInfo("OBJ load of %u triangles: %llu heap allocations of 1 MB or more (%llu allocations in all)",
		      Count,
		      static_cast<unsigned long long>(large),
		      static_cast<unsigned long long>(scope.calls()));
		QVERIFY2(large <= MaxLargeAllocations,
		         qPrintable(QString("%1 heap allocations of 1 MB or more for %2 triangles (limit %3): the triangle tables grow by a fixed step")
		                        .arg(large)
		                        .arg(Count)
		                        .arg(MaxLargeAllocations)));
#else
		QSKIP("The heap allocation counter is for Windows only: the allocations are not counted on this platform");
#endif
	}
};

QTEST_MAIN(TestObjMeshGrowth)
#include "TestObjMeshGrowth.moc"
