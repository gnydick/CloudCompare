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

// Frustum culling of the blocks of a cached mesh draw (#19). Each test draws one view with culling on (counted) and off,
// and compares the pictures: 0 differing pixels in every channel (R4).
// The grid of MeshFixtures lies in block order along Y (a block of 65,536 triangles is 128 rows of 256 quads), so a view
// on the middle of its Y range holds the middle blocks. Partial views follow the view rule: the fit view of a render is
// asserted first (RenderWithViewRule), then the view zooms in toward its pivot only (ZoomedTowardPivot).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLDrawStats.h>
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPlane.h>
#include <ccPointCloud.h>
#include <ccSubMesh.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::ShowLikeParent;
	using CachedDrawTestHelpers::WarningCounter;
	using DrawPath = ccGenericMesh::DrawPath;

	constexpr unsigned B = static_cast<unsigned>(ccMeshBlockTriangles);
	//! 4 blocks of the grid: rows 0-127, 128-255, 256-383, 384-511
	constexpr unsigned GridTriangles = 4 * B;
	//! Zoom of the partial views of the grid: the rows near 256 (blocks 1 and 2)
	constexpr double QuarterZoom = 0.25;

	//! One view drawn with culling on (counted) and with culling off
	struct CullCompare
	{
		bool          cachedPath = false; //!< the draw with culling on drew from the cache
		ccGLDrawStats stats;              //!< the counts of the draw with culling on
		int           glErrors = 0;       //!< GL errors that the cached draws reported (both draws)
		QImage        culled;
		QImage        unculled;

		bool ok() const
		{
			return !culled.isNull() && !unculled.isNull();
		}
	};

	//! Whether the last draw of the entity was on the cached path: the entity's own (a mesh), or that of each of its child meshes
	bool DrewCached(const ccHObject& entity)
	{
		if (entity.isKindOf(CC_TYPES::MESH))
		{
			return static_cast<const ccGenericMesh&>(entity).lastDrawPath() == DrawPath::Cached;
		}
		unsigned meshes = 0;
		for (unsigned i = 0; i < entity.getChildrenNumber(); ++i)
		{
			const ccHObject* child = entity.getChild(i);
			if (child->isKindOf(CC_TYPES::MESH))
			{
				if (static_cast<const ccGenericMesh*>(child)->lastDrawPath() != DrawPath::Cached)
				{
					return false;
				}
				++meshes;
			}
		}
		return meshes != 0;
	}

	//! Draws the entity (a mesh, or a group of meshes) with the given matrices (or the fit view when 'projection' is null),
	//! culling on, then off. The cache is on.
	/** The picking table of the context is reset before each draw, so the picking colors are equal. **/
	CullCompare DrawCulledAndNot(GLTestHarness& h, ccHObject& mesh, const ccGLMatrixd* projection, const ccGLMatrixd* modelView)
	{
		CullCompare    result;
		WarningCounter glErrors(QStringLiteral("[ccMesh::cached.draw]"));
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		auto draw = [&]() { return projection ? h.renderWithView(mesh, *projection, *modelView) : RenderWithViewRule(h, mesh); };

		ccGenericMesh::SetBlockCullingEnabled(true);
		h.context().entityPicking.reset();
		h.context().drawStats = &result.stats;
		result.culled         = draw();
		result.cachedPath     = DrewCached(mesh);
		h.context().drawStats = nullptr;

		ccGenericMesh::SetBlockCullingEnabled(false);
		h.context().entityPicking.reset();
		result.unculled = draw();
		ccGenericMesh::SetBlockCullingEnabled(true);
		result.glErrors = glErrors.count;
		return result;
	}

	//! Renders the fit view (asserting the view rule), then gives the view zoomed in toward its pivot by 'factor'
	/** 'ok' is false when the view rule or GL fails. **/
	OrthoViewVolume ZoomedView(GLTestHarness& h, ccHObject& mesh, double factor, bool& ok)
	{
		h.context().drawStats = nullptr;
		h.context().entityPicking.reset();
		ok = !RenderWithViewRule(h, mesh).isNull();
		return ZoomedTowardPivot(h.lastView(), factor);
	}

	//! The fit view, zoomed by 'factor', drawn with culling on and off
	CullCompare PartialCulledAndNot(GLTestHarness& h, ccHObject& mesh, double factor, bool& ok)
	{
		const OrthoViewVolume view = ZoomedView(h, mesh, factor, ok);
		if (!ok)
		{
			return {};
		}
		const ccGLMatrixd projection = OrthoProjectionOf(view);
		const ccGLMatrixd modelView;
		CullCompare       result = DrawCulledAndNot(h, mesh, &projection, &modelView);
		ok                       = result.ok();
		return result;
	}

	//! What one block of a block mesh holds (ccMeshBlockTriangles triangles each)
	struct BlockSpec
	{
		enum class Kind
		{
			Grid,  //!< a grid of 256 x 128 quads over [x0, x1] x [y0, y1], at height z
			Repeat //!< the triangle (a, b, c), every time
		};
		Kind         kind = Kind::Grid;
		float        x0 = 0, y0 = 0, x1 = 0, y1 = 0, z = 0;
		CCVector3    a, b, c;
		ccColor::Rgb color;

		static BlockSpec Grid(float x0, float y0, float x1, float y1, float z, ccColor::Rgb color)
		{
			BlockSpec s;
			s.kind  = Kind::Grid;
			s.x0    = x0;
			s.y0    = y0;
			s.x1    = x1;
			s.y1    = y1;
			s.z     = z;
			s.color = color;
			return s;
		}
		static BlockSpec Repeat(const CCVector3& a, const CCVector3& b, const CCVector3& c, ccColor::Rgb color)
		{
			BlockSpec s;
			s.kind  = Kind::Repeat;
			s.a     = a;
			s.b     = b;
			s.c     = c;
			s.color = color;
			return s;
		}
	};

	//! A mesh of one block per spec, in spec order, with RGB vertex colors. It owns its cloud. No name: no PNG file.
	std::unique_ptr<ccMesh> MakeBlockMesh(const std::vector<BlockSpec>& blocks)
	{
		constexpr unsigned Columns = 256;
		constexpr unsigned Rows    = B / (2 * Columns);
		static_assert(2 * Columns * Rows == B, "a grid block is one block");

		auto* cloud = new ccPointCloud(QString());
		auto  mesh  = std::make_unique<ccMesh>(cloud);
		mesh->addChild(cloud);
		unsigned vertexCount = 0;
		for (const BlockSpec& s : blocks)
		{
			vertexCount += (s.kind == BlockSpec::Kind::Grid ? (Columns + 1) * (Rows + 1) : 3);
		}
		if (!cloud->reserve(vertexCount) || !cloud->reserveTheRGBTable() || !mesh->reserve(static_cast<unsigned>(blocks.size()) * B))
		{
			return nullptr;
		}
		for (const BlockSpec& s : blocks)
		{
			const unsigned base = cloud->size();
			if (s.kind == BlockSpec::Kind::Repeat)
			{
				cloud->addPoint(s.a);
				cloud->addPoint(s.b);
				cloud->addPoint(s.c);
				for (int k = 0; k < 3; ++k)
				{
					cloud->addColor(s.color);
				}
				for (unsigned t = 0; t < B; ++t)
				{
					mesh->addTriangle(base, base + 1, base + 2);
				}
				continue;
			}
			for (unsigned y = 0; y <= Rows; ++y)
			{
				for (unsigned x = 0; x <= Columns; ++x)
				{
					cloud->addPoint(CCVector3(s.x0 + (s.x1 - s.x0) * x / Columns, s.y0 + (s.y1 - s.y0) * y / Rows, s.z));
					// a pattern on the block color, so the picture has detail
					const int shade = static_cast<int>((x * 7 + y * 13) % 64);
					cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(std::max(0, s.color.r - shade)),
					                             static_cast<ColorCompType>(std::max(0, s.color.g - shade)),
					                             static_cast<ColorCompType>(std::max(0, s.color.b - shade))));
				}
			}
			for (unsigned quad = 0; quad < Columns * Rows; ++quad)
			{
				const unsigned v00 = base + (quad / Columns) * (Columns + 1) + quad % Columns;
				const unsigned v10 = v00 + 1;
				const unsigned v01 = v00 + Columns + 1;
				mesh->addTriangle(v00, v10, v01 + 1);
				mesh->addTriangle(v00, v01 + 1, v01);
			}
		}
		if (mesh->size() != blocks.size() * B)
		{
			return nullptr;
		}
		return mesh;
	}

	//! Pixels of an image that have exactly one of the given colors
	int PixelsOf(const QImage& image, const std::vector<QRgb>& colors)
	{
		int count = 0;
		for (int y = 0; y < image.height(); ++y)
		{
			for (int x = 0; x < image.width(); ++x)
			{
				const QRgb p = image.pixel(x, y) | 0xff000000u;
				for (QRgb c : colors)
				{
					if (p == (c | 0xff000000u))
					{
						++count;
						break;
					}
				}
			}
		}
		return count;
	}

	//! The GL line width that a test row sets, restored by the destructor
	class LineWidthScope
	{
	  public:
		LineWidthScope(QOpenGLFunctions_2_1* gl, float width)
		    : m_gl(gl)
		{
			m_gl->glLineWidth(width);
		}
		~LineWidthScope()
		{
			m_gl->glLineWidth(1.0f);
		}

		LineWidthScope(const LineWidthScope&)            = delete;
		LineWidthScope& operator=(const LineWidthScope&) = delete;

	  private:
		QOpenGLFunctions_2_1* m_gl;
	};

	//! The shared checks of a culled draw: the cache drew, no GL error, no buffer stays bound, equal pictures (R4)
