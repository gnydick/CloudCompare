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

// The frame of the GPU memory residency is one paint of one view (#112 final review I2, Ruling 16):
// two views that paint in turn do not let the draw order pick the winner, and a stereo paint is one frame.
// (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
// text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
// The views are shown on the screen: the test needs real paints.

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <TestControl.h>
#include <MeshFixtures.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QApplication>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// System
#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint (ms)
	constexpr int WaitMs = 5000;
	//! Paints of each view in the two-view test
	constexpr int Rounds = 10;

	//! One 3D view on the screen, with its own objects
	class View
	{
	  public:
		ccGLWindow* win = nullptr;
		//! The shown view, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		explicit View(int x)
		{
			QSurfaceFormat format = TestWindowFormat();
			win                   = new ccGLWindow(&format, nullptr, true);
			win->setWindowFlag(Qt::FramelessWindowHint, true);
			win->resize(ViewWidth, ViewHeight);
			win->move(x, 0);
			win->setAutoPickPivotAtCenter(false); // the pivot stays at the box centre (view rule)
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
		}

		~View()
		{
			m_spy.reset();
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent(); // the clouds own GL objects
			}
			for (ccHObject* object : m_objects)
			{
				win->removeFromOwnDB(object);
				// the object outlives the window: no pointer to it may stay (a later notifyGeometryUpdate would use it)
				object->setDisplay_recursive(nullptr);
			}
			delete win;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		//! Adds an object to the view (the caller keeps it); the objects draw in the order of their addition
		void add(ccHObject* object)
		{
			win->addToOwnDB(object);
			m_objects.push_back(object);
		}

		bool showAndPaint(const TestDesktop& desktop)
		{
			shown = ShownTestWindow::OnScreen(desktop, *win, WaitMs);
			if (!shown)
			{
				return false;
			}
			return QTest::qWaitFor([this]()
			                       { return m_spy->count() > 0; },
			                       WaitMs);
		}

		//! One 3D paint now (QOpenGLWidget::grabFramebuffer paints at once). \return the draw3D calls of the paint
		qsizetype paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() - count;
		}

		//! The draw3D calls so far (one per mono paint)
		qsizetype paints() const
		{
			return m_spy->count();
		}

	  private:
		std::vector<ccHObject*>     m_objects;
		std::unique_ptr<QSignalSpy> m_spy;
	};

	//! Mono or stereo, perspective, camera on +Z looking down -Z; then the view rule (FitViewToObjects)
	QString FitPerspective(ccGLWindow& win)
	{
		ccViewportParameters params = win.getViewportParameters();
		params.perspectiveView      = true;
		params.objectCenteredView   = true;
		params.viewMat.toIdentity();
		win.setViewportParameters(params);
		return FitViewToObjects(win);
	}
} // namespace

