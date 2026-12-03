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

// The Moving sequence of a cached mesh draw (#118, spec technique 4): while the camera moves, a cached mesh sends every
// N-th triangle of its sequence, N = ceil(count / limit). One setting for both paths (task 15): the limit is
// "When moved, decimate meshes over" (CC_DRAW_CONTEXT::minLODTriangleCount) x ccGLCachedMeshMovingFactor.
// Each picture test follows the view rule (T1): the mesh is centred on the view pivot and the view holds it
// (RenderWithViewRule); the partial view zooms toward the pivot only (T2).
// The reference of a moving picture is a mesh made of every N-th triangle only, drawn with the cache off in the same view:
// the stride of the reference is a plain loop of this file, apart from the code of the caches (R1, light off).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLDecimStep.h>
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::GlBeginTriangles;
	using CachedDrawTestHelpers::ShaderImageOfDrawn;
	using CachedDrawTestHelpers::WarningCounter;
	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;

	//! Triangles of the grid of most tests: about 20 rows of 256 quads (a quad is about 1 x 13 pixels in the fit view)
	constexpr unsigned Count = 10000;
	//! ceil(a / b), the reference of the step and of the counts (b > 0)
	constexpr std::uint64_t CeilDiv(std::uint64_t a, std::uint64_t b)
	{
		return (a + b - 1) / b;
	}

	//! The cached limit of a setting "When moved, decimate meshes over" (task 15): the reference of ccGLMovingLimit::CachedMesh
	constexpr unsigned LimitOf(unsigned over)
	{
		return over * ccGLCachedMeshMovingFactor;
	}

	//! The smallest setting whose cached limit is at or above 'limit' (that limit is below limit + the factor)
	constexpr unsigned OverFor(unsigned limit)
	{
		return static_cast<unsigned>(CeilDiv(limit, ccGLCachedMeshMovingFactor));
	}

	//! The setting of most tests: a low limit, N = ceil(10000 / Limit) = 4, so 2500 triangles are sent
	constexpr unsigned Over  = OverFor(3000);
	constexpr unsigned Limit = LimitOf(Over);
	static_assert(CeilDiv(Count, Limit) == 4, "the factor is too large for the low limit of the tests");

	//! Every step-th entry of 'source', from entry 0 (the reference of the stride: a plain loop)
	std::vector<unsigned> EveryNth(const std::vector<unsigned>& source, std::uint64_t step)
	{
		std::vector<unsigned> out;
		for (std::size_t i = 0; i < source.size(); i += static_cast<std::size_t>(step))
		{
			out.push_back(source[i]);
		}
		return out;
	}

	//! The local triangle numbers 0 to count - 1
	std::vector<unsigned> AllTriangles(unsigned count)
	{
		std::vector<unsigned> all(count);
		for (unsigned t = 0; t < count; ++t)
		{
			all[t] = t;
		}
		return all;
	}

	//! The four Moving kinds (#118)
	constexpr Kind MovingKinds[] = {Kind::TrianglesIndexedMoving, Kind::TrianglesExpandedMoving, Kind::WireIndexedMoving, Kind::WireExpandedMoving};

	//! Builds of the Moving kinds of the index cache of a mesh (0: no Moving buffer was ever built)
	unsigned MovingBuilds(ccGenericMesh& mesh)
	{
		unsigned builds = 0;
		for (Kind kind : MovingKinds)
		{
			builds += mesh.indexCache().slot(kind).rebuildCount();
		}
		return builds;
	}

	//! The camera state of a moving frame, as ccGLWindowInterface sets it; the destructor restores the context
	class MovingScope
	{
	  public:
		//! 'over': the setting "When moved, decimate meshes over" (minLODTriangleCount); the cached limit is LimitOf(over)
		MovingScope(CC_DRAW_CONTEXT& ctx, unsigned over, bool decimateMeshOnMove = true)
		    : m_ctx(ctx)
		    , m_saved(ctx)
		{
			ctx.cameraMoving        = true;
			ctx.decimateMeshOnMove  = decimateMeshOnMove;
			ctx.minLODTriangleCount = over;
			ctx.drawingFlags |= CC_LOD_ACTIVATED;
		}
		~MovingScope()
		{
			m_ctx.cameraMoving            = m_saved.cameraMoving;
			m_ctx.decimateMeshOnMove      = m_saved.decimateMeshOnMove;
			m_ctx.minLODTriangleCount     = m_saved.minLODTriangleCount;
			m_ctx.drawingFlags            = m_saved.drawingFlags;
		}

		MovingScope(const MovingScope&)            = delete;
		MovingScope& operator=(const MovingScope&) = delete;

	  private:
		CC_DRAW_CONTEXT& m_ctx;
		CC_DRAW_CONTEXT  m_saved;
	};

	//! One draw in the view rule, counted
	struct Frame
	{
		QImage        image;
		ccGLDrawStats stats;
		DrawPath      path     = DrawPath::None;
		int           glErrors = 0;
	};

	//! The bytes of the Moving kinds of the index cache of a mesh
	std::uint64_t MovingBytes(ccGenericMesh& mesh)
	{
		std::uint64_t bytes = 0;
		for (Kind kind : MovingKinds)
		{
			bytes += mesh.indexCache().slot(kind).byteCount();
		}
		return bytes;
	}

	//! Draws a mesh in the view rule with the cache on (or off), counted. The picking table is reset first.
	Frame Draw(GLTestHarness& h, ccGenericMesh& mesh, bool cacheEnabled = true)
	{
		Frame          frame;
		WarningCounter glErrors(QStringLiteral("[ccMesh::cached.draw]"));
		ccGenericMesh::SetGLCacheEnabled(cacheEnabled);
		h.context().entityPicking.reset();
		h.context().drawStats = &frame.stats;
		frame.image           = RenderWithViewRule(h, mesh);
		h.context().drawStats = nullptr;
		ccGenericMesh::SetGLCacheEnabled(true);
		frame.path     = mesh.lastDrawPath();
		frame.glErrors = glErrors.count;
		return frame;
	}

	//! Gives a mesh of the given triangles of 'source' their texture coordinates (DrawnTrianglesMesh copies none)
	bool CopyTexCoords(const ccMesh& source, const std::vector<unsigned>& local, ccMesh& drawn)
	{
		drawn.setTexCoordinatesTable(source.getTexCoordinatesTable());
		if (!drawn.reservePerTriangleTexCoordIndexes())
		{
			return false;
		}
		for (unsigned t : local)
		{
			int i1 = -1;
			int i2 = -1;
			int i3 = -1;
			source.getTriangleTexCoordinatesIndexes(t, i1, i2, i3);
			drawn.addTriangleTexCoordIndexes(i1, i2, i3);
		}
		return true;
	}

	//! The picture of a mesh made of the given triangles of 'grid' only, in 'mode', cache off, in the view of the grid mesh
	/** The visibility table of the cloud is set aside during the draw (ShaderImageOfDrawn). **/
	QImage Reference(GLTestHarness& h, MeshFixtures::Grid& grid, Mode mode, const std::vector<unsigned>& local, QString& why)
	{
		CC_DRAW_CONTEXT& ctx = h.context();
		const QImage     ref = ShaderImageOfDrawn(h,
                                              *grid.mesh,
                                              local,
                                              [&](ccMesh& drawn)
                                              { return (mode != Mode::Texture || CopyTexCoords(*grid.mesh, local, drawn)) && applyMode(drawn, ctx, mode); },
                                              why);
		// ShaderImageOfDrawn leaves the cache off
		ccGenericMesh::SetGLCacheEnabled(true);
		return ref;
	}

	//! The shared checks of a cached draw: the cache drew, no GL error, no buffer stays bound
