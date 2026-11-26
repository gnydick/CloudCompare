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
#include <ccMaterial.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccMeshBufferFill.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccSubMesh.h>

// Local
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <memory>
#include <stdexcept>
#include <vector>

namespace
{
	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;
	using Layout   = ccMeshBufferFill::Layout;

	//! Two full chunks of the per-frame path and a ragged last chunk (as in TestMeshCachedDraw).
	//! The count is 1 above a multiple of 3: the last triangle of the mesh is in the sub-mesh of the fixture.
	constexpr unsigned TriangleCount = 65536 * 2 + 5;

	//! Smallest fraction of the image that a draw of the sub-mesh must cover (it holds a third of the triangles)
	constexpr double MinSubMeshFraction = 0.05;

	//! Rebuild count of each buffer of the index cache of a mesh, in the order of the kinds
	std::vector<unsigned> IndexRebuildCounts(ccGenericMesh& mesh)
	{
		std::vector<unsigned> counts;
		for (unsigned k = static_cast<unsigned>(ccMeshVertexKindCount); k < static_cast<unsigned>(Kind::Count); ++k)
		{
			counts.push_back(mesh.indexCache().slot(static_cast<Kind>(k)).rebuildCount());
		}
		return counts;
	}

	//! Rebuild count of each buffer of the vertex cache of a mesh, in the order of the kinds
	std::vector<unsigned> VertexRebuildCounts(ccMesh& mesh)
	{
		std::vector<unsigned> counts;
		ccMeshVertexCache*    vertexCache = mesh.vertexCacheForDraw();
		for (unsigned k = 0; k < static_cast<unsigned>(ccMeshVertexKindCount); ++k)
		{
			counts.push_back(vertexCache ? vertexCache->slot(static_cast<Kind>(k)).rebuildCount() : 0u);
		}
		return counts;
	}

	//! Sum of the rebuild counts
	unsigned Total(const std::vector<unsigned>& counts)
	{
		unsigned total = 0;
		for (unsigned count : counts)
		{
			total += count;
		}
		return total;
	}

	//! Draws one entity with the GPU caches switched on or off
	QImage Render(GLTestHarness& h, ccHObject& entity, bool cacheEnabled)
	{
		ccGenericMesh::SetGLCacheEnabled(cacheEnabled);
		return h.render(entity);
	}

	//! Gives the sub-mesh the display state that 'applyMode' gave to its parent
	/** The clip planes and the GL transformation of the parent are not copied.
	 **/
	void ShowLikeParent(ccSubMesh& sub, const ccMesh& parent)
	{
		sub.setEnabled(true);
		sub.setVisible(true);
		sub.showColors(parent.colorsShown());
		sub.showSF(parent.sfShown());
		sub.showNormals(parent.normalsShown()); // also sets the per-triangle flag
		sub.showTriNorms(parent.triNormsShown());
		sub.showMaterials(parent.materialsShown());
		sub.showWired(parent.isShownAsWire());
		sub.enableStippling(parent.stipplingEnabled());
		sub.setTempColor(parent.getTempColor(), parent.isColorOverridden());
		sub.setName(QString()); // no PNG file
	}

	//! Sets the mode on the parent and on the sub-mesh
	bool ApplyModeToBoth(MeshFixtures::Grid& grid, ccSubMesh& sub, CC_DRAW_CONTEXT& ctx, Mode mode, bool wire = false)
	{
		if (!applyMode(*grid.mesh, ctx, mode))
		{
			return false;
		}
		grid.mesh->setName(QString()); // no PNG file
		if (wire)
		{
			grid.mesh->showWired(true);
		}
		ShowLikeParent(sub, *grid.mesh);
		return true;
	}

