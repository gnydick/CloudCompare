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
#include <ccPointCloud.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "MeshFixtures.h"

// Qt
#include <QObject>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QTest>

// System
#include <cstdint>
#include <memory>

namespace
{
	using CachedDrawTestHelpers::Render;

	using DrawPath = ccGenericMesh::DrawPath;

	//! One full chunk of the per-frame mesh path and a ragged last chunk
	constexpr unsigned TriangleCount = 65536 + 5;

	//! Cloud of 'count' points with colors, shown with its RGB (a grid of 100 columns in the XY plane)
	std::unique_ptr<ccPointCloud> MakeColoredCloud(unsigned count)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString()); // no name: no PNG file
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable())
		{
			return nullptr;
		}
		for (unsigned i = 0; i < count; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i % 100), static_cast<PointCoordinateType>(i / 100), 0));
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), 200, 90));
		}
		cloud->showColors(true);
		return cloud;
	}

	//! Draws a colored cloud on the old path (the whole-cloud GPU cache is off), then destroys the cloud
	/** What stays in the context after it is the process statics of that path: the per-frame VBOs of ccPointCloud.
	    \return false when the cloud cannot be built or the draw gives no picture
	**/
	bool DrawCloudOnPerFramePath(GLTestHarness& h)
	{
		std::unique_ptr<ccPointCloud> cloud = MakeColoredCloud(1000);
		if (!cloud)
		{
			return false;
		}
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
		const QImage image = RenderWithViewRule(h, *cloud);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		return GLTestHarness::DrawnFraction(image) > 0.0;
	}

	//! Counts the buffer objects of a context at the moment Qt is about to destroy it
	/** QOpenGLContext::aboutToBeDestroyed is the last moment the context can be current. The count is taken on a
	    surface of this object, because the harness has released its own by then.
	**/
	class EndOfContextCount
	{
	  public:
		explicit EndOfContextCount(QOpenGLContext* context)
		{
			m_surface.setFormat(context->format());
			m_surface.create();
			// a direct connection: the slot runs inside the destruction, with the context still alive
			QObject::connect(context, &QOpenGLContext::aboutToBeDestroyed, &m_surface, [this, context]()
			                 {
				                 if (context->makeCurrent(&m_surface))
				                 {
					                 m_count = GLTestHarness::LiveBufferObjectCount();
					                 context->doneCurrent();
				                 }
				                 m_ran = true; }, Qt::DirectConnection);
		}

		//! Whether the context was destroyed
		bool ran() const
		{
			return m_ran;
		}
		//! The count at the end of the context (-1: the context could not be made current)
		int count() const
		{
			return m_count;
		}

	  private:
		QOffscreenSurface m_surface;
		bool              m_ran   = false;
		int               m_count = -1;
	};
} // namespace

//! The GL test harness leaves no GL buffer object of qCC_db in a context that ends (#179)
class TestGLHarnessTeardown : public QObject
{
	Q_OBJECT

  private slots:
	void cleanup();

	void bufferObjectCountFollowsEachBuffer();
	void bufferObjectCountNeedsACurrentContext();
	void noBufferObjectIsLeftWhenTheContextEnds();
	void unsharedSecondHarnessStartsWithNoStaticOfTheFirstGroup();
	void harnessEndFailsATestWhoseObjectOutlivesTheContext();
	void lastHarnessOfAShareGroupChecksTheGroup();
	void namedCallLetsTheContextEndBeforeATestObject();
};

void TestGLHarnessTeardown::cleanup()
{
	// a failed test can leave a cache off
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	ccGLCacheTestAccess::SetMeshCacheEnabled(true);
}