#define CC_CHECK_CACHED_FRAME(h, f)                           \
	do                                                        \
	{                                                         \
		QVERIFY2(!(f).image.isNull(), "view rule or GL failed"); \
		QCOMPARE((f).path, DrawPath::Cached);                 \
		QCOMPARE((f).glErrors, 0);                            \
		QCOMPARE((h).arrayBufferBinding(), 0);                \
		QCOMPARE((h).elementArrayBufferBinding(), 0);         \
	} while (false)

	//! Restores the budget limit when the test ends, also when a QVERIFY returns early
	struct BudgetScope
	{
		const std::uint64_t limit = ccGLProcessMemoryResidency().budget().limit();

		BudgetScope()                              = default;
		BudgetScope(const BudgetScope&)            = delete;
		BudgetScope& operator=(const BudgetScope&) = delete;

		~BudgetScope()
		{
			ccGLProcessMemoryResidency().budget().setLimit(limit);
		}
	};
} // namespace

class TestMeshMovingDraw : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void stillFrameLowLimitIsFull();
	void movingFrameSendsCeilCountOverN();
	void cachedLimitFollowsTheSetting();
	void defaultLimitBuildsNoMovingKind();
	void textureAndWireStayWhileMoving_data();
	void textureAndWireStayWhileMoving();
	void noRoomForMovingKindsDrawsFull();
	void decimateMeshOnMoveOffDrawsFull();
	void lodOffDrawsFull();
	void uncachedMeshKeepsPointReduction();
	void pickingWhileMovingUsesFull();
	void keptChangeWhileMovingRebuildsMoving();
	void movingFrameCullsItsOwnBlocks();
	void stopThenMoveBuildsNothing();
	void stillRebuildAfterStopKeepsFamilyAndOthers_data();
	void stillRebuildAfterStopKeepsFamilyAndOthers();
};

