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
#include <ccBBox.h>
#include <ccGLDrawStats.h>
#include <ccGenericMesh.h>
#include <ccLog.h>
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
#include <memory>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::FixedFrame;
	using CachedDrawTestHelpers::LogRecorder;
	using CachedDrawTestHelpers::WarningCounter;

	using DrawPath = ccGenericMesh::DrawPath;

	//! 8 rows of the grid (9 rows of 257 vertices): every vertex lands in the image
	constexpr unsigned TriangleCount = 2048;

	//! Length of the normal lines (grid units; the vertices are 1 unit apart)
	constexpr float LineLength = 0.5f;

	//! Normal of every vertex: up the Y axis and toward the viewer (+Z), so a line rises above the flat grid
	const CCVector3 LineNormal(0, static_cast<PointCoordinateType>(0.6), static_cast<PointCoordinateType>(0.8));

	//! Start of the warnings of the display shader programs of the mesh and cloud draws (ccGLSL::BuildDisplayProgram)
	/** Not the DrawNormals program: its load failure goes to ccLog::Error (see normalLinesBranchIsRecorded). **/
	const char* DisplayProgramWarningStart = "[BuildDisplayProgram]";

	//! The message of CreateProgramDrawNormals when the context has no geometry shader
	const char* NoGeometryShaderStart = "[ccPointCloud] This system doesn't support geometry shaders";

	//! Minimum number of pixels that the lines change (linesAreDrawn); it catches half the lines missing
	/** View: the frame box is the grid box (X 0..256, Y 0..8, Z 0) grown by LineLength on each side;
	    OrthoFitVolume adds 5 %. Scale: Y 256 px / ((8 + 1) * 1.1) = 25.9 px per unit;
	    X 256 px / (257 * 1.1) = 0.906 px per unit.
	    A line spans 0.6 * 0.5 = 0.3 unit in Y = 7.8 px, straight up its column (no X part).
	    Rows are 25.9 px apart: lines of two rows never meet. The 257 vertices of a row span 232 px:
	    at least 231 distinct columns per row.
	    All lines (lower bound): 9 rows * 231 columns * 6 px (7.8 px less the start pixel, which ties the
	    depth of the grid, less one for rasterization) = 12474 px.
	    Half the lines missing (upper bound): 2313 / 2 = 1157 lines * 9 px (7.8 px plus both end pixels) = 10413 px.
	    The floor sits between the two bounds.
	**/
	constexpr int MinLinePixels = 11500;

	//! A flat grid mesh shown with its colors, its vertices cloud enabled and visible, the normals of the cloud as lines or not
	/** The grid is flattened to Z = 0 and every vertex gets LineNormal, so no line hides under the grid.
	    The frame holds the grid box grown by LineLength: the whole of every line is in the view.
	    No entity has a name: no PNG file. Members are destroyed in reverse order: the frame before the grid.
	**/
	struct Scene
	{
		MeshFixtures::Grid          grid;
		std::unique_ptr<FixedFrame> frame;
	};

	bool MakeScene(GLTestHarness& h, Scene& scene, bool lines)
	{
		MeshFixtures::Grid& grid = scene.grid;
		if (!MeshFixtures::MakeGrid(TriangleCount, grid) || !applyMode(*grid.mesh, h.context(), Mode::RGB))
		{
			return false;
		}
		grid.cloud->scale(1, 1, 0);
		for (unsigned i = 0; i < grid.cloud->size(); ++i)
		{
			grid.cloud->setPointNormal(i, LineNormal);
		}
		grid.cloud->setNormalLength(LineLength);
		grid.mesh->setName(QString());
		grid.cloud->setName(QString());
		// applyMode disables the vertices cloud: the lines need it drawn
		grid.cloud->setEnabled(true);
		grid.cloud->setVisible(true);
		grid.cloud->showNormalsAsLines(lines);

		const ccBBox    box = grid.mesh->getOwnBB();
		const CCVector3 grow(LineLength, LineLength, LineLength);
		scene.frame         = std::make_unique<FixedFrame>(*grid.mesh, ccBBox(box.minCorner() - grow, box.maxCorner() + grow, true));
		return box.isValid() && box.getDiagVec().z == 0 && grid.cloud->hasNormals() && grid.cloud->normalsAreDrawn() == lines;
	}

	//! Draws the scene with the mesh GPU caches on, the view rule asserted on the frame (null image when it fails)
	QImage DrawCached(GLTestHarness& h, Scene& scene)
	{
		ccGenericMesh::SetGLCacheEnabled(true);
		return RenderWithViewRule(h, *scene.frame);
	}
} // namespace

