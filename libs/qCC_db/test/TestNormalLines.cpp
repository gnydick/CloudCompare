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

// Normals drawn as lines on the vertices of a mesh that draws from its GPU caches (#63 step 1).
// These tests pin today's code: the cloud draws its lines from RAM, the mesh stays on the cached path.

// qCC_db
#include <ccGLDrawStats.h>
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
#include <QString>
#include <QTest>

// System
#include <cstdint>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::WarningCounter;

	using DrawPath = ccGenericMesh::DrawPath;

	//! 8 rows of the grid: every vertex lands in the image
	constexpr unsigned TriangleCount = 2048;

	//! Start of the warnings of the display shader programs (ccGLSL::BuildDisplayProgram)
	const char* ShaderWarningStart = "[BuildDisplayProgram]";

	//! A grid mesh shown with its colors, its vertices cloud enabled and visible, the normals of the cloud as lines or not
	/** No entity has a name: no PNG file. **/
	bool MakeScene(GLTestHarness& h, MeshFixtures::Grid& grid, bool lines)
	{
		if (!MeshFixtures::MakeGrid(TriangleCount, grid) || !applyMode(*grid.mesh, h.context(), Mode::RGB))
		{
			return false;
		}
		grid.mesh->setName(QString());
		grid.cloud->setName(QString());
		// applyMode disables the vertices cloud: the lines need it drawn
		grid.cloud->setEnabled(true);
		grid.cloud->setVisible(true);
		grid.cloud->showNormalsAsLines(lines);
		return grid.cloud->hasNormals() && grid.cloud->normalsAreDrawn() == lines;
	}

	//! Draws the scene with the mesh GPU caches on, the view rule asserted (null image when it fails)
	QImage DrawCached(GLTestHarness& h, MeshFixtures::Grid& grid)
	{
		ccGenericMesh::SetGLCacheEnabled(true);
		return RenderWithViewRule(h, *grid.mesh);
	}
} // namespace

class TestNormalLines : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init()
	{
		ccGenericMesh::SetGLCacheEnabled(true);
	}

	void cleanup()
	{
		ccLog::RegisterInstance(nullptr);
		ccGenericMesh::SetGLCacheEnabled(true);
	}

	//! The lines on a cached mesh: no GL error, no shader warning, one line per vertex
	void linesOnCachedMeshNoGLError()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		MeshFixtures::Grid grid;
		QVERIFY(MakeScene(h, grid, true));

		// the errors of the setup are not the draw's
		while (h.gl()->glGetError() != GL_NO_ERROR)
		{
		}

		WarningCounter warnings{QString::fromLatin1(ShaderWarningStart)};
		ccGLDrawStats  stats;
		h.context().drawStats = &stats;
		const QImage image    = DrawCached(h, grid);
		h.context().drawStats = nullptr;
		QVERIFY2(!image.isNull(), "view rule or GL failed");

		QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
		QCOMPARE(warnings.count, 0);
		QCOMPARE(stats.normalLinesSent, static_cast<std::uint64_t>(grid.cloud->size()));
	}

	//! The lines on the vertices do not send the mesh off the cached path (first draw builds, second reuses)
	void meshStaysCached()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		MeshFixtures::Grid grid;
		QVERIFY(MakeScene(h, grid, true));

		QVERIFY2(!DrawCached(h, grid).isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY2(!DrawCached(h, grid).isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	}

	//! The lines show: the image differs from the image with the lines off in at least 1 pixel
	void linesAreDrawn()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		MeshFixtures::Grid grid;
		QVERIFY(MakeScene(h, grid, false));

		const QImage imageOff = DrawCached(h, grid);
		QVERIFY2(!imageOff.isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

		grid.cloud->showNormalsAsLines(true);
		QVERIFY(grid.cloud->normalsAreDrawn());
		const QImage imageOn = DrawCached(h, grid);
		QVERIFY2(!imageOn.isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

		const int differing = DifferingPixels(imageOn, imageOff);
		QVERIFY2(differing >= 1, qPrintable(QString("%1 pixels differ").arg(differing)));
	}
};

QTEST_MAIN(TestNormalLines)
#include "TestNormalLines.moc"