#define CC_CHECK_CULLED_DRAW(h, r)                                  \
	do                                                              \
	{                                                               \
		QVERIFY2((r).ok(), "view rule or GL failed");               \
		QVERIFY((r).cachedPath);                                    \
		QCOMPARE((r).glErrors, 0);                                  \
		QCOMPARE((h).arrayBufferBinding(), 0);                      \
		QCOMPARE((h).elementArrayBufferBinding(), 0);               \
		QCOMPARE(DifferingPixels((r).culled, (r).unculled), 0);     \
	} while (false)
} // namespace

//! The display of a zoomed test row
enum class Shape
{
	Indexed,  //!< RGB, indexed layout: glMultiDrawElements
	Expanded, //!< per-triangle normals (light on), the Full sequence of a ccMesh: glMultiDrawArrays
	Wire,     //!< RGB wire: glMultiDrawElements of lines
	Kept,     //!< RGB with 1 % of the vertices hidden: the Kept sequence
	SubMesh   //!< the sub-mesh of every third triangle, RGB
};
Q_DECLARE_METATYPE(Shape)

class TestMeshCulling : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void cullingIsOnByDefault();
	void fullViewDrawsAllBlocks();
	void zoomedInSkipsBlocks_data();
	void zoomedInSkipsBlocks();
	void emptyViewNoDrawCall();
	void smallMeshOutOfViewNoDrawCall();
	void emptySequenceMakesNoDrawCall_data();
	void emptySequenceMakesNoDrawCall();
	void triangleCrossesViewEdge();
	void wideWireAtEachEdge_data();
	void wideWireAtEachEdge();
	void withGLTransformation();
	void pickingEqual();
	void withMaterials();
	void movingFrame();
	void moveVertexOutOfBoxNextFrame();
	void pointsChangingEachFrameScanNoBox();
	void noBoxTableDrawsEveryBlock();
	void nanVertex_data();
	void nanVertex();
};