void TestMeshMovingDraw::cleanup()
{
	ccGenericMesh::SetGLCacheEnabled(true);
	ccGenericMesh::SetBlockCullingEnabled(true);
}

//! R3: a still frame never shows a reduced picture, whatever the limit
void TestMeshMovingDraw::stillFrameLowLimitIsFull()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame full = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, full);

	// the decimation switch on and a low limit, but the camera does not move
	const unsigned savedOver = ctx.minLODTriangleCount;
	ctx.cameraMoving         = false;
	ctx.decimateMeshOnMove   = true;
	ctx.minLODTriangleCount  = Over;
	const Frame still        = Draw(h, *grid.mesh);
	ctx.minLODTriangleCount  = savedOver;

	CC_CHECK_CACHED_FRAME(h, still);
	QCOMPARE(still.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(still.image, full.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);
}

//! A moving frame with a low limit sends ceil(count / N) triangles: every N-th one, in a picture equal to a mesh of those only
void TestMeshMovingDraw::movingFrameSendsCeilCountOverN()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, still);

	const std::uint64_t n = CeilDiv(Count, Limit);
	QCOMPARE(n, std::uint64_t(4));
	Frame moving;
	{
		MovingScope scope(ctx, Over);
		moving = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(moving.stats.trianglesSent, CeilDiv(Count, n));
	QCOMPARE(moving.stats.meshDrawCalls, std::uint64_t(1));
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
	// the reduction shows (the test can tell a moving picture from a still one)
	QVERIFY(DifferingPixels(moving.image, still.image) > 0);

	QString      why;
	const QImage ref = Reference(h, grid, Mode::RGB, EveryNth(AllTriangles(Count), n), why);
	QVERIFY2(!ref.isNull(), qPrintable(why));
	QCOMPARE(DifferingPixels(moving.image, ref), 0);

	// a second moving frame builds nothing and gives the same picture
	Frame again;
	{
		MovingScope scope(ctx, Over);
		again = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, again);
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
	QCOMPARE(DifferingPixels(again.image, moving.image), 0);

	// the next still frame is full again (R3), with no build
	const Frame stillAgain = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, stillAgain);
	QCOMPARE(stillAgain.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(stillAgain.image, still.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
}

//! Task 15: the cached limit is "When moved, decimate meshes over" x ccGLCachedMeshMovingFactor; another setting, another count
void TestMeshMovingDraw::cachedLimitFollowsTheSetting()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	// two settings with two steps: N = 4 (Over) and N = 2 (the smallest limit at or above 5000)
	const unsigned overs[] = {Over, OverFor(5000)};
	std::uint64_t  sent[2] = {0, 0};
	for (int i = 0; i < 2; ++i)
	{
		Frame moving;
		{
			MovingScope scope(ctx, overs[i]);
			moving = Draw(h, *grid.mesh);
		}
		CC_CHECK_CACHED_FRAME(h, moving);
		// the reference: every N-th triangle, N = ceil(count / (setting x factor))
		QCOMPARE(moving.stats.trianglesSent, CeilDiv(Count, CeilDiv(Count, LimitOf(overs[i]))));
		QVERIFY(moving.stats.trianglesSent <= LimitOf(overs[i]));
		sent[i] = moving.stats.trianglesSent;
	}
	// positive control: the two settings give two counts (a draw that ignores the setting fails here)
	QCOMPARE(sent[0], CeilDiv(Count, 4));
	QCOMPARE(sent[1], CeilDiv(Count, 2));
}