class TestNormalLines : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init()
	{
		ccGenericMesh::SetGLCacheEnabled(true);
		// the DrawNormals program and its failure flag are process statics: each test tries to build it again
		// (no context is current here; the program is null today, and a program of a destroyed context frees nothing)
		ccPointCloud::ReleaseShaders();
	}

	void cleanup()
	{
		ccLog::RegisterInstance(nullptr);
		ccGenericMesh::SetGLCacheEnabled(true);
	}

	//! The lines on a cached mesh: no GL error, no display program warning, one line per vertex
	void linesOnCachedMeshNoGLError()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));

		// the errors of the setup are not the draw's
		while (h.gl()->glGetError() != GL_NO_ERROR)
		{
		}

		WarningCounter displayProgramWarnings{QString::fromLatin1(DisplayProgramWarningStart)};
		ccGLDrawStats  stats;
		h.context().drawStats = &stats;
		const QImage image    = DrawCached(h, scene);
		h.context().drawStats = nullptr;
		QVERIFY2(!image.isNull(), "view rule or GL failed");

		QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
		QCOMPARE(displayProgramWarnings.count, 0);
		QCOMPARE(stats.normalLinesSent, static_cast<std::uint64_t>(scene.grid.cloud->size()));
	}

	//! Which branch drew the lines: the GPU branch (DrawNormals program) or the CPU branch (lines built in RAM)
	/** The CPU branch is taken when CreateProgramDrawNormals fails; it logs one message then (an error,
	    or the no-geometry-shader message). init() resets the failure flag, so the first draw tries again.
	    Today the test process has no shader folder: the CPU branch draws, an expected failure until Task 17.
	**/
	void normalLinesBranchIsRecorded()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));

		bool cpuBranch = false;
		{
			LogRecorder  log;
			const QImage image = DrawCached(h, scene);
			QVERIFY2(!image.isNull(), "view rule or GL failed");
			cpuBranch = log.countLevel(ccLog::LOG_ERROR) > 0 || log.countPrefix(QString::fromLatin1(NoGeometryShaderStart)) > 0;
		}
		if (cpuBranch)
		{
			qInfo("normal lines: CPU branch: DrawNormals shader not found or not built");
		}
		else
		{
			qInfo("normal lines: GPU branch: DrawNormals shader");
		}

		QEXPECT_FAIL("", "Task 17 (#63 GPU normals): the test process has no shader folder, so the CPU branch draws", Continue);
		QVERIFY2(!cpuBranch, "the CPU branch drew the normal lines");
	}

	//! The lines on the vertices do not send the mesh off the cached path (first draw builds, second reuses)
	void meshStaysCached()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, true));

		QVERIFY2(!DrawCached(h, scene).isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY2(!DrawCached(h, scene).isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);
	}

	//! The lines show: the image differs from the image with the lines off in at least MinLinePixels pixels
	void linesAreDrawn()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}
		Scene scene;
		QVERIFY(MakeScene(h, scene, false));

		const QImage imageOff = DrawCached(h, scene);
		QVERIFY2(!imageOff.isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);

		scene.grid.cloud->showNormalsAsLines(true);
		QVERIFY(scene.grid.cloud->normalsAreDrawn());
		const QImage imageOn = DrawCached(h, scene);
		QVERIFY2(!imageOn.isNull(), "view rule or GL failed");
		QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);

		const int differing = DifferingPixels(imageOn, imageOff);
		qInfo("linesAreDrawn: %d pixels differ (floor %d)", differing, MinLinePixels);
		QVERIFY2(differing >= MinLinePixels, qPrintable(QString("%1 pixels differ, floor %2").arg(differing).arg(MinLinePixels)));
	}
};

QTEST_MAIN(TestNormalLines)
#include "TestNormalLines.moc"