void TestMeshCulling::cleanup()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	ccGenericMesh::SetBlockCullingEnabled(true);
	ccGLBufferTestHooks::failNextBoxTable = false;
}

void TestMeshCulling::cullingIsOnByDefault()
{
	// every test that turns it off is followed by 'cleanup', which turns it on again
	QVERIFY(ccGenericMesh::IsBlockCullingEnabled());
	ccGenericMesh::SetBlockCullingEnabled(false);
	QVERIFY(!ccGenericMesh::IsBlockCullingEnabled());
}

//! T1: the fit view holds every block: all are drawn, in one call, and the picture equals culling off
void TestMeshCulling::fullViewDrawsAllBlocks()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	const CullCompare r = DrawCulledAndNot(h, *grid.mesh, nullptr, nullptr);
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(4));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(4));
	QCOMPARE(r.stats.meshDrawCalls, std::uint64_t(1));
	QCOMPARE(r.stats.meshRuns, std::uint64_t(1));
	QCOMPARE(r.stats.trianglesSent, std::uint64_t(GridTriangles));
}

void TestMeshCulling::zoomedInSkipsBlocks_data()
{
	QTest::addColumn<Shape>("shape");
	QTest::addColumn<int>("blocksTotal");
	QTest::addColumn<int>("blocksDrawn"); // -1: fewer than the total, more than 0
	QTest::newRow("indexed") << Shape::Indexed << 4 << 2;
	QTest::newRow("expanded (multi-draw arrays)") << Shape::Expanded << 4 << 2;
	QTest::newRow("wire") << Shape::Wire << 4 << 2;
	QTest::newRow("kept") << Shape::Kept << 4 << -1;
	// every third triangle: 87,382 triangles, 2 blocks; block 0 covers rows 0-383
	QTest::newRow("sub-mesh") << Shape::SubMesh << 2 << 1;
}