	//! A second sub-mesh of the grid: the triangles 1, 4, 7...
	std::unique_ptr<ccSubMesh> MakeSecondSubMesh(ccMesh& parent)
	{
		std::unique_ptr<ccSubMesh> sub = std::make_unique<ccSubMesh>(&parent);
		for (unsigned t = 1; t < parent.size(); t += 3)
		{
			if (!sub->addTriangleIndex(t))
			{
				return nullptr;
			}
		}
		return sub;
	}

	//! Number of pixels that differ between two images of the same size
	int DifferingPixels(const QImage& a, const QImage& b)
	{
		int differing = 0;
		for (int y = 0; y < a.height(); ++y)
		{
			for (int x = 0; x < a.width(); ++x)
			{
				if (a.pixel(x, y) != b.pixel(x, y))
				{
					++differing;
				}
			}
		}
		return differing;
	}
} // namespace

//! Cached draw of a sub-mesh from the GPU buffers of its parent, in an offscreen GL context
class TestSubMeshCachedDraw : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void imageEqualsPerFrameImage_data();
	void imageEqualsPerFrameImage();
	void drawsWhenParentWasNeverDrawn();
	void subMeshShowsSFWhileParentShowsRGB();
	void subMeshHoldsNoVertexBuffer();
	void expandedSubMeshUsesDrawElements();
	void parentFailureSeenInSubMeshDraw();
	void indexCacheFailureAffectsOnlyThatSubMesh();
	void parentIndexCacheFailureLeavesSubMeshCached();
	void parentShrinkUsesPerFramePath_data();
	void parentShrinkUsesPerFramePath();
	void multiMaterialSubMeshStaysOnFallback();
	void switchOffUsesPerFramePath();
};

void TestSubMeshCachedDraw::init()
{
	ccGenericMesh::SetGLCacheEnabled(false);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
}

void TestSubMeshCachedDraw::cleanup()
{
	ccGenericMesh::SetGLCacheEnabled(false);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
}

void TestSubMeshCachedDraw::imageEqualsPerFrameImage_data()
{
	QTest::addColumn<Mode>("mode");
	QTest::addColumn<bool>("wire");
	QTest::addColumn<bool>("expanded");

	// indexed layout
	QTest::newRow("NoColor") << Mode::NoColor << false << false;
	QTest::newRow("RGB") << Mode::RGB << false << false;
	QTest::newRow("SF") << Mode::SF << false << false;
	QTest::newRow("VertexNormals") << Mode::VertexNormals << false << false;
	QTest::newRow("Picking") << Mode::Picking << false << false;
	QTest::newRow("ColorOverride") << Mode::ColorOverride << false << false;
	QTest::newRow("Stipple") << Mode::Stipple << false << false;
	QTest::newRow("Wire (indexed)") << Mode::Wire << false << false;
	// expanded layout
	QTest::newRow("TriNormals") << Mode::TriNormals << false << true;
	QTest::newRow("Texture") << Mode::Texture << false << true;
	QTest::newRow("Wire (expanded)") << Mode::TriNormals << true << true;
}