//! The limit of the default setting (2.5M x the factor) is above the count: N == 1, no Moving buffer, the still picture
void TestMeshMovingDraw::defaultLimitBuildsNoMovingKind()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, still);

	Frame moving;
	{
		MovingScope scope(ctx, CC_DRAW_CONTEXT().minLODTriangleCount);
		QVERIFY(LimitOf(ctx.minLODTriangleCount) > Count);
		moving = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(moving.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(moving.image, still.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);
}

void TestMeshMovingDraw::textureAndWireStayWhileMoving_data()
{
	QTest::addColumn<Mode>("mode");
	QTest::newRow("Texture") << Mode::Texture; // the expanded layout: TrianglesExpandedMoving of a ccMesh
	QTest::newRow("Wire") << Mode::Wire;       // WireIndexedMoving
}

//! The texture and the wire stay in a moving frame: the picture equals a mesh of every N-th triangle in the same mode
void TestMeshMovingDraw::textureAndWireStayWhileMoving()
{
	QFETCH(Mode, mode);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, mode));
	grid.mesh->setName(QString());

	const std::uint64_t n = CeilDiv(Count, Limit);
	Frame               moving;
	{
		MovingScope scope(ctx, Over);
		moving = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(moving.stats.trianglesSent, CeilDiv(Count, n));
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);

	QString      why;
	const QImage ref = Reference(h, grid, mode, EveryNth(AllTriangles(Count), n), why);
	QVERIFY2(!ref.isNull(), qPrintable(why));
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.0);
	QCOMPARE(DifferingPixels(moving.image, ref), 0);
}

//! B5: with no room for the Moving kinds, the draw is full and the family stays resident (no eviction for an optional buffer)
void TestMeshMovingDraw::noRoomForMovingKindsDrawsFull()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	BudgetScope        budgetScope;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, still);
	ccGLMemoryResidency& residency   = ccGLProcessMemoryResidency();
	const std::uint64_t  familyBytes = residency.bytesOf(grid.mesh->getUniqueID());
	QVERIFY(familyBytes > 0);

	// no room left: the family holds its bytes, the Moving kinds have none
	residency.budget().setLimit(residency.budget().inUse());
	Frame moving;
	{
		MovingScope scope(ctx, Over);
		moving = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(moving.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(moving.image, still.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);
	QCOMPARE(residency.bytesOf(grid.mesh->getUniqueID()), familyBytes);

	// with room again, the next moving frame sends the Moving sequence (the control: this test sees a Moving draw)
	residency.budget().setLimit(budgetScope.limit);
	Frame roomy;
	{
		MovingScope scope(ctx, Over);
		roomy = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, roomy);
	QCOMPARE(roomy.stats.trianglesSent, CeilDiv(Count, CeilDiv(Count, Limit)));
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
	QVERIFY(residency.bytesOf(grid.mesh->getUniqueID()) > familyBytes);
}

//! "Decimate meshes on move" off: a moving frame draws every triangle
void TestMeshMovingDraw::decimateMeshOnMoveOffDrawsFull()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, still);

	Frame moving;
	{
		MovingScope scope(ctx, Over, false);
		moving = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(moving.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(moving.image, still.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);
}

//! The L.O.D. of the window off (no CC_LOD_ACTIVATED flag): a moving frame draws every triangle (#200)
void TestMeshMovingDraw::lodOffDrawsFull()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, still);

	// the mesh is over the cached limit: only the L.O.D. flag differs between the two moving frames
	QVERIFY(Count > LimitOf(Over));
	Frame lodOff;
	{
		MovingScope scope(ctx, Over);
		ctx.drawingFlags &= ~CC_LOD_ACTIVATED;
		QVERIFY(!grid.mesh->lodWanted(ctx));
		lodOff = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, lodOff);
	QCOMPARE(lodOff.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(lodOff.image, still.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);

	// positive control: the L.O.D. on, the same frame is decimated
	Frame lodOn;
	{
		MovingScope scope(ctx, Over);
		lodOn = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, lodOn);
	QVERIFY(lodOn.stats.trianglesSent < std::uint64_t(Count));
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
}