//! T2: a view zoomed toward the pivot skips blocks, and the picture equals culling off
void TestMeshCulling::zoomedInSkipsBlocks()
{
	QFETCH(Shape, shape);
	QFETCH(int, blocksTotal);
	QFETCH(int, blocksDrawn);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	const Mode mode = (shape == Shape::Expanded ? Mode::TriNormals : (shape == Shape::Wire ? Mode::Wire : Mode::RGB));
	QVERIFY(applyMode(*grid.mesh, h.context(), mode));
	grid.mesh->setName(QString());
	if (shape == Shape::Kept)
	{
		QVERIFY(MeshFixtures::HideVertices(grid, 0.01));
	}
	ccGenericMesh& subject = (shape == Shape::SubMesh) ? static_cast<ccGenericMesh&>(*grid.sub) : *grid.mesh;
	if (shape == Shape::SubMesh)
	{
		ShowLikeParent(*grid.sub, *grid.mesh);
	}

	bool              ok = false;
	const CullCompare r  = PartialCulledAndNot(h, subject, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(subject.cacheLayout(), shape == Shape::Expanded ? ccMeshBufferFill::Layout::Expanded : ccMeshBufferFill::Layout::Indexed);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(blocksTotal));
	QVERIFY(r.stats.meshBlocksDrawn < r.stats.meshBlocksTotal);
	QVERIFY(r.stats.meshBlocksDrawn > 0);
	if (blocksDrawn >= 0)
	{
		QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(blocksDrawn));
	}
	// adjacent blocks merge: one range, one call
	QCOMPARE(r.stats.meshDrawCalls, std::uint64_t(1));
	QVERIFY(r.stats.trianglesSent < subject.size());
	QVERIFY(r.stats.trianglesSent <= r.stats.meshBlocksDrawn * B);

	if (shape == Shape::SubMesh)
	{
		// T3 (M-5): the three draws of the view: culled cached, glBegin, culled cached after a release and a rebuild
		const OrthoViewVolume view = ZoomedView(h, subject, QuarterZoom, ok);
		QVERIFY2(ok, "view rule or GL failed");
		const ccGLMatrixd projection = OrthoProjectionOf(view);
		const ccGLMatrixd modelView;

		h.context().drawingFlags |= CC_NO_SHADER;
		const QImage glBegin = h.renderWithView(subject, projection, modelView);
		h.context().drawingFlags &= ~CC_NO_SHADER;
		QCOMPARE(subject.lastDrawPath(), DrawPath::Fallback);
		// the glBegin coverage. Its RGBA colors differ from the shader colors by 1 in one channel of a few pixels, culled or
		// not (as TestMeshCachedDraw notes; an owner question): the colors are compared with the rebuilt cache, exactly
		// The sub-mesh row: every third triangle leaves gaps, so the coverage can differ (the zoomed full grid covers the view)
		const double drawn = GLTestHarness::DrawnFraction(glBegin);
		QVERIFY2(drawn > 0.0 && drawn < 1.0, qPrintable(QString::number(drawn)));
		QCOMPARE(CachedDrawTestHelpers::DifferingCoverage(glBegin, r.culled), 0);

		subject.releaseGLCache();
		ccGLDrawStats again;
		h.context().drawStats = &again;
		const QImage rebuilt  = h.renderWithView(subject, projection, modelView);
		h.context().drawStats = nullptr;
		QCOMPARE(subject.lastDrawPath(), DrawPath::Cached);
		QCOMPARE(again.meshBlocksDrawn, std::uint64_t(blocksDrawn));
		QCOMPARE(DifferingPixels(rebuilt, r.culled), 0);
	}
}

//! A view that holds no triangle: no block, no draw call; the mesh stays on the cached path (the cull is after the residency calls)
void TestMeshCulling::emptyViewNoDrawCall()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// one block at each side; the middle of the view holds none
	std::unique_ptr<ccMesh> mesh = MakeBlockMesh({BlockSpec::Grid(-10, -10, -8, 10, 0, ccColor::Rgb(250, 120, 80)),
	                                               BlockSpec::Grid(8, -10, 10, 10, 0, ccColor::Rgb(80, 200, 250))});
	QVERIFY(mesh);
	QVERIFY(applyMode(*mesh, h.context(), Mode::RGB));

	bool              ok = false;
	const CullCompare r  = PartialCulledAndNot(h, *mesh, 0.5, ok);
	QVERIFY2(ok, "view rule or GL failed");
	CC_CHECK_CULLED_DRAW(h, r);
	QCOMPARE(GLTestHarness::DrawnFraction(r.unculled), 0.0);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(2));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(0));
	QCOMPARE(r.stats.meshDrawCalls, std::uint64_t(0));
	QCOMPARE(r.stats.trianglesSent, std::uint64_t(0));
	QCOMPARE(r.stats.meshRuns, std::uint64_t(0));
}

//! #59 stage 6a: a small mesh is one block; out of view, it makes no draw call, and a small mesh in view makes one
void TestMeshCulling::smallMeshOutOfViewNoDrawCall()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	h.context().drawingFlags = CC_DRAW_3D;

	// 3 planes of 1 x 1 along X (a plane is a ccMesh of 2 triangles): the view zoomed in by half holds the middle one only
	ccHObject group{QString()};
	for (int i = -1; i <= 1; ++i)
	{
		ccGLMatrix trans;
		trans.setTranslation(CCVector3(10.0f * static_cast<float>(i), 0.0f, 0.0f));
		ccPlane* plane = new ccPlane(1, 1, &trans, QString());
		plane->setColor(ccColor::Rgb(250, static_cast<ColorCompType>(100 + 50 * i), 80));
		plane->showColors(true);
		group.addChild(plane);
	}

	bool              ok = false;
	const CullCompare r  = PartialCulledAndNot(h, group, 0.5, ok);
	QVERIFY2(ok, "view rule or GL failed");
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(3));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(1));
	QCOMPARE(r.stats.meshDrawCalls, std::uint64_t(1));
	QCOMPARE(r.stats.trianglesSent, std::uint64_t(2));

	h.makeCurrent(); // the planes free their GL buffers at the end of the scope
}