//! The counter of the other tests: it sees a buffer object from its first binding to its deletion
void TestGLHarnessTeardown::bufferObjectCountFollowsEachBuffer()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	QOpenGLFunctions_2_1* gl = h.gl();

	const int start = GLTestHarness::LiveBufferObjectCount();
	QVERIFY(start >= 0);

	GLuint ids[3] = {0, 0, 0};
	gl->glGenBuffers(3, ids);
	// a name is no buffer object before its first binding (glIsBuffer)
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);

	gl->glBindBuffer(GL_ARRAY_BUFFER, ids[0]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 1);
	gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ids[1]);
	gl->glBindBuffer(GL_ARRAY_BUFFER, ids[2]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 3);
	gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
	gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 3); // unbound buffers still exist

	gl->glDeleteBuffers(1, &ids[1]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 2);
	gl->glDeleteBuffers(1, &ids[0]);
	gl->glDeleteBuffers(1, &ids[2]);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);
	QCOMPARE(gl->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// a buffer object that a slot of qCC_db holds
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	{
		ccGLBufferSlot    slot;
		const float       values[3] = {1.0f, 2.0f, 3.0f};
		const std::size_t entries   = 3;
		QCOMPARE(slot.upload(gl, QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, values, sizeof(values), entries, ccGLBufferSlot::Stamps{}), ccGLBufferSlot::Result::Ok);
		QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart + 1);
		QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start + 1);
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);
}

void TestGLHarnessTeardown::bufferObjectCountNeedsACurrentContext()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();
	QVERIFY(GLTestHarness::LiveBufferObjectCount() >= 0);
	h.doneCurrent();
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), -1);
}

//! A cloud drawn with per-frame VBOs, a mesh drawn from its GPU cache and with per-frame VBOs; then the context ends
/** Every count is back at its start value: the count of GL at the end of the context, and the count of the slots. **/
void TestGLHarnessTeardown::noBufferObjectIsLeftWhenTheContextEnds()
{
	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
		CC_GL_SKIP();

	const int           start      = GLTestHarness::LiveBufferObjectCount();
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	QVERIFY(start >= 0);

	// the cloud: its per-frame VBOs are process statics, so they stay after the cloud (positive control of the count)
	QVERIFY(DrawCloudOnPerFramePath(*h));
	const int afterCloud = GLTestHarness::LiveBufferObjectCount();
	QVERIFY2(afterCloud > start, "the count does not see the per-frame VBOs of the cloud");
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart); // no slot holds them: only the count of GL sees them

	// the mesh: buffers of its GPU cache (slots), then the per-frame VBOs of the mesh shader path (process statics)
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::RGB));
		grid.mesh->setName(QString()); // no PNG file

		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsStart);
		const int afterCachedMesh = GLTestHarness::LiveBufferObjectCount();
		QVERIFY(afterCachedMesh > afterCloud);

		h->context().useVBOs = false;
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::PerFrameShader);
		h->context().useVBOs = true;

		// the test destroys its mesh with the context current: the mesh frees the buffers of its cache
		h->makeCurrent();
		grid.sub.reset();
		grid.mesh.reset();
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
	// the statics of the two per-frame paths are still there (positive control: the end below has something to release)
	QVERIFY(GLTestHarness::LiveBufferObjectCount() > afterCloud);

	EndOfContextCount atEnd(h->context().qGLContext);
	QVERIFY(!atEnd.ran());
	h.reset();
	QVERIFY(atEnd.ran());
	QCOMPARE(atEnd.count(), start);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
}

//! GLTestHarnessPair: the statics of the first group are released when a second, unshared harness is created
/** The statics of qCC_db are of one share group. A draw in the second group would use buffers of the first one. **/
void TestGLHarnessTeardown::unsharedSecondHarnessStartsWithNoStaticOfTheFirstGroup()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	const int start = GLTestHarness::LiveBufferObjectCount();
	QVERIFY(start >= 0);
	QVERIFY(DrawCloudOnPerFramePath(*pair.first));
	QVERIFY2(GLTestHarness::LiveBufferObjectCount() > start, "the count does not see the per-frame VBOs of the cloud");

	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	QCOMPARE(QOpenGLContext::currentContext(), pair.second->context().qGLContext);
	const int secondStart = GLTestHarness::LiveBufferObjectCount();

	// the first context is alive, and holds no static any more
	pair.first->makeCurrent();
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);

	// the next draw in the second group creates its own statics, and none in the first group
	pair.second->makeCurrent();
	QVERIFY(DrawCloudOnPerFramePath(*pair.second));
	QVERIFY(GLTestHarness::LiveBufferObjectCount() > secondStart);
	pair.first->makeCurrent();
	QCOMPARE(GLTestHarness::LiveBufferObjectCount(), start);
	pair.second->makeCurrent();
}

