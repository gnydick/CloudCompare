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
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccGenericMesh.h>
#include <ccMaterial.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccMeshBufferFill.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>
#include <ccSubMesh.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "StubDisplay.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::ApplyModeToBoth;
	using CachedDrawTestHelpers::ApplySFShape;
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::GlBeginTriangles;
	using CachedDrawTestHelpers::ReleaseAndRedraw;
	using CachedDrawTestHelpers::IndexRebuildCounts;
	using CachedDrawTestHelpers::IsExpanded;
	using CachedDrawTestHelpers::LitSplitCheck;
	using CachedDrawTestHelpers::Render;
	using CachedDrawTestHelpers::KeptIndexKind;
	using CachedDrawTestHelpers::SFShape;
	using CachedDrawTestHelpers::ShowLikeParent;
	using CachedDrawTestHelpers::Total;
	using CachedDrawTestHelpers::VertexRebuildCounts;
	using MeshFixtures::SFHiding;

	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;
	using Layout   = ccMeshBufferFill::Layout;

	//! Two full chunks of the per-frame path and a ragged last chunk (as in TestMeshCachedDraw).
	//! The count is 1 above a multiple of 3: the last triangle of the mesh is in the sub-mesh of the fixture.
	constexpr unsigned TriangleCount = 65536 * 2 + 5;

	//! Smallest fraction of the image that a draw of the sub-mesh must cover (it holds a third of the triangles)
	constexpr double MinSubMeshFraction = 0.05;

	//! A second sub-mesh of the grid: the triangles 1, 4, 7...
	std::unique_ptr<ccSubMesh> MakeSecondSubMesh(ccMesh& parent)
	{
		std::unique_ptr<ccSubMesh> sub = std::make_unique<ccSubMesh>(parent);
		for (unsigned t = 1; t < parent.size(); t += 3)
		{
			if (!sub->addTriangleIndex(t))
			{
				return nullptr;
			}
		}
		return sub;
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
	void oneMaterialSubMeshOfMultiMaterialParentIsCached();
	void subMeshMaterialsR1();
	void slowSubMeshKeepsParentResident();
	void switchOffUsesPerFramePath();
	void hiddenSFSubMesh_data();
	void hiddenSFSubMesh();
	void hiddenVerticesSubMeshR1_data();
	void hiddenVerticesSubMeshR1();
	void refusedSubMeshDrawsUncached();
	void familyEvictedAsOne();
};

void TestSubMeshCachedDraw::init()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
}

void TestSubMeshCachedDraw::cleanup()
{
	ccGLProcessMemoryResidency().budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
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
		// a sub-mesh with no mesh does not exist (#213, TestSubMeshParent)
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
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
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

namespace
{
	//! Gives the parent of a grid two plain materials of distinct colours (no texture), all its triangles on the first one
	/** \return false when an allocation fails **/
	bool SetTwoPlainMaterials(MeshFixtures::Grid& grid)
	{
		auto               materials = std::make_shared<ccMaterialSet>("TestSubMeshCachedDraw.materials");
		ccMaterial::Shared first(new ccMaterial("first"));
		ccMaterial::Shared second(new ccMaterial("second"));
		first->setDiffuse(ccColor::Rgbaf(0.8f, 0.2f, 0.1f, 1.0f));
		second->setDiffuse(ccColor::Rgbaf(0.1f, 0.5f, 0.9f, 1.0f));
		if (materials->addMaterial(first) != 0 || materials->addMaterial(second) != 1)
		{
			return false;
		}
		grid.mesh->setMaterialSet(materials);
		return grid.mesh->hasMaterials();
	}

	//! The glBegin picture of a mesh or sub-mesh (CC_NO_SHADER, no cache), in the view rule
	QImage GlBeginPicture(GLTestHarness& h, ccGenericMesh& mesh)
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
		h.context().drawingFlags |= CC_NO_SHADER;
		const QImage image = RenderWithViewRule(h, mesh);
		h.context().drawingFlags &= ~CC_NO_SHADER;
		return image;
	}
} // namespace

