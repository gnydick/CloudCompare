// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// The "Refresh GPU cache" command (ccGLCacheList::ReleaseAll) reaches every GPU cache of the process (#33): the caches of
// the objects of the main DB, of the scene DB and of the own DB of each 3D view, of the sphere of the pivot symbol of a
// view, and of the helper meshes that the process keeps for every draw.
// The close of a view releases every GPU store of the objects that it showed, and only those (#284)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// The views are not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLCacheList.h>
#include <ccGLMemoryResidency.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccOctree.h>
#include <ccOctreeProxy.h>
#include <ccPlane.h>
#include <ccPointCloud.h>
#include <ccSphere.h>

// qCC_db tests
#include <CachedDrawTestHelpers.h>
#include <CloudFixtures.h>
#include <GLTestHarness.h>
#include <MeshFixtures.h>
#include <ReleaseCommandLookAlike.h>
#include <TestControl.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QApplication>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions_2_1>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::RebuildCounts;
	using CachedDrawTestHelpers::Total;

	using DrawPath = ccGenericMesh::DrawPath;
	using Kind     = ccMeshBufferKind;

	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint (ms)
	constexpr int WaitMs = 10000;
	//! Triangles of a test mesh
	constexpr unsigned TriangleCount = 2000;

	//! Number of entries that the GPU caches of a mesh hold, over every slot (0: the mesh holds no GPU data)
	std::size_t CacheEntries(ccGenericMesh& mesh)
	{
		std::size_t        entries     = 0;
		ccMeshVertexCache* vertexCache = mesh.vertexCacheForDraw();
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
		{
			entries += mesh.indexCache().slot(static_cast<Kind>(k)).entryCount();
			if (vertexCache)
			{
				entries += vertexCache->slot(static_cast<Kind>(k)).entryCount();
			}
		}
		return entries;
	}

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

	//! Bytes of the GPU buffers that the process holds in its GPU memory budget
	std::uint64_t BytesInUse()
	{
		return ccGLProcessMemoryResidency().budget().inUse();
	}

	//! The view of the tests: a ccGLWindow, plus access to a protected state that no public function gives
	class TestWindow : public ccGLWindow
	{
	  public:
		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		//! The sphere of the pivot symbol of the view (null: the view holds none)
		ccSphere* pivotSphere() const
		{
			return m_pivotSphere.get();
		}
	};

	//! One 3D view (not on the screen), with objects in its own DB and, when asked, a scene DB
	class View
	{
	  public:
		TestWindow* win = nullptr;
		//! The shown view, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		View()
		{
			QSurfaceFormat format = TestWindowFormat();
			win                   = new TestWindow(&format);
			win->resize(ViewWidth, ViewHeight);
			win->setAutoPickPivotAtCenter(false); // no camera write from the paint
			win->setPivotVisibility(ccGLWindowInterface::PIVOT_HIDE);
			// "Use VBOs" of this view: the meshes draw from their GPU caches
			ccGui::ParamStruct params = win->getDisplayParameters();
			params.useVBOs            = true;
			win->setDisplayParameters(params, true);
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
		}

		~View()
		{
			m_spy.reset();
			if (!win)
			{
				return; // closed
			}
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent(); // the meshes own GL objects
			}
			setScene(nullptr);
			for (ccHObject* object : m_ownObjects)
			{
				win->removeFromOwnDB(object);
				// the object outlives the window: no pointer to it may stay
				object->setDisplay_recursive(nullptr);
			}
			delete win;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		//! Adds an object to the own DB of the view (the caller keeps it)
		void addToOwnDB(ccHObject* object)
		{
			win->addToOwnDB(object);
			m_ownObjects.push_back(object);
		}

		//! Sets the scene DB of the view (the caller keeps it); nullptr: none
		void setScene(ccHObject* root)
		{
			if (m_scene)
			{
				m_scene->setDisplay_recursive(nullptr);
			}
			m_scene = root;
			if (m_scene)
			{
				m_scene->setDisplay_recursive(win);
			}
			win->setSceneDB(root);
		}

		//! Takes the scene DB out of the view; its objects keep the view as their display (a change of display releases their caches)
		void detachScene()
		{
			win->setSceneDB(nullptr);
		}

		//! The user closes the view: the view ends with its scene and its own DB, as in the application
		/** The destructor of the view takes the objects out of it (ccGLWindowInterface::~ccGLWindowInterface). **/
		void close()
		{
			m_spy.reset();
			m_ownObjects.clear();
			m_scene = nullptr;
			shown.reset();
			delete win;
			win = nullptr;
		}

		bool showAndPaint()
		{
			shown = ShownTestWindow::OffScreen(*win);
			if (!shown)
			{
				return false;
			}
			return QTest::qWaitFor([this]()
			                       { return m_spy->count() > 0; },
			                       WaitMs);
		}

		//! The view rule, then one 3D paint now (QOpenGLWidget::grabFramebuffer paints at once). \return whether the scene was painted
		bool paintNow()
		{
			if (!FitViewToObjects(*win).isEmpty())
			{
				return false;
			}
			return paintAsIs();
		}

		//! One 3D paint now, with the camera as it is. \return whether the scene was painted
		bool paintAsIs()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() > count;
		}

	  private:
		std::vector<ccHObject*>     m_ownObjects;
		ccHObject*                  m_scene = nullptr;
		std::unique_ptr<QSignalSpy> m_spy;
	};

	//! Look-alike of a helper mesh with a fault: after a release of its cache, its next draw builds its buffer twice
	//! (TestWindowRefreshGPUCacheBuiltTwiceControl)
	/** An object of a view that draws nothing: it builds one GPU buffer at its first draw, as a helper builds its
	    cache, and it is in the list of the GPU caches of the process. **/
	class HelperThatBuildsTwice : public ccHObject
	{
	  public:
		HelperThatBuildsTwice()
		    : ccHObject("helper that builds twice")
		{
			setVisible(true);
		}

	  protected:
		void drawMeOnly(CC_DRAW_CONTEXT& context) override
		{
			QOpenGLFunctions_2_1* gl = context.glFunctions<QOpenGLFunctions_2_1>();
			if (!MACRO_Draw3D(context) || !gl || m_store.built)
			{
				return;
			}
			const float values[3] = {1.0f, 2.0f, 3.0f};
			// the fault: two builds after a release
			const int builds = m_store.released ? 2 : 1;
			for (int i = 0; i < builds; ++i)
			{
				m_store.built = (m_store.slot.upload(gl, QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, values, sizeof(values), 3, ccGLBufferSlot::Stamps{}) == ccGLBufferSlot::Result::Ok);
			}
		}

	  private:
		//! The GPU store of the helper, as a cache class: one buffer slot, in the list of the GPU stores
		class Store
		{
		  public:
			explicit Store(ccGLCacheList::Seat seat)
			    : slot(seat)
			{
			}
			virtual ~Store() = default;

			ccGLBufferSlot slot;
			bool           built    = false;
			bool           released = false;

		  protected:
			void releaseListed()
			{
				slot.release();
				built    = false;
				released = true;
			}
			std::size_t listedBytes() const
			{
				return slot.byteCount();
			}
			ccGLCacheList::Owner listedOwner() const
			{
				return ccGLCacheList::Owner();
			}
		};
		ccGLCacheList::Listed<Store> m_store;
	};

	//! An object of a class that no code of the view close names, with a GPU store of its own (owner: the object)
	/** It builds one GPU buffer at its first draw, as a cache does, and it draws nothing. A new class of GPU store of
	    an entity is this case: the close of its view must release it with no list that names it (#284). **/
	class ObjectWithAStoreOfItsOwn : public ccHObject
	{
	  public:
		ObjectWithAStoreOfItsOwn()
		    : ccHObject("object with a store of its own")
		    , m_store(static_cast<const ccHObject&>(*this))
		{
			setVisible(true);
		}

		//! The bytes of GPU memory that its store holds now
		std::size_t storeBytes() const
		{
			return m_store.slot.byteCount();
		}

	  protected:
		void drawMeOnly(CC_DRAW_CONTEXT& context) override
		{
			QOpenGLFunctions_2_1* gl = context.glFunctions<QOpenGLFunctions_2_1>();
			if (!MACRO_Draw3D(context) || !gl || m_store.slot.byteCount() != 0)
			{
				return;
			}
			const float values[3] = {1.0f, 2.0f, 3.0f};
			m_store.slot.upload(gl, QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, values, sizeof(values), 3, ccGLBufferSlot::Stamps{});
		}

	  private:
		class Store
		{
		  public:
			Store(ccGLCacheList::Seat seat, const ccHObject& owner)
			    : slot(seat)
			    , m_owner(owner)
			{
			}
			virtual ~Store() = default;

			ccGLBufferSlot slot;

		  protected:
			void releaseListed()
			{
				slot.release();
			}
			std::size_t listedBytes() const
			{
				return slot.byteCount();
			}
			ccGLCacheList::Owner listedOwner() const
			{
				return ccGLCacheList::Owner(&m_owner);
			}

		  private:
			const ccHObject& m_owner;
		};
		ccGLCacheList::Listed<Store> m_store;
	};

	//! Look-alike of the close of a view of before #284 (the controls of #274): a list by hand of the GPU stores of
	//! each class, the VBOs and the whole-cloud cache of a cloud and the GPU caches of a mesh, and no other store
	/** The objects of the scene that the view shows leave it as they did (each takes no display), then the view
	    ends with no scene. The octree of a cloud and a store of another class keep their bytes. **/
	void CloseOfBefore284(View& view, ccHObject& scene)
	{
		ccHObject::Container objects;
		scene.filterChildren(objects, true, CC_TYPES::OBJECT, false);
		objects.push_back(&scene);
		for (ccHObject* object : objects)
		{
			if (object->getDisplay() != view.win)
			{
				continue;
			}
			if (object->isA(CC_TYPES::POINT_CLOUD))
			{
				static_cast<ccPointCloud*>(object)->releaseVBOs();
				static_cast<ccPointCloud*>(object)->releaseGLCache();
			}
			else if (object->isKindOf(CC_TYPES::MESH))
			{
				static_cast<ccGenericMesh*>(object)->releaseGLCache();
			}
			object->setDisplay(nullptr);
		}
		view.win->setSceneDB(nullptr);
		view.close();
	}

	//! Look-alike of a close of a view that releases every GPU store of the process (the controls of #274)
	void CloseThatReleasesAll(View& view)
	{
		ccGLCacheList::ReleaseAll();
		view.close();
	}

	//! A cloud in 'tree', with an octree that the view draws from its GPU buffers (the user ticks the octree)
	/** \return the cloud (the tree owns it), or null **/
	ccPointCloud* AddCloudWithShownOctree(ccHObject& tree, int level)
	{
		std::unique_ptr<ccPointCloud> made = CloudFixtures::MakeCloud(20000);
		if (!made)
		{
			return nullptr;
		}
		ccPointCloud* cloud = made.get();
		if (!tree.addChild(made.release()))
		{
			return nullptr;
		}
		cloud->setVisible(true);
		if (!cloud->computeOctree())
		{
			return nullptr;
		}
		ccOctreeProxy* proxy = cloud->getOctreeProxy();
		if (!proxy)
		{
			return nullptr;
		}
		proxy->setEnabled(true);
		ccOctree::Shared octree = cloud->getOctree();
		octree->setDisplayedLevel(level);
		octree->setDisplayMode(ccOctree::WIRE);
		return cloud;
	}

	//! The bytes of the wire buffer of an octree at a level, from the structure: 24 vertices of 3 floats per cell
	std::uint64_t WireBytes(ccPointCloud& cloud, int level)
	{
		return std::uint64_t(cloud.getOctree()->getCellNumber(level)) * 24 * 3 * sizeof(float);
	}

	//! A grid mesh that draws as a mesh only (its vertices are hidden, as in the application)
	bool MakeMesh(MeshFixtures::Grid& grid)
	{
		if (!MeshFixtures::MakeGrid(TriangleCount, grid))
		{
			return false;
		}
		grid.cloud->setVisible(false);
		grid.mesh->setName(QString());
		return true;
	}
} // namespace