//! A test that keeps an object with a GL buffer past the end of its harness fails at that end (#179, owner ruling)
/** QEXPECT_FAIL takes the failure that the harness reports. With no failure from the harness, the next
    verification takes the expectation and fails as an unexpected pass: that is how this test can fail.
**/
void TestGLHarnessTeardown::harnessEndFailsATestWhoseObjectOutlivesTheContext()
{
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	{
		auto h = std::make_unique<GLTestHarness>();
		if (!h->create())
			CC_GL_SKIP();

		// the test object: a mesh that drew from its GPU cache, so it holds GL buffers
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::RGB));
		grid.mesh->setName(QString()); // no PNG file
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsStart);
		QVERIFY(GLTestHarness::LiveBufferObjectCount() > 0);

		// the harness ends first, with no call that allows it
		QEXPECT_FAIL("", "the check of the harness end: the mesh still holds GL buffers", Continue);
		h.reset();
		QVERIFY2(true, "takes the expectation when the harness end reported no failure");

		// (the mesh goes with no context)
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
}

//! Two harnesses of one share group: the end of the first one is no end of the buffers, the end of the last one is
void TestGLHarnessTeardown::lastHarnessOfAShareGroupChecksTheGroup()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();
	if (!pair.createSecond(GLTestHarnessPair::Sharing::Shared))
		CC_GL_SKIP();

	MeshFixtures::Grid grid;
	QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
	QVERIFY(applyMode(*grid.mesh, pair.second->context(), Mode::RGB));
	grid.mesh->setName(QString()); // no PNG file
	QVERIFY(!Render(*pair.second, *grid.mesh, true).isNull());
	QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

	// the group lives on in the first context: the buffers of the mesh are still usable there, and no failure comes
	pair.second.reset();
	QVERIFY(!QTest::currentTestFailed());
	pair.first->makeCurrent();
	QVERIFY(GLTestHarness::LiveBufferObjectCount() > 0);

	// the last context of the group ends with the mesh alive: the failure comes
	QEXPECT_FAIL("", "the check of the harness end: the mesh still holds GL buffers", Continue);
	pair.first.reset();
	QVERIFY2(true, "takes the expectation when the harness end reported no failure");
}

//! The subject "the context ends first": GLTestHarness::DestroyContextBeforeTestObjects ends the harness with no failure
void TestGLHarnessTeardown::namedCallLetsTheContextEndBeforeATestObject()
{
	const std::uint64_t slotsStart = ccGLBufferSlot::LiveBufferCount();
	{
		auto h = std::make_unique<GLTestHarness>();
		if (!h->create())
			CC_GL_SKIP();

		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(TriangleCount, grid));
		QVERIFY(applyMode(*grid.mesh, h->context(), Mode::RGB));
		grid.mesh->setName(QString()); // no PNG file
		QVERIFY(!Render(*h, *grid.mesh, true).isNull());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		// positive control: the check of the harness end has buffers to find
		QVERIFY(GLTestHarness::LiveBufferObjectCount() > 0);

		GLTestHarness::DestroyContextBeforeTestObjects(h);
		QVERIFY(!h);
		QVERIFY(QOpenGLContext::currentContext() == nullptr);
		QVERIFY(!QTest::currentTestFailed());
		// the mesh still holds its buffers, and goes with no context
		QVERIFY(ccGLBufferSlot::LiveBufferCount() > slotsStart);
	}
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), slotsStart);
}

QTEST_MAIN(TestGLHarnessTeardown)
#include "TestGLHarnessTeardown.moc"