void TestMeshCulling::emptySequenceMakesNoDrawCall_data()
{
	QTest::addColumn<bool>("materials");
	QTest::newRow("no material") << false;
	QTest::newRow("3 materials") << true;
}

//! Review Focus 3: every vertex hidden, so the Kept sequence has no triangle: no run, no block, no draw call, no GL error
void TestMeshCulling::emptySequenceMakesNoDrawCall()
{
	QFETCH(bool, materials);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(materials ? MeshFixtures::MakeTexturedGrid(GridTriangles, 3, grid) : MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), materials ? Mode::Texture : Mode::RGB));
	grid.mesh->setName(QString());
	QVERIFY(MeshFixtures::HideVertices(grid, 1.0));

	const CullCompare r = DrawCulledAndNot(h, *grid.mesh, nullptr, nullptr);
	CC_CHECK_CULLED_DRAW(h, r);
	QCOMPARE(GLTestHarness::DrawnFraction(r.unculled), 0.0);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(0));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(0));
	QCOMPARE(r.stats.meshDrawCalls, std::uint64_t(0));
	QCOMPARE(r.stats.meshRuns, std::uint64_t(0));
}

//! Triangles that cross a view edge, or that cover the view with every vertex outside it, are drawn; a block out of view is not
void TestMeshCulling::triangleCrossesViewEdge()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// the view after the zoom is [-1, 1] x [-1, 1]
	std::unique_ptr<ccMesh> mesh = MakeBlockMesh({
	    // every vertex out of the view, the triangle covers it (drawn first, below the others)
	    BlockSpec::Repeat(CCVector3(-10, -10, 0), CCVector3(10, -10, 0), CCVector3(0, 10, 0), ccColor::Rgb(60, 60, 160)),
	    BlockSpec::Grid(-0.5f, -0.5f, 0.5f, 0.5f, 0.5f, ccColor::Rgb(240, 240, 120)),
	    // one vertex in the view, across the left edge
	    BlockSpec::Repeat(CCVector3(-1.5f, -0.3f, 0.6f), CCVector3(-0.8f, 0, 0.6f), CCVector3(-1.5f, 0.3f, 0.6f), ccColor::Rgb(255, 0, 0)),
	    // every vertex right of the view: not drawn
	    BlockSpec::Repeat(CCVector3(1.5f, -0.3f, 0.6f), CCVector3(2.0f, 0, 0.6f), CCVector3(1.5f, 0.3f, 0.6f), ccColor::Rgb(0, 255, 0)),
	});
	QVERIFY(mesh);
	QVERIFY(applyMode(*mesh, h.context(), Mode::RGB));

	bool                  ok   = false;
	const OrthoViewVolume fit  = ZoomedView(h, *mesh, 1.0, ok);
	QVERIFY2(ok, "view rule or GL failed");
	const double          half = (fit.maxCorner.x - fit.minCorner.x) / 2.0;
	QCOMPARE((fit.maxCorner.y - fit.minCorner.y) / 2.0, half); // a square view
	const ccGLMatrixd     projection = OrthoProjectionOf(ZoomedTowardPivot(fit, 1.0 / half));
	const ccGLMatrixd     modelView;

	const CullCompare r = DrawCulledAndNot(h, *mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, r);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(4));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(3));
	// the covering triangle and the edge triangle show
	QVERIFY(PixelsOf(r.unculled, {qRgb(60, 60, 160)}) > 0);
	QVERIFY(PixelsOf(r.unculled, {qRgb(255, 0, 0)}) > 0);
	QCOMPARE(PixelsOf(r.unculled, {qRgb(0, 255, 0)}), 0);
}

void TestMeshCulling::wideWireAtEachEdge_data()
{
	QTest::addColumn<float>("lineWidth");
	QTest::addColumn<int>("blocksDrawn");
	// the 4 edge blocks are 2.5 pixels beyond the edges of the view
	QTest::newRow("width 10: the edge blocks are in the margin") << 10.0f << 5;
	QTest::newRow("width 1: the edge blocks are out") << 1.0f << 1;
}

