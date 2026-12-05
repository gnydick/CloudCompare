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
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccMeshGLCacheRelease.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>
#include <ccSubMesh.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QImage>
#include <QObject>
#include <QOpenGLContext>
#include <QTest>

// System
#include <cstddef>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::ApplyModeToBoth;
	using CachedDrawTestHelpers::IndexRebuildCounts;
	using CachedDrawTestHelpers::Render;
	using CachedDrawTestHelpers::Total;
	using CachedDrawTestHelpers::VertexRebuildCounts;

	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;

	//! Two full chunks of the per-frame path and a ragged last chunk (as in TestSubMeshCachedDraw)
	constexpr unsigned TriangleCount = 65536 * 2 + 5;

	//! The rebuild counts that one more build of each built slot gives
	std::vector<unsigned> OneMoreBuild(const std::vector<unsigned>& counts)
	{
		std::vector<unsigned> next = counts;
		for (unsigned& count : next)
		{
			if (count != 0)
			{
				++count;
			}
		}
		return next;
	}

	//! True when every slot of the index cache of the mesh holds no entry
	bool IndexCacheEmpty(ccGenericMesh& mesh)
	{
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
		{
			if (mesh.indexCache().slot(static_cast<Kind>(k)).entryCount() != 0)
			{
				return false;
			}
		}
		return true;
	}

	//! True when every slot of the vertex cache that the mesh draws from holds no entry
	bool VertexCacheEmpty(ccGenericMesh& mesh)
	{
		ccMeshVertexCache* vertexCache = mesh.vertexCacheForDraw();
		if (!vertexCache)
		{
			return true;
		}
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
		{
			if (vertexCache->slot(static_cast<Kind>(k)).entryCount() != 0)
			{
				return false;
			}
		}
		return true;
	}

	//! Gives the mesh of a grid to the caller (for a tree), with its sub-mesh
	/** A mesh deletes its sub-meshes with it (#219): the grid must not delete the sub-mesh a second time.
	 **/
	ccMesh* ReleaseMeshWithItsSubMesh(MeshFixtures::Grid& grid)
	{
		(void)grid.sub.release();
		return grid.mesh.release();
	}
} // namespace

//! The release of the GPU caches of every mesh under an entity (the "Refresh GPU cache" command)
class TestMeshGLCacheRelease : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void releasesEveryMeshOfTheTree();
	void releaseWalkCountsMeshesAndReleasesClouds();
	void treeWithNoMeshIsUnchanged();
	void nullRootDoesNothing();
};

void TestMeshGLCacheRelease::init()
{
	ccGenericMesh::SetGLCacheEnabled(false);
}

void TestMeshGLCacheRelease::cleanup()
{
	ccGenericMesh::SetGLCacheEnabled(false);
}

void TestMeshGLCacheRelease::releasesEveryMeshOfTheTree()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// root -> mesh 1 -> sub-mesh of mesh 1; root -> group -> mesh 2
	MeshFixtures::Grid grid1;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid1));
	MeshFixtures::Grid grid2;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid2));
	QVERIFY(ApplyModeToBoth(grid1, *grid1.sub, h.context(), Mode::RGB));
	QVERIFY(applyMode(*grid2.mesh, h.context(), Mode::RGB));
	grid2.mesh->setName(QString()); // no PNG file

	// the tree owns the entities (as the DB tree of the application does)
	ccHObject  root("root");
	ccMesh*    mesh1 = grid1.mesh.release();
	ccSubMesh* sub   = grid1.sub.release();
	ccMesh*    mesh2 = ReleaseMeshWithItsSubMesh(grid2);
	ccHObject* group = new ccHObject("group");
	QVERIFY(root.addChild(mesh1));
	QVERIFY(mesh1->addChild(sub));
	QVERIFY(root.addChild(group));
	QVERIFY(group->addChild(mesh2));
	QCOMPARE(sub->getAssociatedMesh(), mesh1);

	// the per-frame pictures
	const QImage ref1   = Render(h, *mesh1, false);
	const QImage refSub = Render(h, *sub, false);
	const QImage ref2   = Render(h, *mesh2, false);
	QCOMPARE(mesh1->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(sub->lastDrawPath(), DrawPath::PerFrameShader);
	QCOMPARE(mesh2->lastDrawPath(), DrawPath::PerFrameShader);
	QVERIFY(GLTestHarness::DrawnFraction(ref1) > 0.5);
	QVERIFY(GLTestHarness::DrawnFraction(refSub) > 0.05);
	QVERIFY(GLTestHarness::DrawnFraction(ref2) > 0.5);

	// each mesh drawn once on the cached path
	QVERIFY(Render(h, *mesh1, true) == ref1);
	QCOMPARE(mesh1->lastDrawPath(), DrawPath::Cached);
	QVERIFY(Render(h, *sub, true) == refSub);
	QCOMPARE(sub->lastDrawPath(), DrawPath::Cached);
	QVERIFY(Render(h, *mesh2, true) == ref2);
	QCOMPARE(mesh2->lastDrawPath(), DrawPath::Cached);

	const std::vector<unsigned> index1   = IndexRebuildCounts(*mesh1);
	const std::vector<unsigned> indexSub = IndexRebuildCounts(*sub);
	const std::vector<unsigned> vertex1  = VertexRebuildCounts(*mesh1);
	const std::vector<unsigned> index2   = IndexRebuildCounts(*mesh2);
	const std::vector<unsigned> vertex2  = VertexRebuildCounts(*mesh2);
	QCOMPARE(Total(index1), 1u);
	QCOMPARE(Total(indexSub), 1u);
	QCOMPARE(Total(vertex1), 2u); // positions and colors, shared by the sub-mesh
	QCOMPARE(Total(index2), 1u);
	QCOMPARE(Total(vertex2), 2u);
	QVERIFY(!IndexCacheEmpty(*mesh1));
	QVERIFY(!IndexCacheEmpty(*sub));
	QVERIFY(!VertexCacheEmpty(*mesh1));
	QVERIFY(!IndexCacheEmpty(*mesh2));
	QVERIFY(!VertexCacheEmpty(*mesh2));

	// the release needs no current context, and makes none current (Qt frees the buffers when the context is current again)
	h.doneCurrent();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);
	QCOMPARE(ccReleaseMeshGLCaches(&root), 3u);
	QVERIFY(QOpenGLContext::currentContext() == nullptr);

	// every cache slot of each mesh holds no entry
	QVERIFY(IndexCacheEmpty(*mesh1));
	QVERIFY(IndexCacheEmpty(*sub));
	QVERIFY(VertexCacheEmpty(*mesh1));
	QVERIFY(VertexCacheEmpty(*sub)); // the vertex cache of mesh 1
	QVERIFY(IndexCacheEmpty(*mesh2));
	QVERIFY(VertexCacheEmpty(*mesh2));
	// a release builds nothing
	QCOMPARE(IndexRebuildCounts(*mesh1), index1);
	QCOMPARE(VertexRebuildCounts(*mesh2), vertex2);

	// the next draw builds each needed slot once, and gives the per-frame picture
	QVERIFY(Render(h, *mesh1, true) == ref1);
	QCOMPARE(mesh1->lastDrawPath(), DrawPath::Cached);
	QVERIFY(Render(h, *sub, true) == refSub);
	QCOMPARE(sub->lastDrawPath(), DrawPath::Cached);
	QVERIFY(Render(h, *mesh2, true) == ref2);
	QCOMPARE(mesh2->lastDrawPath(), DrawPath::Cached);
	QCOMPARE(IndexRebuildCounts(*mesh1), OneMoreBuild(index1));
	QCOMPARE(IndexRebuildCounts(*sub), OneMoreBuild(indexSub));
	QCOMPARE(VertexRebuildCounts(*mesh1), OneMoreBuild(vertex1));
	QCOMPARE(IndexRebuildCounts(*mesh2), OneMoreBuild(index2));
	QCOMPARE(VertexRebuildCounts(*mesh2), OneMoreBuild(vertex2));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

