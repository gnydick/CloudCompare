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
#include <ccGenericGLDisplay.h>
#include <ccGenericMesh.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccSubMesh.h>

// Local
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QObject>
#include <QOpenGLContext>
#include <QTest>

// System
#include <cstddef>
#include <memory>

namespace
{
	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;

	//! A few rows of the grid; 1 above a multiple of 3, so the sub-mesh of the fixture holds the last triangle
	constexpr unsigned TriangleCount = 3001;

	//! Smallest fraction of the image that a draw of the sub-mesh must cover (it holds a third of the triangles)
	constexpr double MinSubMeshFraction = 0.05;

	//! A display that does nothing: a mesh only compares its address
	class StubDisplay : public ccGenericGLDisplay
	{
	  public:
		QSize getScreenSize() const override
		{
			return {};
		}
		void redraw(bool, bool) override
		{
		}
		void toBeRefreshed() override
		{
		}
		void refresh(bool) override
		{
		}
		void invalidateViewport() override
		{
		}
		void deprecate3DLayer() override
		{
		}
		QFont getTextDisplayFont() const override
		{
			return {};
		}
		QFont getLabelDisplayFont() const override
		{
			return {};
		}
		void displayText(QString, int, int, unsigned char, float, const ccColor::Rgba*, const QFont*) override
		{
		}
		void display3DLabel(const QString&, const CCVector3&, const ccColor::Rgba*, const QFont&) override
		{
		}
		void getGLCameraParameters(ccGLCameraParameters&) override
		{
		}
		QPointF toCenteredGLCoordinates(int, int) const override
		{
			return {};
		}
		QPointF toCornerGLCoordinates(int, int) const override
		{
			return {};
		}
		const ccViewportParameters& getViewportParameters() const override
		{
			return m_viewportParameters;
		}
		void setupProjectiveViewport(const ccGLMatrixd&, float, bool, bool, const QPointF&) override
		{
		}
		void aboutToBeRemoved(ccDrawableObject*) override
		{
		}

	  private:
		ccViewportParameters m_viewportParameters;
	};

	//! Sums over the buffers of one cache object
	struct CacheState
	{
		//! Sum of the entry counts: 0 when the cache object holds no buffer
		std::size_t entries = 0;
		//! Sum of the rebuild counts
		unsigned rebuilds = 0;
		//! Number of buffers that exist
		unsigned buffers = 0;

		bool operator==(const CacheState& other) const
		{
			return entries == other.entries && rebuilds == other.rebuilds && buffers == other.buffers;
		}
	};

	void Add(CacheState& state, const ccGLBufferSlot& slot)
	{
		state.entries  += slot.entryCount();
		state.rebuilds += slot.rebuildCount();
		state.buffers  += (slot.entryCount() != 0 ? 1u : 0u);
	}

	//! State of the index cache of a mesh or of a sub-mesh
	CacheState IndexState(ccGenericMesh& mesh)
	{
		CacheState state;
		for (unsigned k = static_cast<unsigned>(ccMeshVertexKindCount); k < static_cast<unsigned>(Kind::Count); ++k)
		{
			Add(state, mesh.indexCache().slot(static_cast<Kind>(k)));
		}
		return state;
	}

	//! State of the vertex cache of a mesh
	CacheState VertexState(ccMesh& mesh)
	{
		CacheState         state;
		ccMeshVertexCache* vertexCache = mesh.vertexCacheForDraw();
		for (unsigned k = 0; vertexCache && k < static_cast<unsigned>(ccMeshVertexKindCount); ++k)
		{
			Add(state, vertexCache->slot(static_cast<Kind>(k)));
		}
		return state;
	}

	//! Sets a display mode on the mesh, and shows the sub-mesh with the RGB colors
	bool Show(MeshFixtures::Grid& grid, GLTestHarness& h, Mode mode = Mode::RGB)
	{
		if (!applyMode(*grid.mesh, h.context(), mode))
		{
			return false;
		}
		grid.mesh->setName(QString()); // no PNG file
		grid.sub->setName(QString());
		grid.sub->setEnabled(true);
		grid.sub->setVisible(true);
		grid.sub->showColors(true);
		return true;
	}

	//! Draws one entity in the view of 'display' (the entity is drawn only when it is on that display)
	QImage Draw(GLTestHarness& h, ccHObject& entity, ccGenericGLDisplay* display, bool cacheEnabled = true)
	{
		h.context().display = display;
		ccGenericMesh::SetGLCacheEnabled(cacheEnabled);
		return h.render(entity);
	}