void TestSubMeshCachedDraw::imageEqualsPerFrameImage()
{
	QFETCH(Mode, mode);
	QFETCH(bool, wire);
	QFETCH(bool, expanded);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), mode, wire));
	QCOMPARE(sub.cacheLayout(), expanded ? Layout::Expanded : Layout::Indexed);
	QCOMPARE(sub.isShownAsWire(), wire || mode == Mode::Wire);

	const QImage ref = Render(h, sub, false);
	QVERIFY(!ref.isNull());
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	// the reference has content: two blank images would also be equal
	const double drawn = GLTestHarness::DrawnFraction(ref);
	QVERIFY2(drawn > MinSubMeshFraction, qPrintable(QString::number(drawn)));
	QCOMPARE(Total(IndexRebuildCounts(sub)), 0u);
	QCOMPARE(Total(VertexRebuildCounts(*grid.mesh)), 0u);

	// the picking table gives the same color to the same entity on the second pass
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), mode, wire));
	const QImage img = Render(h, sub, true);
	QVERIFY(!img.isNull());
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(Total(IndexRebuildCounts(sub)) > 0u);
	QVERIFY(Total(VertexRebuildCounts(*grid.mesh)) > 0u);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// every pixel, every channel
	if (img != ref)
	{
		qWarning("%d of %d pixels differ", DifferingPixels(img, ref), ref.width() * ref.height());
	}
	QVERIFY(img == ref);

	// a second cached frame builds nothing and gives the same image
	const std::vector<unsigned> indexCounts  = IndexRebuildCounts(sub);
	const std::vector<unsigned> vertexCounts = VertexRebuildCounts(*grid.mesh);
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), mode, wire));
	const QImage again = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexRebuildCounts(sub), indexCounts);
	QCOMPARE(VertexRebuildCounts(*grid.mesh), vertexCounts);
	QVERIFY(again == ref);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestSubMeshCachedDraw::drawsWhenParentWasNeverDrawn()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));

	const QImage ref = Render(h, sub, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > MinSubMeshFraction);

	const QImage img = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(img == ref);

	// the parent was never drawn: it has no index buffer
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::None);
	QCOMPARE(Total(IndexRebuildCounts(*grid.mesh)), 0u);
}

void TestSubMeshCachedDraw::subMeshShowsSFWhileParentShowsRGB()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));
	sub.showColors(false);
	sub.showSF(true);
	QVERIFY(grid.mesh->colorsShown() && !grid.mesh->sfShown());

	const QImage parentRef = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	const QImage subRef = Render(h, sub, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(subRef) > MinSubMeshFraction);

	// the SF colors differ from the RGB colors: the sub-mesh with the display state of its parent gives another image
	sub.showSF(false);
	sub.showColors(true);
	const QImage subRGB = Render(h, sub, false);
	QVERIFY(subRGB != subRef);
	sub.showColors(false);
	sub.showSF(true);

	const QImage parentImg = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const QImage subImg = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);

	QVERIFY(parentImg == parentRef);
	QVERIFY(subImg == subRef);

	// one vertex cache holds the two color buffers; the two draws share the position buffer
	ccMeshVertexCache* vertexCache = grid.mesh->vertexCacheForDraw();
	QVERIFY(vertexCache);
	QCOMPARE(vertexCache->slot(Kind::IdxRGBA).rebuildCount(), 1u);
	QCOMPARE(vertexCache->slot(Kind::IdxSFColor).rebuildCount(), 1u);
	QCOMPARE(vertexCache->slot(Kind::IdxPosition).rebuildCount(), 1u);
}

void TestSubMeshCachedDraw::subMeshHoldsNoVertexBuffer()
{
	// no GL: a sub-mesh has no vertex cache of its own
	{
		MeshFixtures::Grid small;
		QVERIFY(MeshFixtures::MakeGrid(16, small));
		ccMeshVertexCache* parentCache = small.mesh->vertexCacheForDraw();
		QVERIFY(parentCache);
		QCOMPARE(small.sub->vertexCacheForDraw(), parentCache);

		ccSubMesh orphan(nullptr);
		QVERIFY(orphan.getAssociatedMesh() == nullptr);
		QVERIFY(orphan.vertexCacheForDraw() == nullptr);
	}

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));

	Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);

	// the index buffer is in the sub-mesh
	ccGLBufferSlot& triangles = sub.indexCache().slot(Kind::TrianglesIndexed);
	QCOMPARE(triangles.rebuildCount(), 1u);
	QCOMPARE(triangles.entryCount(), static_cast<std::size_t>(3) * sub.size());
	QCOMPARE(Total(IndexRebuildCounts(sub)), 1u);

	// the vertex buffers are in the parent: one entry per vertex of the cloud
	ccMeshVertexCache* vertexCache = grid.mesh->vertexCacheForDraw();
	QCOMPARE(sub.vertexCacheForDraw(), vertexCache);
	QCOMPARE(vertexCache->slot(Kind::IdxPosition).rebuildCount(), 1u);
	QCOMPARE(vertexCache->slot(Kind::IdxPosition).entryCount(), static_cast<std::size_t>(grid.cloud->size()));
	QCOMPARE(vertexCache->slot(Kind::IdxRGBA).rebuildCount(), 1u);
	QCOMPARE(vertexCache->slot(Kind::IdxRGBA).entryCount(), static_cast<std::size_t>(grid.cloud->size()));
	QCOMPARE(Total(VertexRebuildCounts(*grid.mesh)), 2u);

	// the draw of the sub-mesh built no index buffer of the parent
	QCOMPARE(Total(IndexRebuildCounts(*grid.mesh)), 0u);
}

