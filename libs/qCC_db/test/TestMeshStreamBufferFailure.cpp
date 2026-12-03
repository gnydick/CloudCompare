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
#include <ccGLBufferSlot.h>
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::Render;

	using DrawPath = ccGenericMesh::DrawPath;

	//! Two full chunks of the per-frame path and a ragged last chunk (as in TestMeshDrawPaths)
	constexpr unsigned TriangleCount = 65536 * 2 + 5;

	//! Smallest fraction of the image that a draw of the whole grid must cover (as in TestMeshDrawPaths)
	constexpr double MinGridFraction = 0.25;
} // namespace

//! The per-frame VBOs of the mesh shader path cannot be created, in an offscreen GL context
/** A process of its own: the mark of the failure stays for the process, so the test has one function.
 **/
class TestMeshStreamBufferFailure : public QObject
{
	Q_OBJECT

  private slots:
	void useVBOsOffThenStreamBufferFailureDrawsWithGlBegin();
};

//! The 3 levels of a mesh draw (#206, owner ruling of 2026-12-01): the GPU cache; with "Use VBOs" off, the per-frame shader
//! path; when that path cannot create its VBOs, the immediate mode (glBegin), with no GPU buffer
void TestMeshStreamBufferFailure::useVBOsOffThenStreamBufferFailureDrawsWithGlBegin()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString()); // no PNG file

	// level 1 (positive control): "Use VBOs" on, the GPU cache
	QVERIFY(ctx.useVBOs);
	QVERIFY(!Render(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	// level 2 (positive control): "Use VBOs" off, the per-frame shader path creates its VBOs
	ctx.useVBOs = false;
	QVERIFY(!Render(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);

	// the per-frame VBOs go: the next draw must create them again
	h.makeCurrent();
	ccGenericMesh::ReleaseOpenGLRessources();

	// level 3: the creation fails, the same draw uses the immediate mode
	ccGLBufferTestHooks::failNextMeshStreamBufferCreation = true;
	const QImage glBegin = Render(h, *grid.mesh, true);
	QVERIFY(!ccGLBufferTestHooks::failNextMeshStreamBufferCreation); // the creation was asked, and refused
	QVERIFY(!glBegin.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	const double drawn = GLTestHarness::DrawnFraction(glBegin);
	QVERIFY2(drawn > MinGridFraction, qPrintable(QString::number(drawn)));

	// the mark stays: the next draws keep the immediate mode, with "Use VBOs" off or on, and the same picture
	const QImage again = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	QCOMPARE(DifferingPixels(again, glBegin), 0);
	ctx.useVBOs = true;
	const QImage on = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
	QCOMPARE(DifferingPixels(on, glBegin), 0);
}

QTEST_MAIN(TestMeshStreamBufferFailure)
#include "TestMeshStreamBufferFailure.moc"