//! A wire with wide lines: the margin of the view test holds half the line width (WireMarginPixels)
void TestMeshCulling::wideWireAtEachEdge()
{
	QFETCH(float, lineWidth);
	QFETCH(int, blocksDrawn);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	GLfloat range[2] = {0, 0};
	h.gl()->glGetFloatv(GL_ALIASED_LINE_WIDTH_RANGE, range);
	if (range[1] < lineWidth)
	{
		QSKIP("the GL lines are not that wide");
	}

	// a tiny triangle at each edge point (+-1, 0) and (0, +-1), outward; the box is [-1 - d, 1 + d] on X and Y
	const float             d     = 0.01f;
	const ccColor::Rgb      edge[4] = {ccColor::Rgb(255, 0, 0), ccColor::Rgb(0, 255, 0), ccColor::Rgb(0, 0, 255), ccColor::Rgb(255, 255, 0)};
	std::unique_ptr<ccMesh> mesh  = MakeBlockMesh({
        BlockSpec::Grid(-0.2f, -0.2f, 0.2f, 0.2f, 0, ccColor::Rgb(180, 180, 180)),
        BlockSpec::Repeat(CCVector3(-1, -d, 0), CCVector3(-1, d, 0), CCVector3(-1 - d, 0, 0), edge[0]),
        BlockSpec::Repeat(CCVector3(1, -d, 0), CCVector3(1, d, 0), CCVector3(1 + d, 0, 0), edge[1]),
        BlockSpec::Repeat(CCVector3(-d, -1, 0), CCVector3(d, -1, 0), CCVector3(0, -1 - d, 0), edge[2]),
        BlockSpec::Repeat(CCVector3(-d, 1, 0), CCVector3(d, 1, 0), CCVector3(0, 1 + d, 0), edge[3]),
    });
	QVERIFY(mesh);
	QVERIFY(applyMode(*mesh, h.context(), Mode::Wire));
	const LineWidthScope width(h.gl(), lineWidth);

	// the fit view, then a zoom that puts the edges of the view 2.5 pixels inside the edge points
	bool                  ok  = false;
	const OrthoViewVolume fit = ZoomedView(h, *mesh, 1.0, ok);
	QVERIFY2(ok, "view rule or GL failed");
	const double fitHalf = (fit.maxCorner.x - fit.minCorner.x) / 2.0;
	QCOMPARE((fit.maxCorner.y - fit.minCorner.y) / 2.0, fitHalf);
	const double      half       = 1.0 / (1.0 + 2.5 / (GLTestHarness::ImageSize / 2.0));
	const ccGLMatrixd projection = OrthoProjectionOf(ZoomedTowardPivot(fit, half / fitHalf));
	const ccGLMatrixd modelView;

	const CullCompare r = DrawCulledAndNot(h, *mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, r);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(5));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(blocksDrawn));
	const int edgePixels = PixelsOf(r.unculled, {qRgb(255, 0, 0), qRgb(0, 255, 0), qRgb(0, 0, 255), qRgb(255, 255, 0)});
	qInfo("edge pixels with culling off: %d", edgePixels);
	if (blocksDrawn == 5)
	{
		// the wide lines of the edge blocks reach into the view: a cull without the line margin would lose them
		QVERIFY(edgePixels > 0);
	}
}

//! The view test reads the matrices of the draw: they hold the GL transformation of the mesh
void TestMeshCulling::withGLTransformation()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	// 90 degrees about Z, then 1000 units along X: the blocks lie along X, far from the boxes of the table
	ccGLMatrix transform;
	transform.initFromParameters(static_cast<PointCoordinateType>(M_PI / 2.0), CCVector3(0, 0, 1), CCVector3(1000, 0, 0));
	grid.mesh->setGLTransformation(transform);

	// the view rule on the box that is shown: the box of the triangles, moved
	const ccBBox          shown = grid.mesh->getOwnBB() * transform;
	const OrthoViewVolume fit   = OrthoFitVolume(shown);
	const QString         why   = CheckOrthoViewHoldsBox(fit, shown);
	QVERIFY2(why.isEmpty(), qPrintable(why));
	const ccGLMatrixd projection = OrthoProjectionOf(ZoomedTowardPivot(fit, QuarterZoom));
	const ccGLMatrixd modelView;

	const CullCompare r = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(4));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(2)); // a cull that missed the transformation would keep none
}

//! R5: entity picking draws the culled blocks with the picking matrices; the picture equals culling off
void TestMeshCulling::pickingEqual()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Picking));
	grid.mesh->setName(QString());

	bool              ok = false;
	const CullCompare r  = PartialCulledAndNot(h, *grid.mesh, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(2));
}