void TestMeshGLCacheRelease::releaseWalkCountsMeshesAndReleasesClouds()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// root -> mesh 1; root -> group -> mesh 2; root -> group -> cloud
	MeshFixtures::Grid grid1;
	QVERIFY(MeshFixtures::MakeGrid(10, grid1));
	MeshFixtures::Grid grid2;
	QVERIFY(MeshFixtures::MakeGrid(10, grid2));
	ccHObject     root("root");
	ccHObject*    group = new ccHObject("group");
	ccPointCloud* cloud = new ccPointCloud(QString()); // no name: no PNG file
	QVERIFY(cloud->reserve(1000));
	for (unsigned i = 0; i < 1000; ++i)
	{
		cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i % 37), static_cast<PointCoordinateType>(i / 37), 0));
	}
	QVERIFY(root.addChild(ReleaseMeshWithItsSubMesh(grid1)));
	QVERIFY(root.addChild(group));
	QVERIFY(group->addChild(ReleaseMeshWithItsSubMesh(grid2)));
	QVERIFY(group->addChild(cloud));

	// the cloud draws from its cache (the switch of the cloud caches is on by default)
	QVERIFY(ccPointCloud::IsGLCacheEnabled());
	QVERIFY(!RenderWithViewRule(h, *cloud).isNull());
	QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(cloud->glCache().rebuildCount(ccCloudBufferKind::Position), 1u);
	QCOMPARE(cloud->glCache().entryCount(ccCloudBufferKind::Position), std::size_t(1000));

	// the walk counts the meshes only, and releases the cloud cache with no current context
	h.doneCurrent();
	QCOMPARE(ccReleaseMeshGLCaches(&root), 2u);
	QCOMPARE(cloud->glCache().entryCount(ccCloudBufferKind::Position), std::size_t(0));

	// the next draw builds the positions again
	QVERIFY(!RenderWithViewRule(h, *cloud).isNull());
	QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(cloud->glCache().rebuildCount(ccCloudBufferKind::Position), 2u);
}

void TestMeshGLCacheRelease::treeWithNoMeshIsUnchanged()
{
	ccHObject     root("root");
	ccPointCloud* cloud = new ccPointCloud("cloud");
	QVERIFY(cloud->reserve(1));
	cloud->addPoint(CCVector3(1, 2, 3));
	ccHObject* group = new ccHObject("group");
	QVERIFY(root.addChild(group));
	QVERIFY(group->addChild(cloud));

	QCOMPARE(ccReleaseMeshGLCaches(&root), 0u);
	QCOMPARE(root.getChildrenNumber(), 1u);
	QCOMPARE(group->getChildrenNumber(), 1u);
	QCOMPARE(cloud->size(), 1u);
}

void TestMeshGLCacheRelease::nullRootDoesNothing()
{
	QCOMPARE(ccReleaseMeshGLCaches(nullptr), 0u);
}

QTEST_MAIN(TestMeshGLCacheRelease)
#include "TestMeshGLCacheRelease.moc"