//! The "Refresh GPU cache" command on the GPU caches of the objects that 3D views draw (needs an OpenGL context)
class TestWindowRefreshGPUCache : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir m_settingsDir;

	//! A mesh that 'view' draws, painted from its GPU cache; then the command; then the next paints.
	/** After the command, every slot of the mesh holds no entry; the next paint builds each needed slot once, and the
	    paint after that builds nothing.
	    \param view the view that draws the mesh (shown already)
	    \param mesh the mesh
	 **/
	void releasedAndBuiltOnce(View& view, ccMesh& mesh)
	{
		QVERIFY(view.paintNow());
		// positive control: the mesh is on the cached path and holds GPU data
		QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
		const std::vector<unsigned> built = RebuildCounts(mesh);
		QVERIFY(Total(built) > 0);
		QVERIFY(CacheEntries(mesh) > 0);
		// a second paint builds nothing: a build after the command comes from the command
		QVERIFY(view.paintNow());
		QCOMPARE(RebuildCounts(mesh), built);

		ccGLCacheList::ReleaseAll();

		// every slot of the mesh holds no entry, and the release builds nothing
		QCOMPARE(CacheEntries(mesh), std::size_t(0));
		QCOMPARE(RebuildCounts(mesh), built);

		// the next paint builds each needed slot once
		QVERIFY(view.paintNow());
		QCOMPARE(mesh.lastDrawPath(), DrawPath::Cached);
		QCOMPARE(RebuildCounts(mesh), OneMoreBuild(built));
		QVERIFY(CacheEntries(mesh) > 0);
		QVERIFY(view.paintNow());
		QCOMPARE(RebuildCounts(mesh), OneMoreBuild(built));
	}

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowRefreshGPUCache"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
	}

	void cleanup()
	{
		ccGLBufferTestHooks::onAllocate = nullptr;
	}

	//! Ticket #33, item 1: a mesh in the own DB of a view (addToOwnDB, as the plane of qBroom) is released
	void meshInOwnDBOfAViewIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		View view;
		view.addToOwnDB(grid.mesh.get());
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");

		releasedAndBuiltOnce(view, *grid.mesh);
	}

	//! Each open view: the own DB of the second view is released as the own DB of the first one
	void meshInOwnDBOfEachViewIsReleased()
	{
		MeshFixtures::Grid first;
		MeshFixtures::Grid second;
		QVERIFY(MakeMesh(first));
		QVERIFY(MakeMesh(second));
		View a;
		View b;
		a.addToOwnDB(first.mesh.get());
		b.addToOwnDB(second.mesh.get());
		QVERIFY2(a.showAndPaint(), "No 3D paint of view A");
		QVERIFY2(b.showAndPaint(), "No 3D paint of view B");
		QVERIFY(a.paintNow());
		QVERIFY(b.paintNow());
		QCOMPARE(first.mesh->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(second.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY(CacheEntries(*first.mesh) > 0);
		QVERIFY(CacheEntries(*second.mesh) > 0);

		ccGLCacheList::ReleaseAll();

		QCOMPARE(CacheEntries(*first.mesh), std::size_t(0));
		QCOMPARE(CacheEntries(*second.mesh), std::size_t(0));
	}

	//! The scene DB of a view that is not the main DB (a view of a dialog with a scene of its own) is released
	void meshInSceneDBOfAViewIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		ccHObject scene("scene of the view");
		QVERIFY(scene.addChild(grid.mesh.get(), ccHObject::DP_NONE));
		View view;
		view.setScene(&scene);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");

		releasedAndBuiltOnce(view, *grid.mesh);

		view.setScene(nullptr);
		scene.removeChild(grid.mesh.get());
	}

	//! The main DB is the scene DB of the view (as in the application): released, and built once at the next paint
	void meshInMainDBIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		ccHObject mainDB("main DB");
		QVERIFY(mainDB.addChild(grid.mesh.get(), ccHObject::DP_NONE));
		View view;
		view.setScene(&mainDB);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");

		releasedAndBuiltOnce(view, *grid.mesh);

		view.setScene(nullptr);
		mainDB.removeChild(grid.mesh.get());
	}

	//! A mesh that no view shows and no DB holds (a tool keeps it; its last view took another scene) is released
	void meshInNoDBAndNoViewIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		ccHObject scene("scene of the view");
		QVERIFY(scene.addChild(grid.mesh.get(), ccHObject::DP_NONE));
		View view;
		view.setScene(&scene);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QVERIFY(view.paintNow());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);

		// the mesh leaves the view and the tree, and keeps its GPU data (positive control)
		view.detachScene();
		scene.removeChild(grid.mesh.get());
		QVERIFY(CacheEntries(*grid.mesh) > 0);

		if (TestControl::Is("release-walks-the-trees"))
		{
			// control (TestWindowRefreshGPUCacheTreeWalkControl): the command of before #33, which walks the DB trees.
			// The tree that held the mesh is the only one
			ReleaseCommandLookAlike::ReleaseCachesOfTree(scene);
		}
		else
		{
			ccGLCacheList::ReleaseAll();
		}
		const std::size_t entries = CacheEntries(*grid.mesh);
		// the mesh outlives the view: no pointer to the view may stay
		grid.mesh->setDisplay_recursive(nullptr);
		QVERIFY2(entries == 0, qPrintable(QString("the mesh in no DB and no view keeps GPU data after the command: %1 entries").arg(entries)));
	}

	//! Ticket #33, item 2: a helper mesh that the process keeps for every draw (the arrow of the normal of a plane) is released
	/** The helper is in no DB and no test can name it. The test reads the bytes of the GPU memory budget of the process
	    (the bytes of the built slots: 0 bytes is 0 entries), and counts the buffer allocations of each paint.
	 **/
	void staticHelperMeshIsReleased()
	{
		const std::uint64_t  before    = BytesInUse();
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		ccPlane plane(10, 10);
		plane.showNormalVector(true);
		// control (TestWindowRefreshGPUCacheBuiltTwiceControl): one more helper in the view, which builds its buffer
		// twice after a release. Before the view: the view ends first
		std::optional<HelperThatBuildsTwice> twice;
		if (TestControl::Is("helper-builds-twice"))
		{
			twice.emplace();
		}
		View view;
		view.addToOwnDB(&plane);
		if (twice)
		{
			view.addToOwnDB(&*twice);
		}
		// the buffer allocations of the process, counted from the first paint (the hook of the buffer slots)
		int allocations                 = 0;
		ccGLBufferTestHooks::onAllocate = [&allocations]()
		{ ++allocations; };
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QVERIFY(view.paintNow());
		QCOMPARE(plane.lastDrawPath(), DrawPath::Cached);
		const int           built      = allocations;
		const int           planeBuilt = static_cast<int>(Total(RebuildCounts(plane)));
		const std::uint64_t held       = BytesInUse() - before;
		const std::uint64_t planeBytes = residency.bytesOf(plane.glResidencyKey());
		// positive control: the helper holds GPU buffers of its own (the bytes and the builds that are not those of the plane)
		QVERIFY(planeBytes > 0);
		QVERIFY2(held > planeBytes, "the arrow of the normal holds no GPU buffer");
		QVERIFY(planeBuilt > 0);
		QVERIFY2(built > planeBuilt, "the arrow of the normal built no GPU buffer");
		// a second paint builds nothing: a build after the command comes from the command
		QVERIFY(view.paintNow());
		QCOMPARE(allocations, built);

		ccGLCacheList::ReleaseAll();

		// no buffer of the plane and none of the helper is held, and the release builds nothing
		QCOMPARE(BytesInUse() - before, std::uint64_t(0));
		QCOMPARE(allocations, built);

		// the next paint builds each buffer once
		QVERIFY(view.paintNow());
		QVERIFY2(allocations == 2 * built, qPrintable(QString("%1 buffer builds in the paint after the command; the first paint made %2").arg(allocations - built).arg(built)));
		QCOMPARE(BytesInUse() - before, held);
		QVERIFY(view.paintNow());
		QVERIFY2(allocations == 2 * built, qPrintable(QString("%1 buffer builds in the paint after the command and the next one; the first paint made %2").arg(allocations - built).arg(built)));
	}

	//! Ticket #33, item 2: the sphere of the pivot symbol of a view (in no DB) is released
	void pivotSphereOfAViewIsReleased()
	{
		// the view draws the pivot symbol only with a scene: a cloud (the 8 corners of a box)
		ccPointCloud cloud("corners");
		QVERIFY(cloud.reserve(8));
		for (int i = 0; i < 8; ++i)
		{
			cloud.addPoint(CCVector3((i & 1) ? 5 : -5, (i & 2) ? 5 : -5, (i & 4) ? 5 : -5));
		}
		ccHObject scene("scene of the view");
		QVERIFY(scene.addChild(&cloud, ccHObject::DP_NONE));
		View view;
		view.setScene(&scene);
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QVERIFY(view.paintNow());

		// positive control: the view holds a sphere, on the cached path, with GPU data
		ccSphere* sphere = view.win->pivotSphere();
		QVERIFY2(sphere, "the view holds no pivot sphere");
		QCOMPARE(sphere->lastDrawPath(), DrawPath::Cached);
		const std::vector<unsigned> built = RebuildCounts(*sphere);
		QVERIFY(Total(built) > 0);
		QVERIFY(CacheEntries(*sphere) > 0);
		QVERIFY(view.paintAsIs());
		QCOMPARE(view.win->pivotSphere(), sphere);
		QCOMPARE(RebuildCounts(*sphere), built);

		ccGLCacheList::ReleaseAll();

		// every slot of the sphere holds no entry
		QCOMPARE(CacheEntries(*sphere), std::size_t(0));
		QCOMPARE(RebuildCounts(*sphere), built);

		// the next paint builds each needed slot once
		QVERIFY(view.paintAsIs());
		QCOMPARE(view.win->pivotSphere(), sphere);
		QCOMPARE(sphere->lastDrawPath(), DrawPath::Cached);
		QCOMPARE(RebuildCounts(*sphere), OneMoreBuild(built));
		QVERIFY(view.paintAsIs());
		QCOMPARE(RebuildCounts(*sphere), OneMoreBuild(built));

		view.setScene(nullptr);
		scene.removeChild(&cloud);
	}

	// --- The close of a view (#284): every GPU store of the objects that it showed goes, and only those ---

	//! The user closes a view that showed a cloud and its octree: no GPU byte of the cloud stays, its octree included
	/** The main DB is the scene of the view, as in the application. Every view shares one GL share group, so the end
	    of the context of the view releases nothing (#262): the close itself must.
	    Control (TestWindowCloseOctreeHandListControl): the close of before #284, with its hand lists. **/
	void closingAViewFreesTheGPUBuffersOfACloudAndItsOctree()
	{
		constexpr int        level     = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccHObject            mainDB("main DB");
		ccPointCloud*        cloud = AddCloudWithShownOctree(mainDB, level);
		QVERIFY(cloud);

		View view;
		view.setScene(&mainDB);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QVERIFY(view.paintNow());
		// positive control: the octree draws from its GPU buffers, and the cloud holds those bytes and more (its VBOs)
		QCOMPARE(cloud->getOctree()->lastDrawPath(), ccOctree::DrawPath::Cached);
		const std::uint64_t wireBytes = WireBytes(*cloud, level);
		QVERIFY(wireBytes > 0);
		QVERIFY(residency.bytesOf(cloud->glResidencyKey()) > wireBytes);

		if (TestControl::Is("view-close-of-before-284"))
		{
			CloseOfBefore284(view, mainDB);
		}
		else
		{
			view.close();
		}

		QCOMPARE(cloud->getDisplay(), static_cast<ccGenericGLDisplay*>(nullptr));
		const std::uint64_t left = residency.bytesOf(cloud->glResidencyKey());
		QVERIFY2(left == 0, qPrintable(QString("the cloud of a closed view keeps %1 GPU bytes (the wire buffer of its octree: %2)").arg(left).arg(wireBytes)));
	}

	//! The close of a view releases a GPU store of a class that no code of the close names (a new store cannot be missed)
	/** Control (TestWindowCloseNewStoreHandListControl): the close of before #284, with its hand lists. **/
	void closingAViewFreesAGPUStoreOfAnyClassOfItsObjects()
	{
		ccHObject                mainDB("main DB");
		ObjectWithAStoreOfItsOwn* object = new ObjectWithAStoreOfItsOwn;
		QVERIFY(mainDB.addChild(object));

		View view;
		view.setScene(&mainDB);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QVERIFY(view.paintAsIs());
		// positive control: the store holds the bytes of its buffer (3 floats)
		QCOMPARE(object->storeBytes(), 3 * sizeof(float));

		if (TestControl::Is("view-close-of-before-284"))
		{
			CloseOfBefore284(view, mainDB);
		}
		else
		{
			view.close();
		}

		const std::size_t left = object->storeBytes();
		QVERIFY2(left == 0, qPrintable(QString("a store of an object of a closed view keeps %1 GPU bytes").arg(left)));
	}

	//! The close of a view leaves the GPU stores of the objects of another view (both views show the main DB)
	/** Control (TestWindowCloseReleasesAllControl): a close that releases every store of the process. **/
	void closingAViewLeavesTheGPUBuffersOfAnotherView()
	{
		constexpr int        level     = 4;
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccHObject            mainDB("main DB");
		ccPointCloud*        closed = AddCloudWithShownOctree(mainDB, level);
		ccPointCloud*        kept   = AddCloudWithShownOctree(mainDB, level);
		QVERIFY(closed && kept);

		// as in the application: each view shows the main DB, and each object is in one view
		View a;
		View b;
		a.win->setSceneDB(&mainDB);
		b.win->setSceneDB(&mainDB);
		closed->setDisplay_recursive(a.win);
		kept->setDisplay_recursive(b.win);
		QVERIFY2(a.showAndPaint(), "No 3D paint of view A");
		QVERIFY2(b.showAndPaint(), "No 3D paint of view B");
		QVERIFY(a.paintNow());
		QVERIFY(b.paintNow());
		// positive control: the cloud of view B and its octree hold GPU bytes
		QCOMPARE(kept->getOctree()->lastDrawPath(), ccOctree::DrawPath::Cached);
		const std::uint64_t keptBytes = residency.bytesOf(kept->glResidencyKey());
		QVERIFY(keptBytes > WireBytes(*kept, level));
		const unsigned keptBuilds = kept->getOctree()->glBufferBuildCount();

		if (TestControl::Is("view-close-releases-all"))
		{
			CloseThatReleasesAll(a);
		}
		else
		{
			a.close();
		}

		QCOMPARE(residency.bytesOf(closed->glResidencyKey()), std::uint64_t(0));
		const std::uint64_t keptAfter = residency.bytesOf(kept->glResidencyKey());
		QVERIFY2(keptAfter == keptBytes, qPrintable(QString("the cloud of an open view holds %1 GPU bytes after the close of another view, %2 before").arg(keptAfter).arg(keptBytes)));
		// the next paint of view B builds nothing
		QVERIFY(b.paintAsIs());
		QCOMPARE(kept->getOctree()->glBufferBuildCount(), keptBuilds);

		b.win->setSceneDB(nullptr);
		kept->setDisplay_recursive(nullptr);
	}
};

int main(int argc, char** argv)
{
	// as the application (ccApplicationBase): every GL context of the process shares its objects.
	// The shader programs of the mesh draw are kept for the process: a view that opens after another one closed uses them
	QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
	QApplication              app(argc, argv);
	TestWindowRefreshGPUCache test;
	QTEST_SET_MAIN_SOURCE_PATH
	return QTest::qExec(&test, argc, argv);
}

#include "TestWindowRefreshGPUCache.moc"