	//! GL name of a vertex buffer (0 when it does not exist). Leaves the binding at 0.
	GLuint VertexBufferId(GLTestHarness& h, ccGLBufferSlot& slot)
	{
		if (!slot.bind())
		{
			return 0;
		}
		const GLint id = h.arrayBufferBinding();
		h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
		return static_cast<GLuint>(id);
	}
} // namespace

//! Life of the GPU buffers of a mesh: display changes, share groups, deletion, application quit
class TestMeshBufferLife : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void setDisplayReleasesAndNextDrawRebuilds();
	void firstDisplayKeepsBuffers();
	void removeFromDisplayReleases();
	void subMeshReleaseKeepsParentVertexBuffers();
	void subMeshDrawsFromParentOnAnotherDisplay();
	void releaseClearsFailedMark();
	void drawInSecondShareGroupRebuilds();
	void secondViewInOneShareGroupRebuildsNothing();
	void deleteDrawnMeshWithNoCurrentContext();
	void deleteDrawnMeshAfterContextDestroyed();
	void quitReleaseKeepsPerMeshCaches();
};

void TestMeshBufferLife::init()
{
	ccGenericMesh::SetGLCacheEnabled(false);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
}

void TestMeshBufferLife::cleanup()
{
	ccGenericMesh::SetGLCacheEnabled(false);
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
}

void TestMeshBufferLife::setDisplayReleasesAndNextDrawRebuilds()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay        displayA;
	StubDisplay        displayB;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh& mesh = *grid.mesh;

	mesh.setDisplay(&displayA);
	const QImage ref = Draw(h, mesh, &displayA, false);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.5);

	QVERIFY(Draw(h, mesh, &displayA) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	ccMeshVertexCache* vertexCache = mesh.vertexCacheForDraw();
	QVERIFY(vertexCache);
	ccGLBufferSlot& triangles = mesh.indexCache().slot(Kind::TrianglesIndexed);
	ccGLBufferSlot& positions = vertexCache->slot(Kind::IdxPosition);
	ccGLBufferSlot& colors    = vertexCache->slot(Kind::IdxRGBA);
	QCOMPARE(triangles.rebuildCount(), 1u);
	QCOMPARE(positions.rebuildCount(), 1u);
	QCOMPARE(colors.rebuildCount(), 1u);
	const CacheState indexBuilt  = IndexState(mesh);
	const CacheState vertexBuilt = VertexState(mesh);
	QCOMPARE(indexBuilt.buffers, 1u);
	QCOMPARE(vertexBuilt.buffers, 2u);

	// the same display again: nothing is released
	mesh.setDisplay(&displayA);
	QVERIFY(IndexState(mesh) == indexBuilt);
	QVERIFY(VertexState(mesh) == vertexBuilt);

	// another display: every buffer of the mesh is released
	mesh.setDisplay(&displayB);
	QCOMPARE(mesh.getDisplay(), static_cast<ccGenericGLDisplay*>(&displayB));
	for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
	{
		const Kind kind = static_cast<Kind>(k);
		QCOMPARE(vertexCache->slot(kind).entryCount(), static_cast<std::size_t>(0));
		QCOMPARE(mesh.indexCache().slot(kind).entryCount(), static_cast<std::size_t>(0));
	}

	// the next draw builds them again
	QVERIFY(Draw(h, mesh, &displayB) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(triangles.rebuildCount(), 2u);
	QCOMPARE(positions.rebuildCount(), 2u);
	QCOMPARE(colors.rebuildCount(), 2u);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestMeshBufferLife::firstDisplayKeepsBuffers()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay        displayA;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh& mesh = *grid.mesh;

	// a mesh with no display (a static primitive, for example) is drawn
	QVERIFY(mesh.getDisplay() == nullptr);
	Draw(h, mesh, nullptr);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	const CacheState indexBuilt  = IndexState(mesh);
	const CacheState vertexBuilt = VertexState(mesh);
	QCOMPARE(indexBuilt.buffers, 1u);
	QCOMPARE(vertexBuilt.buffers, 2u);

	// its first display releases nothing: the rule is the one of the point cloud
	mesh.setDisplay(&displayA);
	QVERIFY(IndexState(mesh) == indexBuilt);
	QVERIFY(VertexState(mesh) == vertexBuilt);

	Draw(h, mesh, &displayA);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QVERIFY(IndexState(mesh) == indexBuilt);
	QVERIFY(VertexState(mesh) == vertexBuilt);
}

void TestMeshBufferLife::removeFromDisplayReleases()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay        displayA;
	StubDisplay        displayB;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh& mesh = *grid.mesh;

	mesh.setDisplay(&displayA);
	const QImage ref = Draw(h, mesh, &displayA, false);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.5);
	Draw(h, mesh, &displayA);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	const CacheState indexBuilt  = IndexState(mesh);
	const CacheState vertexBuilt = VertexState(mesh);
	QCOMPARE(indexBuilt.buffers, 1u);
	QCOMPARE(vertexBuilt.buffers, 2u);

	// a display that the mesh is not on: nothing is released
	mesh.removeFromDisplay(&displayB);
	QCOMPARE(mesh.getDisplay(), static_cast<ccGenericGLDisplay*>(&displayA));
	QVERIFY(IndexState(mesh) == indexBuilt);
	QVERIFY(VertexState(mesh) == vertexBuilt);

	// its own display: every buffer is released
	mesh.removeFromDisplay(&displayA);
	QVERIFY(mesh.getDisplay() == nullptr);
	QCOMPARE(IndexState(mesh).buffers, 0u);
	QCOMPARE(IndexState(mesh).entries, static_cast<std::size_t>(0));
	QCOMPARE(VertexState(mesh).buffers, 0u);
	QCOMPARE(VertexState(mesh).entries, static_cast<std::size_t>(0));

	// the next draw builds them again
	QVERIFY(Draw(h, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(mesh).rebuilds, 2u * indexBuilt.rebuilds);
	QCOMPARE(VertexState(mesh).rebuilds, 2u * vertexBuilt.rebuilds);
	QCOMPARE(IndexState(mesh).buffers, 1u);
	QCOMPARE(VertexState(mesh).buffers, 2u);
}