//! A sub-mesh whose triangles all have one material, of a parent with two: the cached path, one run (#9)
void TestSubMeshCachedDraw::oneMaterialSubMeshOfMultiMaterialParentIsCached()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	// the per-triangle material indexes (all 0), and the materials shown
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::Texture));
	QVERIFY(SetTwoPlainMaterials(grid));
	// triangle 1 is not in the sub-mesh (every third triangle): the parent has two materials, the sub-mesh one
	QVERIFY(sub.getTriGlobalIndex(1) != 1u);
	grid.mesh->setTriangleMtlIndex(1, 1);
	QVERIFY(!grid.mesh->hasUniqueMaterial());
	// ccSubMesh::hasUniqueMaterial gives the parent's answer: the flags say "several materials" for the sub-mesh too
	QVERIFY(!sub.hasUniqueMaterial());
	for (unsigned l = 0; l < sub.size(); ++l)
	{
		QCOMPARE(sub.getTriangleMtlIndex(l), 0);
	}

	const QImage ref = GlBeginPicture(h, sub);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > MinSubMeshFraction);

	ccGLDrawStats stats;
	h.context().drawStats = &stats;
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	const QImage img      = RenderWithViewRule(h, sub);
	h.context().drawStats = nullptr;
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(stats.meshRuns, std::uint64_t(1));
	const int differing = DifferingPixels(img, ref);
	QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(ref.width() * ref.height())));

	// T3: after a release and a rebuild
	QVERIFY(ReleaseAndRedraw(h, sub) == img);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
}

//! R1: a sub-mesh with two materials in its own triangles draws from the cache as glBegin does (#9)
void TestSubMeshCachedDraw::subMeshMaterialsR1()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::Texture));
	QVERIFY(SetTwoPlainMaterials(grid));
	// the second material on the second half of the sub-mesh's triangles
	for (unsigned l = sub.size() / 2; l < sub.size(); ++l)
	{
		grid.mesh->setTriangleMtlIndex(sub.getTriGlobalIndex(l), 1);
	}
	QVERIFY(sub.materialsShown());
	QVERIFY(!sub.hasUniqueMaterial());

	const QImage ref = GlBeginPicture(h, sub);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > MinSubMeshFraction);

	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	const QImage img = RenderWithViewRule(h, sub);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	const int differing = DifferingPixels(img, ref);
	QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(ref.width() * ref.height())));

	// T3: after a release and a rebuild
	QVERIFY(ReleaseAndRedraw(h, sub) == img);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
}

//! A family with one slow member (#112 Task 8 fix round 2): the sub-mesh draws with CC_NO_SHADER (the glBegin path; several
//! materials no longer make a slow member, #9), the parent on the cached path. Over 10 paints the parent builds its buffers once, and the
//! slow sub-mesh holds no byte; the sub-mesh draws first in each paint (it would release before the parent draws)
void TestSubMeshCachedDraw::slowSubMeshKeepsParentResident()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::Texture));
	// the slow member: each draw of the sub-mesh has CC_NO_SHADER (the cache refused, the glBegin path)
	const auto renderSlowSub = [&]()
	{
		h.context().drawingFlags |= CC_NO_SHADER;
		Render(h, sub, true);
		h.context().drawingFlags &= ~CC_NO_SHADER;
	};

	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
	residency.beginFrame();
	Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached); // positive control: the parent is on the cached path
	renderSlowSub();
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback); // positive control: the sub-mesh is not
	const unsigned parentBuilds = Total(VertexRebuildCounts(*grid.mesh)) + Total(IndexRebuildCounts(*grid.mesh));
	QVERIFY(parentBuilds > 0u);
	const std::uint64_t parentBytes = residency.bytesOf(grid.mesh->glResidencyKey());
	QVERIFY(parentBytes > 0);

	for (int paint = 0; paint < 10; ++paint)
	{
		residency.beginFrame();
		renderSlowSub();
		QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
		QCOMPARE(sub.indexCache().reservedBytes(), std::uint64_t(0));
		Render(h, *grid.mesh, true);
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	}
	QCOMPARE(Total(VertexRebuildCounts(*grid.mesh)) + Total(IndexRebuildCounts(*grid.mesh)), parentBuilds);
	QCOMPARE(residency.bytesOf(grid.mesh->glResidencyKey()), parentBytes);
	QCOMPARE(Total(IndexRebuildCounts(sub)), 0u);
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