//! The cache off: a moving mesh above the L.O.D. threshold keeps today's reduction (points at every d-th triangle)
void TestMeshMovingDraw::uncachedMeshKeepsPointReduction()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh, false);
	QVERIFY(!still.image.isNull());
	QCOMPARE(still.path, DrawPath::PerFrameShader);

	// d = ceil(3 * count / minLODTriangleCount) = 30 (ccGenericMesh::evaluateDisplayFlags)
	constexpr unsigned MinLOD = 1000;
	const std::uint64_t d     = CeilDiv(3ull * Count, MinLOD);
	Frame               moving;
	{
		MovingScope scope(ctx, Over);
		ctx.minLODTriangleCount = MinLOD;
		QVERIFY(grid.mesh->lodWanted(ctx));
		moving = Draw(h, *grid.mesh, false);
	}
	QVERIFY(!moving.image.isNull());
	QCOMPARE(moving.path, DrawPath::PerFrameShader);
	// one chunk: the vertices of every d-th triangle, sent as points
	QCOMPARE(moving.stats.trianglesSent, CeilDiv(Count, d));
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);

	// points draw less than the same triangles would
	QString      why;
	const QImage triangles = Reference(h, grid, Mode::RGB, EveryNth(AllTriangles(Count), d), why);
	QVERIFY2(!triangles.isNull(), qPrintable(why));
	const double pointsDrawn = GLTestHarness::DrawnFraction(moving.image);
	QVERIFY2(pointsDrawn > 0.0, qPrintable(QString::number(pointsDrawn)));
	QVERIFY2(pointsDrawn < GLTestHarness::DrawnFraction(triangles), qPrintable(QString::number(pointsDrawn)));
}

//! R5: entity picking while moving uses the Full sequence (every triangle can be picked)
void TestMeshMovingDraw::pickingWhileMovingUsesFull()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::Picking));
	grid.mesh->setName(QString());

	const Frame still = Draw(h, *grid.mesh);
	CC_CHECK_CACHED_FRAME(h, still);
	QVERIFY(GLTestHarness::DrawnFraction(still.image) > 0.0);

	Frame moving;
	{
		MovingScope scope(ctx, Over);
		QVERIFY(MACRO_EntityPicking(ctx));
		moving = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(moving.stats.trianglesSent, std::uint64_t(Count));
	QCOMPARE(DifferingPixels(moving.image, still.image), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 0u);
}

