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
#include <ccGLCacheList.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>
#include <ccSubMesh.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"
#include "ReleaseCommandLookAlike.h"
#include "TestControl.h"

// Qt
#include <QImage>
#include <QObject>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QTest>

// System
#include <cstddef>
#include <cstdint>
#include <optional>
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

	//! Look-alike of a GPU store class with a fault: its release leaves its GPU buffer
	//! (TestMeshGLCacheReleaseKeptBufferControl). The release of the list does not free that buffer
	/** A class that holds a buffer slot and has no place in the list does not compile since #273 (the tests
	    TestSlotSeat...Refused): the fault that is left to a store class is a release that does not release. **/
	class StoreThatKeepsItsBuffer
	{
	  public:
		explicit StoreThatKeepsItsBuffer(ccGLCacheList::Seat seat)
		    : m_slot(seat)
		{
		}
		virtual ~StoreThatKeepsItsBuffer() = default;

		//! Builds the buffer of the store (the context is current)
		bool build(QOpenGLFunctions_2_1* gl)
		{
			const float values[3] = {1.0f, 2.0f, 3.0f};
			return m_slot.upload(gl, QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, values, sizeof(values), 3, ccGLBufferSlot::Stamps{}) == ccGLBufferSlot::Result::Ok;
		}

	  protected:
		void releaseListed()
		{
			// the fault: the slot is not released
		}
		std::size_t listedBytes() const
		{
			return m_slot.byteCount();
		}
		ccGLCacheList::Owner listedOwner() const
		{
			return ccGLCacheList::Owner();
		}

	  private:
		ccGLBufferSlot m_slot;
	};
} // namespace

//! The release of every GPU cache of the process (ccGLCacheList::ReleaseAll, the "Refresh GPU cache" command)
class TestMeshGLCacheRelease : public QObject
{
	Q_OBJECT

  private slots:
	void init();
	void cleanup();

	void releasesEveryMeshOfTheTree();
	void releasesMeshesAndCloudsInNoTree();
	void eachCacheObjectIsInTheListWhileItExists();
};

void TestMeshGLCacheRelease::init()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
}