void TestSubMeshCachedDraw::hiddenSFSubMesh_data()
{
	QTest::addColumn<SFShape>("shape");
	QTest::addColumn<bool>("parentShowsRGB");

	QTest::newRow("indexed") << SFShape::Indexed << false;
	QTest::newRow("expanded (tri normals)") << SFShape::Expanded << false;
	QTest::newRow("parent shows RGB, sub-mesh shows the SF") << SFShape::Indexed << true;
}

void TestSubMeshCachedDraw::hiddenSFSubMesh()
{
	QFETCH(SFShape, shape);
	QFETCH(bool, parentShowsRGB);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::HideSFValues(grid, SFHiding::BelowStart));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplySFShape(*grid.mesh, h.context(), shape));
	ShowLikeParent(sub, *grid.mesh);
	if (parentShowsRGB)
	{
		grid.mesh->showSF(false);
		grid.mesh->showColors(true);
	}
	QCOMPARE(sub.cacheLayout(), IsExpanded(shape) ? Layout::Expanded : Layout::Indexed);

	// the references: the cache switched off
	const QImage subRef = Render(h, sub, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
	const double drawn = GLTestHarness::DrawnFraction(subRef);
	QVERIFY2(drawn > MinSubMeshFraction / 2, qPrintable(QString::number(drawn)));
	const QImage parentRef = Render(h, *grid.mesh, false);
	QCOMPARE(grid.mesh->lastDrawPath(), parentShowsRGB ? DrawPath::PerFrameShader : DrawPath::Fallback);

	const QImage subImg = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	// the glBegin path lights a mesh another way than the shader: a lit image takes the split check (below)
	const bool litSplit = IsExpanded(shape);
	if (!litSplit)
	{
		const int differing = DifferingPixels(subImg, subRef);
		QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(subRef.width() * subRef.height())));
	}
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// the sub-mesh filters its own triangles, in its own index cache
	QCOMPARE(sub.indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 1u);
	QVERIFY(sub.indexCache().keptTriangleCount() != 0);
	QVERIFY(sub.indexCache().keptTriangleCount() < sub.size());
	QCOMPARE(grid.mesh->indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 0u);

	const QImage parentImg = Render(h, *grid.mesh, true);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	if (!litSplit)
	{
		QVERIFY(parentImg == parentRef);
	}

	// a second cached frame builds nothing and gives the same image
	const std::vector<unsigned> indexCounts  = IndexRebuildCounts(sub);
	const std::vector<unsigned> vertexCounts = VertexRebuildCounts(*grid.mesh);
	const QImage                again        = Render(h, sub, true);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexRebuildCounts(sub), indexCounts);
	QCOMPARE(VertexRebuildCounts(*grid.mesh), vertexCounts);
	QVERIFY(again == subImg);

	if (litSplit)
	{
		const auto    apply   = [&](ccMesh& kept) { return ApplySFShape(kept, h.context(), shape); };
		const QString failure = LitSplitCheck(h, subImg, subRef, sub, *grid.sf, apply);
		QVERIFY2(failure.isEmpty(), qPrintable(failure));
		const QString parentFailure = LitSplitCheck(h, parentImg, parentRef, *grid.mesh, *grid.sf, apply);
		QVERIFY2(parentFailure.isEmpty(), qPrintable("parent: " + parentFailure));
	}
}

void TestSubMeshCachedDraw::hiddenVerticesSubMeshR1_data()
{
	QTest::addColumn<SFShape>("shape");
	QTest::newRow("indexed") << SFShape::Indexed;
	QTest::newRow("expanded (tri normals, light off)") << SFShape::Expanded;
}

