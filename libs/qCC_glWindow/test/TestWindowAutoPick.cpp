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
// (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
// text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccPlane.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <TestControl.h>
#include <ViewFitHelpers.h>

// Local
#include "GLWindowTestAccess.h"
#include "WindowTestHelpers.h"

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLFunctions_2_1>
#include <QSignalSpy>
#include <QStringList>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>

// System
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <type_traits>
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

	//! What one paint did with the auto-pick request, as states and counts. It holds no time: no check on it can read a clock.
	struct PaintPollRecord
	{
		//! The paint took its draw context (before its first draw). False: the paint drew nothing.
		bool tookContext = false;
		//! A request was pending when the paint took its draw context
		bool pendingAtContext = false;
		//! The paint had tested a pending request by then
		bool polledAtContext = false;
		//! A request was pending at the end of the paint
		bool pendingAtEnd = false;
		//! Requests that the paint started
		std::uint32_t requestsStarted = 0;
		//! Depth reads of the paint that wait for the GPU by design
		std::uint32_t syncReads = 0;
	};

	//! Why the auto-pick of a paint waits for the GPU, from what the paint did (no clock)
	/** A PBO read waits for the draws that are queued before it (ccGLAsyncDepthRead). So no wait means:
	    the paint tests a pending request before its first draw, nothing ends a request after that draw,
	    and the paint makes no synchronous depth read.
	    \return empty when none of the three happened
	**/
	QString PaintWaitFault(const PaintPollRecord& record)
	{
		if (!record.tookContext)
		{
			return {};
		}
		QStringList faults;
		if (record.pendingAtContext && !record.polledAtContext)
		{
			faults << "the paint began its draws with a pending request that it did not test first";
		}
		if (record.pendingAtContext && (!record.pendingAtEnd || record.requestsStarted != 0))
		{
			faults << "a pending request ended after the paint began its draws";
		}
		if (record.syncReads != 0)
		{
			faults << QString("the paint made %1 synchronous depth read(s)").arg(record.syncReads);
		}
		return faults.join("; ");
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

		//! The proof that a paint tested its pending request (the tests cannot build one: noPaintTurnOutsideThePaintStart)
		using PaintTurn = AutoPickPaintTurn;

		//! The proof that a 3D pass takes the asynchronous read (the tests cannot build one: noAsyncPassOutsideTheChoiceOfTheRead)
		using AsyncPass = AutoPickAsyncPass;

		//! The point that the auto-pick gives to the pivot, and the number of a paint (the tests cannot build them: noAutoPickPointWithoutItsPaint)
		using PickPoint   = AutoPickPoint;
		using PaintNumber = AutoPickPaintNumber;

		//! Whether the rendering parameters of a new render path hold a proof (they must not)
		static bool NewRenderingParamsHoldAPaintTurn()
		{
			return RenderingParams().autoPickTurn != nullptr;
		}

		bool requestPending() const
		{
			return autoPickRequestPending();
		}

		bool passSkipped() const
		{
			return autoPickPassSkipped();
		}

		//! Whether code of a class that derives from the view can call the test hook of the poll (#83: it cannot)
		/** The functions are members of this class: they test the call with the access rights of a derived class.
		 **/
		static constexpr bool CanCallPollHook()
		{
			return decltype(TestPollHookCall<TestWindow>(0))::value;
		}

		//! Positive control of CanCallPollHook: the same test on a function that a derived class can call
		static constexpr bool CanCallPendingRead()
		{
			return decltype(TestPendingReadCall<TestWindow>(0))::value;
		}

		//! While held, the pending request stays pending (the polls do not test it)
		void holdPoll(bool state)
		{
			ccGLWindowTestAccess::HoldAutoPickPoll(*this, state);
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

		//! The records of the paints since the last call, in paint order
		std::vector<PaintPollRecord> takePaintRecords()
		{
			std::vector<PaintPollRecord> records;
			records.swap(m_paintRecords);
			return records;
		}

		//! The first draw context of a paint: the paint has queued no draw yet (doPaintGL takes it before its passes)
		void getContext(CC_DRAW_CONTEXT& context) override
		{
			if (m_inPaint && !m_paintRecord.tookContext)
			{
				m_paintRecord.tookContext      = true;
				m_paintRecord.pendingAtContext = requestPending();
				// the paint writes a poll time (1 ns or more) only when it tests a pending request
				m_paintRecord.polledAtContext = lastDrawStats().pickPollNs > 0;
				if (m_paintRecord.polledAtContext && TestControl::Is("poll-keeps-the-3d-layer"))
				{
					// control (TestWindowAutoPickKeptLayerControl): the look-alike of a view whose poll at the start
					// of a paint does not ask for a new 3D layer. The paint reads the mark after this call
					m_updateFBO = false;
				}
			}
			ccGLWindow::getContext(context);
		}

	  protected:
		//! Every paint of the widget (event loop or grabFramebuffer) gives one record
		void paintGL() override
		{
			m_paintRecord = PaintPollRecord();
			m_inPaint     = true;
			ccGLWindow::paintGL();
			m_inPaint = false;
			if (m_paintRecord.tookContext)
			{
				// the statistics are those of this paint only then (a paint that stops before its context keeps the former ones)
				m_paintRecord.pendingAtEnd    = requestPending();
				m_paintRecord.requestsStarted = lastDrawStats().pickRequestsStarted;
				m_paintRecord.syncReads       = lastDrawStats().pickReadsSynchronous;
			}
			m_paintRecords.push_back(m_paintRecord);
		}

	  private:
		// the first function of each pair exists only when the call in its return type is one that this class can make
		template <class Window>
		static auto TestPollHookCall(int) -> decltype(std::declval<Window&>().holdAutoPickPollForTest(true), std::true_type());
		template <class Window>
		static std::false_type TestPollHookCall(...);

		template <class Window>
		static auto TestPendingReadCall(int) -> decltype(std::declval<const Window&>().autoPickRequestPending(), std::true_type());
		template <class Window>
		static std::false_type TestPendingReadCall(...);

		PaintPollRecord              m_paintRecord;
		std::vector<PaintPollRecord> m_paintRecords;
		bool                         m_inPaint = false;
	};

	//! Scenes of the tests. Both are centred on the Z axis; the camera looks down -Z.
	enum class Scene
	{
		//! A 10 x 10 plane at z = 0, and a 2 x 2 plane at z = -10 off the axis.
		//! Box centre: (0, 0, -5). The centre pixel shows the first plane (z = 0), so the pick moves the pivot.
		CenterHit,
		//! Two 2 x 2 planes at x = -4 and x = +4 (z = 0). The centre pixel shows nothing.
		EmptyCenter,
		//! Two 2 x 2 planes at (x = -4, z = -3) and (x = +4, z = +3). Box centre: (0, 0, 0).
		//! The centre pixel shows nothing, and the depth range of the view holds points off the planes
		//! (with planes at one Z, a view down -Z has a depth range with no room for another Z).
		EmptyCenterDeep
	};

	//! One 3D view, on the screen (real paints and buffer swaps)
	class View
	{
	  public:
		TestWindow* win    = nullptr;
		QWidget*    widget = nullptr;
		//! The shown widget, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		View()
		{
			win    = TestWindow::Create();
			widget = win;
			widget->setWindowFlag(Qt::FramelessWindowHint, true);
			widget->resize(ViewWidth, ViewHeight);
			widget->move(0, 0);
			win->setAutoPickPivotAtCenter(true);
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
		}

		~View()
		{
			m_spy.reset();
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
			case Scene::EmptyCenterDeep:
				add(2, -4, 0, -3);
				add(2, 4, 0, 3);
				break;
			}
		}

		//! Mono, perspective, camera on +Z looking down -Z; then the view rule (FitViewToObjects)
		/** \return FitViewToObjects: empty when the rule holds
		 **/
		QString fitView()
		{
			return fitView(ccGLMatrixd(), true);
		}

		//! Mono, the given rotation of the view and the given projection; then the view rule (FitViewToObjects)
		/** \param viewMat the rotation of the view (identity: the camera looks down -Z)
		    \param perspective perspective (object-centred), else orthographic
		    \return FitViewToObjects: empty when the rule holds
		**/
		QString fitView(const ccGLMatrixd& viewMat, bool perspective)
		{
			if (win->stereoModeIsEnabled())
			{
				win->disableStereoMode();
			}
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = perspective;
			params.objectCenteredView   = true;
			params.viewMat              = viewMat;
			win->setViewportParameters(params);
			return FitViewToObjects(*win);
		}

		//! Shows the view on the screen and waits for its first 3D paint
		bool showAndPaint(const TestDesktop& desktop)
		{
			shown = ShownTestWindow::OnScreen(desktop, *widget, WaitMs);
			if (!shown)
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

		//! One paint now with the 3D layer as it is, with no buffer swap and no event loop
		/** As paintNow, with no call for a new 3D layer: the paint draws the 3D layer again only when the view itself
		    asks for it. \return whether the 3D layer was drawn again
		**/
		bool paintAsIs()
		{
			const qsizetype count = m_spy->count();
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
			return WaitWithoutPaint(
			    *widget,
			    *m_spy,
			    [this]()
			    { return !win->requestPending(); },
			    WaitMs);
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
	};

	QString VectorText(const CCVector3d& v)
	{
		return QString("(%1, %2, %3)").arg(v.x, 0, 'g', 12).arg(v.y, 0, 'g', 12).arg(v.z, 0, 'g', 12);
	}

	bool SamePoint(const CCVector3d& a, const CCVector3d& b, double tolerance)
	{
		return (a - b).norm() <= tolerance;
	}

	//! Shift of the pivot from the centre ray in the tests of the re-centre mode (#236), along X and Y
	constexpr double OffRayX = -2.0;
	constexpr double OffRayY = 1.5;
	//! Z of that pivot: not the Z of the planes (0), so "the depth of the pivot" is not "the depth of the scene"
	constexpr double OffRayZ = -1.0;

	//! Largest difference between two window depths (0..1) that the tests take as the same depth
	constexpr double DepthTolerance = 1.0e-9;

	//! Puts the pivot off the centre ray, at 'z', with no change of the camera
	/** The view matrix of the tests is the identity (fitView), so the pivot does not change the view.
	    \return the pivot
	**/
	CCVector3d SetOffRayPivot(View& view, double z)
	{
		const CCVector3d camera = view.cameraCenter();
		const CCVector3d pivot(camera.x + OffRayX, camera.y + OffRayY, z);
		view.win->setPivotPoint(pivot, false, false);
		return pivot;
	}

	//! Largest distance from the optical axis to the ray of the centre pixel, at 'distance' from the camera
	/** The centre pixel is at most 1 pixel from the axis. Field of view of 90 degrees at most: a pixel is
	    2 * distance / height wide at most. The limit is 2 pixels.
	**/
	double CentreRayTolerance(const View& view, double distance)
	{
		return 4.0 * distance / view.win->glHeight();
	}

	//! Distance on the screen (GL pixels) between two window positions
	double PixelDistance(const CCVector3d& a, const CCVector3d& b)
	{
		return std::hypot(a.x - b.x, a.y - b.y);
	}

	//! One paint with the auto-pick, and the end of its read. 'async': the read mode
	/** \return empty, or why the read did not run as the mode says
	 **/
	QString PickOnce(View& view, bool async)
	{
		ccGLWindowInterface::SetAsyncAutoPickEnabled(async);
		if (!view.paintNow())
		{
			return "no paint";
		}
		const ccGLDrawStats& stats = view.win->lastDrawStats();
		if (async)
		{
			if (stats.pickRequestsStarted != 1 || stats.pickReadsSynchronous != 0)
			{
				return "no asynchronous request";
			}
			if (!view.waitRequestEndsWithoutPaint())
			{
				return "the request did not end";
			}
		}
		else if (stats.pickRequestsStarted != 0 || stats.pickReadsSynchronous != 1)
		{
			return "no synchronous read";
		}
		return {};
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
		// the view is shown on the screen (real paints and buffer swaps): it needs a desktop (#79)
		CC_NEED_DESKTOP(desktop);

		ccGLDrawStatsSink::OpenMemory(0); // the statistics on; the tests read the record of the view, not the lines

		m_view.reset(new View);
		m_view->setScene(Scene::CenterHit);
		QVERIFY2(m_view->showAndPaint(desktop), "No 3D paint of the view");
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
			m_view->win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::OnlyOnObject);
		}
	}

	void cleanupTestCase()
	{
		m_view.reset();
		ccGLDrawStatsSink::Close();
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
	}

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		QVERIFY(m_view && m_view->shown);
		const QString why = m_view->shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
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

	//! With real paints and buffer swaps, no paint makes the auto-pick wait for the GPU (PaintWaitFault)
	/** The check reads what the paints did, never a clock: the load of the machine cannot fail it (#256).
	    The poll time is printed only (a measure).
	**/
	void realSwapPaintsNeverMakeThePickWait()
	{
		PREPARE_VIEW(view, Scene::CenterHit);

		std::int64_t maxPollNs = 0;
		view.win->takePaintRecords();
		for (int i = 0; i < Paints; ++i)
		{
			QVERIFY(view.paintAndSwap());
			maxPollNs = std::max(maxPollNs, view.win->lastDrawStats().pickPollNs);
		}
		const std::vector<PaintPollRecord> records = view.win->takePaintRecords();

		int polls = 0;
		for (size_t i = 0; i < records.size(); ++i)
		{
			const QString why = PaintWaitFault(records[i]);
			QVERIFY2(why.isEmpty(), qPrintable(QString("paint %1 of %2: %3").arg(i + 1).arg(records.size()).arg(why)));
			if (records[i].polledAtContext)
			{
				++polls;
			}
		}
		qInfo("realSwapPaintsNeverMakeThePickWait: %d polls in %d paints; max poll time = %.3f ms (a measure, not a check)",
		      polls,
		      static_cast<int>(records.size()),
		      maxPollNs / 1.0e6);
		QVERIFY2(records.size() >= static_cast<size_t>(Paints), qPrintable(QString("%1 records for %2 paints").arg(records.size()).arg(Paints)));
		// positive control: the paints polled pending requests (the timer polls the others)
		QVERIFY2(polls >= Paints / 4, qPrintable(QString("%1 polls in %2 paints").arg(polls).arg(records.size())));
	}

	//! Positive control of PaintWaitFault: it names each paint that makes the auto-pick wait for the GPU
	void paintWaitFaultSeesPaintsThatWait()
	{
		// the rules, on written records
		{
			PaintPollRecord drewNothing;
			drewNothing.pendingAtContext = true;
			drewNothing.syncReads        = 1;
			QVERIFY(PaintWaitFault(drewNothing).isEmpty());

			PaintPollRecord noRequest;
			noRequest.tookContext     = true;
			noRequest.pendingAtEnd    = true;
			noRequest.requestsStarted = 1;
			QVERIFY2(PaintWaitFault(noRequest).isEmpty(), qPrintable(PaintWaitFault(noRequest)));

			PaintPollRecord polledNotReady;
			polledNotReady.tookContext      = true;
			polledNotReady.pendingAtContext = true;
			polledNotReady.polledAtContext  = true;
			polledNotReady.pendingAtEnd     = true;
			QVERIFY2(PaintWaitFault(polledNotReady).isEmpty(), qPrintable(PaintWaitFault(polledNotReady)));

			// a poll after the first draw of the paint ended the request
			PaintPollRecord endedAfterDraws = polledNotReady;
			endedAfterDraws.pendingAtEnd    = false;
			QCOMPARE(PaintWaitFault(endedAfterDraws), QString("a pending request ended after the paint began its draws"));

			// the same, and the scene of the paint started the next request
			PaintPollRecord replacedAfterDraws = polledNotReady;
			replacedAfterDraws.requestsStarted = 1;
			QCOMPARE(PaintWaitFault(replacedAfterDraws), QString("a pending request ended after the paint began its draws"));
		}

		PREPARE_VIEW(view, Scene::CenterHit);

		// a real paint that does not test its pending request first: the poll that ends that request comes
		// after the draws of this paint, so its read waits for them
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());
		view.win->holdPoll(true);
		view.win->takePaintRecords();
		QVERIFY(view.paintAndSwap());
		view.win->holdPoll(false);
		{
			const std::vector<PaintPollRecord> records = view.win->takePaintRecords();
			QVERIFY(!records.empty());
			for (const PaintPollRecord& record : records)
			{
				// the check of realSwapPaintsNeverMakeThePickWait, on this paint: it fails (each run prints it as XFAIL; a pass here is an XPASS failure)
				const QString why = PaintWaitFault(record);
				QEXPECT_FAIL("", "positive control: this paint does not test its pending request first", Continue);
				QVERIFY2(why.isEmpty(), qPrintable(why));
				QCOMPARE(why, QString("the paint began its draws with a pending request that it did not test first"));
			}
		}
		// the late poll (the timer) ends the request; a redraw starts the request that the held paint did not start
		{
			const qsizetype paints = view.paintCount();
			QVERIFY(QTest::qWaitFor([&view, paints]()
			                        { return view.paintCount() > paints && !view.win->requestPending() && !view.win->passSkipped(); },
			                        WaitMs));
		}

		// a real paint that reads the depth synchronously (the read as before #73: it waits for the frame)
		ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		view.win->takePaintRecords();
		QVERIFY(view.paintAndSwap());
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		{
			const std::vector<PaintPollRecord> records = view.win->takePaintRecords();
			QVERIFY(!records.empty());
			const QString why = PaintWaitFault(records.back());
			QEXPECT_FAIL("", "positive control: this paint reads the depth synchronously", Continue);
			QVERIFY2(why.isEmpty(), qPrintable(why));
			QCOMPARE(why, QString("the paint made 1 synchronous depth read(s)"));
		}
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

	//! The guard type of the auto-pick: only the start of a paint gives the proof that a 3D pass needs to change the asynchronous state
	/** Each check has a positive control: a look-alike type without the guard, for which the same trait gives the opposite answer.
	 **/
	void noPaintTurnOutsideThePaintStart()
	{
		using Turn = TestWindow::PaintTurn;
		//! A proof that any code can build, copy and keep
		struct LooseTurn
		{
		};

		// "Turn turn;", "Turn()" and "Turn{}" do not compile outside the function that tests the pending request
		QVERIFY(!(std::is_default_constructible_v<Turn>));
		QVERIFY(!(std::is_aggregate_v<Turn>));
		QVERIFY((std::is_default_constructible_v<LooseTurn>));
		QVERIFY((std::is_aggregate_v<LooseTurn>));
		// a proof cannot be copied or kept for a later render
		QVERIFY(!(std::is_copy_constructible_v<Turn>));
		QVERIFY(!(std::is_move_constructible_v<Turn>));
		QVERIFY(!(std::is_copy_assignable_v<Turn>));
		QVERIFY(!(std::is_move_assignable_v<Turn>));
		QVERIFY((std::is_copy_constructible_v<LooseTurn>));
		QVERIFY((std::is_move_constructible_v<LooseTurn>));
		QVERIFY((std::is_copy_assignable_v<LooseTurn>));
		QVERIFY((std::is_move_assignable_v<LooseTurn>));
		// a render path that sets nothing has no proof (the screen capture is one)
		QVERIFY(!TestWindow::NewRenderingParamsHoldAPaintTurn());
	}

	//! The second guard type of the auto-pick: only the function that chooses the read of a 3D pass gives the proof
	//! that the pass needs to change the asynchronous state (#83)
	/** Each check has a positive control: a look-alike type without the guard, for which the same trait gives the opposite answer.
	 **/
	void noAsyncPassOutsideTheChoiceOfTheRead()
	{
		using Turn = TestWindow::PaintTurn;
		using Pass = TestWindow::AsyncPass;
		//! A proof that any code can build from the proof of a paint, copy and keep
		struct LoosePass
		{
			LoosePass() = default;
			explicit LoosePass(const Turn&)
			{
			}
		};

		// "Pass pass;" and "Pass(turn)" do not compile outside the function that chooses the read
		QVERIFY(!(std::is_default_constructible_v<Pass>));
		QVERIFY(!(std::is_constructible_v<Pass, const Turn&>));
		QVERIFY(!(std::is_aggregate_v<Pass>));
		QVERIFY((std::is_default_constructible_v<LoosePass>));
		QVERIFY((std::is_constructible_v<LoosePass, const Turn&>));
		// a proof cannot be copied or kept for a later pass
		QVERIFY(!(std::is_copy_constructible_v<Pass>));
		QVERIFY(!(std::is_move_constructible_v<Pass>));
		QVERIFY(!(std::is_copy_assignable_v<Pass>));
		QVERIFY(!(std::is_move_assignable_v<Pass>));
		QVERIFY((std::is_copy_constructible_v<LoosePass>));
		QVERIFY((std::is_move_constructible_v<LoosePass>));
		QVERIFY((std::is_copy_assignable_v<LoosePass>));
		QVERIFY((std::is_move_assignable_v<LoosePass>));
		// the proof of a paint is not the proof of the asynchronous read: one does not stand for the other
		QVERIFY(!(std::is_convertible_v<const Turn&, const Pass&>));
	}

	//! The point that the auto-pick gives to the pivot holds its paint: no code builds one from a point alone (#266)
	/** The pivot takes a point of the auto-pick only as this type, and it compares the paint of the point with the
	    paint of the last one that it took. Each check has a positive control: a look-alike type without the guard,
	    for which the same trait gives the opposite answer.
	**/
	void noAutoPickPointWithoutItsPaint()
	{
		using Turn   = TestWindow::PaintTurn;
		using Point  = TestWindow::PickPoint;
		using Number = TestWindow::PaintNumber;
		//! A point that any code can build with no paint
		struct LoosePoint
		{
			LoosePoint() = default;
			LoosePoint(const CCVector3d&)
			{
			}
		};
		//! A number of a paint that any code can build
		struct LooseNumber
		{
			LooseNumber() = default;
			LooseNumber(std::uint64_t)
			{
			}
		};

		// "Point point;", "Point(P)" and "Point{P}" do not compile, and a bare point does not stand for one
		QVERIFY(!(std::is_default_constructible_v<Point>));
		QVERIFY(!(std::is_constructible_v<Point, const CCVector3d&>));
		QVERIFY(!(std::is_convertible_v<const CCVector3d&, Point>));
		QVERIFY(!(std::is_aggregate_v<Point>));
		QVERIFY((std::is_default_constructible_v<LoosePoint>));
		QVERIFY((std::is_constructible_v<LoosePoint, const CCVector3d&>));
		QVERIFY((std::is_convertible_v<const CCVector3d&, LoosePoint>));
		// a number of a paint and a point do not make one either: the number of the last paint cannot be put on an older point
		QVERIFY(!(std::is_constructible_v<Point, Number, const CCVector3d&>));
		// the point of a synchronous read comes with the proof of its paint
		QVERIFY((std::is_constructible_v<Point, const Turn&, const CCVector3d&>));
		// the number of a paint comes from the proof of a paint only
		QVERIFY(!(std::is_default_constructible_v<Number>));
		QVERIFY(!(std::is_constructible_v<Number, std::uint64_t>));
		QVERIFY(!(std::is_convertible_v<std::uint64_t, Number>));
		QVERIFY(!(std::is_aggregate_v<Number>));
		QVERIFY((std::is_default_constructible_v<LooseNumber>));
		QVERIFY((std::is_constructible_v<LooseNumber, std::uint64_t>));
		QVERIFY((std::is_convertible_v<std::uint64_t, LooseNumber>));
	}

	void captureWhilePendingEndsWithFinalPivot_data()
	{
		QTest::addColumn<float>("zoom");
		QTest::addColumn<bool>("dontScaleFeatures");
		// the capture draws to the main FBO of the view
		QTest::newRow("zoom 1") << 1.0f << false;
		// the capture draws to its own FBO, with another viewport
		QTest::newRow("zoom 2, features not scaled") << 2.0f << true;
		// as above; the capture also changes the point size and puts it back (that makes the 3D layer out of date)
		QTest::newRow("zoom 2, features scaled") << 2.0f << false;
	}

	//! A screen capture (renderToImage) is no paint of the view: it leaves the pending request and the pass that waits for it
	/** As cameraChangeWhilePendingEndsWithFinalPivot, with a capture between the last paint and the end of the request.
	    The capture gives no point to the pivot, so the pass of the final camera must still come.
	**/
	void captureWhilePendingEndsWithFinalPivot()
	{
		QFETCH(float, zoom);
		QFETCH(bool, dontScaleFeatures);
		constexpr double Shift = 2.0;

		// a request of a former paint (the first paint of the view, or the test before) must not end in this test
		QVERIFY(m_view);
		QVERIFY(QTest::qWaitFor([this]()
		                        { return !m_view->win->requestPending(); },
		                        WaitMs));

		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		// the request stays pending over the next paint and over the capture (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(0));
		QVERIFY(view.win->passSkipped());

		// the capture, through the function that the application calls (renderToFile calls it)
		const CCVector3d pivotBeforeCapture = view.pivot();
		const qsizetype  paints             = view.paintCount();
		view.win->takePaintRecords();
		const QImage image = view.win->renderToImage(zoom, dontScaleFeatures, false, true);
		QVERIFY(!image.isNull());
		QCOMPARE(image.width(), static_cast<int>(view.win->glWidth() * zoom));
		// the capture ran its 3D pass (else it could not disturb anything), and that pass is no paint of the widget
		QCOMPARE(view.paintCount(), paints + 1);
		QVERIFY(view.win->takePaintRecords().empty());
		// the capture ends no request and gives no point to the pivot
		QVERIFY(view.win->requestPending());
		QVERIFY2(SamePoint(view.pivot(), pivotBeforeCapture, 0.0), qPrintable(VectorText(view.pivot())));
		view.win->holdPoll(false);

		// no more input: the first request ends, then a 3D paint starts the request of the final camera.
		// The centre ray of the final camera (looking down -Z) hits the first plane at x = camera x.
		// The point of the first request is 'Shift' (20 times the tolerance) away: a pivot left there fails.
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x - (firstCamera.x + Shift)) < 1.0e-9, qPrintable(VectorText(finalCamera)));
		const bool finalPivot = QTest::qWaitFor([&view, &finalCamera]()
		                                        { return std::abs(view.pivot().x - finalCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3; },
		                                        WaitMs);
		QVERIFY2(finalPivot,
		         qPrintable(QString("After the capture the pivot stays at %1 (request pending: %2); the centre point of the last paint has x = %3, z = 0")
		                        .arg(VectorText(view.pivot()))
		                        .arg(view.win->requestPending() ? 1 : 0)
		                        .arg(finalCamera.x)));
		QVERIFY(SamePoint(view.cameraCenter(), finalCamera, 1.0e-9));
		QVERIFY(!view.win->requestPending());
		QVERIFY(!view.win->passSkipped());
	}

	//! The paint that ends a pending request starts the request of its own camera, when a newer pass waited for that end (#83)
	/** As cameraChangeWhilePendingEndsWithFinalPivot, but the request ends at the start of a paint, not by the timer:
	    no event loop runs between the release of the poll and the end of that paint.
	    That paint is a paint of the 3D layer as it is (paintAsIs): only the poll at its start can ask for a new 3D layer
	    (#274: with a paint that asks for one itself, the test could not see a poll that asks for none).
	    Control (TestWindowAutoPickKeptLayerControl): a view whose poll leaves the old 3D layer.
	**/
	void paintThatEndsTheRequestStartsTheNextOne()
	{
		constexpr double Shift = 2.0;

		// a request of a former paint must not end in this test
		QVERIFY(m_view);
		QVERIFY(QTest::qWaitFor([this]()
		                        { return !m_view->win->requestPending(); },
		                        WaitMs));

		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.win->requestPending());

		// the request stays pending over the next paint (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x - (firstCamera.x + Shift)) < 1.0e-9, qPrintable(VectorText(finalCamera)));
		QVERIFY(view.paintNow());
		// positive control of the checks below: a paint that cannot end the request starts none, and its pass waits
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(0));
		QVERIFY(view.win->passSkipped());
		QVERIFY(view.win->requestPending());

		// the GPU ends all its commands: the depth of the first request is ready for the next poll
		view.win->doMakeCurrent();
		QVERIFY(QOpenGLContext::currentContext());
		QOpenGLContext::currentContext()->functions()->glFinish();
		view.win->holdPoll(false);
		// no timer ran: the request and the pass that waits are as the held paint left them
		QVERIFY(view.win->requestPending());
		QVERIFY(view.win->passSkipped());

		// positive control: a paint with a held poll and no call for a new 3D layer draws no 3D layer
		view.win->holdPoll(true);
		QVERIFY2(!view.paintAsIs(), "a paint with nothing new drew its 3D layer again: the test proves nothing");
		view.win->holdPoll(false);
		QVERIFY(view.win->requestPending());
		QVERIFY(view.win->passSkipped());

		// the paint: its start ends the first request, its 3D pass starts the request of the final camera
		view.win->takePaintRecords();
		const CCVector3d                   cameraBeforePaint = view.cameraCenter();
		const bool                         drew3D            = view.paintAsIs();
		const std::vector<PaintPollRecord> records           = view.win->takePaintRecords();
		QCOMPARE(records.size(), size_t(1));
		// the new pivot of the ended request moved no camera, to the last bit. A camera that moves asks for a new 3D
		// layer by itself (setCameraPos), and the test could then not tell it from the poll (#274)
		QVERIFY2(SamePoint(view.cameraCenter(), cameraBeforePaint, 0.0),
		         qPrintable("the paint moved the camera: " + VectorText(cameraBeforePaint) + " to " + VectorText(view.cameraCenter())));
		// the first request ended before the first draw of the paint...
		QVERIFY(records[0].tookContext);
		QVERIFY(records[0].polledAtContext);
		QVERIFY(!records[0].pendingAtContext);
		// ...and its point is the pivot: the centre ray of the first camera hits the first plane at x = camera x
		// ('Shift', 20 times the tolerance, from the point of the final camera)
		QVERIFY2(std::abs(view.pivot().x - firstCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3,
		         qPrintable(VectorText(view.pivot()) + " / first camera " + VectorText(firstCamera)));
		// one request started in that paint, and no pass waits
		QVERIFY2(drew3D && records[0].requestsStarted == 1,
		         qPrintable(QString("the paint that ended the request started no request of its own camera: 3D layer drawn %1, requests started %2")
		                        .arg(drew3D ? 1 : 0)
		                        .arg(records[0].requestsStarted)));
		QCOMPARE(records[0].syncReads, std::uint32_t(0));
		QVERIFY(records[0].pendingAtEnd);
		QVERIFY(!view.win->passSkipped());

		// the request of that paint is the one of the final camera: with no other paint, the pivot ends at its point
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY(SamePoint(view.cameraCenter(), finalCamera, 1.0e-9));
		QVERIFY2(std::abs(view.pivot().x - finalCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3,
		         qPrintable(VectorText(view.pivot()) + " / final camera " + VectorText(finalCamera)));
		QVERIFY(!view.win->passSkipped());

		// positive control of paintAsIs above: the new pivot of an ended request asks for no new 3D layer by itself
		// (the same call as the poll makes for the point of a request), so the 3D layer of that paint came from the poll
		view.win->setPivotPoint(view.pivot() + CCVector3d(Shift, 0, 0), true, false);
		QVERIFY(SamePoint(view.cameraCenter(), finalCamera, 0.0));
		QVERIFY2(!view.paintAsIs(), "a new pivot draws the 3D layer again: the test cannot tell the poll from the pivot");
	}

	void syncPaintWhilePendingEndsWithFinalPivot_data()
	{
		QTest::addColumn<bool>("stereo");
		// a paint of the view in stereo: the synchronous read
		QTest::newRow("stereo") << true;
		// a mono paint with the asynchronous read off: the synchronous read
		QTest::newRow("asynchronous read off") << false;
	}

	//! A paint with the synchronous read leaves the pass that waits for the pending request (#83)
	/** As cameraChangeWhilePendingEndsWithFinalPivot, with a paint that reads synchronously between the pass that
	    waits and the end of the request. The request of the first camera ends after that paint (the pivot drops its
	    older point, #266), and the pass of the final camera must still come.
	**/
	void syncPaintWhilePendingEndsWithFinalPivot()
	{
		QFETCH(bool, stereo);
		constexpr double Shift = 2.0;

		// a request of a former paint must not end in this test
		QVERIFY(m_view);
		QVERIFY(QTest::qWaitFor([this]()
		                        { return !m_view->win->requestPending(); },
		                        WaitMs));

		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		// the request stays pending over the next paints (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x - (firstCamera.x + Shift)) < 1.0e-9, qPrintable(VectorText(finalCamera)));
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(0));
		QVERIFY(view.win->passSkipped());

		// the paint with the synchronous read
		if (stereo)
		{
			QVERIFY(view.win->enableStereoMode(ccGLWindowInterface::StereoParams()));
		}
		else
		{
			ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		}
		const bool          painted = view.paintNow();
		const ccGLDrawStats stats   = view.win->lastDrawStats();
		if (stereo)
		{
			view.win->disableStereoMode();
		}
		else
		{
			ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		}
		QVERIFY(painted);
		// it read synchronously (else it is not the paint of this test), and it ended no request
		QCOMPARE(stats.pickReadsSynchronous, std::uint32_t(1));
		QCOMPARE(stats.pickRequestsStarted, std::uint32_t(0));
		QVERIFY(view.win->requestPending());
		const bool passWaitsAfterSyncPaint = view.win->passSkipped();

		// no more input: the first request ends, then a mono 3D paint starts the request of the final camera.
		// The synchronous read gave a point of the final camera already, so the pivot alone proves nothing
		// here: the check waits for the request that a paint starts after the release.
		view.win->takePaintRecords();
		view.win->holdPoll(false);
		std::uint32_t started  = 0;
		const bool    caughtUp = QTest::qWaitFor([&view, &started]()
                                              {
			                                              for (const PaintPollRecord& record : view.win->takePaintRecords())
			                                              {
				                                              started += record.requestsStarted;
			                                              }
			                                              return started != 0 && !view.win->requestPending() && !view.win->passSkipped(); },
                                              WaitMs);
		// The centre ray of the final camera (looking down -Z) hits the first plane at x = camera x.
		// The point of the first request is 'Shift' (20 times the tolerance) away: a pivot left there fails.
		QVERIFY2(caughtUp,
		         qPrintable(QString("After the synchronous paint, %1 request(s) started and the pivot stays at %2 (request pending: %3, a pass waited after the synchronous paint: %4); the centre point of the last paint has x = %5, z = 0")
		                        .arg(started)
		                        .arg(VectorText(view.pivot()))
		                        .arg(view.win->requestPending() ? 1 : 0)
		                        .arg(passWaitsAfterSyncPaint ? 1 : 0)
		                        .arg(finalCamera.x)));
		QVERIFY(SamePoint(view.cameraCenter(), finalCamera, 1.0e-9));
		QVERIFY2(std::abs(view.pivot().x - finalCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3,
		         qPrintable(VectorText(view.pivot()) + " / final camera " + VectorText(finalCamera)));
		// the synchronous paint left the pass that waited
		QVERIFY(passWaitsAfterSyncPaint);
	}

	void syncPaintNewerThanThePendingRequestKeepsItsPivot_data()
	{
		QTest::addColumn<bool>("stereo");
		// a paint of the view in stereo: the synchronous read
		QTest::newRow("stereo") << true;
		// a mono paint with the asynchronous read off: the synchronous read
		QTest::newRow("asynchronous read off") << false;
	}

	//! A request of an older paint gives no point to the pivot after a newer paint gave one (#266)
	/** A mono paint starts the request of the first camera. The camera moves. A paint with the synchronous read
	    gives the centre point of the final camera to the pivot. Then the request ends, with no other paint: no pass
	    waited for it, so nothing comes after it. The pivot must stay the point of the final camera.
	    Control (TestWindowAutoPickNoNewerPaintControl): with no synchronous paint, the request is the newest source,
	    and its point is the pivot: the request of this test ends with a point that can move the pivot.
	**/
	void syncPaintNewerThanThePendingRequestKeepsItsPivot()
	{
		QFETCH(bool, stereo);
		constexpr double Shift = 2.0;
		// stereo: only the left eye gives the point (syncAutoPick), and that eye is beside the camera, so its centre
		// point is beside the centre point of the camera. How far depends on the stereo parameters, and the test
		// has no bound from them. Half the shift still tells the point of the final camera from the point of the first one.
		const double tolerance = stereo ? Shift / 2 : 0.1;

		// a request of a former paint must not end in this test
		QVERIFY(m_view);
		QVERIFY(QTest::qWaitFor([this]()
		                        { return !m_view->win->requestPending(); },
		                        WaitMs));

		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.win->requestPending());

		// the request stays pending over the next paint (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x - (firstCamera.x + Shift)) < 1.0e-9, qPrintable(VectorText(finalCamera)));
		// the centre ray of a camera (looking down -Z) hits the first plane at x = camera x, z = 0
		auto atCentrePointOf = [&view, tolerance](const CCVector3d& camera)
		{
			return std::abs(view.pivot().x - camera.x) < tolerance && std::abs(view.pivot().z) < 1.0e-3;
		};

		if (!TestControl::Is("no-newer-paint"))
		{
			// the paint with the synchronous read, at the final camera
			if (stereo)
			{
				QVERIFY(view.win->enableStereoMode(ccGLWindowInterface::StereoParams()));
			}
			else
			{
				ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
			}
			const bool          painted = view.paintNow();
			const ccGLDrawStats stats   = view.win->lastDrawStats();
			if (stereo)
			{
				view.win->disableStereoMode();
			}
			else
			{
				ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
			}
			QVERIFY(painted);
			// it read synchronously (else it is not the paint of this test), and it started and ended no request
			QCOMPARE(stats.pickReadsSynchronous, std::uint32_t(1));
			QCOMPARE(stats.pickRequestsStarted, std::uint32_t(0));
			// its point is the pivot
			QVERIFY2(atCentrePointOf(finalCamera),
			         qPrintable("the synchronous paint left the pivot at " + VectorText(view.pivot()) + " / final camera " + VectorText(finalCamera)));
		}
		// the request of the first camera is still pending, and no pass waits for its end
		QVERIFY(view.win->requestPending());
		QVERIFY(!view.win->passSkipped());

		// the request ends, with no paint
		view.win->holdPoll(false);
		QVERIFY(view.waitRequestEndsWithoutPaint());
		QVERIFY(!view.win->passSkipped());
		QVERIFY(SamePoint(view.cameraCenter(), finalCamera, 1.0e-9));
		QVERIFY2(atCentrePointOf(finalCamera),
		         qPrintable(QString("after the end of the request of the first camera the pivot is at %1, not at the centre point of the final camera (x = %2, z = 0); the first camera has x = %3")
		                        .arg(VectorText(view.pivot()))
		                        .arg(finalCamera.x)
		                        .arg(firstCamera.x)));
	}

	//! A screen capture is no source of the pivot: the request that is pending over it still gives its point (#266)
	/** A mono paint starts the request of the first camera. The camera moves. A capture draws the final camera, and
	    gives no point to the pivot. Then the request ends, with no other paint. It is the newest paint that gave a
	    point, so its point is the pivot.
	    Control (TestWindowAutoPickCaptureIsAPaintControl): a paint of the view with the synchronous read in the place
	    of the capture is a newer source, and the point of the request is dropped.
	**/
	void captureNewerThanThePendingRequestLeavesItsPivot()
	{
		constexpr double Shift = 2.0;

		// a request of a former paint must not end in this test
		QVERIFY(m_view);
		QVERIFY(QTest::qWaitFor([this]()
		                        { return !m_view->win->requestPending(); },
		                        WaitMs));

		PREPARE_VIEW(view, Scene::CenterHit);
		QVERIFY2(view.fitViewWithMargin().isEmpty(), "View rule");
		const CCVector3d firstCamera = view.cameraCenter();
		const CCVector3d startPivot  = view.pivot();
		// the pivot of the start is not on the first plane (z = 0): a pivot there comes from a pick
		QVERIFY2(std::abs(startPivot.z) > 1.0, qPrintable(VectorText(startPivot)));
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.win->requestPending());

		// the request stays pending over the capture (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x - (firstCamera.x + Shift)) < 1.0e-9, qPrintable(VectorText(finalCamera)));

		if (TestControl::Is("capture-is-a-paint-of-the-view"))
		{
			ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
			const bool painted = view.paintNow();
			ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
			QVERIFY(painted);
		}
		else
		{
			// the capture, through the function that the application calls (renderToFile calls it)
			const qsizetype paints = view.paintCount();
			view.win->takePaintRecords();
			const QImage image = view.win->renderToImage(1.0f, false, false, true);
			QVERIFY(!image.isNull());
			// the capture ran its 3D pass, and that pass is no paint of the widget
			QCOMPARE(view.paintCount(), paints + 1);
			QVERIFY(view.win->takePaintRecords().empty());
			// it gave no point to the pivot
			QVERIFY2(SamePoint(view.pivot(), startPivot, 0.0), qPrintable(VectorText(view.pivot())));
		}
		QVERIFY(view.win->requestPending());
		QVERIFY(!view.win->passSkipped());

		// the request ends, with no paint
		view.win->holdPoll(false);
		QVERIFY(view.waitRequestEndsWithoutPaint());
		// The centre ray of the first camera (looking down -Z) hits the first plane at x = camera x, z = 0.
		// The point of the final camera is 'Shift' (20 times the tolerance) away.
		QVERIFY2(std::abs(view.pivot().x - firstCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3,
		         qPrintable(QString("the request that was pending over the capture did not give its point to the pivot: the pivot is at %1, the first camera has x = %2")
		                        .arg(VectorText(view.pivot()))
		                        .arg(firstCamera.x)));
	}

	void syncPaintWithNoPointLeavesThePendingRequestItsPivot_data()
	{
		QTest::addColumn<bool>("stereo");
		// a paint of the view in stereo: the synchronous read
		QTest::newRow("stereo") << true;
		// a mono paint with the asynchronous read off: the synchronous read
		QTest::newRow("asynchronous read off") << false;
	}

	//! A newer paint of the view that gives no point leaves the pivot to the pending request (#266)
	/** Only a point that the pivot took makes an older result stale: in upstream (synchronous only), a later paint
	    with no point keeps the earlier pivot.
	    A mono paint starts the request of the first camera, whose centre ray hits a plane. The camera moves to a
	    place where the centre pixel shows the background. A paint with the synchronous read finds no object there
	    (mode OnlyOnObject), so it gives no point. Then the request ends, with no other paint. It is the newest
	    paint that gave a point, so its point is the pivot.
	    This test pins a behaviour that the code had when the test came: it was not red against product code.
	    Control (TestWindowAutoPickPaintGivesAPointControl): the look-alike of a rule that takes the paint with the
	    background as a source. In the control that paint gives a point (mode Always), so it is the newest source,
	    and the point of the request is dropped.
	**/
	void syncPaintWithNoPointLeavesThePendingRequestItsPivot()
	{
		QFETCH(bool, stereo);
		// the planes are at x = -4 and x = +4, 2 wide: the centre ray of a camera at x = 4 hits one,
		// the centre ray of a camera at x = 0 hits none (also the ray of an eye beside it: the gap is 6 wide)
		constexpr double Shift = 4.0;
		const bool       control = TestControl::Is("paint-with-the-background-gives-a-point");

		// a request of a former paint must not end in this test
		QVERIFY(m_view);
		QVERIFY(QTest::qWaitFor([this]()
		                        { return !m_view->win->requestPending(); },
		                        WaitMs));

		PREPARE_VIEW(view, Scene::EmptyCenter);
		// the camera 2.5 times farther from the pivot: room for the shift
		{
			const CCVector3d pivotPoint = view.pivot();
			view.win->setCameraPos(pivotPoint + (view.cameraCenter() - pivotPoint) * 2.5);
			const QString why = CheckViewHoldsObjects(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const CCVector3d finalCamera = view.cameraCenter();
		QVERIFY2(std::abs(finalCamera.x) < 1.0e-6, qPrintable(VectorText(finalCamera)));
		{
			const QString why = view.shiftCamera(Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift: " + why));
		}
		const CCVector3d firstCamera = view.cameraCenter();
		const CCVector3d startPivot  = view.pivot();
		// the pivot of the start is 'Shift' from the centre point of the first camera
		QVERIFY2(std::abs(startPivot.x - firstCamera.x) > Shift / 2, qPrintable(VectorText(startPivot)));
		QVERIFY(view.paintNow());
		QCOMPARE(view.win->lastDrawStats().pickRequestsStarted, std::uint32_t(1));
		QVERIFY(view.win->requestPending());

		// the request stays pending over the next paint (as when the GPU is behind)
		view.win->holdPoll(true);
		{
			const QString why = view.shiftCamera(-Shift);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the shift back: " + why));
		}
		QVERIFY(SamePoint(view.cameraCenter(), finalCamera, 1.0e-9));

		// the paint with the synchronous read, at the final camera: the centre pixel shows the background
		if (control)
		{
			view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::Always);
		}
		if (stereo)
		{
			QVERIFY(view.win->enableStereoMode(ccGLWindowInterface::StereoParams()));
		}
		else
		{
			ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		}
		const bool          painted = view.paintNow();
		const ccGLDrawStats stats   = view.win->lastDrawStats();
		if (stereo)
		{
			view.win->disableStereoMode();
		}
		else
		{
			ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		}
		if (control)
		{
			view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::OnlyOnObject);
		}
		QVERIFY(painted);
		// it read synchronously (else it is not the paint of this test), and it started and ended no request
		QCOMPARE(stats.pickReadsSynchronous, std::uint32_t(1));
		QCOMPARE(stats.pickRequestsStarted, std::uint32_t(0));
		if (!control)
		{
			// it gave no point to the pivot
			QVERIFY2(SamePoint(view.pivot(), startPivot, 0.0),
			         qPrintable("the paint with the background at the centre moved the pivot to " + VectorText(view.pivot())));
		}
		// the request of the first camera is still pending, and no pass waits for its end
		QVERIFY(view.win->requestPending());
		QVERIFY(!view.win->passSkipped());

		// the request ends, with no paint
		view.win->holdPoll(false);
		QVERIFY(view.waitRequestEndsWithoutPaint());
		// The centre ray of the first camera (looking down -Z) hits a plane at x = camera x, z = 0.
		// The pivot of the start is 'Shift' (40 times the tolerance) away.
		QVERIFY2(std::abs(view.pivot().x - firstCamera.x) < 0.1 && std::abs(view.pivot().z) < 1.0e-3,
		         qPrintable(QString("the request did not give its point to the pivot after a newer paint with the background at the centre: the pivot is at %1, the first camera has x = %2")
		                        .arg(VectorText(view.pivot()))
		                        .arg(firstCamera.x)));
	}

	//! No class that derives from the view can call the test hook of the poll: held, the auto-pick would stop with no sign (#83)
	void pollHookIsOutOfReachOfDerivedClasses()
	{
		QVERIFY(!TestWindow::CanCallPollHook());
		// positive control: the same test sees a function that a derived class can call
		QVERIFY(TestWindow::CanCallPendingRead());
	}

	// re-centre modes of the auto-pick (#236)

	void readModes_data()
	{
		QTest::addColumn<bool>("async");
		QTest::newRow("asynchronous read") << true;
		QTest::newRow("synchronous read") << false;
	}

	void defaultModeIsOnlyOnObject()
	{
		std::unique_ptr<TestWindow> win(TestWindow::Create());
		QCOMPARE(win->autoPickPivotMode(), ccGLWindowInterface::AutoPickPivotMode::OnlyOnObject);
	}

	//! The text of a mode in the persistent settings, and back. An unknown text gives the default mode.
	void modeSettingText()
	{
		using Mode = ccGLWindowInterface::AutoPickPivotMode;
		// the stored texts (a change of them loses the choice of the users)
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeSettingText(Mode::OnlyOnObject), QString("OnlyOnObject"));
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeSettingText(Mode::Always), QString("Always"));
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeFromSettingText("OnlyOnObject"), Mode::OnlyOnObject);
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeFromSettingText("Always"), Mode::Always);
		// no setting yet, or a text of another version
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeFromSettingText(QString()), Mode::OnlyOnObject);
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeFromSettingText("always"), Mode::OnlyOnObject);
		QCOMPARE(ccGLWindowInterface::AutoPickPivotModeFromSettingText("Sometimes"), Mode::OnlyOnObject);
	}

	void alwaysModeBackgroundMovesPivotToCentreRay_data()
	{
		readModes_data();
	}

	//! "Always", background at the centre pixel: the pivot goes to the centre ray, at its former depth
	void alwaysModeBackgroundMovesPivotToCentreRay()
	{
		QFETCH(bool, async);
		PREPARE_VIEW(view, Scene::EmptyCenter);
		view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::Always);
		const CCVector3d camera = view.cameraCenter();
		const CCVector3d start  = SetOffRayPivot(view, OffRayZ);

		const QString why = PickOnce(view, async);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		// the camera looks down -Z: the centre ray is the line (camera x, camera y), and the depth is Z
		const CCVector3d pivot     = view.pivot();
		const double     tolerance = CentreRayTolerance(view, camera.z - OffRayZ);
		const QString    text      = VectorText(pivot) + " / start " + VectorText(start) + " / camera " + VectorText(camera);
		QVERIFY2(std::abs(pivot.x - camera.x) <= tolerance, qPrintable(text));
		QVERIFY2(std::abs(pivot.y - camera.y) <= tolerance, qPrintable(text));
		QVERIFY2(std::abs(pivot.z - OffRayZ) <= 1.0e-6, qPrintable(text));
		// the test can see a pivot that stays: the start is far from the ray
		QVERIFY2(std::abs(OffRayX) > 4 * tolerance && std::abs(OffRayY) > 4 * tolerance, qPrintable(QString::number(tolerance)));
		// this view has no rotation, so "the depth" is the world Z here, and a pivot change cannot move the view:
		// alwaysModeKeepsWindowDepthAndView tests the depth and the view with a rotation, and in orthographic views
		QVERIFY2(SamePoint(view.cameraCenter(), camera, 1.0e-9), qPrintable(VectorText(view.cameraCenter())));
	}

	void alwaysModeKeepsWindowDepthAndView_data()
	{
		QTest::addColumn<bool>("async");
		QTest::addColumn<bool>("perspective");
		QTest::addColumn<double>("angleDeg");
		QTest::newRow("perspective, rotated, asynchronous read") << true << true << 30.0;
		QTest::newRow("perspective, rotated, synchronous read") << false << true << 30.0;
		QTest::newRow("orthographic, asynchronous read") << true << false << 0.0;
		QTest::newRow("orthographic, synchronous read") << false << false << 0.0;
		QTest::newRow("orthographic, rotated, asynchronous read") << true << false << 30.0;
		QTest::newRow("orthographic, rotated, synchronous read") << false << false << 30.0;
	}

	//! "Always", background at the centre pixel, in a rotated view and in orthographic views (#236)
	/** The new pivot is at the centre pixel, at the window depth of the former pivot. The view does not move.
	    With a rotation of the view, the window depth is not the world Z: a pivot that keeps its world Z fails.
	    With a rotation, a new pivot moves the view unless the camera follows: a view that jumps fails.
	**/
	void alwaysModeKeepsWindowDepthAndView()
	{
		QFETCH(bool, async);
		QFETCH(bool, perspective);
		QFETCH(double, angleDeg);

		QVERIFY2(m_view, "No view");
		View& view = *m_view;
		// a request of an older view (the first paint of the test case) would give its point to this one
		QVERIFY(view.waitRequestEndsWithoutPaint());
		view.setScene(Scene::EmptyCenterDeep);
		{
			// rotation of the view about the vertical axis of the screen
			ccGLMatrixd viewMat;
			viewMat.initFromParameters(CCCoreLib::DegreesToRadians(angleDeg), CCVector3d(0, 1, 0), CCVector3d(0, 0, 0));
			const QString why = view.fitView(viewMat, perspective);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		// the start pivot: off the centre pixel, off the planes, between their depths.
		// The camera follows (as a pick of the user): same view
		const CCVector3d start = view.pivot() + CCVector3d(OffRayX, OffRayY, OffRayZ);
		view.win->setPivotPoint(start, true, false);

		ccGLCameraParameters before;
		view.win->getGLCameraParameters(before);
		const CCVector3d centre(before.viewport[0] + before.viewport[2] / 2.0, before.viewport[1] + before.viewport[3] / 2.0, 0);
		CCVector3d       startWindow;
		QVERIFY(before.project(start, startWindow));
		// the test can see a pivot that stays (far from the centre pixel), and the start has a depth to keep
		QVERIFY2(PixelDistance(startWindow, centre) > 20.0, qPrintable(VectorText(startWindow)));
		QVERIFY2(startWindow.z > 0.0 && startWindow.z < 1.0, qPrintable(VectorText(startWindow)));

		// two fixed points of the scene (a corner of each plane): where the view shows them
		const CCVector3d fixed[2] = {CCVector3d(-5, 1, -3), CCVector3d(5, -1, 3)};
		CCVector3d       fixedBefore[2];
		for (int i = 0; i < 2; ++i)
		{
			QVERIFY(before.project(fixed[i], fixedBefore[i]));
		}

		// control: "Only on object" keeps the pivot, so the centre pixel shows the background in this view
		QString why = PickOnce(view, async);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(SamePoint(view.pivot(), start, 0.0), qPrintable(VectorText(view.pivot())));

		view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::Always);
		why = PickOnce(view, async);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const CCVector3d pivot = view.pivot();
		const QString    text  = VectorText(pivot) + " / start " + VectorText(start);
		QVERIFY2(!SamePoint(pivot, start, 1.0), qPrintable(text));

		// the view does not move: the fixed points stay at their pixels and at their depths
		ccGLCameraParameters after;
		view.win->getGLCameraParameters(after);
		for (int i = 0; i < 2; ++i)
		{
			CCVector3d fixedAfter;
			QVERIFY(after.project(fixed[i], fixedAfter));
			const QString fixedText = QString("point %1: ").arg(i) + VectorText(fixedAfter) + " / before " + VectorText(fixedBefore[i]);
			QVERIFY2(PixelDistance(fixedAfter, fixedBefore[i]) <= 1.0e-6, qPrintable(fixedText));
			QVERIFY2(std::abs(fixedAfter.z - fixedBefore[i].z) <= DepthTolerance, qPrintable(fixedText));
		}

		// the centre pixel and the depth of the start, with the camera of the pick and with the camera after it
		int index = 0;
		for (const ccGLCameraParameters* camera : {&before, &after})
		{
			CCVector3d pivotWindow;
			QVERIFY(camera->project(pivot, pivotWindow));
			const QString windowText = QString("camera %1: window ").arg(index++) + VectorText(pivotWindow) + " / start window " + VectorText(startWindow) + " / pivot " + text;
			// the pixel of the pick is the one at (width / 2, height / 2): at most 1 pixel from the centre of the viewport
			QVERIFY2(std::abs(pivotWindow.x - centre.x) <= 1.0 && std::abs(pivotWindow.y - centre.y) <= 1.0, qPrintable(windowText));
			QVERIFY2(std::abs(pivotWindow.z - startWindow.z) <= DepthTolerance, qPrintable(windowText));
		}

		// with a rotation, the depth of the view is not the world Z: the same depth gives another Z
		if (angleDeg != 0.0)
		{
			QVERIFY2(std::abs(pivot.z - start.z) > 0.5, qPrintable(text));
		}

		// the two points are apart on the screen: a view that keeps one pixel only (another zoom) fails
		QVERIFY2(PixelDistance(fixedBefore[0], fixedBefore[1]) > 50.0, qPrintable(VectorText(fixedBefore[0]) + VectorText(fixedBefore[1])));
	}

	void onlyOnObjectBackgroundKeepsPivot_data()
	{
		readModes_data();
	}

	//! Control of the test above: "Only on object", same view, the pivot stays
	void onlyOnObjectBackgroundKeepsPivot()
	{
		QFETCH(bool, async);
		PREPARE_VIEW(view, Scene::EmptyCenter);
		const CCVector3d start = SetOffRayPivot(view, OffRayZ);

		const QString why = PickOnce(view, async);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(SamePoint(view.pivot(), start, 0.0), qPrintable(VectorText(view.pivot())));
	}

	void alwaysModeObjectAtCentreEqualsOnlyOnObject_data()
	{
		readModes_data();
	}

	//! "Always", an object at the centre pixel: the picked point, as "Only on object"
	void alwaysModeObjectAtCentreEqualsOnlyOnObject()
	{
		QFETCH(bool, async);
		using Mode = ccGLWindowInterface::AutoPickPivotMode;
		CCVector3d pivots[2];
		int        index = 0;
		for (Mode mode : {Mode::OnlyOnObject, Mode::Always})
		{
			PREPARE_VIEW(view, Scene::CenterHit);
			view.win->setAutoPickPivotMode(mode);
			// the start is off the ray and off the plane: neither the start nor its depth is the result
			SetOffRayPivot(view, OffRayZ);
			const QString why = PickOnce(view, async);
			QVERIFY2(why.isEmpty(), qPrintable(why));
			pivots[index++] = view.pivot();
		}
		// the first plane is at z = 0, and the centre ray is the line (camera x, camera y)
		const CCVector3d camera    = m_view->cameraCenter();
		const double     tolerance = CentreRayTolerance(*m_view, camera.z);
		const QString    text      = VectorText(pivots[0]) + " / always " + VectorText(pivots[1]);
		QVERIFY2(std::abs(pivots[0].z) < 1.0e-3, qPrintable(text));
		QVERIFY2(std::abs(pivots[0].x - camera.x) <= tolerance && std::abs(pivots[0].y - camera.y) <= tolerance, qPrintable(text));
		QVERIFY2(SamePoint(pivots[1], pivots[0], 1.0e-9), qPrintable(text));
	}

	void alwaysModePivotBehindCameraKeepsPivot_data()
	{
		readModes_data();
	}

	//! "Always", background at the centre pixel, the pivot behind the camera (no depth in the view): the pivot stays
	void alwaysModePivotBehindCameraKeepsPivot()
	{
		QFETCH(bool, async);
		PREPARE_VIEW(view, Scene::EmptyCenter);
		view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::Always);
		const CCVector3d camera = view.cameraCenter();
		const CCVector3d behind = SetOffRayPivot(view, camera.z + 5.0);

		QString why = PickOnce(view, async);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(SamePoint(view.pivot(), behind, 0.0), qPrintable(VectorText(view.pivot())));

		// positive control: from the same view, a pivot in front of the camera moves
		const CCVector3d front = SetOffRayPivot(view, OffRayZ);
		why                    = PickOnce(view, async);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(!SamePoint(view.pivot(), front, 1.0), qPrintable(VectorText(view.pivot())));
	}

	//! "Always", background at the centre pixel, the mouse moves the view: the pivot stays (the rule of the pick)
	void alwaysModeMouseMovedKeepsPivot()
	{
		PREPARE_VIEW(view, Scene::EmptyCenter);
		view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::Always);
		const CCVector3d start = SetOffRayPivot(view, OffRayZ);

		// the synchronous read runs in each pass; the paint drops its point while the mouse moves the view
		view.win->setMouseMovedState(true);
		QString why = PickOnce(view, false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(SamePoint(view.pivot(), start, 0.0), qPrintable(VectorText(view.pivot())));

		// positive control: the same paint with a still mouse moves the pivot
		view.win->setMouseMovedState(false);
		why = PickOnce(view, false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(!SamePoint(view.pivot(), start, 1.0), qPrintable(VectorText(view.pivot())));
	}

	//! "Always", the auto-pick off: the pivot stays
	void alwaysModeAutoPickOffKeepsPivot()
	{
		PREPARE_VIEW(view, Scene::EmptyCenter);
		view.win->setAutoPickPivotMode(ccGLWindowInterface::AutoPickPivotMode::Always);
		view.win->setAutoPickPivotAtCenter(false);
		const CCVector3d start = SetOffRayPivot(view, OffRayZ);
		QVERIFY(view.paintNow());
		QVERIFY(!view.win->requestPending());
		QVERIFY2(SamePoint(view.pivot(), start, 0.0), qPrintable(VectorText(view.pivot())));

		// positive control: on again, the same view moves the pivot
		view.win->setAutoPickPivotAtCenter(true);
		const QString why = PickOnce(view, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		QVERIFY2(!SamePoint(view.pivot(), start, 1.0), qPrintable(VectorText(view.pivot())));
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