void TestSubMeshCachedDraw::expandedSubMeshUsesDrawElements()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::TriNormals));
	QCOMPARE(sub.cacheLayout(), Layout::Expanded);

	const QImage ref = Render(h, sub, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);

	const QImage img = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(img == ref);

	// an index buffer of 3 entries per local triangle, into the expanded set of the parent
	ccGLBufferSlot& triangles = sub.indexCache().slot(Kind::TrianglesExpanded);
	QCOMPARE(triangles.rebuildCount(), 1u);
	QCOMPARE(triangles.entryCount(), static_cast<std::size_t>(3) * sub.size());
	QCOMPARE(sub.indexCache().slot(Kind::TrianglesIndexed).rebuildCount(), 0u);

	ccMeshVertexCache* vertexCache = grid.mesh->vertexCacheForDraw();
	QVERIFY(vertexCache);
	ccGLBufferSlot& positions = vertexCache->slot(Kind::ExpPosition);
	QCOMPARE(positions.rebuildCount(), 1u);
	QCOMPARE(positions.entryCount(), static_cast<std::size_t>(3) * grid.mesh->size());
	QCOMPARE(vertexCache->slot(Kind::IdxPosition).rebuildCount(), 0u);

	// a change of the parent's triangles builds the expanded set again, not the triangle numbers of the sub-mesh
	grid.mesh->trianglesStamp().touch();
	const QImage again = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(again == ref);
	QCOMPARE(positions.rebuildCount(), 2u);
	QCOMPARE(triangles.rebuildCount(), 1u);
}

void TestSubMeshCachedDraw::parentFailureSeenInSubMeshDraw()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh&                 sub1 = *grid.sub;
	std::unique_ptr<ccSubMesh> sub2 = MakeSecondSubMesh(*grid.mesh);
	QVERIFY(sub2);
	QVERIFY(sub2->size() != 0);

	// sub-mesh 1 builds its index buffer and the position buffer of the parent
	QVERIFY(ApplyModeToBoth(grid, sub1, h.context(), Mode::NoColor));
	Render(h, sub1, true);
	QCOMPARE(sub1.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(Total(IndexRebuildCounts(sub1)), 1u);
	QCOMPARE(Total(VertexRebuildCounts(*grid.mesh)), 1u);

	// the next build is the RGBA buffer of the parent, in a draw of sub-mesh 1: it fails
	QVERIFY(ApplyModeToBoth(grid, sub1, h.context(), Mode::RGB));
	ShowLikeParent(*sub2, *grid.mesh);
	ccGLBufferTestHooks::failNextAllocation = true;
	Render(h, sub1, true);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the failure was used
	QCOMPARE(sub1.lastDrawPath(), DrawPath::PerFrameShader);

	// the mark is on the vertex cache of the parent, not on an index cache
	ccMeshVertexCache* vertexCache = grid.mesh->vertexCacheForDraw();
	QVERIFY(vertexCache);
	QVERIFY(vertexCache->failed());
	QVERIFY(!sub1.indexCache().failed());
	QVERIFY(!sub2->indexCache().failed());
	QVERIFY(!grid.mesh->indexCache().failed());

	// the parent and the other sub-mesh see the mark in their own draw
	const std::vector<unsigned> vertexCounts = VertexRebuildCounts(*grid.mesh);
	Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	Render(h, *sub2, true);
	QCOMPARE(sub2->lastDrawPath(), DrawPath::PerFrameShader);
	Render(h, sub1, true);
	QCOMPARE(sub1.lastDrawPath(), DrawPath::PerFrameShader);

	// a marked draw tries no build
	QCOMPARE(VertexRebuildCounts(*grid.mesh), vertexCounts);
	QCOMPARE(Total(IndexRebuildCounts(*grid.mesh)), 0u);
	QCOMPARE(Total(IndexRebuildCounts(*sub2)), 0u);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// a change of a source clears the mark: every mesh comes back to the cached path
	grid.cloud->colorsStamp().touch();
	Render(h, *sub2, true);
	QCOMPARE(sub2->lastDrawPath(), DrawPath::Cached);
	Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	Render(h, sub1, true);
	QCOMPARE(sub1.lastDrawPath(), DrawPath::Cached);
}

