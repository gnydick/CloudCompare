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
#include <ccGLDrawContext.h>
#include <ccGLDrawStats.h>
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
#include <QTest>

namespace
{
	using DrawPath = ccGenericMesh::DrawPath;

	//! Triangles of the small grid (one draw call on every path)
	constexpr unsigned SmallTriangleCount = 2048;
	//! Two full chunks of the per-frame path and a ragged last chunk
	constexpr unsigned ChunkedTriangleCount = 65536 * 2 + 5;

	//! Draws the mesh once in the view rule, with 'stats' as the record of the context (null: no record)
	QImage DrawCounted(GLTestHarness& h, ccMesh& mesh, ccGLDrawStats* stats)
	{
		h.context().drawStats = stats;
		const QImage image    = RenderWithViewRule(h, mesh);
		h.context().drawStats = nullptr;
		return image;
	}

	//! Number of triangles whose three vertices are visible
	std::uint64_t KeptTriangles(ccMesh& mesh, ccPointCloud& vertices)
	{
		const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(vertices).getTheVisibilityArray();
		std::uint64_t                                   kept       = 0;
		for (unsigned t = 0; t < mesh.size(); ++t)
		{
			const CCCoreLib::VerticesIndexes* tri = mesh.getTriangleVertIndexes(t);
			if (visibility[tri->i1] == CCCoreLib::POINT_VISIBLE && visibility[tri->i2] == CCCoreLib::POINT_VISIBLE
			    && visibility[tri->i3] == CCCoreLib::POINT_VISIBLE)
			{
				++kept;
			}
		}
		return kept;
	}
} // namespace