//! Several materials: the visible ranges are cut at the run borders; each run keeps its material state
void TestMeshCulling::withMaterials()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// 3 materials in 3 runs: borders at 87,382 and 174,763, inside blocks 1 and 2
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeTexturedGrid(GridTriangles, 3, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::Texture)); // keeps the materials of the grid
	grid.mesh->setName(QString());

	bool              ok = false;
	const CullCompare r  = PartialCulledAndNot(h, *grid.mesh, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(2));
	// blocks 1 and 2 hold a part of each run: one call per run
	QCOMPARE(r.stats.meshRuns, std::uint64_t(3));
	QCOMPARE(r.stats.meshDrawCalls, std::uint64_t(3));
	QCOMPARE(r.stats.trianglesSent, std::uint64_t(2 * B));
}

//! A moving frame (cameraMoving) culls as a still one
void TestMeshCulling::movingFrame()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	bool                  ok   = false;
	const OrthoViewVolume view = ZoomedView(h, *grid.mesh, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");

	// the camera state of a moving frame, as ccGLWindowInterface sets it
	CC_DRAW_CONTEXT& ctx   = h.context();
	ctx.cameraMoving       = true;
	ctx.decimateMeshOnMove = true;
	ctx.drawingFlags |= CC_LOD_ACTIVATED;

	const ccGLMatrixd projection = OrthoProjectionOf(view);
	const ccGLMatrixd modelView;
	const CullCompare r = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	ctx.cameraMoving       = false;
	ctx.decimateMeshOnMove = false;
	ctx.drawingFlags &= ~CC_LOD_ACTIVATED;

	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(2));
}

//! T4: a vertex of a block out of view moves into the view; the next frame draws that block
void TestMeshCulling::moveVertexOutOfBoxNextFrame()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	bool                  ok   = false;
	const OrthoViewVolume view = ZoomedView(h, *grid.mesh, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");
	const ccGLMatrixd projection = OrthoProjectionOf(view);
	const ccGLMatrixd modelView;

	const CullCompare before = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, before);
	QCOMPARE(before.stats.meshBlocksDrawn, std::uint64_t(2));

	// vertex 0 belongs to triangle 0 only (block 0): it moves to the pivot, inside the box of the mesh
	const CCVector3d pivot = (view.minCorner + view.maxCorner) / 2.0;
	*const_cast<CCVector3*>(grid.cloud->getPoint(0)) = CCVector3(static_cast<PointCoordinateType>(pivot.x), static_cast<PointCoordinateType>(pivot.y), 4);
	grid.cloud->pointsHaveChanged();

	// the first frame after the move: the points stamp of the box table is new, so its key is not settled: every block
	const CullCompare moved = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, moved);
	QCOMPARE(moved.stats.meshBlocksDrawn, std::uint64_t(4));

	// the next frame (no change): the table is made for the new points, and the block of the moved vertex is drawn
	const CullCompare after = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, after);
	QCOMPARE(after.stats.meshBlocksDrawn, std::uint64_t(3));
	// positive control: the moved triangle shows in the view
	QVERIFY(DifferingPixels(before.unculled, after.unculled) > 0);
	QCOMPARE(DifferingPixels(moved.culled, after.culled), 0);
}

//! M-4: points that change at each frame scan no box: each frame draws every block; one frame with no change, then the cull
void TestMeshCulling::pointsChangingEachFrameScanNoBox()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	bool                  ok   = false;
	const OrthoViewVolume view = ZoomedView(h, *grid.mesh, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");
	const ccGLMatrixd projection = OrthoProjectionOf(view);
	const ccGLMatrixd modelView;

	const CullCompare still = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, still);
	QCOMPARE(still.stats.meshBlocksDrawn, std::uint64_t(2));

	// the observer of a box scan: the next scan consumes the hook (and fails as with std::bad_alloc)
	ccGLBufferTestHooks::failNextBoxTable = true;
	CCVector3* const moved  = const_cast<CCVector3*>(grid.cloud->getPoint(0));
	const CCVector3  origin = *moved;
	for (int frame = 0; frame < 3; ++frame)
	{
		// one vertex moves in place at each frame, as the bench 'dynamic' series does
		moved->z = origin.z + ((frame % 2 == 0) ? 0.5f : 0.25f);
		grid.cloud->pointsHaveChanged();
		const CullCompare r = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
		CC_CHECK_CULLED_DRAW(h, r);
		QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(4));
		QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(4));
		QVERIFY(ccGLBufferTestHooks::failNextBoxTable); // no scan
	}

	// positive control of the observer: the first frame with no change scans (here: the hook fails it, every block)
	const CullCompare settled = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, settled);
	QVERIFY(!ccGLBufferTestHooks::failNextBoxTable);
	QCOMPARE(settled.stats.meshBlocksDrawn, std::uint64_t(4));

	// and the next one culls again
	const CullCompare culled = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, culled);
	QCOMPARE(culled.stats.meshBlocksDrawn, std::uint64_t(2));
}