void TestSubMeshCachedDraw::indexCacheFailureAffectsOnlyThatSubMesh()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh&                 sub1 = *grid.sub;
	std::unique_ptr<ccSubMesh> sub2 = MakeSecondSubMesh(*grid.mesh);
	QVERIFY(sub2);
	QVERIFY(sub2->size() != 0);
	QVERIFY(ApplyModeToBoth(grid, sub1, h.context(), Mode::RGB));
	ShowLikeParent(*sub2, *grid.mesh);

	const QImage ref1 = Render(h, sub1, false);
	const QImage ref2 = Render(h, *sub2, false);
	QVERIFY(GLTestHarness::DrawnFraction(ref2) > MinSubMeshFraction);

	// the first build of a draw is the index buffer: the failure is in the index cache of sub-mesh 1
	ccGLBufferTestHooks::failNextAllocation = true;
	const QImage failed1                    = Render(h, sub1, true);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the failure was used
	QCOMPARE(sub1.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(failed1 == ref1);
	QVERIFY(sub1.indexCache().failed());
	QVERIFY(!grid.mesh->vertexCacheForDraw()->failed());
	QVERIFY(!sub2->indexCache().failed());
	QVERIFY(!grid.mesh->indexCache().failed());

	// the parent and the other sub-mesh draw from the caches
	Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const QImage img2 = Render(h, *sub2, true);
	QCOMPARE(sub2->lastDrawPath(), DrawPath::Cached);
	QVERIFY(img2 == ref2);

	// sub-mesh 1 stays on the per-frame path, and builds nothing
	const QImage still1 = Render(h, sub1, true);
	QCOMPARE(sub1.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(still1 == ref1);
	QCOMPARE(Total(IndexRebuildCounts(sub1)), 0u);

	// a change of its triangle numbers clears its mark
	sub1.subMeshStamp().touch();
	const QImage img1 = Render(h, sub1, true);
	QCOMPARE(sub1.lastDrawPath(), DrawPath::Cached);
	QVERIFY(img1 == ref1);
}

void TestSubMeshCachedDraw::parentIndexCacheFailureLeavesSubMeshCached()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));

	const QImage ref = Render(h, sub, false);

	// the failure is in the index cache of the parent
	ccGLBufferTestHooks::failNextAllocation = true;
	Render(h, *grid.mesh, true);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the failure was used
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(grid.mesh->indexCache().failed());
	QVERIFY(!grid.mesh->vertexCacheForDraw()->failed());

	// an index cache mark sends only its own mesh to the per-frame path
	const QImage img = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(img == ref);
	QVERIFY(grid.mesh->indexCache().failed());
	QCOMPARE(Total(IndexRebuildCounts(*grid.mesh)), 0u);
}