void TestMeshBufferLife::subMeshReleaseKeepsParentVertexBuffers()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay        displayA;
	StubDisplay        displayB;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh&    mesh = *grid.mesh;
	ccSubMesh& sub  = *grid.sub;

	mesh.setDisplay(&displayA);
	sub.setDisplay(&displayA);
	const QImage ref = Draw(h, mesh, &displayA, false);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.5);

	Draw(h, mesh, &displayA);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	Draw(h, sub, &displayA);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);

	const CacheState parentIndex  = IndexState(mesh);
	const CacheState parentVertex = VertexState(mesh);
	QCOMPARE(parentIndex.buffers, 1u);
	QCOMPARE(parentVertex.buffers, 2u);
	QCOMPARE(IndexState(sub).buffers, 1u);
	QCOMPARE(IndexState(sub).rebuilds, 1u);
	const GLuint positionId = VertexBufferId(h, mesh.vertexCacheForDraw()->slot(Kind::IdxPosition));
	QVERIFY(positionId != 0);

	// a display change of the sub-mesh releases its index buffer only
	sub.setDisplay(&displayB);
	QCOMPARE(IndexState(sub).buffers, 0u);
	QCOMPARE(IndexState(sub).entries, static_cast<std::size_t>(0));
	QVERIFY(VertexState(mesh) == parentVertex);
	QVERIFY(IndexState(mesh) == parentIndex);
	QVERIFY(h.gl()->glIsBuffer(positionId) == GL_TRUE);

	Draw(h, sub, &displayB);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(sub).rebuilds, 2u);
	QVERIFY(VertexState(mesh) == parentVertex);

	// the same for removeFromDisplay
	sub.removeFromDisplay(&displayB);
	QVERIFY(sub.getDisplay() == nullptr);
	QCOMPARE(IndexState(sub).buffers, 0u);
	QVERIFY(VertexState(mesh) == parentVertex);
	QVERIFY(IndexState(mesh) == parentIndex);

	Draw(h, sub, nullptr);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(sub).rebuilds, 3u);
	QVERIFY(VertexState(mesh) == parentVertex);

	// the deletion of the sub-mesh frees no buffer of the parent
	grid.sub.reset();
	QVERIFY(VertexState(mesh) == parentVertex);
	QVERIFY(IndexState(mesh) == parentIndex);
	QVERIFY(h.gl()->glIsBuffer(positionId) == GL_TRUE);
	QCOMPARE(VertexBufferId(h, mesh.vertexCacheForDraw()->slot(Kind::IdxPosition)), positionId);

	// the parent still draws from its buffers, and builds none
	QVERIFY(Draw(h, mesh, &displayA) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QVERIFY(VertexState(mesh) == parentVertex);
	QVERIFY(IndexState(mesh) == parentIndex);
}