//! No box table (an allocation failure): every block is drawn, never none
void TestMeshCulling::noBoxTableDrawsEveryBlock()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(GridTriangles, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString());

	// the fit view with culling off makes no box table
	ccGenericMesh::SetBlockCullingEnabled(false);
	bool                  ok   = false;
	const OrthoViewVolume view = ZoomedView(h, *grid.mesh, QuarterZoom, ok);
	QVERIFY2(ok, "view rule or GL failed");
	const ccGLMatrixd projection = OrthoProjectionOf(view);
	const ccGLMatrixd modelView;

	// the first build of the box table fails (as with std::bad_alloc)
	ccGLBufferTestHooks::failNextBoxTable = true;
	const CullCompare failed              = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	QVERIFY(!ccGLBufferTestHooks::failNextBoxTable); // the hook was used
	CC_CHECK_CULLED_DRAW(h, failed);
	QVERIFY(GLTestHarness::DrawnFraction(failed.unculled) > 0.0);
	QCOMPARE(failed.stats.meshBlocksTotal, std::uint64_t(4));
	QCOMPARE(failed.stats.meshBlocksDrawn, std::uint64_t(4));
	QCOMPARE(failed.stats.trianglesSent, std::uint64_t(GridTriangles));

	// positive control: the next frame builds the table and culls
	const CullCompare next = DrawCulledAndNot(h, *grid.mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, next);
	QCOMPARE(next.stats.meshBlocksDrawn, std::uint64_t(2));
}

void TestMeshCulling::nanVertex_data()
{
	QTest::addColumn<int>("nanCorner"); // the vertex of the out-of-view triangle that is NaN (-1: none)
	QTest::addColumn<int>("blocksDrawn");
	// a NaN anywhere in a block makes its box NaN (M-2), and a NaN box is never skipped
	QTest::newRow("NaN first vertex: the box is NaN, drawn") << 0 << 2;
	QTest::newRow("no NaN: positive control, not drawn") << -1 << 1;
	QTest::newRow("NaN second vertex: the box is NaN, drawn") << 1 << 2;
	QTest::newRow("NaN third vertex: the box is NaN, drawn") << 2 << 2;
}

//! A block with a NaN vertex: a NaN box is drawn; the picture equals culling off
void TestMeshCulling::nanVertex()
{
	QFETCH(int, nanCorner);
	QFETCH(int, blocksDrawn);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// block 0 around the pivot; block 1 right of the view (its finite vertices), block 2 its mirror at the left
	std::unique_ptr<ccMesh> mesh = MakeBlockMesh({BlockSpec::Grid(-1, -1, 1, 1, 0, ccColor::Rgb(200, 160, 90)),
	                                               BlockSpec::Repeat(CCVector3(5, -0.5f, 0), CCVector3(6, 0, 0), CCVector3(5, 0.5f, 0), ccColor::Rgb(255, 0, 0)),
	                                               BlockSpec::Repeat(CCVector3(-5, -0.5f, 0), CCVector3(-6, 0, 0), CCVector3(-5, 0.5f, 0), ccColor::Rgb(0, 255, 0))});
	QVERIFY(mesh);
	QVERIFY(applyMode(*mesh, h.context(), Mode::RGB));
	if (nanCorner >= 0)
	{
		// addPoint gives (0, 0, 0) for a NaN point: the NaN is written in place, as a filter or a loader may leave it
		const float      nan    = std::numeric_limits<float>::quiet_NaN();
		const unsigned   vertex = mesh->getTriangleVertIndexes(B)->i[nanCorner]; // triangle B: the first of block 1
		ccPointCloud*    cloud  = static_cast<ccPointCloud*>(mesh->getAssociatedCloud());
		*const_cast<CCVector3*>(cloud->getPoint(vertex)) = CCVector3(nan, nan, nan);
		cloud->pointsHaveChanged();
		QVERIFY(std::isnan(cloud->getPoint(vertex)->x));
	}

	// the view rule on the box of the finite vertices ([-6, 6] x [-1, 1], centred on 0), then the zoom on block 0
	ccBBox finite;
	finite.add(CCVector3(-6, -1, 0));
	finite.add(CCVector3(6, 1, 0));
	const OrthoViewVolume fit = OrthoFitVolume(finite);
	const QString         why = CheckOrthoViewHoldsBox(fit, finite);
	QVERIFY2(why.isEmpty(), qPrintable(why));
	const ccGLMatrixd projection = OrthoProjectionOf(ZoomedTowardPivot(fit, 0.15));
	const ccGLMatrixd modelView;

	const CullCompare r = DrawCulledAndNot(h, *mesh, &projection, &modelView);
	CC_CHECK_CULLED_DRAW(h, r);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(r.stats.meshBlocksTotal, std::uint64_t(3));
	QCOMPARE(r.stats.meshBlocksDrawn, std::uint64_t(blocksDrawn));
}

QTEST_MAIN(TestMeshCulling)
#include "TestMeshCulling.moc"
