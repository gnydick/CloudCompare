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
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// Local
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QObject>
#include <QOpenGLBuffer>
#include <QTest>

// System
#include <vector>

namespace
{
	//! Two full chunks of the per-frame path and a ragged last chunk
	constexpr unsigned TriangleCount = 65536 * 2 + 5;

	//! Smallest fraction of the image that a draw of the whole grid must cover
	/** The grid covers about 81% of the image (a margin of 5% on each side).
	    ClipPlane keeps half of it, Stipple keeps every second pixel, GLTransform turns its corners out of the view.
	    Wire draws lines one pixel wide, less than one pixel apart, so it also covers the grid.
	**/
	constexpr double MinGridFraction = 0.25;
	//! Smallest fraction of the image for the fallback draw during motion
	/** That draw gives a few points of one pixel (one triangle out of 24577). The bound is one pixel.
	 **/
	constexpr double MinPointsFraction = 1.0 / (GLTestHarness::ImageSize * GLTestHarness::ImageSize);
} // namespace

//! Draw paths of a mesh, in an offscreen GL context
class TestMeshDrawPaths : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void perFramePathDrawsEachMode_data();
	void perFramePathDrawsEachMode();
	void modesGiveDistinctImages();
	void fallbackMeshDrawsPointsDuringMotion();
	void bindingsAreZeroAfterPerFrameDraw();
};

void TestMeshDrawPaths::init()
{
	// these tests define the per-frame reference: no mesh draws from its GPU caches
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
}

void TestMeshDrawPaths::perFramePathDrawsEachMode_data()
{
	addModeRows();
}

void TestMeshDrawPaths::perFramePathDrawsEachMode()
{
	QFETCH(Mode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	grid.mesh->setName(modeName(mode)); // name of the PNG file

	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::None);

	const QImage image = h.render(*grid.mesh);

	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
	const double drawn = GLTestHarness::DrawnFraction(image);
	qInfo("drawn fraction of %s: %.4f", modeName(mode), drawn);
	QVERIFY2(drawn > MinGridFraction, qPrintable(QString::number(drawn)));
}

void TestMeshDrawPaths::modesGiveDistinctImages()
{
	// a mode that changes nothing would give the picture of another mode
	std::vector<QImage> images;
	for (Mode mode : allModes())
	{
		// a fresh harness per mode, as in perFramePathDrawsEachMode
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), mode));
		grid.mesh->setName(QString()); // no PNG file

		images.push_back(h.render(*grid.mesh));
		QVERIFY2(!images.back().isNull(), modeName(mode));
	}

	QCOMPARE(images.size(), allModes().size());
	for (size_t i = 0; i < images.size(); ++i)
	{
		for (size_t j = i + 1; j < images.size(); ++j)
		{
			QVERIFY2(images[i] != images[j],
			         qPrintable(QString("%1 and %2 give the same image").arg(modeName(allModes()[i]), modeName(allModes()[j]))));
		}
	}
}

void TestMeshDrawPaths::fallbackMeshDrawsPointsDuringMotion()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));

	// a full vertex visibility table sends the mesh to the glBegin path
	QVERIFY(grid.cloud->resetVisibilityArray());
	QVERIFY(std::as_const(*grid.cloud).getTheVisibilityArray().size() >= grid.cloud->size());

	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	ctx.minLODTriangleCount = 16;
	QVERIFY(ctx.decimateMeshOnMove);
	QVERIFY(grid.mesh->size() > ctx.minLODTriangleCount);

	// still camera: triangles
	grid.mesh->setName("FallbackStill");
	const QImage stillImage = h.render(*grid.mesh);
	QVERIFY(!stillImage.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	const double stillDrawn = GLTestHarness::DrawnFraction(stillImage);
	QVERIFY2(stillDrawn > MinGridFraction, qPrintable(QString::number(stillDrawn)));

	// camera in motion: a few points
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	grid.mesh->setName("FallbackMotion");
	const QImage motionImage = h.render(*grid.mesh);
	QVERIFY(!motionImage.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	const double motionDrawn = GLTestHarness::DrawnFraction(motionImage);
	qInfo("drawn fraction: still %.4f, motion %.6f", stillDrawn, motionDrawn);
	QVERIFY2(motionDrawn >= MinPointsFraction, qPrintable(QString::number(motionDrawn)));
	QVERIFY2(motionDrawn < stillDrawn, qPrintable(QString::number(motionDrawn)));
	QVERIFY(motionImage != stillImage);
}

void TestMeshDrawPaths::bindingsAreZeroAfterPerFrameDraw()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// the two queries see a bound buffer
	{
		QOpenGLBuffer arrayBuffer(QOpenGLBuffer::VertexBuffer);
		QVERIFY(arrayBuffer.create());
		QVERIFY(arrayBuffer.bind());
		QCOMPARE(h.arrayBufferBinding(), static_cast<GLint>(arrayBuffer.bufferId()));
		arrayBuffer.release();
		arrayBuffer.destroy();

		QOpenGLBuffer indexBuffer(QOpenGLBuffer::IndexBuffer);
		QVERIFY(indexBuffer.create());
		QVERIFY(indexBuffer.bind());
		QCOMPARE(h.elementArrayBufferBinding(), static_cast<GLint>(indexBuffer.bufferId()));
		indexBuffer.release();
		indexBuffer.destroy();
	}
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	for (Mode mode : allModes())
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), mode));
		grid.mesh->setName(QString()); // no PNG file

		const QImage image = h.render(*grid.mesh);

		QVERIFY2(!image.isNull(), modeName(mode));
		// the draw went through the path that binds the per-frame VBOs
		QVERIFY2(grid.mesh->lastDrawPath() == ccGenericMesh::DrawPath::PerFrameShader, modeName(mode));
		QVERIFY2(h.arrayBufferBinding() == 0, modeName(mode));
		QVERIFY2(h.elementArrayBufferBinding() == 0, modeName(mode));
	}
}

QTEST_MAIN(TestMeshDrawPaths)
#include "TestMeshDrawPaths.moc"