void TestSubMeshCachedDraw::parentShrinkUsesPerFramePath_data()
{
	QTest::addColumn<bool>("expanded");
	QTest::newRow("indexed layout") << false;
	QTest::newRow("expanded layout") << true;
}

void TestSubMeshCachedDraw::parentShrinkUsesPerFramePath()
{
	QFETCH(bool, expanded);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), expanded ? Mode::TriNormals : Mode::RGB));
	QCOMPARE(sub.cacheLayout(), expanded ? Layout::Expanded : Layout::Indexed);

	Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	const std::vector<unsigned> indexCounts  = IndexRebuildCounts(sub);
	const std::vector<unsigned> vertexCounts = VertexRebuildCounts(*grid.mesh);

	// the parent loses its last triangle, which the sub-mesh uses
	const unsigned fullSize   = grid.mesh->size();
	const unsigned lastGlobal = sub.getTriGlobalIndex(sub.size() - 1);
	QCOMPARE(lastGlobal, fullSize - 1);
	QVERIFY(grid.mesh->resize(fullSize - 1));
	QVERIFY(lastGlobal >= grid.mesh->size());

	// The per-frame path keeps today's behaviour for such data: its read of the missing triangle
	// can throw. 'render' is not used: it asks the bounding box, which reads the same triangle.
	h.makeCurrent();
	ccGenericMesh::SetGLCacheEnabled(true);
	bool threw = false;
	try
	{
		sub.draw(h.context());
	}
	catch (const std::out_of_range&)
	{
		threw = true;
	}
	qInfo("per-frame draw of a sub-mesh past the parent's size: %s", threw ? "std::out_of_range" : "no exception");

	// the draw left the cached path before any build
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(IndexRebuildCounts(sub), indexCounts);
	QCOMPARE(VertexRebuildCounts(*grid.mesh), vertexCounts);
	// a failed check sets no mark
	QVERIFY(!sub.indexCache().failed());
	QVERIFY(!grid.mesh->vertexCacheForDraw()->failed());

	if (threw)
	{
		// the exception left the GL state of the draw in place: no more draw in this context
		return;
	}

	// the triangle is back: the next frame is on the cached path
	QVERIFY(grid.mesh->resize(fullSize));
	Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
}

void TestSubMeshCachedDraw::multiMaterialSubMeshStaysOnFallback()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	// the per-triangle material indexes (all 0), and the materials shown
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::Texture));
	QVERIFY(sub.hasUniqueMaterial());

	// the parent gets two materials: one triangle of the sub-mesh uses the second one
	auto materials = std::make_shared<ccMaterialSet>("TestSubMeshCachedDraw.materials");
	materials->addMaterial(ccMaterial::CShared(new ccMaterial("first")));
	materials->addMaterial(ccMaterial::CShared(new ccMaterial("second")));
	QCOMPARE(materials->size(), std::size_t(2));
	grid.mesh->setMaterialSet(materials);
	grid.mesh->setTriangleMtlIndex(sub.getTriGlobalIndex(1), 1);
	QVERIFY(sub.hasMaterials());
	QVERIFY(sub.materialsShown());
	QVERIFY(!sub.hasUniqueMaterial());

	const QImage ref = Render(h, sub, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > MinSubMeshFraction);

	const QImage img = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
	QVERIFY(img == ref);

	// the fallback path builds no GPU buffer
	QCOMPARE(Total(IndexRebuildCounts(sub)), 0u);
	QCOMPARE(Total(VertexRebuildCounts(*grid.mesh)), 0u);
}

void TestSubMeshCachedDraw::switchOffUsesPerFramePath()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));

	Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	const std::vector<unsigned> indexCounts = IndexRebuildCounts(sub);

	Render(h, sub, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(IndexRebuildCounts(sub), indexCounts);
}

QTEST_MAIN(TestSubMeshCachedDraw)
#include "TestSubMeshCachedDraw.moc"
