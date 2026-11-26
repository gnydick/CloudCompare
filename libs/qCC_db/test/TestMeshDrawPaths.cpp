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
} // namespace

//! Draw paths of a mesh, in an offscreen GL context
class TestMeshDrawPaths : public QObject
{
	Q_OBJECT

  private slots:
	void perFramePathDrawsEachMode_data();
	void perFramePathDrawsEachMode();
	void modesGiveDistinctImages();
	void fallbackMeshDrawsPointsDuringMotion();
	void bindingsAreZeroAfterPerFrameDraw();
};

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
	applyMode(*grid.mesh, h.context(), mode);
	grid.mesh->setName(modeName(mode)); // name of the PNG file

	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::None);

	const QImage image = h.render(*grid.mesh);

	QVERIFY(!image.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::PerFrameShader);
	QVERIFY(image != GLTestHarness::BlankImage());
}

void TestMeshDrawPaths::modesGiveDistinctImages()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// a mode that changes nothing would give the picture of another mode
	std::vector<QImage> images;
	for (Mode mode : allModes())
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		applyMode(*grid.mesh, h.context(), mode);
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
	QVERIFY(grid.cloud->getTheVisibilityArray().size() >= grid.cloud->size());

	CC_DRAW_CONTEXT& ctx = h.context();
	applyMode(*grid.mesh, ctx, Mode::RGB);
	ctx.minLODTriangleCount = 16;
	QVERIFY(ctx.decimateMeshOnMove);
	QVERIFY(grid.mesh->size() > ctx.minLODTriangleCount);

	// still camera: triangles
	grid.mesh->setName("FallbackStill");
	const QImage stillImage = h.render(*grid.mesh);
	QVERIFY(!stillImage.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(stillImage != GLTestHarness::BlankImage());

	// camera in motion: a few points
	ctx.drawingFlags |= CC_LOD_ACTIVATED;
	grid.mesh->setName("FallbackMotion");
	const QImage motionImage = h.render(*grid.mesh);
	QVERIFY(!motionImage.isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), ccGenericMesh::DrawPath::Fallback);
	QVERIFY(motionImage != GLTestHarness::BlankImage());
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
		applyMode(*grid.mesh, h.context(), mode);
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
