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

// Auto-pick of the pivot at the view centre, through the asynchronous depth read (#73)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccHObject.h>
#include <ccPlane.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLFunctions_2_1>
#include <QSignalSpy>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>

// System
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace
{
	//! Size of the view (Qt pixels)
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a request to end, or for a paint (ms)
	constexpr int WaitMs = 5000;
	//! Paints of the paint-loop tests
	constexpr int Paints = 20;

	//! Takes every pending GL error of the current context. \return the first one, or GL_NO_ERROR
	GLenum TakeGLError()
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		if (!context)
		{
			return GL_INVALID_OPERATION;
		}
		GLenum first = GL_NO_ERROR;
		for (int i = 0; i < 32; ++i)
		{
			const GLenum error = context->functions()->glGetError();
			if (error == GL_NO_ERROR)
			{
				break;
			}
			if (first == GL_NO_ERROR)
			{
				first = error;
			}
		}
		return first;
	}

	//! The view of the tests: a ccGLWindow, plus access to protected states that no public function gives
	/** It is built as ccGLWindow::Create builds its window (same surface format).
	 **/
	class TestWindow : public ccGLWindow
	{
	  public:
		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		static TestWindow* Create()
		{
			QSurfaceFormat format = TestWindowFormat();
			return new TestWindow(&format);
		}

		bool requestPending() const
		{
			return autoPickRequestPending();
		}

		bool passSkipped() const
		{
			return autoPickPassSkipped();
		}

		//! While held, the pending request stays pending (the polls do not test it)
		void holdPoll(bool state)
		{
			holdAutoPickPollForTest(state);
		}

		//! What a drag of the mouse sets
		void setMouseMovedState(bool state)
		{
			m_mouseMoved = state;
		}

		bool hasMainFBO() const
		{
			return m_fbo != nullptr;
		}

		//! The count of the paints that the residency asked for (endResidencyFrame); a redraw() starts it again
		int settlePaints() const
		{
			return m_settlePaints;
		}

		void setSettlePaints(int count)
		{
			m_settlePaints = count;
		}

		//! While held, a paint that the view asks for is not asked from Qt (it is not counted either)
		void holdUpdateRequests(bool state)
		{
			m_updateRequestsHeld = state;
		}

		//! Paints that the view asked for (redraw and the like)
		int updateRequests() const
		{
			return m_updateRequests;
		}

		//! Whether the view asked for a paint that has not come
		bool updateAsked() const
		{
			return m_updateAsked;
		}

		void requestUpdate() override
		{
			if (m_updateRequestsHeld)
			{
				return;
			}
			++m_updateRequests;
			m_updateAsked = true;
			ccGLWindow::requestUpdate();
		}

	  protected:
		void paintGL() override
		{
			// before the paint: a request inside the paint is a paint to come
			m_updateAsked = false;
			ccGLWindow::paintGL();
		}

	  private:
		bool m_updateRequestsHeld = false;
		int  m_updateRequests     = 0;
		bool m_updateAsked        = false;

	  public:

		//! The view then paints to the default buffer
		void removeMainFBO()
		{
			m_alwaysUseFBO = false;
			removeFBO();
		}

		bool restoreMainFBO()
		{
			m_alwaysUseFBO = true;
			return initFBO(QOpenGLWidget::width(), QOpenGLWidget::height());
		}

		//! What the resize of the widget calls (with no paint after it)
		void resizeGLOnly(int w, int h)
		{
			onResizeGL(w, h);
		}

		void releaseGL()
		{
			uninitializeGL();
		}
	};

	//! Scenes of the tests. Both are centred on the Z axis; the camera looks down -Z.
	enum class Scene
	{
		//! A 10 x 10 plane at z = 0, and a 2 x 2 plane at z = -10 off the axis.
		//! Box centre: (0, 0, -5). The centre pixel shows the first plane (z = 0), so the pick moves the pivot.
		CenterHit,
		//! Two 2 x 2 planes at x = -4 and x = +4 (z = 0). The centre pixel shows nothing.
		EmptyCenter
	};

	//! One 3D view, on the screen (real paints and buffer swaps)
	class View
	{
	  public:
		TestWindow* win    = nullptr;
		QWidget*    widget = nullptr;

		View()
		{
			win    = TestWindow::Create();
			widget = win;
			widget->setWindowFlag(Qt::FramelessWindowHint, true);
			widget->resize(ViewWidth, ViewHeight);
			widget->move(0, 0);
			win->setAutoPickPivotAtCenter(true);
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
			// the signal comes in the 3D pass, after the pivot symbol
			QObject::connect(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D, win->signalEmitter(), [this]()
			                 { m_paintPivots.push_back(pivot()); });
			QObject::connect(win->signalEmitter(), &ccGLWindowSignalEmitter::pivotPointChanged, win->signalEmitter(), [this](const CCVector3d& P)
			                 { m_pivotChanges.push_back(P); });
			m_sceneRoot.addChild(&m_sceneChild, ccHObject::DP_NONE);
		}

		~View()
		{
			m_spy.reset();
			win->setSceneDB(nullptr);
			clearScene();
			delete widget;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		//! Puts the objects of a scene in the view (the former ones go)
		void setScene(Scene scene)
		{
			clearScene();
			auto add = [this](PointCoordinateType size, double x, double y, double z)
			{
				ccGLMatrix trans;
				trans.setTranslation(CCVector3(static_cast<PointCoordinateType>(x), static_cast<PointCoordinateType>(y), static_cast<PointCoordinateType>(z)));
				m_planes.emplace_back(new ccPlane(size, size, &trans));
				win->addToOwnDB(m_planes.back().get());
			};
			switch (scene)
			{
			case Scene::CenterHit:
				add(10, 0, 0, 0);
				add(2, 3, 3, -10);
				break;
			case Scene::EmptyCenter:
				add(2, -4, 0, 0);
				add(2, 4, 0, 0);
				break;
			}
		}

		//! Adds a square plane to the scene, parallel to XY, with its centre at (x, y, z). The camera does not change.
		void addPlane(PointCoordinateType size, double x, double y, double z)
		{
			ccGLMatrix trans;
			trans.setTranslation(CCVector3(static_cast<PointCoordinateType>(x), static_cast<PointCoordinateType>(y), static_cast<PointCoordinateType>(z)));
			m_planes.emplace_back(new ccPlane(size, size, &trans));
			win->addToOwnDB(m_planes.back().get());
		}

		//! Distance on the screen (GL pixels) between two points, with the camera of the view (-1: one does not project)
		double pixelsBetween(const CCVector3d& a, const CCVector3d& b)
		{
			ccGLCameraParameters camera;
			win->getGLCameraParameters(camera);
			CCVector3d a2D;
			CCVector3d b2D;
			if (!camera.project(a, a2D) || !camera.project(b, b2D))
			{
				return -1.0;
			}
			return std::hypot(b2D.x - a2D.x, b2D.y - a2D.y);
		}

		//! Mono, perspective, camera on +Z looking down -Z; then the view rule (FitViewToObjects)
		/** \return FitViewToObjects: empty when the rule holds
		 **/
		QString fitView()
		{
			if (win->stereoModeIsEnabled())
			{
				win->disableStereoMode();
			}
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = true;
			params.objectCenteredView   = true;
			params.viewMat.toIdentity();
			win->setViewportParameters(params);
			return FitViewToObjects(*win);
		}

		//! As fitView, with the view turned 0.35 rad (about 20 degrees) about X (a camera matrix with no exact value)
		/** The centre pixel of Scene::CenterHit still shows the first plane (z = 0).
		 **/
		QString fitTiltedView()
		{
			if (win->stereoModeIsEnabled())
			{
				win->disableStereoMode();
			}
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = true;
			params.objectCenteredView   = true;
			params.viewMat.initFromParameters(0.35, CCVector3d(1, 0, 0), CCVector3d(0, 0, 0));
			win->setViewportParameters(params);
			return FitViewToObjects(*win);
		}

		//! Whether each 3D pass draws the pivot symbol (as the pivot setting "always visible", with a scene in the view)
		/** The view draws the symbol only with a child in its scene DB. The scene DB changes the camera: fit the view after.
		 **/
		void showPivotSymbol(bool state)
		{
			win->setPivotVisibility(state ? ccGLWindowInterface::PIVOT_ALWAYS_SHOW : ccGLWindowInterface::PIVOT_SHOW_ON_MOVE);
			win->setSceneDB(state ? &m_sceneRoot : nullptr);
		}

		//! The pivot of the view at each of its 3D passes, in the order of the paints
		const std::vector<CCVector3d>& paintPivots() const
		{
			return m_paintPivots;
		}

		//! Each pivot that the view got (setPivotPoint), in the order of the calls
		const std::vector<CCVector3d>& pivotChanges() const
		{
			return m_pivotChanges;
		}

		//! Positive control of a "no paint" test: here, a pick that changes the pivot gets one paint by itself
		/** It proves that the test sees such a paint. Before the fix of #235 no paint comes, so it fails.
		    The reads are as the test set them (SetAsyncAutoPickEnabled).
		    \return an empty text, or what failed
		 **/
		QString changedPivotGetsItsPaint()
		{
			const QString why = prepareStillView(Scene::CenterHit, true);
			if (!why.isEmpty())
			{
				return why;
			}
			const CCVector3d start = pivot();
			if (!paintNow())
			{
				return "no 3D paint";
			}
			const std::size_t painted = m_paintPivots.size();
			if (!QTest::qWaitFor([this]()
			                     { return atRest(); },
			                     WaitMs))
			{
				return "the view is not at rest";
			}
			if ((pivot() - start).norm() <= 1.0e-3)
			{
				return "the pick did not change the pivot";
			}
			if (m_paintPivots.size() - painted != 1)
			{
				return QString("%1 3D passes after a change of the pivot, 1 expected").arg(m_paintPivots.size() - painted);
			}
			return {};
		}

		//! Whether nothing is left that paints with no input: no pending request, no paint asked for
		/** A pick that has not ended is a pending request. The queued calls run first (a redraw asked "after the paint").
		 **/
		bool atRest()
		{
			QCoreApplication::processEvents();
			return !win->requestPending() && !win->updateAsked();
		}

		//! Depth reads of the last paint: requests started and synchronous reads
		std::uint32_t picksOfLastPaint() const
		{
			return win->lastDrawStats().pickRequestsStarted + win->lastDrawStats().pickReadsSynchronous;
		}

		//! Shift of the camera of prepareStillView along X (the planes are 10 wide: the centre pixel stays on the first plane)
		static constexpr double OffAxisShift = 0.5;
		//! The least move of the pivot on the screen that a pick of prepareStillView makes (GL pixels; the rule limit is 1)
		static constexpr double MinPickMovePixels = 5.0;

		//! Distance on the screen (GL pixels) from the pivot to the window point that the auto-pick reads
		/** From the camera of the view and the centre pixel only: no pick runs. -1 when the pivot does not project.
		 **/
		double pivotPixelsFromPick()
		{
			ccGLCameraParameters camera;
			win->getGLCameraParameters(camera);
			CCVector3d onScreen;
			if (!camera.project(pivot(), onScreen))
			{
				return -1.0;
			}
			// the centre pixel, as a GL window point (origin: lower left)
			const double x = win->glWidth() / 2;
			const double y = win->glHeight() - 1 - win->glHeight() / 2;
			return std::hypot(onScreen.x - x, onScreen.y - y);
		}

		//! A scene in a view that fits it (tilted or not), with no paint and no pick left to come
		/** The paints that the set-up asks for are held: the next paint is the one that the test makes (paintNow).
		    The pivot is the box centre, and the camera is off the axis of the pivot (see OffAxisShift).
		    \return an empty text, or what failed
		 **/
		QString prepareStillView(Scene scene, bool symbolDrawn, bool tilted = true, bool stereo = false)
		{
			// the paints and the picks of the former test end
			win->holdUpdateRequests(false);
			if (!QTest::qWaitFor([this]()
			                     { return atRest(); },
			                     WaitMs))
			{
				return "the view of the former test is not at rest";
			}
			win->holdUpdateRequests(true);
			setScene(scene);
			showPivotSymbol(symbolDrawn);
			QString why = tilted ? fitTiltedView() : fitView();
			if (why.isEmpty())
			{
				// the fit view has the pivot on the camera axis, 1 pixel from the point of the pick: the limit of
				// the 1 pixel rule. The camera goes to the side, so the pick moves the pivot by some pixels
				why = shiftCamera(OffAxisShift);
			}
			if (!why.isEmpty())
			{
				win->holdUpdateRequests(false);
				return "View rule: " + why;
			}
			const double pixels = pivotPixelsFromPick();
			if (!(pixels >= MinPickMovePixels))
			{
				win->holdUpdateRequests(false);
				return QString("the pivot is %1 pixels from the point of the pick, at least %2 expected").arg(pixels).arg(MinPickMovePixels);
			}
			if (stereo && !win->enableStereoMode(ccGLWindowInterface::StereoParams()))
			{
				win->holdUpdateRequests(false);
				return "no stereo mode";
			}
			win->holdUpdateRequests(false);
			return {};
		}

		//! Shows the view on the screen and waits for its first 3D paint
		bool show()
		{
			widget->show();
			if (!QTest::qWaitForWindowExposed(widget, WaitMs))
			{
				return false;
			}
			return QTest::qWaitFor([this]()
			                       { return m_spy->count() > 0; },
			                       WaitMs);
		}

		//! One 3D paint now, with no buffer swap and no event loop (so no timer runs)
		/** QOpenGLWidget::grabFramebuffer paints the widget at once. QWidget::repaint does not: Qt defers it
		    while a former frame waits for its swap.
		**/
		bool paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() > count;
		}

		//! One 3D paint through the event loop: a real paint with its buffer swap (the poll timer can run too)
		bool paintAndSwap()
		{
			const qsizetype count = m_spy->count();
			win->redraw();
			return QTest::qWaitFor([this, count]()
			                       { return m_spy->count() > count; },
			                       WaitMs);
		}

		qsizetype paintCount() const
		{
			return m_spy->count();
		}

		//! Runs the event loop until no request is pending, with no paint (only the poll timer can end it)
		/** \return false when a paint came, or when the request is still pending after WaitMs
		 **/
		bool waitRequestEndsWithoutPaint()
		{
			const qsizetype count = m_spy->count();
			widget->setUpdatesEnabled(false);
			const bool ended = QTest::qWaitFor([this]()
			                                   { return !win->requestPending(); },
			                                   WaitMs);
			widget->setUpdatesEnabled(true);
			return ended && m_spy->count() == count;
		}

		CCVector3d pivot() const
		{
			return win->getViewportParameters().getPivotPoint();
		}

		CCVector3d cameraCenter() const
		{
			return win->getViewportParameters().getCameraCenter();
		}

		//! The view rule, then the camera 1.5 times farther from the pivot (room for a camera shift)
		QString fitViewWithMargin()
		{
			const QString why = fitView();
			if (!why.isEmpty())
			{
				return why;
			}
			const CCVector3d pivotPoint = pivot();
			win->setCameraPos(pivotPoint + (cameraCenter() - pivotPoint) * 1.5);
			return CheckViewHoldsObjects(*win);
		}

		//! Moves the camera along X with no mouse (the view keeps its direction). Then checks the view rule.
		QString shiftCamera(double dx)
		{
			win->setCameraPos(cameraCenter() + CCVector3d(dx, 0, 0));
			return CheckViewHoldsObjects(*win);
		}

	  private:
		void clearScene()
		{
			if (!win)
			{
				return;
			}
			if (win->getOpenGLContext())
			{
				// the planes own GL objects
				win->doMakeCurrent();
			}
			for (auto& plane : m_planes)
			{
				win->removeFromOwnDB(plane.get());
			}
			m_planes.clear();
		}

		std::vector<std::unique_ptr<ccPlane>> m_planes;
		std::unique_ptr<QSignalSpy>           m_spy;
		std::vector<CCVector3d>               m_paintPivots;
		std::vector<CCVector3d>               m_pivotChanges;
		//! The scene DB of showPivotSymbol: one child with nothing to draw
		ccHObject m_sceneRoot{"scene"};
		ccHObject m_sceneChild{"child"};
	};

	QString VectorText(const CCVector3d& v)
	{
		return QString("(%1, %2, %3)").arg(v.x, 0, 'g', 12).arg(v.y, 0, 'g', 12).arg(v.z, 0, 'g', 12);
	}

	bool SamePoint(const CCVector3d& a, const CCVector3d& b, double tolerance)
	{
		return (a - b).norm() <= tolerance;
	}
} // namespace