//! R1 (light off) for a sub-mesh with hidden vertices: cached, glBegin and cached after a release all equal (T1, T3, #7).
//! The sub-mesh filters its own triangles in its own index cache; the parent filters its own.
void TestSubMeshCachedDraw::hiddenVerticesSubMeshR1()
{
	QFETCH(SFShape, shape);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(MeshFixtures::HideSFValues(grid, SFHiding::None));
	QVERIFY(MeshFixtures::HideVertices(grid, 0.3));
	ccSubMesh&       sub = *grid.sub;
	CC_DRAW_CONTEXT& ctx = h.context();
	QVERIFY(ApplySFShape(*grid.mesh, ctx, shape));
	ctx.drawingFlags &= ~CC_LIGHT_ENABLED;
	ShowLikeParent(sub, *grid.mesh);
	QCOMPARE(sub.cacheLayout(), IsExpanded(shape) ? Layout::Expanded : Layout::Indexed);

	const auto glBegin = [&](ccHObject& entity)
	{
		ctx.drawingFlags |= CC_NO_SHADER;
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		const QImage image = RenderWithViewRule(h, entity);
		ctx.drawingFlags &= ~CC_NO_SHADER;
		return image;
	};
	const auto cached = [&](ccHObject& entity)
	{
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		return RenderWithViewRule(h, entity);
	};

	// the glBegin pictures
	const QImage subRef = glBegin(sub);
	QVERIFY(!subRef.isNull());
	QCOMPARE(sub.lastDrawPath(), DrawPath::Fallback);
	const double drawn = GLTestHarness::DrawnFraction(subRef);
	QVERIFY2(drawn > MinSubMeshFraction / 2, qPrintable(QString::number(drawn)));
	const QImage parentRef = glBegin(*grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Fallback);

	const QImage subImg = cached(sub);
	QVERIFY(!subImg.isNull());
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	const int differing = DifferingPixels(subImg, subRef);
	QVERIFY2(differing == 0, qPrintable(QString("%1 of %2 pixels differ").arg(differing).arg(subRef.width() * subRef.height())));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// the sub-mesh filters its own triangles, in its own index cache
	const ccGenericPointCloud::VisibilityTableType& visibility = std::as_const(*grid.cloud).getTheVisibilityArray();
	QCOMPARE(sub.indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 1u);
	QCOMPARE(sub.indexCache().keptTriangleCount(), GlBeginTriangles(sub, nullptr, &visibility).size());
	QVERIFY(sub.indexCache().keptTriangleCount() != 0);
	QVERIFY(sub.indexCache().keptTriangleCount() < sub.size());
	QCOMPARE(grid.mesh->indexCache().slot(KeptIndexKind(shape)).rebuildCount(), 0u);

	const QImage parentImg = cached(*grid.mesh);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(DifferingPixels(parentImg, parentRef), 0);
	QCOMPARE(grid.mesh->indexCache().keptTriangleCount(), GlBeginTriangles(*grid.mesh, nullptr, &visibility).size());

	// T3: after a release and a rebuild (the sub-mesh and its parent)
	const QImage again = ReleaseAndRedraw(h, sub);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(again == subImg);
}

void TestSubMeshCachedDraw::refusedSubMeshDrawsUncached()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	ccGLMemoryBudget&  budget = ccGLProcessMemoryResidency().budget();
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));
	QCOMPARE(sub.cacheLayout(), Layout::Indexed);

	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
	const QImage subRef = RenderWithViewRule(h, sub);
	QVERIFY(!subRef.isNull());
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(subRef) > MinSubMeshFraction);
	const QImage parentRef = RenderWithViewRule(h, *grid.mesh);
	QVERIFY(!parentRef.isNull());

	// the parent is resident: its vertex cache and its index cache
	const std::uint64_t base = budget.inUse();
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(RenderWithViewRule(h, *grid.mesh) == parentRef);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	const std::uint64_t parentBytes = grid.mesh->vertexCacheForDraw()->reservedBytes() + grid.mesh->indexCache().reservedBytes();
	QVERIFY(parentBytes > 0);

	// room for every buffer of the family but one byte: 3 indexes per triangle of the sub-mesh
	const std::uint64_t subBytes = 3ull * sub.size() * sizeof(unsigned);
	budget.setLimit(base + parentBytes + subBytes - 1);

	// the sub-mesh asks: the family (the parent and its sub-meshes) is one object, refused as one
	for (int frame = 0; frame < 3; ++frame)
	{
		ccGLProcessMemoryResidency().beginFrame();
		const QImage image = RenderWithViewRule(h, sub);
		QVERIFY(!image.isNull());
		QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
		if (image != subRef)
		{
			qWarning("%d of %d pixels differ", DifferingPixels(image, subRef), subRef.width() * subRef.height());
		}
		QVERIFY(image == subRef);
		// the family leaves together: no cache of it holds a byte, and the sub-mesh built nothing
		QCOMPARE(sub.indexCache().reservedBytes(), std::uint64_t(0));
		QCOMPARE(Total(IndexRebuildCounts(sub)), 0u);
		QCOMPARE(grid.mesh->vertexCacheForDraw()->reservedBytes(), std::uint64_t(0));
		QCOMPARE(grid.mesh->indexCache().reservedBytes(), std::uint64_t(0));
		QCOMPARE(budget.inUse(), base);

		// the parent stays out with it, and builds nothing
		const std::vector<unsigned> vertexCounts = VertexRebuildCounts(*grid.mesh);
		const std::vector<unsigned> indexCounts  = IndexRebuildCounts(*grid.mesh);
		QVERIFY(RenderWithViewRule(h, *grid.mesh) == parentRef);
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		QCOMPARE(VertexRebuildCounts(*grid.mesh), vertexCounts);
		QCOMPARE(IndexRebuildCounts(*grid.mesh), indexCounts);
		QCOMPARE(budget.inUse(), base);
	}
	QVERIFY(!sub.indexCache().failed());

	// positive control: with the bytes of the whole family, both draw from the caches, with the same images
	budget.setLimit(base + parentBytes + subBytes);
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(RenderWithViewRule(h, sub) == subRef);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(RenderWithViewRule(h, *grid.mesh) == parentRef);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(sub.indexCache().reservedBytes(), subBytes);
	QCOMPARE(budget.inUse(), budget.limit());
}