void TestMeshBufferLife::subMeshDrawsFromParentOnAnotherDisplay()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay        displayA;
	StubDisplay        displayB;
	StubDisplay        displayC;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh&    mesh = *grid.mesh;
	ccSubMesh& sub  = *grid.sub;

	// the parent and the sub-mesh are on two displays
	mesh.setDisplay(&displayA);
	sub.setDisplay(&displayB);
	const QImage subRef = Draw(h, sub, &displayB, false);
	QCOMPARE(sub.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(subRef) > MinSubMeshFraction);

	QVERIFY(Draw(h, sub, &displayB) == subRef);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	Draw(h, mesh, &displayA);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);

	ccMeshVertexCache* vertexCache = mesh.vertexCacheForDraw();
	QVERIFY(vertexCache);
	QCOMPARE(sub.vertexCacheForDraw(), vertexCache);
	ccGLBufferSlot& positions = vertexCache->slot(Kind::IdxPosition);
	ccGLBufferSlot& colors    = vertexCache->slot(Kind::IdxRGBA);
	QCOMPARE(positions.rebuildCount(), 1u);
	QCOMPARE(colors.rebuildCount(), 1u);
	const CacheState subIndex = IndexState(sub);
	QCOMPARE(subIndex.buffers, 1u);
	QCOMPARE(subIndex.rebuilds, 1u);
	const GLuint oldPositionId = VertexBufferId(h, positions);
	QVERIFY(oldPositionId != 0);

	// the parent goes to a third display: its buffers are released, the index buffer of the sub-mesh stays
	mesh.setDisplay(&displayC);
	QCOMPARE(VertexState(mesh).buffers, 0u);
	QCOMPARE(VertexState(mesh).entries, static_cast<std::size_t>(0));
	QCOMPARE(IndexState(mesh).buffers, 0u);
	QVERIFY(IndexState(sub) == subIndex);
	QVERIFY(h.gl()->glIsBuffer(oldPositionId) == GL_FALSE);
	QCOMPARE(VertexBufferId(h, positions), static_cast<GLuint>(0));

	// the sub-mesh does not draw from the freed buffers: its draw builds the vertex buffers again
	QVERIFY(Draw(h, sub, &displayB) == subRef);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(positions.rebuildCount(), 2u);
	QCOMPARE(colors.rebuildCount(), 2u);
	QCOMPARE(positions.entryCount(), static_cast<std::size_t>(grid.cloud->size()));
	QVERIFY(IndexState(sub) == subIndex);
	QVERIFY(VertexBufferId(h, positions) != 0);
	// the draw of the sub-mesh built no index buffer of the parent
	QCOMPARE(IndexState(mesh).buffers, 0u);

	// the parent then draws on its display from the same vertex buffers
	Draw(h, mesh, &displayC);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(positions.rebuildCount(), 2u);
	QCOMPARE(colors.rebuildCount(), 2u);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestMeshBufferLife::releaseClearsFailedMark()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	StubDisplay        displayA;
	StubDisplay        displayB;
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh& mesh = *grid.mesh;
	mesh.setDisplay(&displayA);
	ccMeshVertexCache* vertexCache = mesh.vertexCacheForDraw();
	QVERIFY(vertexCache);

	// the mark of the index cache: the first build of a draw is the index buffer
	ccGLBufferTestHooks::failNextAllocation = true;
	Draw(h, mesh, &displayA);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation); // the failure was used
	QCOMPARE(mesh.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(mesh.indexCache().failed());
	QVERIFY(!vertexCache->failed());
	// no source changed: the mark stays, and the next draw tries nothing
	Draw(h, mesh, &displayA);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(mesh.indexCache().failed());
	QCOMPARE(IndexState(mesh).rebuilds, 0u);

	mesh.setDisplay(&displayB);
	QVERIFY(!mesh.indexCache().failed());
	Draw(h, mesh, &displayB);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(mesh).rebuilds, 1u);
	QCOMPARE(VertexState(mesh).rebuilds, 2u);

	// the mark of the vertex cache: the only buffer that the SF mode still needs is the SF color buffer
	QVERIFY(Show(grid, h, Mode::SF));
	ccGLBufferTestHooks::failNextAllocation = true;
	Draw(h, mesh, &displayB);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(vertexCache->failed());
	QVERIFY(!mesh.indexCache().failed());
	Draw(h, mesh, &displayB);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(vertexCache->failed());

	mesh.removeFromDisplay(&displayB);
	QVERIFY(!vertexCache->failed());
	Draw(h, mesh, nullptr);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(vertexCache->slot(Kind::IdxSFColor).rebuildCount(), 1u);
}