//! The mesh counters of the draw statistics record, on each draw path
class TestMeshDrawStats : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void init()
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	}

	void cleanup()
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	}

	//! The cached draw: one GL call, every triangle, one run and one block (until the runs and blocks exist)
	/** Each row takes another GL call: glDrawElements of triangles (RGB), glDrawArrays of the expanded set (TriNormals),
	    glDrawElements of lines, 6 entries per triangle (Wire).
	**/
	void cachedDrawCountsOneCall_data()
	{
		QTest::addColumn<Mode>("mode");
		QTest::newRow("indexed triangles") << Mode::RGB;
		QTest::newRow("expanded triangles") << Mode::TriNormals;
		QTest::newRow("wire") << Mode::Wire;
	}

	void cachedDrawCountsOneCall()
	{
		QFETCH(Mode, mode);

		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), mode));
		grid.mesh->setName(QString()); // no PNG file

		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		ccGLDrawStats stats;
		const QImage  image = DrawCounted(h, *grid.mesh, &stats);

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QVERIFY(GLTestHarness::DrawnFraction(image) > 0.0);
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(stats.meshDrawCalls, std::uint64_t(1));
		QCOMPARE(stats.trianglesSent, std::uint64_t(SmallTriangleCount));
		QCOMPARE(stats.meshRuns, std::uint64_t(1));
		QCOMPARE(stats.meshBlocksDrawn, std::uint64_t(1));
		QCOMPARE(stats.meshBlocksTotal, std::uint64_t(1));
	}

	//! The glBegin path: one block, every kept triangle; no run or block counts
	void fallbackDrawCountsKeptTriangles()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
		grid.mesh->setName(QString());
		h.context().drawingFlags |= CC_NO_SHADER;

		ccGLDrawStats stats;
		const QImage  image = DrawCounted(h, *grid.mesh, &stats);

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QVERIFY(GLTestHarness::DrawnFraction(image) > 0.0);
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);
		QCOMPARE(stats.meshDrawCalls, std::uint64_t(1));
		QCOMPARE(stats.trianglesSent, std::uint64_t(SmallTriangleCount));
		QCOMPARE(stats.meshRuns, std::uint64_t(0));
		QCOMPARE(stats.meshBlocksDrawn, std::uint64_t(0));
		QCOMPARE(stats.meshBlocksTotal, std::uint64_t(0));
	}

	//! Positive control of the kept count: hidden vertices remove their triangles from 'trianglesSent'
	void fallbackDrawSkipsHiddenTriangles()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
		grid.mesh->setName(QString());
		QVERIFY(MeshFixtures::HideVertices(grid, 0.3));

		const std::uint64_t kept = KeptTriangles(*grid.mesh, *grid.cloud);
		QVERIFY(kept > 0);
		QVERIFY(kept < SmallTriangleCount);

		ccGLDrawStats stats;
		const QImage  image = DrawCounted(h, *grid.mesh, &stats);

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback); // the cache is off: a mesh with hidden vertices draws with glBegin
		QCOMPARE(stats.meshDrawCalls, std::uint64_t(1));
		QCOMPARE(stats.trianglesSent, kept);
	}

	//! The cached draw of a mesh with hidden vertices: one GL call, the kept triangles only (#7)
	void cachedDrawSkipsHiddenTriangles()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
		grid.mesh->setName(QString());
		QVERIFY(MeshFixtures::HideVertices(grid, 0.3));

		const std::uint64_t kept = KeptTriangles(*grid.mesh, *grid.cloud);
		QVERIFY(kept > 0);
		QVERIFY(kept < SmallTriangleCount);

		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		ccGLDrawStats stats;
		const QImage  image = DrawCounted(h, *grid.mesh, &stats);

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(stats.meshDrawCalls, std::uint64_t(1));
		QCOMPARE(stats.trianglesSent, kept);
	}

	//! One call per run of equal materials (blocks: 16; alternating: one per triangle), on the cached path and on glBegin
	/** The cached path counts each run it sends (meshRuns); glBegin counts no run (#9). **/
	void materialDrawCountsOneCallPerRun_data()
	{
		QTest::addColumn<bool>("alternate");
		QTest::addColumn<bool>("cache");
		QTest::addColumn<unsigned>("calls");
		QTest::newRow("16 blocks, cached") << false << true << 16u;
		QTest::newRow("alternating, cached") << true << true << SmallTriangleCount;
		QTest::newRow("16 blocks, glBegin") << false << false << 16u;
		QTest::newRow("alternating, glBegin") << true << false << SmallTriangleCount;
	}

	void materialDrawCountsOneCallPerRun()
	{
		QFETCH(bool, alternate);
		QFETCH(bool, cache);
		QFETCH(unsigned, calls);

		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(SmallTriangleCount, grid));
		QVERIFY(MeshFixtures::SetMaterialBlocks(grid, 16, alternate));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture)); // keeps the materials of the grid
		grid.mesh->setName(QString());
		ccGLCacheTestAccess::SetMeshCacheEnabled(cache);

		ccGLDrawStats stats;
		const QImage  image = DrawCounted(h, *grid.mesh, &stats);

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		// several materials draw from the cache (#9); with the cache off they take the glBegin path
		QCOMPARE(grid.mesh->lastDrawPath(), cache ? DrawPath::Cached : DrawPath::Fallback);
		QCOMPARE(stats.meshDrawCalls, std::uint64_t(calls));
		QCOMPARE(stats.trianglesSent, std::uint64_t(SmallTriangleCount));
		QCOMPARE(stats.meshRuns, std::uint64_t(cache ? calls : 0u));
		QCOMPARE(stats.meshBlocksDrawn, std::uint64_t(cache ? 1u : 0u));
		QCOMPARE(stats.meshBlocksTotal, std::uint64_t(cache ? 1u : 0u));
	}

	//! The per-frame path: one call per chunk, every triangle; no run or block counts
	void perFrameDrawCountsChunks()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(ChunkedTriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
		grid.mesh->setName(QString());

		ccGLDrawStats stats;
		const QImage  image = DrawCounted(h, *grid.mesh, &stats);

		QVERIFY2(!image.isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		QCOMPARE(stats.meshDrawCalls, std::uint64_t(3));
		QCOMPARE(stats.trianglesSent, std::uint64_t(ChunkedTriangleCount));
		QCOMPARE(stats.meshRuns, std::uint64_t(0));
		QCOMPARE(stats.meshBlocksDrawn, std::uint64_t(0));
		QCOMPARE(stats.meshBlocksTotal, std::uint64_t(0));
	}

	//! No record: the draw counts nothing, and the next draw with a record counts as a first draw would
	/** One row per path. The record of the second draw must hold the counts of one draw of that path,
	    and its picture must equal the picture of the draw with no record.
	**/
	void noRecordCountsNothing_data()
	{
		QTest::addColumn<int>("path");
		QTest::addColumn<unsigned>("triangles");
		QTest::addColumn<unsigned>("calls");
		QTest::addColumn<unsigned>("runs");
		QTest::newRow("cached") << static_cast<int>(DrawPath::Cached) << SmallTriangleCount << 1u << 1u;
		QTest::newRow("per-frame") << static_cast<int>(DrawPath::PerFrameShader) << ChunkedTriangleCount << 3u << 0u;
		QTest::newRow("fallback") << static_cast<int>(DrawPath::Fallback) << SmallTriangleCount << 1u << 0u;
	}

	void noRecordCountsNothing()
	{
		QFETCH(int, path);
		QFETCH(unsigned, triangles);
		QFETCH(unsigned, calls);
		QFETCH(unsigned, runs);
		const DrawPath expected = static_cast<DrawPath>(path);

		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(triangles, grid));
		QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
		grid.mesh->setName(QString());
		ccGLCacheTestAccess::SetMeshCacheEnabled(expected == DrawPath::Cached);
		if (expected == DrawPath::Fallback)
		{
			h.context().drawingFlags |= CC_NO_SHADER;
		}

		const QImage without = DrawCounted(h, *grid.mesh, nullptr);
		QVERIFY2(!without.isNull(), "view rule or GL failed");
		QCOMPARE(grid.mesh->lastDrawPath(), expected);
		QVERIFY(GLTestHarness::DrawnFraction(without) > 0.0);

		// a record set after the draw stays at zero: the draw kept no count to give it
		ccGLDrawStats after;
		h.context().drawStats = &after;
		const ccGLDrawStats zero{};
#define CC_CHECK_ZERO(type, name) QCOMPARE(after.name, zero.name);
		CC_GL_DRAW_STATS_FIELDS(CC_CHECK_ZERO)
#undef CC_CHECK_ZERO

		// the next draw counts into that record the counts of one draw, and draws the same picture
		const QImage image = RenderWithViewRule(h, *grid.mesh);
		h.context().drawStats = nullptr;
		QVERIFY(!image.isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), expected);
		QVERIFY(image == without);
		QCOMPARE(after.meshDrawCalls, std::uint64_t(calls));
		QCOMPARE(after.trianglesSent, std::uint64_t(triangles));
		QCOMPARE(after.meshRuns, std::uint64_t(runs));
		QCOMPARE(after.meshBlocksDrawn, std::uint64_t(runs));
		QCOMPARE(after.meshBlocksTotal, std::uint64_t(runs));
	}

	void statisticsLineNamesMeshFields()
	{
		ccGLDrawStatsSink::OpenMemory(1);
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		const QString line = ccGLDrawStatsSink::MemoryLines().value(0);
		ccGLDrawStatsSink::Close();
		QVERIFY(line.contains(" meshDrawCalls=0"));
		QVERIFY(line.contains(" trianglesSent=0"));
		QVERIFY(line.contains(" meshBlocksDrawn=0"));
		QVERIFY(line.contains(" meshBlocksTotal=0"));
		QVERIFY(line.contains(" meshRuns=0"));
	}
};

QTEST_MAIN(TestMeshDrawStats)
#include "TestMeshDrawStats.moc"
