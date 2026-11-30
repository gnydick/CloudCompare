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

	//! 1024 quads in 4 rows of 256 (MeshFixtures::GridWidth): 5 rows of 257 vertices, 1285 vertices; each lands in the image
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

	//! Normal of the vertices whose line is left out of a half-lines image: straight at the viewer (+Z)
	/** The line is seen end-on: it covers at most its start pixel. **/
	const CCVector3 EndOnNormal(0, 0, 1);

	//! Which vertices get LineNormal; the others get EndOnNormal
	enum class Lines
	{
		All,        //!< every vertex
		EverySecond //!< the even vertices only: every second line is left out
	};

	//! How much more the full lines change the image than the half lines do (linesAreDrawn)
	/** Rule: differing(all lines, lines off) >= LineShareRatio * differing(every second line, lines off).
	    Every line covers about the same pixels, but an end-on line still covers its start pixel:
	    all lines give about 1.8 times the half-lines count (measured: 15936 / 8837 = 1.80).
	    An image that misses half its lines gives about 1 time the half-lines count.
	    1.5 sits between the two.
	    The ratio is blind to a bug that drops lines in both scenes: MinFullLinePixels covers it.
	**/
	constexpr double LineShareRatio = 1.5;

	//! Minimum number of pixels that all lines change (linesAreDrawn), whatever the half-lines count
	/** Estimate: 5 rows * 231 columns * ~13 px = 15015 (a line spans 0.3 unit in Y = 14 px at 46.5 px per unit,
	    less the start pixel, which ties the depth of the grid).
	    Measured at this scene and image size: all lines 15936 pixels, every second line 8837 pixels.
	    With only the first half of the vertices drawing lines: all lines 8048, every second line 4458 (measured): below the floor.
	**/
	constexpr int MinFullLinePixels = 12000;

	//! A flat grid mesh shown with its colors, its vertices cloud enabled and visible, the normals of the cloud as lines or not
	/** The grid is flattened to Z = 0, so no line hides under the grid. With Lines::All every vertex gets LineNormal;
	    with Lines::EverySecond (the half-lines scene) the odd vertices get EndOnNormal.
	    The frame holds the grid box grown by LineLength: the whole of every line is in the view.
	    No entity has a name: no PNG file. Members are destroyed in reverse order: the frame before the grid.
	**/
	struct Scene
	{
		MeshFixtures::Grid          grid;
		std::unique_ptr<FixedFrame> frame;
	};

	bool MakeScene(GLTestHarness& h, Scene& scene, bool lines, Lines lineSet = Lines::All)
	{
		MeshFixtures::Grid& grid = scene.grid;
		if (!MeshFixtures::MakeGrid(TriangleCount, grid) || !applyMode(*grid.mesh, h.context(), Mode::RGB))
		{
			return false;
		}
		grid.cloud->scale(1, 1, 0);
		for (unsigned i = 0; i < grid.cloud->size(); ++i)
		{
			grid.cloud->setPointNormal(i, (lineSet == Lines::All || i % 2 == 0) ? LineNormal : EndOnNormal);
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

	//! The lines show: at least MinFullLinePixels pixels, and clearly more than every second line changes (LineShareRatio)
	/** The half-lines reference is a second scene in which every odd vertex has EndOnNormal. **/
	void linesAreDrawn()
	{
		GLTestHarness h;
		if (!h.create())
		{
			CC_GL_SKIP();
		}

		// pixels that the lines of a scene change: lines off, then lines on, both on the cached path
		const auto LinePixels = [&h](Lines lineSet, int& differing)
		{
			differing = -1;
			Scene scene;
			QVERIFY(MakeScene(h, scene, false, lineSet));
			const QImage imageOff = DrawCached(h, scene);
			QVERIFY2(!imageOff.isNull(), "view rule or GL failed");
			QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);

			scene.grid.cloud->showNormalsAsLines(true);
			QVERIFY(scene.grid.cloud->normalsAreDrawn());
			const QImage imageOn = DrawCached(h, scene);
			QVERIFY2(!imageOn.isNull(), "view rule or GL failed");
			QCOMPARE(scene.grid.mesh->lastDrawPath(), DrawPath::Cached);

			differing = DifferingPixels(imageOn, imageOff);
		};

		int full = -1;
		LinePixels(Lines::All, full);
		if (QTest::currentTestFailed())
		{
			return;
		}
		int half = -1;
		LinePixels(Lines::EverySecond, half);
		if (QTest::currentTestFailed())
		{
			return;
		}

		qInfo("linesAreDrawn: all lines %d pixels, every second line %d pixels (ratio %.2f, rule >= %.2f)",
		      full,
		      half,
		      half > 0 ? static_cast<double>(full) / half : 0.0,
		      LineShareRatio);
		QVERIFY2(half > 0, "the half-lines reference draws no line");
		QVERIFY2(full >= MinFullLinePixels, qPrintable(QString("all lines %1 pixels, floor %2").arg(full).arg(MinFullLinePixels)));
		QVERIFY2(full >= LineShareRatio * half, qPrintable(QString("all lines %1 pixels, every second line %2 pixels").arg(full).arg(half)));
	}
};

QTEST_MAIN(TestNormalLines)
#include "TestNormalLines.moc"