void TestMeshBufferLife::drawInSecondShareGroupRebuilds()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, *pair.first));
	ccMesh& mesh = *grid.mesh;

	const QImage ref = Draw(*pair.first, mesh, nullptr, false);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.5);
	QVERIFY(Draw(*pair.first, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	const CacheState indexBuilt  = IndexState(mesh);
	const CacheState vertexBuilt = VertexState(mesh);
	QCOMPARE(indexBuilt.rebuilds, 1u);
	QCOMPARE(vertexBuilt.rebuilds, 2u);

	// The first context stays alive, so the buffers of the mesh still exist in its share group.
	// The process statics of qCC_db (programs, per-frame buffers) are released here, in their group:
	// the draw in the second group creates them again there.
	ccGenericMesh::ReleaseOpenGLRessources();
	QOpenGLContext* firstContext = pair.first->context().qGLContext;
	QVERIFY(firstContext);

	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	QOpenGLContext* secondContext = pair.second->context().qGLContext;
	QVERIFY(secondContext);
	QVERIFY(secondContext->shareGroup() != firstContext->shareGroup());
	QCOMPARE(QOpenGLContext::currentContext(), secondContext);

	// the buffers belong to another share group: the draw builds each of them again, once
	QVERIFY(Show(grid, *pair.second));
	QVERIFY(Draw(*pair.second, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(mesh).rebuilds, 2u);
	QCOMPARE(VertexState(mesh).rebuilds, 4u);
	QCOMPARE(IndexState(mesh).buffers, 1u);
	QCOMPARE(VertexState(mesh).buffers, 2u);
	QCOMPARE(pair.second->arrayBufferBinding(), 0);
	QCOMPARE(pair.second->elementArrayBufferBinding(), 0);

	// a second frame in that group builds nothing
	QVERIFY(Draw(*pair.second, mesh, nullptr) == ref);
	QCOMPARE(IndexState(mesh).rebuilds, 2u);
	QCOMPARE(VertexState(mesh).rebuilds, 4u);

	// the mesh goes before the two harnesses (the second context is current)
	grid.sub.reset();
	grid.mesh.reset();
}

void TestMeshBufferLife::secondViewInOneShareGroupRebuildsNothing()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, *pair.first));
	ccMesh& mesh = *grid.mesh;

	const QImage ref = Draw(*pair.first, mesh, nullptr, false);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.5);
	QVERIFY(Draw(*pair.first, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	const CacheState indexBuilt  = IndexState(mesh);
	const CacheState vertexBuilt = VertexState(mesh);
	QCOMPARE(indexBuilt.rebuilds, 1u);
	QCOMPARE(vertexBuilt.rebuilds, 2u);

	if (!pair.createSecond(GLTestHarnessPair::Sharing::Shared))
		CC_GL_SKIP();
	QOpenGLContext* firstContext  = pair.first->context().qGLContext;
	QOpenGLContext* secondContext = pair.second->context().qGLContext;
	QVERIFY(secondContext != firstContext);
	QCOMPARE(secondContext->shareGroup(), firstContext->shareGroup());
	QCOMPARE(QOpenGLContext::currentContext(), secondContext);

	// a second view of the same share group draws from the same buffers
	QVERIFY(Show(grid, *pair.second));
	QVERIFY(Draw(*pair.second, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QVERIFY(IndexState(mesh) == indexBuilt);
	QVERIFY(VertexState(mesh) == vertexBuilt);
	QCOMPARE(pair.second->arrayBufferBinding(), 0);
	QCOMPARE(pair.second->elementArrayBufferBinding(), 0);

	// and back in the first view
	QVERIFY(Show(grid, *pair.first));
	QVERIFY(Draw(*pair.first, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	QVERIFY(IndexState(mesh) == indexBuilt);
	QVERIFY(VertexState(mesh) == vertexBuilt);

	grid.sub.reset();
	grid.mesh.reset();
}

void TestMeshBufferLife::deleteDrawnMeshWithNoCurrentContext()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));

	Draw(h, *grid.mesh, nullptr);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	Draw(h, *grid.sub, nullptr);
	QCOMPARE(grid.sub->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(*grid.mesh).buffers, 1u);
	QCOMPARE(IndexState(*grid.sub).buffers, 1u);
	QCOMPARE(VertexState(*grid.mesh).buffers, 2u);
	const GLuint positionId = VertexBufferId(h, grid.mesh->vertexCacheForDraw()->slot(Kind::IdxPosition));
	const GLuint colorId    = VertexBufferId(h, grid.mesh->vertexCacheForDraw()->slot(Kind::IdxRGBA));
	QVERIFY(positionId != 0);
	QVERIFY(colorId != 0);
	QVERIFY(h.gl()->glIsBuffer(positionId) == GL_TRUE);

	// no context is current: the destructors make none current
	h.doneCurrent();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);
	grid.sub.reset();
	grid.mesh.reset();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);

	// Qt frees the buffers when the context is current again
	h.makeCurrent();
	QVERIFY(h.gl()->glIsBuffer(positionId) == GL_FALSE);
	QVERIFY(h.gl()->glIsBuffer(colorId) == GL_FALSE);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// the context still draws
	MeshFixtures::Grid other;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, other));
	QVERIFY(Show(other, h));
	const QImage img = Draw(h, *other.mesh, nullptr);
	QCOMPARE(other.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(img) > 0.5);
}