class TestWindowGPUResidency : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir      m_settingsDir;
	ccGui::ParamStruct m_savedParams;
	//! The proof of a desktop, of initTestCase: the views are shown on the screen (#79)
	std::optional<TestDesktop> m_desktop;

	//! The proof of a desktop. No test function runs when initTestCase is skipped; with no proof, the call throws.
	const TestDesktop& desktop() const
	{
		return m_desktop.value();
	}

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowGPUResidency"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
		CC_NEED_DESKTOP(desktop);
		m_desktop = desktop;
		ccGLDrawStatsSink::OpenMemory(0); // the statistics on; the tests read the record of the view, not the lines
		m_savedParams = ccGui::Parameters();
	}

	void cleanup()
	{
		ccGui::Set(m_savedParams);
		ccGLProcessMemoryResidency().budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}

	void cleanupTestCase()
	{
		ccGLDrawStatsSink::Close();
	}

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		View view(0);
		QVERIFY2(view.showAndPaint(desktop()), "No 3D paint of the view");
		const QString why = view.shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! G2 (B-3, #29, review I-2): a view that painted is open in the residency; its destructor closes it, so the kind
	//! records of its paints stop counting (no time limit stands for the close)
	void closedViewLeavesTheResidency()
	{
		std::unique_ptr<ccPointCloud> cloud = GridCloud("C", 20, 2);
		QVERIFY(cloud);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		std::uintptr_t       id        = 0;
		{
			View view(0);
			view.add(cloud.get());
			QVERIFY2(view.showAndPaint(desktop()), "No 3D paint of the view");
			const QString why = FitPerspective(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
			QVERIFY(view.paintNow() > 0);
			// the view of the residency frames is the window (ccGLWindowInterface::beginResidencyFrame)
			id = reinterpret_cast<std::uintptr_t>(static_cast<ccGLWindowInterface*>(view.win));
			QVERIFY(residency.epochOf(id) != 0);
		}
		QCOMPARE(residency.epochOf(id), std::uint64_t(0));
	}

	//! Two views paint in turn (A, B, A, B: a camera link). In A, H is placed above L; they do not fit together, and L
	//! draws first. H becomes resident and stays; L does not upload its buffers again at each paint of A.
	void twoViewsInTurnKeepHigherResident()
	{
		std::unique_ptr<ccPointCloud> low  = GridCloud("L", 100, 2); // 20,000 points
		std::unique_ptr<ccPointCloud> high = GridCloud("H", 100, 2);
		QVERIFY(low && high);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccGLSetRankOrder({high.get(), low.get()}, residency); // H above L

		View a(0);
		View b(ViewWidth + 10); // no object: its paints only count as frames
		a.add(low.get());       // drawn first
		QVERIFY2(a.showAndPaint(desktop()), "No 3D paint of view A");
		QVERIFY2(b.showAndPaint(desktop()), "No 3D paint of view B");
		{
			const QString why = FitPerspective(*a.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		// L alone, with the fallback budget: the bytes of one cloud
		QVERIFY(a.paintNow() > 0);
		const std::uint64_t cloudBytes = residency.bytesOf(low->glResidencyKey());
		QVERIFY2(cloudBytes > 0, "positive control: L is not on the cached path");
		const std::uint64_t others = residency.budget().inUse() - cloudBytes;

		// room for one cloud and a half: H and L do not fit together
		ccGui::ParamStruct params  = ccGui::Parameters();
		params.cloudGPUBudgetBytes = others + cloudBytes + cloudBytes / 2;
		ccGui::Set(params);
		a.add(high.get()); // drawn after L
		{
			const QString why = FitPerspective(*a.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		for (int round = 0; round < Rounds; ++round)
		{
			QVERIFY(a.paintNow() > 0);
			const std::uint64_t builds   = a.win->lastDrawStats().bytesBufferBuilds;
			const std::uint64_t highHeld = residency.bytesOf(high->glResidencyKey());
			const std::uint64_t lowHeld  = residency.bytesOf(low->glResidencyKey());
			const QString       state    = QString("paint %1 of A: H holds %2, L holds %3, built %4 (one cloud: %5)").arg(round + 1).arg(highHeld).arg(lowHeld).arg(builds).arg(cloudBytes);
			qInfo("%s", qPrintable(state));
			QVERIFY2(residency.budget().inUse() <= residency.budget().limit(), qPrintable(state));
			if (round >= 2)
			{
				// from the second paint of A on, H holds its bytes and L holds none; from the third on, nothing is built
				QVERIFY2(highHeld == cloudBytes, qPrintable(state));
				QVERIFY2(lowHeld == 0, qPrintable(state));
				QVERIFY2(builds == 0, qPrintable(state));
			}
			QVERIFY(b.paintNow() > 0);
		}
	}

  private:
	//! A priority change reaches its final residency with no input (#112 owner check: "slow to change").
	//! Objects 'a' and 'b' fit one at a time. The change asks for one paint (redraw, as the panel and the menu do);
	//! the eviction takes that paint and the build of the asker the next one, which the view asks for itself; then the
	//! view stops. 'exactlyTwoPaints': the change takes exactly those two paints. Prints the time of each change.
	void settleCase(const QString& label, ccHObject& a, ccHObject& b, const std::vector<ccPointCloud*>& lodClouds, bool exactlyTwoPaints)
	{
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccGLSetRankOrder({&a, &b}, residency); // a above b

		View view(0);
		view.add(&a);
		view.add(&b);
		QVERIFY2(view.showAndPaint(desktop()), "No 3D paint of the view");
		{
			// the scene is centred on the pivot and zoomed out to hold every object
			const QString why = FitPerspective(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		for (ccPointCloud* cloud : lodClouds)
		{
			QVERIFY2(WaitForLOD(*view.win, *cloud, WaitMs), "the LOD structure is not ready");
		}

		// both resident with the fallback budget: the bytes of each
		QVERIFY(view.paintNow() > 0);
		QTest::qWait(100); // any paint that the view asks for
		const std::uint64_t bytesA = residency.bytesOf(a.glResidencyKey());
		const std::uint64_t bytesB = residency.bytesOf(b.glResidencyKey());
		QVERIFY2(bytesA > 0 && bytesB > 0, qPrintable(QString("positive control: both on the cached path (%1, %2)").arg(bytesA).arg(bytesB)));
		const std::uint64_t others = residency.budget().inUse() - bytesA - bytesB;

		// room for the larger one and half the smaller one: only one of the two is resident
		ccGui::ParamStruct params  = ccGui::Parameters();
		params.cloudGPUBudgetBytes = others + std::max(bytesA, bytesB) + std::min(bytesA, bytesB) / 2;
		if (TestControl::Is("room-for-both-objects"))
		{
			// control of the wait below (#268, test TestWindowGPUResidencySettleWaitControl): room for both objects,
			// so 'b' never leaves and the wait must fail the test
			params.cloudGPUBudgetBytes = others + bytesA + bytesB;
		}
		ccGui::Set(params);
		QVERIFY(view.paintNow() > 0);
		const bool firstResidency = QTest::qWaitFor([&]()
		                                            { return residency.bytesOf(b.glResidencyKey()) == 0 && residency.bytesOf(a.glResidencyKey()) == bytesA; },
		                                            WaitMs);
		QVERIFY2(firstResidency, qPrintable(QString("the first residency did not come in %1 ms: 'a' holds %2 of %3, 'b' holds %4")
		                                        .arg(WaitMs)
		                                        .arg(residency.bytesOf(a.glResidencyKey()))
		                                        .arg(bytesA)
		                                        .arg(residency.bytesOf(b.glResidencyKey()))));
		QTest::qWait(100);
		QVERIFY2(residency.bytesOf(a.glResidencyKey()) == bytesA && residency.bytesOf(b.glResidencyKey()) == 0,
		         "positive control: 'a' is resident, 'b' is not");

		constexpr int       Changes = 5;
		std::vector<qint64> times;
		for (int change = 0; change < Changes; ++change)
		{
			// raise the object that is not resident
			ccHObject&          raised      = (change % 2 == 0) ? b : a;
			ccHObject&          lowered     = (change % 2 == 0) ? a : b;
			const std::uint64_t raisedBytes = (change % 2 == 0) ? bytesB : bytesA;
			ccGLSetRankOrder({&raised, &lowered}, residency);

			const qsizetype before = view.paints();
			QElapsedTimer   timer;
			timer.start();
			view.win->redraw(); // the one paint that the change asks for (MainWindow::redrawAll)
			const bool reached = QTest::qWaitFor([&]()
			                                     { return residency.bytesOf(raised.glResidencyKey()) == raisedBytes
				                                          && residency.bytesOf(lowered.glResidencyKey()) == 0; },
			                                     WaitMs);
			const qint64 ms = timer.elapsed();
			// then the view stops
			QTest::qWait(200);
			const QString state = QString("%1, change %2: raised '%3' holds %4 of %5, lowered '%6' holds %7 after %8 ms; %9 paints")
			                          .arg(label)
			                          .arg(change + 1)
			                          .arg(raised.getName())
			                          .arg(residency.bytesOf(raised.glResidencyKey()))
			                          .arg(raisedBytes)
			                          .arg(lowered.getName())
			                          .arg(residency.bytesOf(lowered.glResidencyKey()))
			                          .arg(ms)
			                          .arg(view.paints() - before);
			qInfo("%s", qPrintable(state));
			QVERIFY2(reached, qPrintable("no final residency without input: " + state));
			times.push_back(ms);
			if (exactlyTwoPaints)
			{
				QVERIFY2(view.paints() - before == 2, qPrintable("the eviction paint and the build paint only: " + state));
			}
			QVERIFY2(!residency.settlingIn(reinterpret_cast<std::uintptr_t>(static_cast<ccGLWindowInterface*>(view.win))), qPrintable(state));
		}
		std::sort(times.begin(), times.end());
		qInfo("%s: priority change to final residency: median %lld ms of %d changes (min %lld, max %lld)",
		      qPrintable(label),
		      static_cast<long long>(times[times.size() / 2]),
		      Changes,
		      static_cast<long long>(times.front()),
		      static_cast<long long>(times.back()));
	}

  private Q_SLOTS:
	//! Two small clouds
	void priorityChangeSettlesWithoutInput()
	{
		std::unique_ptr<ccPointCloud> first  = GridCloud("first", 100, 2); // 20,000 points
		std::unique_ptr<ccPointCloud> second = GridCloud("second", 100, 2);
		QVERIFY(first && second);
		settleCase("two clouds of 20,000 points", *first, *second, {}, true);
	}

	//! A mesh family (a ccMesh and a sub-mesh) and a cloud: the family is the target, then the asker
	void priorityChangeSettlesWithMesh()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(20000, grid));
		grid.cloud->setVisible(false); // the vertices draw as the mesh only (as in the application)
		std::unique_ptr<ccPointCloud> cloud = GridCloud("cloud", 100, 2); // 20,000 points
		QVERIFY(cloud);
		settleCase("a mesh of 20,000 triangles and a cloud of 20,000 points", *grid.mesh, *cloud, {}, true);
	}

	//! Two clouds above the LOD minimum: a still frame builds the cache of the raised cloud (#112, owner 2026-11-29)
	void priorityChangeSettlesWithLODClouds()
	{
		ccGui::ParamStruct params = ccGui::Parameters();
		params.minLoDCloudSize    = 1000;
		ccGui::Set(params);
		std::unique_ptr<ccPointCloud> first  = GridCloud("lod first", 250, 8); // 500,000 points
		std::unique_ptr<ccPointCloud> second = GridCloud("lod second", 250, 8);
		QVERIFY(first && second);
		settleCase("two LOD clouds of 500,000 points", *first, *second, {first.get(), second.get()}, false);
	}

	//! The measure of fix round 1: a large mesh and a large cloud (default settings: no LOD below 50M points)
	void priorityChangeSettlesLarge()
	{
		MeshFixtures::Grid grid;
		QVERIFY(MeshFixtures::MakeGrid(2000000, grid));
		grid.cloud->setVisible(false);
		std::unique_ptr<ccPointCloud> cloud = GridCloud("large cloud", 500, 10); // 2,500,000 points
		QVERIFY(cloud);
		settleCase("a mesh of 2,000,000 triangles and a cloud of 2,500,000 points", *grid.mesh, *cloud, {}, false);
	}

  private:
	//! Hiding a resident object lets a refused shown object reach the cache with no input (B-2, #120; controller ruling:
	//! the settle rule covers a hidden object). The hide asks for one paint (redraw, as the DB tree does); the view asks
	//! for the paint that names the hidden object, then for the build paint; then it stops.
	//! 'paintsBeforeHide': paints of the view between the refusal and the hide (an orbit)
	void hiddenCase(int paintsBeforeHide)
	{
		std::unique_ptr<ccPointCloud> a = GridCloud("hidden", 100, 2); // 20,000 points
		// 'b' is a mesh: a refused mesh asks again only through canFit while its budget mark holds (no reserve at each
		// paint, unlike the old VBOs of a cloud), so the time of its refusal is old after many paints
		MeshFixtures::Grid grid;
		QVERIFY(a && MeshFixtures::MakeGrid(20000, grid));
		grid.cloud->setVisible(false); // the vertices draw as the mesh only (as in the application)
		ccMesh* const        b         = grid.mesh.get();
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccGLSetRankOrder({a.get(), b}, residency); // a above b

		View view(0);
		view.add(a.get());
		view.add(b);
		QVERIFY2(view.showAndPaint(desktop()), "No 3D paint of the view");
		{
			// the scene is centred on the pivot and zoomed out to hold every object
			const QString why = FitPerspective(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		// both resident with the fallback budget: the bytes of each
		QVERIFY(view.paintNow() > 0);
		QTest::qWait(100);
		const std::uint64_t bytesA = residency.bytesOf(a->glResidencyKey());
		const std::uint64_t bytesB = residency.bytesOf(b->glResidencyKey());
		QVERIFY2(bytesA > 0 && bytesB > 0, qPrintable(QString("positive control: both on the cached path (%1, %2)").arg(bytesA).arg(bytesB)));
		const std::uint64_t others = residency.budget().inUse() - bytesA - bytesB;

		// room for one of the two: 'a' is resident, 'b' is refused
		ccGui::ParamStruct params  = ccGui::Parameters();
		params.cloudGPUBudgetBytes = others + std::max(bytesA, bytesB) + std::min(bytesA, bytesB) / 2;
		ccGui::Set(params);
		QVERIFY(view.paintNow() > 0);
		QVERIFY(view.paintNow() > 0);
		QTest::qWait(200);
		QVERIFY2(residency.bytesOf(a->glResidencyKey()) == bytesA && residency.bytesOf(b->glResidencyKey()) == 0,
		         "positive control: 'a' is resident, 'b' is not");
		// positive control: with 'a' shown, more paints change nothing
		QVERIFY(view.paintNow() > 0);
		QTest::qWait(200);
		QVERIFY2(residency.bytesOf(b->glResidencyKey()) == 0, "positive control: 'b' stays out while 'a' is shown");
		for (int paint = 0; paint < paintsBeforeHide; ++paint)
		{
			QVERIFY(view.paintNow() > 0);
		}
		QTest::qWait(100);
		QVERIFY2(residency.bytesOf(b->glResidencyKey()) == 0, "positive control: 'b' stays out after the paints before the hide");

		a->setVisible(false);
		const qsizetype before = view.paints();
		view.win->redraw(); // the one paint that the hide asks for
		const bool reached = QTest::qWaitFor([&]()
		                                     { return residency.bytesOf(b->glResidencyKey()) == bytesB && residency.bytesOf(a->glResidencyKey()) == 0; },
		                                     WaitMs);
		QTest::qWait(200); // then the view stops
		const QString state = QString("%1 paints before the hide: 'b' holds %2 of %3, hidden 'a' holds %4; %5 paints")
		                          .arg(paintsBeforeHide)
		                          .arg(residency.bytesOf(b->glResidencyKey()))
		                          .arg(bytesB)
		                          .arg(residency.bytesOf(a->glResidencyKey()))
		                          .arg(view.paints() - before);
		qInfo("%s", qPrintable(state));
		QVERIFY2(reached, qPrintable("no final residency without input: " + state));
		// the hide paint (a becomes hidden), the paint that names it, the build paint
		QVERIFY2(view.paints() - before == 3, qPrintable(state));
		QVERIFY2(!residency.settlingIn(reinterpret_cast<std::uintptr_t>(static_cast<ccGLWindowInterface*>(view.win))), qPrintable(state));
		QVERIFY(residency.budget().inUse() <= residency.budget().limit());
	}

  private Q_SLOTS:
	void hiddenObjectGivesWayWithoutInput()
	{
		hiddenCase(0);
	}

	//! The refusal is older than ClaimExpiryFrames paints at the hide (fix round 1, I-1)
	void hiddenObjectGivesWayLongAfterRefusal()
	{
		hiddenCase(static_cast<int>(ccGLMemoryResidency::ClaimExpiryFrames) + 6);
	}

	//! A stereo paint draws the 3D scene twice (one per eye), and is one frame of the residency
	void stereoPaintIsOneFrame()
	{
		std::unique_ptr<ccPointCloud> cloud = GridCloud("stereo", 50, 2);
		QVERIFY(cloud);
		View view(0);
		view.add(cloud.get());
		QVERIFY2(view.showAndPaint(desktop()), "No 3D paint of the view");
		{
			const QString why = FitPerspective(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		std::uint64_t        before    = residency.frame();
		QCOMPARE(view.paintNow(), qsizetype(1)); // positive control: a mono paint
		QCOMPARE(residency.frame(), before + 1);

		ccGLWindowInterface::StereoParams stereo;
		stereo.glassType = ccGLWindowInterface::StereoParams::RED_BLUE;
		QVERIFY(view.win->enableStereoMode(stereo));
		before = residency.frame();
		QCOMPARE(view.paintNow(), qsizetype(2)); // positive control: one draw of the scene per eye
		QCOMPARE(residency.frame(), before + 1);
		view.win->disableStereoMode();
	}
};

int main(int argc, char** argv)
{
	// as the application (ccApplicationBase): every GL context of the process shares its objects
	QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
	QApplication           app(argc, argv);
	TestWindowGPUResidency test;
	QTEST_SET_MAIN_SOURCE_PATH
	return QTest::qExec(&test, argc, argv);
}

#include "TestWindowGPUResidency.moc"