//! Review Focus 5: vertices hidden while the camera moves; the next moving frame strides the new Kept sequence
void TestMeshMovingDraw::keptChangeWhileMovingRebuildsMoving()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());
	QVERIFY(MeshFixtures::HideVertices(grid, 0.1));

	// the reference of a moving frame: every N-th kept triangle, N from the count of the kept list
	constexpr unsigned KeptOver  = OverFor(1000);
	constexpr unsigned KeptLimit = LimitOf(KeptOver);
	std::uint64_t      n         = 0;
	auto               check     = [&](unsigned expectedBuilds) -> bool
	{
		const std::vector<unsigned> kept = GlBeginTriangles(*grid.mesh, nullptr, &std::as_const(*grid.cloud).getTheVisibilityArray());
		n                                = CeilDiv(kept.size(), KeptLimit);
		if (n < 2)
		{
			qWarning("the kept list (%zu triangles) is not above the limit", kept.size());
			return false;
		}
		Frame moving;
		{
			MovingScope scope(ctx, KeptOver);
			moving = Draw(h, *grid.mesh);
		}
		QString      why;
		const QImage ref = Reference(h, grid, Mode::RGB, EveryNth(kept, n), why);
		if (moving.image.isNull() || ref.isNull() || moving.path != DrawPath::Cached || moving.glErrors != 0)
		{
			qWarning("draw failed: %s", qPrintable(why));
			return false;
		}
		const int differing = DifferingPixels(moving.image, ref);
		if (moving.stats.trianglesSent != CeilDiv(kept.size(), n) || differing != 0 || MovingBuilds(*grid.mesh) != expectedBuilds)
		{
			qWarning("kept %zu, N %llu: sent %llu, %d pixels differ, %u Moving builds",
			         kept.size(),
			         static_cast<unsigned long long>(n),
			         static_cast<unsigned long long>(moving.stats.trianglesSent),
			         differing,
			         MovingBuilds(*grid.mesh));
			return false;
		}
		return true;
	};

	QVERIFY(check(1u));
	const std::size_t   keptBefore = grid.mesh->indexCache().keptTriangleCount();
	const std::uint64_t nBefore    = n;

	// more vertices hidden (a write of the visibility table) between two moving frames: 7000 kept triangles, then 6101.
	// N stays 7: only the new kept list (its identity, the key of the Moving source) makes the Moving list again
	QVERIFY(MeshFixtures::HideVertices(grid, 0.13));
	QVERIFY(check(2u));
	QCOMPARE(n, nBefore);
	QVERIFY(grid.mesh->indexCache().keptTriangleCount() < keptBefore);
}

//! Culling in a moving frame (#19 x #118): the Moving sequence has its own blocks; the culled picture equals the unculled one (R4)
/** 8 blocks of the grid (1024 rows); N = 2 gives a Moving sequence of 4 blocks of 256 rows each. The view zoomed by a quarter
    holds the rows near 512: Moving blocks 1 and 2.
**/
void TestMeshMovingDraw::movingFrameCullsItsOwnBlocks()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr unsigned B          = static_cast<unsigned>(ccMeshBlockTriangles);
	constexpr unsigned BigCount   = 8 * B;
	// the smallest cached limit at or above 4 B, below 8 B: N = 2
	constexpr unsigned BlockOver = OverFor(4 * B);
	static_assert(LimitOf(BlockOver) < BigCount, "the factor is too large for the block test");
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(BigCount, grid));
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(applyMode(*grid.mesh, ctx, Mode::RGB));
	grid.mesh->setName(QString());

	// the fit view first (T1): every Moving block drawn, the picture of every 2nd triangle
	Frame fit;
	{
		MovingScope scope(ctx, BlockOver);
		fit = Draw(h, *grid.mesh);
	}
	CC_CHECK_CACHED_FRAME(h, fit);
	QCOMPARE(fit.stats.trianglesSent, std::uint64_t(BigCount / 2));
	QCOMPARE(fit.stats.meshBlocksTotal, std::uint64_t(4));
	QCOMPARE(fit.stats.meshBlocksDrawn, std::uint64_t(4));
	QString      why;
	const QImage ref = Reference(h, grid, Mode::RGB, EveryNth(AllTriangles(BigCount), 2), why);
	QVERIFY2(!ref.isNull(), qPrintable(why));
	QCOMPARE(DifferingPixels(fit.image, ref), 0);

	// then zoomed toward the pivot (T2), culling on (counted) and off
	h.context().entityPicking.reset();
	QVERIFY(!RenderWithViewRule(h, *grid.mesh).isNull());
	const ccGLMatrixd projection = OrthoProjectionOf(ZoomedTowardPivot(h.lastView(), 0.25));
	const ccGLMatrixd modelView;
	ccGLDrawStats     stats;
	QImage            culled;
	QImage            unculled;
	{
		MovingScope scope(ctx, BlockOver);
		ccGenericMesh::SetBlockCullingEnabled(true);
		h.context().drawStats = &stats;
		culled                = h.renderWithView(*grid.mesh, projection, modelView);
		h.context().drawStats = nullptr;
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		ccGenericMesh::SetBlockCullingEnabled(false);
		unculled = h.renderWithView(*grid.mesh, projection, modelView);
		ccGenericMesh::SetBlockCullingEnabled(true);
	}
	QVERIFY(!culled.isNull() && !unculled.isNull());
	QVERIFY(GLTestHarness::DrawnFraction(unculled) > 0.0);
	QCOMPARE(stats.meshBlocksTotal, std::uint64_t(4));
	QCOMPARE(stats.meshBlocksDrawn, std::uint64_t(2));
	QCOMPARE(stats.trianglesSent, std::uint64_t(2 * B));
	QCOMPARE(DifferingPixels(culled, unculled), 0);
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
}