void TestSubMeshCachedDraw::familyEvictedAsOne()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// the display outlives the entities
	StubDisplay        display;
	ccGLMemoryBudget&  budget = ccGLProcessMemoryResidency().budget();
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	ccSubMesh& sub = *grid.sub;
	QVERIFY(ApplyModeToBoth(grid, sub, h.context(), Mode::RGB));

	// a cloud with its colors shown, in the display of the meshes, placed above the family
	constexpr unsigned                  CloudCount = 20000;
	const std::unique_ptr<ccPointCloud> cloud      = CloudFixtures::MakeCloud(CloudCount);
	QVERIFY(cloud);
	cloud->showColors(true);
	cloud->setDisplay(&display);
	grid.mesh->setDisplay_recursive(&display);
	sub.setDisplay(&display);
	h.context().display = &display;
	ccGLSetRankOrder({cloud.get(), grid.mesh.get()}, ccGLProcessMemoryResidency());

	// the family is resident: the parent's vertex and index caches, the sub-mesh's index cache
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
	const std::uint64_t base = budget.inUse();
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(!RenderWithViewRule(h, *grid.mesh).isNull());
	QVERIFY(!RenderWithViewRule(h, sub).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	const std::uint64_t familyBytes = budget.inUse() - base;
	QVERIFY(sub.indexCache().reservedBytes() > 0);
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), familyBytes);

	// the cloud asks for one byte more than the room: any one cache of the family would cover it
	const std::uint64_t cloudBytes = static_cast<std::uint64_t>(CloudCount) * (sizeof(CCVector3) + 4);
	budget.setLimit(base + familyBytes + cloudBytes - 1);
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(!RenderWithViewRule(h, *cloud).isNull());
	QCOMPARE(cloud->glCache().byteCount(), std::size_t(0));
	// every holder of the family is named
	int named = 0;
	for (const ccGLMemoryResidency::HolderInfo& row : ccGLProcessMemoryResidency().snapshot())
	{
		if (row.key == grid.mesh->glResidencyKey())
		{
			QVERIFY(row.evictRequested);
			++named;
		}
	}
	QCOMPARE(named, 3);
	// the end of the paint: the whole family gives back its bytes
	ccGLProcessMemoryResidency().releaseRequested();
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), std::uint64_t(0));
	QCOMPARE(budget.inUse(), base);

	// the next frame: the cloud builds; the family stays out
	ccGLProcessMemoryResidency().beginFrame();
	QVERIFY(!RenderWithViewRule(h, *cloud).isNull());
	QCOMPARE(static_cast<std::uint64_t>(cloud->glCache().byteCount()), cloudBytes);
	QVERIFY(!RenderWithViewRule(h, sub).isNull());
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(ccGLProcessMemoryResidency().bytesOf(grid.mesh->glResidencyKey()), std::uint64_t(0));
	QVERIFY(budget.inUse() <= budget.limit());

	h.context().display = nullptr;
	cloud->setDisplay(nullptr);
	sub.setDisplay(nullptr);
}

QTEST_MAIN(TestSubMeshCachedDraw)
#include "TestSubMeshCachedDraw.moc"