void TestMeshBufferLife::deleteDrawnMeshAfterContextDestroyed()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, *pair.first));

	Draw(*pair.first, *grid.mesh, nullptr);
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	Draw(*pair.first, *grid.sub, nullptr);
	QCOMPARE(grid.sub->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexState(*grid.mesh).buffers, 1u);
	QCOMPARE(IndexState(*grid.sub).buffers, 1u);
	QCOMPARE(VertexState(*grid.mesh).buffers, 2u);

	// the context dies first (as for a static primitive at the end of the process)
	pair.first.reset();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);
	// the mesh still holds its buffer objects
	QCOMPARE(IndexState(*grid.mesh).buffers, 1u);
	QCOMPARE(VertexState(*grid.mesh).buffers, 2u);

	// a display change and the deletion need no context, and make none current
	StubDisplay displayA;
	StubDisplay displayB;
	grid.sub->setDisplay(&displayA);
	grid.sub->setDisplay(&displayB);
	QCOMPARE(IndexState(*grid.sub).buffers, 0u);
	QCOMPARE(VertexState(*grid.mesh).buffers, 2u);
	grid.sub.reset();
	grid.mesh.reset();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);

	// a new context draws a new mesh
	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	MeshFixtures::Grid other;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, other));
	QVERIFY(Show(other, *pair.second));
	const QImage img = Draw(*pair.second, *other.mesh, nullptr);
	QCOMPARE(other.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(GLTestHarness::DrawnFraction(img) > 0.5);
	QCOMPARE(pair.second->gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
	other.sub.reset();
	other.mesh.reset();
}

void TestMeshBufferLife::quitReleaseKeepsPerMeshCaches()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(Show(grid, h));
	ccMesh&    mesh = *grid.mesh;
	ccSubMesh& sub  = *grid.sub;

	const QImage ref = Draw(h, mesh, nullptr, false);
	QVERIFY(GLTestHarness::DrawnFraction(ref) > 0.5);
	QVERIFY(Draw(h, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	Draw(h, sub, nullptr);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	const CacheState meshIndex  = IndexState(mesh);
	const CacheState meshVertex = VertexState(mesh);
	const CacheState subIndex   = IndexState(sub);
	QCOMPARE(meshIndex.buffers, 1u);
	QCOMPARE(meshVertex.buffers, 2u);
	QCOMPARE(subIndex.buffers, 1u);
	const GLuint positionId = VertexBufferId(h, mesh.vertexCacheForDraw()->slot(Kind::IdxPosition));
	QVERIFY(positionId != 0);

	// the release of the application quit: the shared statics only
	h.makeCurrent();
	ccGenericMesh::ReleaseOpenGLRessources();
	QVERIFY(IndexState(mesh) == meshIndex);
	QVERIFY(VertexState(mesh) == meshVertex);
	QVERIFY(IndexState(sub) == subIndex);
	QVERIFY(h.gl()->glIsBuffer(positionId) == GL_TRUE);

	// the next draws build no buffer of a mesh
	QVERIFY(Draw(h, mesh, nullptr) == ref);
	QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
	Draw(h, sub, nullptr);
	QCOMPARE(sub.lastDrawPath(), DrawPath::Cached);
	QVERIFY(IndexState(mesh) == meshIndex);
	QVERIFY(VertexState(mesh) == meshVertex);
	QVERIFY(IndexState(sub) == subIndex);
}

QTEST_MAIN(TestMeshBufferLife)
#include "TestMeshBufferLife.moc"
