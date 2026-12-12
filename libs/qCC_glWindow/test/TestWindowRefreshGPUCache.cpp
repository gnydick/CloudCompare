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

// The "Refresh GPU cache" command reaches every DB: the main DB, and the scene DB and the own DB of each 3D view (#33)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// The views are not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <CachedDrawTestHelpers.h>
#include <GLTestHarness.h>
#include <MeshFixtures.h>
#include <ViewFitHelpers.h>

// Local
#include "GLWindowTestAccess.h"
#include "WindowTestHelpers.h"

// Qt
#include <QApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cstddef>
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

	//! One 3D view (not on the screen), with objects in its own DB and, when asked, a scene DB
	class View
	{
	  public:
		ccGLWindow* win = nullptr;
		//! The shown view, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		View()
		{
			QSurfaceFormat format = TestWindowFormat();
			win                   = new ccGLWindow(&format, nullptr, true);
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

//! The walk of the "Refresh GPU cache" command over every DB of the application (needs an OpenGL context)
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
	    \param mainDB the main DB that the command gets
	 **/
	void releasedAndBuiltOnce(View& view, ccMesh& mesh, ccHObject* mainDB)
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

		ccGLWindowInterface::ReleaseGLCachesOfEveryDB(mainDB);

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

	//! Ticket #33, item 1: a mesh in the own DB of a view (addToOwnDB, as the plane of qBroom) is released
	void meshInOwnDBOfAViewIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		View view;
		view.addToOwnDB(grid.mesh.get());
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");

		// no main DB: the command finds the view by itself
		releasedAndBuiltOnce(view, *grid.mesh, nullptr);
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

		ccGLWindowInterface::ReleaseGLCachesOfEveryDB(nullptr);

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

		// the command does not get this scene as the main DB
		ccHObject mainDB("main DB");
		releasedAndBuiltOnce(view, *grid.mesh, &mainDB);

		view.setScene(nullptr);
		scene.removeChild(grid.mesh.get());
	}

	//! The main DB is the scene DB of the view (as in the application): reached twice, released, and built once at the next paint
	void meshInMainDBIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		ccHObject mainDB("main DB");
		QVERIFY(mainDB.addChild(grid.mesh.get(), ccHObject::DP_NONE));
		View view;
		view.setScene(&mainDB);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");

		releasedAndBuiltOnce(view, *grid.mesh, &mainDB);

		view.setScene(nullptr);
		mainDB.removeChild(grid.mesh.get());
	}

	//! The main DB with no view that shows it (the last view took another scene): its meshes are released
	void meshInMainDBWithNoViewIsReleased()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MakeMesh(grid));
		ccHObject mainDB("main DB");
		QVERIFY(mainDB.addChild(grid.mesh.get(), ccHObject::DP_NONE));
		View view;
		view.setScene(&mainDB);
		QVERIFY2(view.showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QVERIFY(view.paintNow());
		QCOMPARE(grid.mesh->lastDrawPath(), DrawPath::Cached);
		QVERIFY(CacheEntries(*grid.mesh) > 0);

		// positive control: with no DB that holds the mesh, the command leaves the mesh as it is
		view.detachScene();
		ccGLWindowInterface::ReleaseGLCachesOfEveryDB(nullptr);
		QVERIFY(CacheEntries(*grid.mesh) > 0);

		ccGLWindowInterface::ReleaseGLCachesOfEveryDB(&mainDB);
		QCOMPARE(CacheEntries(*grid.mesh), std::size_t(0));

		view.setScene(nullptr);
		mainDB.removeChild(grid.mesh.get());
	}

	//! The command walks the views that exist, and only them: a view is counted from its construction to its destruction
	void commandWalksTheViewsThatExist()
	{
		const std::size_t before = ccGLWindowTestAccess::LiveViewCount();
		{
			View a;
			QCOMPARE(ccGLWindowTestAccess::LiveViewCount(), before + 1);
			{
				View b;
				QCOMPARE(ccGLWindowTestAccess::LiveViewCount(), before + 2);
			}
			QCOMPARE(ccGLWindowTestAccess::LiveViewCount(), before + 1);
		}
		QCOMPARE(ccGLWindowTestAccess::LiveViewCount(), before);

		// a view that closed is not walked: the command after its close reads no view
		ccGLWindowInterface::ReleaseGLCachesOfEveryDB(nullptr);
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
