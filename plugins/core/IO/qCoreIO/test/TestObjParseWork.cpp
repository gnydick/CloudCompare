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

//! The work of the OBJ reader per line of the file (#188): the reader parses the bytes of a line in place
/** TestObjGolden holds the result of the load equal; it cannot see how the lines are read. These tests can:
    - the count that the load returns (ObjLoadWork): the lines that the reader made into a QString. Every platform.
      It sees a return to a QString per line. It does not see a text object made in the parse of a line (ObjLine,
      ccUtf8Text), nor a number that goes to the Qt parser.
    - the heap allocations of the whole load (TestHeapCount.h). Windows only. It sees all of those.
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
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
	//! Grid of Side x Side vertices, Blender layout: 'o', every 'v', every 'vt', every 'vn', then the faces 'f v/vt/vn' x 3
	constexpr unsigned Side = 100;
	//! Lines of the grid file, from its layout: 1 'o', 3 lines per vertex, 2 triangles per cell
	constexpr unsigned GridLines = 1 + 3 * Side * Side + 2 * (Side - 1) * (Side - 1);
	//! Lines of the grid file that name something ('o', 'g', 'usemtl', 'mtllib'): the 'o' line
	constexpr unsigned GridNameLines = 1;

	bool WriteFile(const QString& filename, const QByteArray& text)
	{
		QFile file(filename);
		return file.open(QFile::WriteOnly) && file.write(text) == text.size();
	}

	//! Writes the grid; gives the number of lines written (0: failure)
	unsigned WriteGrid(const QString& filename)
	{
		QByteArray text;
		unsigned   lines = 0;
		char       buffer[128];
		text += "o grid\n";
		++lines;
		for (unsigned y = 0; y < Side; ++y)
		{
			for (unsigned x = 0; x < Side; ++x)
			{
				std::snprintf(buffer, sizeof(buffer), "v %u.250000 %u.500000 %.6f\n", x, y, 0.001 * ((x * 7 + y * 13) % 100));
				text += buffer;
				++lines;
			}
		}
		for (unsigned y = 0; y < Side; ++y)
		{
			for (unsigned x = 0; x < Side; ++x)
			{
				std::snprintf(buffer, sizeof(buffer), "vt %.6f %.6f\n", x / double(Side - 1), y / double(Side - 1));
				text += buffer;
				++lines;
			}
		}
		for (unsigned i = 0; i < Side * Side; ++i)
		{
			text += "vn 0.0000 0.6000 0.8000\n";
			++lines;
		}
		for (unsigned y = 0; y + 1 < Side; ++y)
		{
			for (unsigned x = 0; x + 1 < Side; ++x)
			{
				const unsigned a = y * Side + x + 1; // 1-based
				const unsigned b = a + 1;
				const unsigned c = a + Side;
				const unsigned d = c + 1;
				std::snprintf(buffer, sizeof(buffer), "f %u/%u/%u %u/%u/%u %u/%u/%u\n", a, a, a, b, b, b, d, d, d);
				text += buffer;
				std::snprintf(buffer, sizeof(buffer), "f %u/%u/%u %u/%u/%u %u/%u/%u\n", a, a, a, d, d, d, c, c, c);
				text += buffer;
				lines += 2;
			}
		}
		return WriteFile(filename, text) ? lines : 0;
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

	//! The file was read: one mesh, with the triangles and the vertices of the grid
	void VerifyGrid(ccHObject& container)
	{
		ccHObject::Container meshes;
		container.filterChildren(meshes, true, CC_TYPES::MESH, true);
		QCOMPARE(meshes.size(), std::size_t(1));
		ccMesh* mesh = static_cast<ccMesh*>(meshes.front());
		QCOMPARE(mesh->size(), 2 * (Side - 1) * (Side - 1));
		QCOMPARE(mesh->getAssociatedCloud()->size(), Side * Side);
	}
} // namespace

class TestObjParseWork : public QObject
{
	Q_OBJECT

  private slots:
	//! Control: the count sees each line that the reader makes into a QString (a file of 3 group lines: 3 of 3)
	void workCountsTheLinesReadAsText()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = QDir(dir.path()).filePath("names.obj");
		QVERIFY(WriteFile(filename, "o first\ng second\ng third\n"));

		ObjFilter                    filter;
		ccHObject                    container;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		FileIOFilter::LoadParameters params       = QuietParameters(shift, shiftEnabled);

		const ObjLoadResult result = filter.loadFileCounted(filename, container, params);

		QCOMPARE(result.work.lines, std::uint64_t(3));
		QCOMPARE(result.work.linesReadAsText, std::uint64_t(3));
	}

	//! The load makes a QString only of the lines that name something: 1 line of the grid file, not each line
	void loadReadsOnlyNameLinesAsText()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = QDir(dir.path()).filePath("grid.obj");
		QCOMPARE(WriteGrid(filename), GridLines);

		ObjFilter                    filter;
		ccHObject                    container;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		FileIOFilter::LoadParameters params       = QuietParameters(shift, shiftEnabled);

		const ObjLoadResult result = filter.loadFileCounted(filename, container, params);

		// positive control: the file was read, and each of its lines was counted
		QCOMPARE(result.error, CC_FERR_NO_ERROR);
		VerifyGrid(container);
		if (QTest::currentTestFailed())
		{
			return;
		}
		QCOMPARE(result.work.lines, std::uint64_t(GridLines));

		QVERIFY2(result.work.linesReadAsText == GridNameLines,
		         qPrintable(QString("the load made a QString of %1 of %2 lines (expected %3: the 'o' line)")
		                        .arg(result.work.linesReadAsText)
		                        .arg(result.work.lines)
		                        .arg(GridNameLines)));
	}

	//! Control (Windows): the heap counter sees the allocations of the C runtime, of operator new and of Qt
	void heapCounterSeesAllocations()
	{
#if TEST_HEAP_COUNT_AVAILABLE
		QVERIFY2(TestHeap::Install(), "no HeapAlloc import entry in ucrtbase.dll");
		TestHeap::Scope scope;
		void*           a = std::malloc(100);
		auto*           b = new std::vector<int>(1000);
		QString         c = QString::number(123456789) + QString(200, QChar('x'));
		void*           d = std::malloc(4u << 20);
		scope.stop();
		std::free(a);
		delete b;
		std::free(d);
		QVERIFY(c.size() > 200);
		QVERIFY2(scope.calls() >= 5, qPrintable(QString("%1 allocations counted").arg(scope.calls())));
		QCOMPARE(scope.largeCalls(), std::uint64_t(1));
#else
		QSKIP("The heap allocation counter is for Windows only: the allocations are not counted on this platform");
#endif
	}

	//! (Windows) The load reads the numbers from the bytes of the file: less than one heap allocation per line
	void loadAllocatesLessThanOncePerLine()
	{
#if TEST_HEAP_COUNT_AVAILABLE
		QVERIFY2(TestHeap::Install(), "no HeapAlloc import entry in ucrtbase.dll");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = QDir(dir.path()).filePath("grid.obj");
		QCOMPARE(WriteGrid(filename), GridLines);

		ObjFilter                    filter;
		ccHObject                    container;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		FileIOFilter::LoadParameters params       = QuietParameters(shift, shiftEnabled);

		TestHeap::Scope     scope;
		const CC_FILE_ERROR result = filter.loadFile(filename, container, params);
		scope.stop();
		const std::uint64_t allocations = scope.calls();

		// positive control: the file was read (the counter is checked by heapCounterSeesAllocations)
		QCOMPARE(result, CC_FERR_NO_ERROR);
		VerifyGrid(container);
		if (QTest::currentTestFailed())
		{
			return;
		}

		qInfo("OBJ load: %llu heap allocations for %u lines (%.2f per line)",
		      static_cast<unsigned long long>(allocations),
		      GridLines,
		      static_cast<double>(allocations) / GridLines);
		QVERIFY2(allocations < GridLines,
		         qPrintable(QString("the load made %1 heap allocations for %2 lines (%3 per line): the reader builds objects for each line")
		                        .arg(allocations)
		                        .arg(GridLines)
		                        .arg(static_cast<double>(allocations) / GridLines, 0, 'f', 2)));
#else
		QSKIP("The heap allocation counter is for Windows only: the allocations are not counted on this platform");
#endif
	}
};

QTEST_MAIN(TestObjParseWork)
#include "TestObjParseWork.moc"