//! Gives the view of the test case with a scene, in the view rule, and leaves the test when that fails
#define PREPARE_VIEW(view, scene) \
	QVERIFY2(m_view, "No view"); \
	View& view = *m_view; \
	view.setScene(scene); \
	do \
	{ \
		const QString why = view.fitView(); \
		QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why)); \
	} while (false)

//! Auto-pick of the pivot at the view centre through the asynchronous depth read (needs an OpenGL context)
class TestWindowAutoPick : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir         m_settingsDir;
	std::unique_ptr<View> m_view;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowAutoPick"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		QString harnessRenderer;
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
			harnessRenderer = GLString(GL_RENDERER);
		}

		ccGLDrawStats::SetEnabled(true);

		m_view.reset(new View);
		m_view->setScene(Scene::CenterHit);
		QVERIFY2(m_view->show(), "No 3D paint of the view");
		m_view->win->doMakeCurrent();
		const QString viewRenderer = GLString(GL_RENDERER);
		qInfo("TestWindowAutoPick: view GL_RENDERER = '%s', GL_VERSION = '%s', GL size = %d x %d, main FBO = %d",
		      qPrintable(viewRenderer),
		      qPrintable(GLString(GL_VERSION)),
		      m_view->win->glWidth(),
		      m_view->win->glHeight(),
		      m_view->win->hasMainFBO() ? 1 : 0);
		QCOMPARE(viewRenderer, harnessRenderer);
	}

	void init()
	{
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		if (m_view)
		{
			m_view->win->setMouseMovedState(false);
			m_view->win->holdPoll(false);
			m_view->win->setAutoPickPivotAtCenter(true);
			m_view->win->holdUpdateRequests(false);
			if (m_view->win->stereoModeIsEnabled())
			{
				m_view->win->disableStereoMode();
			}
			m_view->showPivotSymbol(false);
		}
	}

	void cleanupTestCase()
	{
		m_view.reset();
		ccGLDrawStats::SetEnabled(false);
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
	}

	void asyncIsTheDefault()
	{
		QVERIFY(ccGLWindowInterface::IsAsyncAutoPickEnabled());
		ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		QVERIFY(!ccGLWindowInterface::IsAsyncAutoPickEnabled());
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
	}

	//! A 3D paint sets the limit of the cloud budget from the display setting (#71): a change applies at the next frame
	void paintAppliesCloudBudgetSetting()
	{
		PREPARE_VIEW(view, Scene::CenterHit);

		const ccGui::ParamStruct saved = ccGui::Parameters();
		ccGui::ParamStruct       params = saved;

		params.cloudGPUBudgetBytes = 5ull << 30;
		ccGui::Set(params);
		QVERIFY(view.paintNow());
		QCOMPARE(ccGLProcessMemoryResidency().budget().limit(), std::uint64_t(5ull << 30));

		params.cloudGPUBudgetBytes = 3ull << 30;
		ccGui::Set(params);
		QVERIFY(view.paintNow());
		QCOMPARE(ccGLProcessMemoryResidency().budget().limit(), std::uint64_t(3ull << 30));

		// automatic: the value of the context of this view
		params.cloudGPUBudgetBytes = 0;
		ccGui::Set(params);
		QVERIFY(view.paintNow());
		view.win->doMakeCurrent();
		QOpenGLFunctions_2_1 viewGL;
		QVERIFY(viewGL.initializeOpenGLFunctions());
		QCOMPARE(ccGLProcessMemoryResidency().budget().limit(), ccGLAutomaticBudget(&viewGL));
		QVERIFY(ccGui::KnownAutomaticCloudGPUBudget() > 0);

		ccGui::Set(saved);
		ccGLProcessMemoryResidency().budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}

	//! A 3D paint runs the frame hooks of the residency (#112): a new frame, the focus setting, the trim, the end-of-paint release
	void paintRunsResidencyFrameHooks()
	{
		PREPARE_VIEW(view, Scene::CenterHit);

		const ccGui::ParamStruct saved     = ccGui::Parameters();
		ccGui::ParamStruct       params    = saved;
		ccGLMemoryResidency&     residency = ccGLProcessMemoryResidency();

		// each paint starts a frame and applies the focus setting
		params.gpuFocusSelection = true;
		ccGui::Set(params);
		const std::uint64_t frameBefore = residency.frame();
		QVERIFY(view.paintNow());
		QVERIFY(residency.frame() > frameBefore);
		QVERIFY(residency.focusSelection());
		params.gpuFocusSelection = false;
		ccGui::Set(params);
		QVERIFY(view.paintNow());
		QVERIFY(!residency.focusSelection());

		// a lower setting names the least important holder in the paint, and the end of the same paint releases it
		constexpr std::uint64_t MiB   = 1ull << 20;
		const std::uint64_t     scene = residency.budget().inUse();
		int                     released = 0;
		{
			// no rank: the least important holder of the process
			ccGLMemoryReservation holder(residency, std::numeric_limits<std::uint64_t>::max());
			residency.budget().setLimit(scene + 2 * MiB);
			QVERIFY(holder.resize(MiB));
			holder.setOnEvict(
			    [&]()
			    {
				    ++released;
				    holder.clear();
			    });

			params.cloudGPUBudgetBytes = scene + MiB - 1; // one byte too few for the scene and the holder
			ccGui::Set(params);
			QVERIFY(view.paintNow());
			QCOMPARE(released, 1);
			QCOMPARE(holder.bytes(), std::uint64_t(0));
			QCOMPARE(residency.budget().inUse(), scene); // positive control: the scene is not a target
		}

		ccGui::Set(saved);
		residency.budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}

	//! 20 paints: the paints start requests and never read the depth synchronously
	void twentyPaintsNeverWait()
	{
		PREPARE_VIEW(view, Scene::CenterHit);

		std::uint64_t started = 0;
		std::uint64_t waits   = 0;
		for (int i = 0; i < Paints; ++i)
		{
			QVERIFY(view.paintNow());
			const ccGLDrawStats& stats = view.win->lastDrawStats();
			started += stats.pickRequestsStarted;
			waits += stats.pickReadsNotReady + stats.pickReadsSynchronous;
		}
		QCOMPARE(waits, std::uint64_t(0));
		// positive control: the auto-pick ran (a request needs the former one to be read)
		QVERIFY2(started >= Paints / 2, qPrintable(QString("%1 requests in %2 paints").arg(started).arg(Paints)));
		QVERIFY(view.waitRequestEndsWithoutPaint());
		// the pivot is on the first plane
		QVERIFY2(std::abs(view.pivot().z) < 1.0e-3, qPrintable(VectorText(view.pivot())));
	}

	//! With real paints and buffer swaps, the poll at the start of a paint takes less than 1 ms
	void realSwapPollUnderOneMs()
	{
		PREPARE_VIEW(view, Scene::CenterHit);

		std::int64_t maxPollNs = 0;
		int          polls     = 0;
		for (int i = 0; i < Paints; ++i)
		{
			QVERIFY(view.paintAndSwap());
			const ccGLDrawStats& stats = view.win->lastDrawStats();
			if (stats.pickPollNs > 0)
			{
				++polls;
				maxPollNs = std::max(maxPollNs, stats.pickPollNs);
			}
			QCOMPARE(stats.pickReadsSynchronous, std::uint32_t(0));
		}
		qInfo("realSwapPollUnderOneMs: max poll time = %.3f ms over %d polls in %d paints", maxPollNs / 1.0e6, polls, Paints);
		// positive control: the paints polled pending requests (the timer polls the others)
		QVERIFY2(polls >= Paints / 4, qPrintable(QString("%1 polls in %2 paints").arg(polls).arg(Paints)));
		QVERIFY2(maxPollNs < 1000000, qPrintable(QString("a poll took %1 ms").arg(maxPollNs / 1.0e6)));
	}

	//! For a still view, the pivot of the asynchronous read equals the pivot of the synchronous read
	void stillViewPivotEqualsSyncPivot()
	{
		// synchronous read (as before #73)
		PREPARE_VIEW(view, Scene::CenterHit);
		ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickReadsSynchronous, std::uint32_t(1));
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(0));
		const CCVector3d syncPivot = view.pivot();
		// positive control: the pick moved the pivot from the box centre (z = -5) to the first plane (z = 0)
		QVERIFY2(std::abs(start.z + 5.0) < 1.0e-6, qPrintable(VectorText(start)));
		QVERIFY2(std::abs(syncPivot.z) < 1.0e-3, qPrintable(VectorText(syncPivot)));

		// asynchronous read, from the same view
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		{
			const QString why = view.fitView();
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		QVERIFY(SamePoint(view.pivot(), start, 1.0e-9));
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QCOMPARE(view.win->lastDrawStats().pickReadsSynchronous, std::uint32_t(0));
		// the paint does not change the pivot: the result comes later
		QVERIFY(SamePoint(view.pivot(), start, 1.0e-9));
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY2(SamePoint(view.pivot(), syncPivot, 1.0e-9),
		         qPrintable(VectorText(view.pivot()) + " / sync " + VectorText(syncPivot)));
	}

	//! A paint of a view that the mouse moves starts no request (the result would be dropped)
	void mouseMovedStartsNoRequest()
	{
		PREPARE_VIEW(view, Scene::CenterHit);
		const CCVector3d start = view.pivot();

		view.win->setMouseMovedState(true);
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(0));
		QCOMPARE(view.win->lastDrawStats().pickReadsSynchronous, std::uint32_t(0));
		QVERIFY(!view.win->requestPending());
		QVERIFY(SamePoint(view.pivot(), start, 1.0e-9));

		// positive control: the same paint with a still mouse starts one
		view.win->setMouseMovedState(false);
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.waitRequestEndsWithoutPaint());
	}

	//! A resize with a pending request cancels it: the pivot does not change, no GL error
	void resizeCancels()
	{
		PREPARE_VIEW(view, Scene::CenterHit);
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		view.win->doMakeCurrent();
		TakeGLError();
		view.win->resizeGLOnly(ViewWidth - 20, ViewHeight - 20);
		QVERIFY(!view.win->requestPending());
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY2(SamePoint(view.pivot(), start, 1.0e-9), qPrintable(VectorText(view.pivot())));
		view.win->doMakeCurrent();
		QCOMPARE(static_cast<int>(TakeGLError()), GL_NO_ERROR);

		// positive control: back to the size of the widget, the same paint moves the pivot
		view.win->resizeGLOnly(view.widget->width(), view.widget->height());
		{
			const QString why = view.fitView();
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY2(std::abs(view.pivot().z) < 1.0e-3, qPrintable(VectorText(view.pivot())));
	}

	//! A change of the main FBO with a pending request cancels it
	void fboChangeCancels()
	{
		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY(view.win->hasMainFBO());
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		view.win->doMakeCurrent();
		TakeGLError();
		view.win->removeMainFBO();
		QVERIFY(!view.win->requestPending());
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY(SamePoint(view.pivot(), start, 1.0e-9));
		view.win->doMakeCurrent();
		QCOMPARE(static_cast<int>(TakeGLError()), GL_NO_ERROR);

		// without the main FBO (the default buffer): still a request, and the pivot moves
		{
			const QString why = view.fitView();
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY2(std::abs(view.pivot().z) < 1.0e-3, qPrintable(VectorText(view.pivot())));

		// the FBO back: the request is cancelled again
		{
			const QString why = view.fitView();
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());
		QVERIFY(view.win->restoreMainFBO());
		QVERIFY(!view.win->requestPending());
		QVERIFY(view.paintNow());
		QVERIFY(view.waitRequestEndsWithoutPaint());
	}

	//! Stereo: the synchronous read, as before #73
	void stereoKeepsSyncPick()
	{
		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY(view.win->enableStereoMode(ccGLWindowInterface::StereoParams()));
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		const ccGLDrawStats stats = view.win->lastDrawStats();
		view.win->disableStereoMode();

		QCOMPARE(stats.pickRequestsStarted, std::uint32_t(0));
		// one read: the left pass only
		QCOMPARE(stats.pickReadsSynchronous, std::uint32_t(1));
		QVERIFY(!view.win->requestPending());
		// the pivot moved in the paint, from the box centre to the first plane
		QVERIFY2(!SamePoint(view.pivot(), start, 1.0e-3), qPrintable(VectorText(view.pivot())));
		QVERIFY2(std::abs(view.pivot().z) < 1.0e-3, qPrintable(VectorText(view.pivot())));
	}

	//! No geometry at the centre pixel: the request ends, and the pivot does not change
	void emptyCenterKeepsPivot()
	{
		PREPARE_VIEW(view, Scene::EmptyCenter);
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		// positive control: a request ran
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY2(SamePoint(view.pivot(), start, 0.0), qPrintable(VectorText(view.pivot())));
	}

	//! The request is unprojected with the camera of its frame, not with the live camera
	void requestUsesItsOwnCamera()
	{
		constexpr double Shift = 2.0;

		// the point of the first camera, from the synchronous read
		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		QVERIFY(view.paintNow());
		const CCVector3d syncPivot = view.pivot();
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);

		// the same view, asynchronous read; then the live camera moves before the result
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		QVERIFY(SamePoint(view.cameraCenter(), firstCamera, 1.0e-9));
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		QVERIFY(view.waitRequestEndsWithoutPaint());

		QVERIFY2(SamePoint(view.pivot(), syncPivot, 1.0e-9),
		         qPrintable(VectorText(view.pivot()) + " / first camera " + VectorText(syncPivot)));
		// positive control: the live camera would give a point about 'Shift' away
		QVERIFY2(std::abs(view.pivot().x - (firstCamera.x + Shift)) > Shift / 2, qPrintable(VectorText(view.pivot())));
	}

	//! A camera change while a request is pending: with no more input, the pivot ends as the point of the final camera
	void cameraChangeWhilePendingEndsWithFinalPivot()
	{
		constexpr double Shift = 2.0;

		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		// the request stays pending over the next paint (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(0));
		QVERIFY(view.win->passSkipped());
		view.win->holdPoll(false);

		// no more input: the timer ends the first request, a redraw starts the request of the final camera
		const qsizetype paints = view.paintCount();
		QVERIFY(QTest::qWaitFor([&view, paints]()
		                        { return view.paintCount() > paints && !view.win->requestPending() && !view.win->passSkipped(); },
		                        WaitMs));
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x - (firstCamera.x + Shift)) < 1.0e-9, qPrintable(VectorText(finalCamera)));
		// the centre ray of the final camera (looking down -Z) hits the first plane at x = camera x
		QVERIFY2(std::abs(view.pivot().x - finalCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3,
		         qPrintable(VectorText(view.pivot()) + " / final camera " + VectorText(finalCamera)));
	}

	void pickedPivotPaintsAgain_data()
	{
		QTest::addColumn<bool>("async");
		QTest::addColumn<bool>("stereo");
		QTest::addColumn<bool>("symbolDrawn");
		QTest::addColumn<int>("expectedPasses");
		// one paint for one change of the pivot: the paint of the new pivot runs a pick too, and that pick asks for no paint
		QTest::newRow("asynchronous read") << true << false << true << 1;
		QTest::newRow("synchronous read") << false << false << true << 1;
		// stereo reads synchronously; one paint has two 3D passes (two eyes)
		QTest::newRow("stereo") << true << true << true << 2;
		// the paint comes whether or not the pivot symbol is drawn (owner, 2026-12-04)
		QTest::newRow("asynchronous read, symbol not drawn") << true << false << false << 1;
		QTest::newRow("synchronous read, symbol not drawn") << false << false << false << 1;
	}

	//! The auto-pick changes the pivot and no input comes: the view paints once by itself, with the new pivot (#235)
	void pickedPivotPaintsAgain()
	{
		QFETCH(bool, async);
		QFETCH(bool, stereo);
		QFETCH(bool, symbolDrawn);
		QFETCH(int, expectedPasses);
		// a depth read of a tilted plane gives the plane within this distance
		constexpr double PlaneTolerance = 0.05;

		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		ccGLWindowInterface::SetAsyncAutoPickEnabled(async);
		{
			const QString why = view.prepareStillView(Scene::CenterHit, symbolDrawn, true, stereo);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}

		// the last paint of a move: its pick moves the pivot from the box centre (z = -5) to the first plane (z = 0)
		const CCVector3d start = view.pivot();
		QVERIFY2(std::abs(start.z + 5.0) < 1.0e-6, qPrintable(VectorText(start)));
		const std::size_t changes = view.pivotChanges().size();
		QVERIFY(view.paintNow());
		const std::size_t painted = view.paintPivots().size();
		QCOMPARE(view.picksOfLastPaint(), std::uint32_t(1));
		QVERIFY(QTest::qWaitFor([&view, changes]()
		                        { return view.pivotChanges().size() > changes; },
		                        WaitMs));
		// the first pivot that the view got: the point of that pick (a later pick can give another value)
		const CCVector3d picked = view.pivotChanges()[changes];
		QVERIFY2(!SamePoint(picked, start, 1.0e-3), qPrintable(VectorText(picked)));
		QVERIFY2(std::abs(picked.z) < PlaneTolerance, qPrintable(VectorText(picked)));

		// no input from here. The view comes to rest (the wait is a guard against a hang: a chain of paints never rests)
		QVERIFY2(QTest::qWaitFor([&view]()
		                         { return view.atRest(); },
		                         WaitMs),
		         qPrintable(QString("the view is not at rest after %1 paints").arg(view.paintPivots().size() - painted)));
		QCOMPARE(static_cast<int>(view.paintPivots().size() - painted), expectedPasses);
		// that paint drew the 3D layer (and the symbol in it, when it is drawn) with the picked point as the pivot
		for (std::size_t i = painted; i < view.paintPivots().size(); ++i)
		{
			QVERIFY2(SamePoint(view.paintPivots()[i], picked, 0.0),
			         qPrintable(VectorText(view.paintPivots()[i]) + " / picked " + VectorText(picked)));
		}
		// positive control of the count: the paint of the new pivot ran its own pick (the next link of a chain),
		// and that pick ended (at rest)
		QCOMPARE(view.picksOfLastPaint(), std::uint32_t(1));
		QVERIFY2(std::abs(view.pivot().z) < PlaneTolerance, qPrintable(VectorText(view.pivot())));
	}

	//! The point of a request comes at the start of a paint that has no 3D layer to draw: that paint draws the 3D layer (#235)
	void pickedPivotAtPaintStartDrawsInThatPaint()
	{
		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		// not tilted: the change of the pivot leaves the camera centre, so only the auto-pick asks for the 3D layer
		{
			const QString why = view.prepareStillView(Scene::CenterHit, true, false);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());
		// the GPU ends its commands: the depth of the request is ready for the next poll
		view.win->doMakeCurrent();
		QOpenGLContext::currentContext()->functions()->glFinish();
		QVERIFY(view.win->requestPending());
		QVERIFY(SamePoint(view.pivot(), start, 0.0));

		const std::size_t painted  = view.paintPivots().size();
		const int         requests = view.win->updateRequests();
		// a paint now, with no event loop before it (the poll timer cannot end the request first).
		// Not paintNow: the 3D layer is not deprecated here
		view.win->grabFramebuffer();
		// positive control: the poll at the start of that paint ended the request (the point of the first plane, z = 0)
		QVERIFY2(std::abs(view.pivot().z) < 1.0e-3, qPrintable(VectorText(view.pivot())));
		// that paint drew the 3D layer, with the picked point as the pivot
		QCOMPARE(view.paintPivots().size() - painted, std::size_t(1));
		// and no other paint comes
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		QCOMPARE(view.win->updateRequests() - requests, 0);
		QCOMPARE(view.paintPivots().size() - painted, std::size_t(1));
		QVERIFY2(std::abs(view.paintPivots()[painted].z) < 1.0e-3, qPrintable(VectorText(view.paintPivots()[painted])));
	}

	//! A 3D mouse stops moving the view (as cc3DMouseEndMotion): the paint of the stop picks, and draws the picked pivot (#235)
	/** Owner, 2026-12-04: the pick of the stop sets the pivot in the paint of the stop, before the pivot symbol.
	    So one 3D pass comes, not two. The scene has no cloud of the LOD size (TestWindowStopPaint has one).
	**/
	void motionEndOf3DMousePaintsThePickedPivot()
	{
		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		{
			const QString why = view.prepareStillView(Scene::CenterHit, true);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		const CCVector3d start = view.pivot();

		// the 3D mouse moves the view (as cc3DMouseBeginMotion, then a frame of motion)
		view.win->setLODEnabled(true);
		view.win->set3DMouseActive(true);
		{
			const QString why = view.shiftCamera(0.5);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		view.win->redraw(false, true);
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		// positive control: a paint of a moving view runs no pick, and the pivot stays
		QCOMPARE(view.picksOfLastPaint(), std::uint32_t(0));
		QVERIFY2(SamePoint(view.pivot(), start, 0.0), qPrintable(VectorText(view.pivot())));

		// the motion ends (as cc3DMouseEndMotion with LOD on). No input after it
		const std::size_t painted = view.paintPivots().size();
		const std::size_t changes = view.pivotChanges().size();
		view.win->set3DMouseActive(false);
		view.win->redraw();
		QVERIFY2(QTest::qWaitFor([&view]()
		                         { return view.atRest(); },
		                         WaitMs),
		         qPrintable(QString("the view is not at rest after %1 paints").arg(view.paintPivots().size() - painted)));

		// the pick of the stop moved the pivot from the box centre to the first plane
		QVERIFY(view.pivotChanges().size() > changes);
		const CCVector3d picked = view.pivotChanges()[changes];
		QVERIFY2(!SamePoint(picked, start, 1.0e-3), qPrintable(VectorText(picked)));
		// one 3D pass: the paint of the stop, with the picked pivot
		QCOMPARE(view.paintPivots().size() - painted, std::size_t(1));
		QVERIFY2(SamePoint(view.paintPivots()[painted], picked, 0.0),
		         qPrintable(VectorText(view.paintPivots()[painted]) + " / picked " + VectorText(picked)));
		QCOMPARE(view.pivotChanges().size() - changes, std::size_t(1));
	}

	void unchangedPivotDoesNotPaint_data()
	{
		QTest::addColumn<bool>("async");
		QTest::addColumn<int>("scene");
		QTest::newRow("asynchronous read, same point") << true << static_cast<int>(Scene::CenterHit);
		QTest::newRow("synchronous read, same point") << false << static_cast<int>(Scene::CenterHit);
		// as upstream: no geometry at the centre pixel leaves the pivot
		QTest::newRow("asynchronous read, no point") << true << static_cast<int>(Scene::EmptyCenter);
		QTest::newRow("synchronous read, no point") << false << static_cast<int>(Scene::EmptyCenter);
	}

	//! A paint from outside, of a still view: its pick leaves the pivot on its pixel, and asks for no paint
	void unchangedPivotDoesNotPaint()
	{
		QFETCH(bool, async);
		QFETCH(int, scene);

		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		ccGLWindowInterface::SetAsyncAutoPickEnabled(async);
		{
			// a "no paint" result counts only if this test sees the paint of a changed pivot
			const QString why = view.changedPivotGetsItsPaint();
			QVERIFY2(why.isEmpty(), qPrintable("positive control: " + why));
		}
		{
			const QString why = view.prepareStillView(static_cast<Scene>(scene), true);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}

		// the pivot gets the point of this view, if there is one
		QVERIFY(view.paintNow());
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		const CCVector3d pivot = view.pivot();

		// one paint from outside, of the same view
		const int requests = view.win->updateRequests();
		QVERIFY(view.paintNow());
		const std::size_t painted = view.paintPivots().size();
		// positive control: a pick ran
		QCOMPARE(view.picksOfLastPaint(), std::uint32_t(1));
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		// no paint, and none asked for. The pick of a still view can differ by a rounding error: far below one pixel
		QCOMPARE(view.paintPivots().size() - painted, std::size_t(0));
		QCOMPARE(view.win->updateRequests(), requests);
		QVERIFY2(SamePoint(view.pivot(), pivot, 1.0e-6), qPrintable(VectorText(view.pivot()) + " / " + VectorText(pivot)));
	}

	void onePixelRule_data()
	{
		QTest::addColumn<bool>("async");
		QTest::newRow("asynchronous read") << true;
		QTest::newRow("synchronous read") << false;
	}

	//! A pivot change of 3 pixels on the screen gets exactly one paint; a change of a quarter of a pixel gets none
	/** Owner, 2026-12-04: a pivot change whose screen displacement is below 1 pixel counts as no change.
	 **/
	void onePixelRule()
	{
		QFETCH(bool, async);

		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		ccGLWindowInterface::SetAsyncAutoPickEnabled(async);
		// not tilted: a new pivot at the same depth leaves the camera, so the pick gives the same point again
		{
			const QString why = view.prepareStillView(Scene::CenterHit, true, false);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		// the pivot gets the point of the centre pixel
		QVERIFY(view.paintNow());
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		const CCVector3d center = view.pivot();
		QVERIFY2(std::abs(center.z) < 1.0e-3, qPrintable(VectorText(center)));

		struct Step
		{
			double      pixels;
			std::size_t expectedPasses;
		};
		// first the change that gets its paint: it proves that the test sees a paint
		for (const Step& step : {Step{3.0, 1}, Step{0.25, 0}})
		{
			// the pivot goes 'pixels' GL pixels to the right of the centre point, on the screen of this view
			ccGLCameraParameters camera;
			view.win->getGLCameraParameters(camera);
			CCVector3d onScreen;
			QVERIFY(camera.project(center, onScreen));
			onScreen.x += step.pixels;
			CCVector3d offset;
			QVERIFY(camera.unproject(onScreen, offset));
			view.win->holdUpdateRequests(true);
			view.win->setPivotPoint(offset, true, false);
			view.win->holdUpdateRequests(false);
			QVERIFY2(SamePoint(view.pivot(), offset, 0.0), qPrintable(VectorText(view.pivot())));

			// a paint: its pick takes the pivot back to the centre point
			const int requests = view.win->updateRequests();
			QVERIFY(view.paintNow());
			const std::size_t painted = view.paintPivots().size();
			QCOMPARE(view.picksOfLastPaint(), std::uint32_t(1));
			QVERIFY(QTest::qWaitFor([&view]()
			                        { return view.atRest(); },
			                        WaitMs));
			// positive control: the pick did change the pivot
			QVERIFY2(!SamePoint(view.pivot(), offset, 0.0) && SamePoint(view.pivot(), center, 1.0e-6),
			         qPrintable(QString("%1 pixels: ").arg(step.pixels) + VectorText(view.pivot())));
			QVERIFY2(view.paintPivots().size() - painted == step.expectedPasses,
			         qPrintable(QString("%1 pixels: %2 3D passes, %3 expected").arg(step.pixels).arg(view.paintPivots().size() - painted).arg(step.expectedPasses)));
			if (step.expectedPasses == 0)
			{
				QCOMPARE(view.win->updateRequests(), requests);
			}
		}
	}

	void depthOnlyChangePaints_data()
	{
		QTest::addColumn<bool>("async");
		QTest::addColumn<bool>("behindCamera");
		// a nearer object comes over the centre pixel: the pick gives a point on the same ray, nearer
		QTest::newRow("nearer object, asynchronous read") << true << false;
		QTest::newRow("nearer object, synchronous read") << false << false;
		// the former pivot is behind the camera, on the line of the centre ray
		QTest::newRow("pivot behind the camera, asynchronous read") << true << true;
		QTest::newRow("pivot behind the camera, synchronous read") << false << true;
	}

	//! A pivot change that moves less than 1 pixel on the screen but changes the depth gets one paint
	/** Owner, 2026-12-04: the view paints when the pivot moves only in depth ("the symbol then shows where it really is").
	    Then a paint from outside, of the still view, gets none.
	 **/
	void depthOnlyChangePaints()
	{
		QFETCH(bool, async);
		QFETCH(bool, behindCamera);
		//! Z of the plane that comes over the centre pixel (the first plane is at z = 0; the camera is on the +Z side)
		constexpr double NearZ = 2.0;

		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		ccGLWindowInterface::SetAsyncAutoPickEnabled(async);
		// not tilted: the camera looks down -Z, and a change of the pivot leaves the camera centre
		{
			const QString why = view.prepareStillView(Scene::CenterHit, true, false);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		// the pivot gets the point of the centre pixel, on the first plane
		QVERIFY(view.paintNow());
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		const CCVector3d center = view.pivot();
		QVERIFY2(std::abs(center.z) < 1.0e-3, qPrintable(VectorText(center)));
		const CCVector3d eye = view.cameraCenter();
		QVERIFY2(eye.z > NearZ + 1.0, qPrintable(VectorText(eye)));

		// the change, with no paint asked for
		CCVector3d former   = center;
		double     expectedZ = 0.0;
		view.win->holdUpdateRequests(true);
		if (behindCamera)
		{
			// the mirror of the centre point through the eye: behind the camera, on the line of the centre ray
			former = eye + (eye - center);
			view.win->setPivotPoint(former, true, false);
			expectedZ = 0.0; // the pick gives the first plane again
		}
		else
		{
			// a small plane on the centre ray, nearer than the first plane
			const CCVector3d onRay = center + (eye - center) * (NearZ / (eye.z - center.z));
			view.addPlane(1, onRay.x, onRay.y, NearZ);
			expectedZ = NearZ;
		}
		view.win->holdUpdateRequests(false);
		QVERIFY2(SamePoint(view.pivot(), former, 0.0), qPrintable(VectorText(view.pivot())));
		QVERIFY2(SamePoint(view.cameraCenter(), eye, 0.0), qPrintable(VectorText(view.cameraCenter())));

		// a paint: its pick gives a point on the same ray, at another depth
		QVERIFY(view.paintNow());
		const std::size_t painted = view.paintPivots().size();
		QCOMPARE(view.picksOfLastPaint(), std::uint32_t(1));
		QVERIFY2(QTest::qWaitFor([&view]()
		                         { return view.atRest(); },
		                         WaitMs),
		         qPrintable(QString("the view is not at rest after %1 paints").arg(view.paintPivots().size() - painted)));
		const CCVector3d picked = view.pivot();
		QVERIFY2(std::abs(picked.z - expectedZ) < 1.0e-3, qPrintable(VectorText(picked)));
		// the move on the screen is below 1 pixel (same ray): only the depth changed
		if (!behindCamera)
		{
			const double pixels = view.pixelsBetween(former, picked);
			QVERIFY2(pixels >= 0.0 && pixels < 0.5, qPrintable(QString("%1 pixels").arg(pixels)));
		}
		// exactly one paint, with the picked point as the pivot
		QCOMPARE(view.paintPivots().size() - painted, std::size_t(1));
		QVERIFY2(std::abs(view.paintPivots()[painted].z - expectedZ) < 1.0e-3, qPrintable(VectorText(view.paintPivots()[painted])));

		// one paint from outside, of the still view: its pick gives the same point, and no paint comes
		const int requests = view.win->updateRequests();
		QVERIFY(view.paintNow());
		const std::size_t paintedAgain = view.paintPivots().size();
		QCOMPARE(view.picksOfLastPaint(), std::uint32_t(1));
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		QCOMPARE(view.paintPivots().size() - paintedAgain, std::size_t(0));
		QCOMPARE(view.win->updateRequests(), requests);
	}

	void pivotPaintKeepsSettleCount_data()
	{
		QTest::addColumn<bool>("async");
		QTest::newRow("asynchronous read") << true;
		QTest::newRow("synchronous read") << false;
	}

	//! The paint of a picked pivot does not start the count of the settle paints again (only a redraw from outside does)
	/** The count ends a chain of paints that the residency asks for (MaxSettlePaints).
	 **/
	void pivotPaintKeepsSettleCount()
	{
		QFETCH(bool, async);
		constexpr int Count = 5;

		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		ccGLWindowInterface::SetAsyncAutoPickEnabled(async);
		{
			const QString why = view.prepareStillView(Scene::CenterHit, true);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		view.win->setSettlePaints(Count);
		QVERIFY(view.paintNow());
		const std::size_t painted = view.paintPivots().size();
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return view.atRest(); },
		                        WaitMs));
		// positive control: the picked pivot got its paint
		QCOMPARE(view.paintPivots().size() - painted, std::size_t(1));
		QCOMPARE(view.win->settlePaints(), Count);

		// positive control of the count: a redraw from outside starts it again
		view.win->redraw();
		QCOMPARE(view.win->settlePaints(), 0);
	}

	//! Last test: the release of the GL state cancels a pending request, with no GL error
	void zzReleaseOfTheGLStateCancels()
	{
		PREPARE_VIEW(view, Scene::CenterHit);
		const CCVector3d start = view.pivot();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		view.win->doMakeCurrent();
		TakeGLError();
		view.win->releaseGL();
		QVERIFY(!view.win->requestPending());
		view.win->doMakeCurrent();
		QCOMPARE(static_cast<int>(TakeGLError()), GL_NO_ERROR);
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY(SamePoint(view.pivot(), start, 1.0e-9));
	}
};

QTEST_MAIN(TestWindowAutoPick)
#include "TestWindowAutoPick.moc"