namespace
{
	//! The view of the paints of the B-3 tests
	constexpr std::uintptr_t PaintView = 1;

	//! One paint as the window paints: beginFrame, the draws of 'meshes' in order, endFrame, releaseRequested.
	//! 'moving[i]': mesh i draws in a moving frame
	std::vector<Frame> Paint(GLTestHarness& h, std::initializer_list<std::pair<ccGenericMesh*, bool>> meshes)
	{
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		residency.beginFrame(PaintView);
		std::vector<Frame> frames;
		for (const std::pair<ccGenericMesh*, bool>& m : meshes)
		{
			if (m.second)
			{
				MovingScope scope(h.context(), Over);
				frames.push_back(Draw(h, *m.first));
			}
			else
			{
				frames.push_back(Draw(h, *m.first));
			}
		}
		residency.endFrame();
		residency.releaseRequested();
		return frames;
	}
} // namespace

//! B-3: after the view stops, the Moving kinds are unused; with room free they stay, so a new move builds nothing
void TestMeshMovingDraw::stopThenMoveBuildsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(Count, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const Frame still = Paint(h, {{grid.mesh.get(), false}}).front();
	CC_CHECK_CACHED_FRAME(h, still);
	const Frame moving = Paint(h, {{grid.mesh.get(), true}}).front();
	CC_CHECK_CACHED_FRAME(h, moving);
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
	const std::uint64_t movingBytes = MovingBytes(*grid.mesh);
	QVERIFY(movingBytes > 0);

	// stop: from the second still paint on, the Moving kinds are unused; they stay while the budget has room
	for (int paint = 0; paint < 3; ++paint)
	{
		const Frame stopped = Paint(h, {{grid.mesh.get(), false}}).front();
		CC_CHECK_CACHED_FRAME(h, stopped);
		QCOMPARE(stopped.stats.trianglesSent, std::uint64_t(Count));
		QCOMPARE(MovingBytes(*grid.mesh), movingBytes);
	}

	// move again: the Moving sequence, with no build
	const Frame again = Paint(h, {{grid.mesh.get(), true}}).front();
	CC_CHECK_CACHED_FRAME(h, again);
	QCOMPARE(again.stats.trianglesSent, CeilDiv(Count, CeilDiv(Count, Limit)));
	QCOMPARE(MovingBuilds(*grid.mesh), 1u);
	QCOMPARE(DifferingPixels(again.image, moving.image), 0);
}

void TestMeshMovingDraw::stillRebuildAfterStopKeepsFamilyAndOthers_data()
{
	QTest::addColumn<int>("stillPaintsBefore");
	QTest::newRow("first still paint") << 0; // Task 16 review I-1: the colours change in the paint of the stop
	QTest::newRow("second still paint") << 1;
}