void TestMeshGLCacheRelease::cleanup()
{
	ccGLCacheTestAccess::SetMeshCacheEnabled(false);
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
	ccMesh*    mesh2 = grid2.mesh.release();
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
	// the caches of the tree are in the list: two of mesh 1 (vertices, indexes), one of the sub-mesh, two of mesh 2
	QVERIFY(ccGLCacheList::ReleaseAll() >= std::size_t(5));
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

void TestMeshGLCacheRelease::releasesMeshesAndCloudsInNoTree()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// a mesh and a cloud that no tree holds (a tool or the process keeps them)
	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(10, grid));
	QVERIFY(applyMode(*grid.mesh, h.context(), Mode::RGB));
	grid.mesh->setName(QString()); // no PNG file
	ccPointCloud cloud{QString()};
	QVERIFY(cloud.reserve(1000));
	for (unsigned i = 0; i < 1000; ++i)
	{
		cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(i % 37), static_cast<PointCoordinateType>(i / 37), 0));
	}

	// both draw from their caches (the switch of the cloud caches is on by default)
	QVERIFY(!Render(h, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
	QVERIFY(!IndexCacheEmpty(*grid.mesh));
	QVERIFY(!VertexCacheEmpty(*grid.mesh));
	QVERIFY(ccPointCloud::IsGLCacheEnabled());
	QVERIFY(!RenderWithViewRule(h, cloud).isNull());
	QCOMPARE(cloud.lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(cloud.glCache().rebuildCount(ccCloudBufferKind::Position), 1u);
	QCOMPARE(cloud.glCache().entryCount(ccCloudBufferKind::Position), std::size_t(1000));

	// the release reaches both, with no current context
	h.doneCurrent();
	const bool missesTheMesh  = TestControl::Is("release-misses-the-mesh");
	const bool missesTheCloud = TestControl::Is("release-misses-the-cloud");
	if (missesTheMesh || missesTheCloud)
	{
		// controls (TestMeshGLCacheReleaseMissedMeshControl, ...MissedCloudControl): the release of before #33, which
		// walks a tree. The tree holds one of the two objects; the other one is in no tree, and keeps its GPU data
		ccHObject tree("tree of the control");
		ccHObject* inTheTree = missesTheMesh ? static_cast<ccHObject*>(&cloud) : grid.mesh.get();
		QVERIFY(tree.addChild(inTheTree, ccHObject::DP_NONE));
		ReleaseCommandLookAlike::ReleaseCachesOfTree(tree);
		tree.detachChild(inTheTree);
	}
	else
	{
		ccGLCacheList::ReleaseAll();
	}
	QVERIFY2(IndexCacheEmpty(*grid.mesh) && VertexCacheEmpty(*grid.mesh), "the mesh in no tree keeps GPU data after the release");
	QVERIFY2(cloud.glCache().entryCount(ccCloudBufferKind::Position) == 0, "the cloud in no tree keeps GPU data after the release");

	// the next draw builds the positions of the cloud again
	QVERIFY(!RenderWithViewRule(h, cloud).isNull());
	QCOMPARE(cloud.lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(cloud.glCache().rebuildCount(ccCloudBufferKind::Position), 2u);
}

void TestMeshGLCacheRelease::eachCacheObjectIsInTheListWhileItExists()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// every older store of this program is empty now: the byte count of the list starts at 0
	ccGLCacheList::ReleaseAll();
	QCOMPARE(ccGLCacheList::BytesHeld(), std::size_t(0));
	const std::size_t   countBefore = ccGLCacheList::Count();
	const std::uint64_t slotsBefore = ccGLBufferSlot::LiveBufferCount();
	{
		// control (TestMeshGLCacheReleaseKeptBufferControl): one more store with a built buffer, of a class whose
		// release leaves its buffer. Made before the count of the list is read: the counts below do not see it
		std::optional<ccGLCacheList::Listed<StoreThatKeepsItsBuffer>> keeper;
		if (TestControl::Is("store-keeps-its-buffer"))
		{
			keeper.emplace();
			QVERIFY(keeper->build(h.gl()));
		}
		const std::size_t before = ccGLCacheList::Count();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(10, grid));
		QVERIFY(ApplyModeToBoth(grid, *grid.sub, h.context(), Mode::RGB));
		ccPointCloud cloud{QString()};
		QVERIFY(cloud.reserve(10));
		for (unsigned i = 0; i < 10; ++i)
		{
			cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(i), 0, 0));
		}

		// a draw of the mesh makes its two cache objects (vertices, indexes); a draw of the sub-mesh makes its index cache;
		// a draw of the cloud makes its cache. The vertices of the grid are a cloud too: it is hidden, it makes none
		grid.cloud->setVisible(false);
		QVERIFY(!Render(h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(ccGLCacheList::Count(), before + 2);
		QVERIFY(!Render(h, *grid.sub, true).isNull());
		QCOMPARE(grid.sub->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(ccGLCacheList::Count(), before + 3);
		QVERIFY(!RenderWithViewRule(h, cloud).isNull());
		QCOMPARE(cloud.lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QCOMPARE(ccGLCacheList::Count(), before + 4);
		// positive control of the counts below: the caches hold GPU buffers now, and the list reports their bytes
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsBefore);
		QVERIFY(ccGLCacheList::BytesHeld() > 0);

		// a release empties the caches; they stay in the list
		ccGLCacheList::ReleaseAll();
		QCOMPARE(ccGLCacheList::Count(), before + 4);
		// each store that exists is in the list, and its release frees its buffers: the release of the list leaves no
		// GPU buffer of a store. The count is the one of the buffer slots of the process, not the one of the list
		const std::uint64_t left = ccGLBufferSlot::LiveBufferCount() - slotsBefore;
		QVERIFY2(left == 0, qPrintable(QString("the release of the list left %1 GPU buffer(s) in the stores").arg(left)));
		// and the list reports no byte
		QCOMPARE(ccGLCacheList::BytesHeld(), std::size_t(0));
	}
	// the objects are gone, and their caches with them
	QCOMPARE(ccGLCacheList::Count(), countBefore);
}

QTEST_MAIN(TestMeshGLCacheRelease)
#include "TestMeshGLCacheRelease.moc"