//! Task 14 review I-1, B5 and B-3: after a move and a stop, the Moving buffers of a mesh never push its own still-kind
//! rebuild over the limit. With the budget full, the rebuild of its colors takes the room of its own (unused) Moving
//! kinds: no other object is evicted, and the family stays on the GPU. Also in the first still paint after the stop:
//! a still draw uses no Moving kind (R3), so for its own ask they are unused at once. The other mesh has no unused
//! kind, so the mesh's own kinds come first in the room order (owner ruling "Least important first")
void TestMeshMovingDraw::stillRebuildAfterStopKeepsFamilyAndOthers()
{
	QFETCH(int, stillPaintsBefore);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	BudgetScope        budgetScope;
	MeshFixtures::Grid mesh;
	MeshFixtures::Grid other;
	QVERIFY(MeshFixtures::MakeGrid(Count, mesh));
	QVERIFY(MeshFixtures::MakeGrid(Count, other));
	QVERIFY(applyMode(*mesh.mesh, h.context(), Mode::RGB));
	QVERIFY(applyMode(*other.mesh, h.context(), Mode::RGB));
	mesh.mesh->setName(QString());
	other.mesh->setName(QString());
	// the other mesh is less important: a whole-object target of the mesh
	mesh.mesh->setMetaData(QStringLiteral("gpuRank"), QVariant(1));
	other.mesh->setMetaData(QStringLiteral("gpuRank"), QVariant(9));
	ccMesh&              m         = *mesh.mesh;
	ccMesh&              o         = *other.mesh;
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

	const std::vector<Frame> first = Paint(h, {{&m, false}, {&o, false}});
	CC_CHECK_CACHED_FRAME(h, first[0]);
	CC_CHECK_CACHED_FRAME(h, first[1]);
	const std::vector<Frame> moved = Paint(h, {{&m, true}, {&o, false}});
	CC_CHECK_CACHED_FRAME(h, moved[0]);
	QCOMPARE(MovingBuilds(m), 1u);
	// the stop: a paint that ends with no Moving ask (none in the first-still-paint row)
	for (int i = 0; i < stillPaintsBefore; ++i)
	{
		const std::vector<Frame> stopped = Paint(h, {{&m, false}, {&o, false}});
		CC_CHECK_CACHED_FRAME(h, stopped[0]);
	}

	const std::uint64_t movingBytes = MovingBytes(m);
	const std::uint64_t rgbaBytes   = m.vertexCacheForDraw()->slot(Kind::IdxRGBA).byteCount();
	QVERIFY(rgbaBytes > 0);
	// the rebuild of the colors needs rgbaBytes more (its old copy lives until the new one is built): the Moving kinds hold that
	QVERIFY(movingBytes >= rgbaBytes);
	const std::uint64_t meshBytes  = residency.bytesOf(m.getUniqueID());
	const std::uint64_t otherBytes = residency.bytesOf(o.getUniqueID());
	QVERIFY(otherBytes > 0);
	const unsigned rgbaBuilds = m.vertexCacheForDraw()->slot(Kind::IdxRGBA).rebuildCount();

	// the budget is full; the colors change
	residency.budget().setLimit(residency.budget().inUse());
	mesh.cloud->colorsStamp().touch();
	const std::vector<Frame> rebuilt = Paint(h, {{&m, false}, {&o, false}});
	CC_CHECK_CACHED_FRAME(h, rebuilt[0]);
	CC_CHECK_CACHED_FRAME(h, rebuilt[1]);
	QCOMPARE(m.vertexCacheForDraw()->slot(Kind::IdxRGBA).rebuildCount(), rgbaBuilds + 1);
	QCOMPARE(MovingBytes(m), std::uint64_t(0));
	QCOMPARE(residency.bytesOf(m.getUniqueID()), meshBytes - movingBytes);
	QCOMPARE(residency.bytesOf(o.getUniqueID()), otherBytes);
	QCOMPARE(DifferingPixels(rebuilt[0].image, first[0].image), 0);
	QVERIFY(residency.budget().inUse() <= residency.budget().limit());
}

QTEST_MAIN(TestMeshMovingDraw)
#include "TestMeshMovingDraw.moc"
