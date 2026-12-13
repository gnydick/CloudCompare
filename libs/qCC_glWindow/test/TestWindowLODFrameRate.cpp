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

// LOD frame-rate test of a 3D view: LOD stays on, no mouse needed (#65)
// (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
// text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)

// qCC_glWindow
#include <ccGLUtils.h>
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGuiParameters.h>
#include <ccLODFrameRateTest.h>

// CCFbo
#include <ccGlFilter.h>
#include <ccShader.h>

// qCC_db
#include <cc2DLabel.h>
#include <ccCircle.h>
#include <ccCoordinateSystem.h>
#include <ccFacet.h>
#include <ccGLDrawStats.h>
#include <ccMaterial.h>
#include <ccMaterialDB.h>
#include <ccMaterialSet.h>
#include <ccMesh.h>
#include <ccPlane.h>
#include <ccPointCloud.h>
#include <ccPolyline.h>
#include <ccPointCloudLOD.h>
#include <ccScalarField.h>
#include <ccSphere.h>

// qCC_db tests
#include <GLCacheTestAccess.h>
#include <GLTestHarness.h>
#include <TestControl.h>
#include <ViewFitHelpers.h>

// Local
#include "GLWindowTestAccess.h"
#include "SteppedClock.h"
#include "WindowTestHelpers.h"

// Qt
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

// System
#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	using Outcome = ccLODFrameRateTestResult::Outcome;
	using Phase   = ccLODFrameRateTest::Phase;

	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint, or for an LOD structure (ms)
	constexpr int WaitMs = 30000;
	//! Moving phase of the tests (the application uses 10 s)
	constexpr std::int64_t MovingMs = 1000;
	//! Time limit of the still phase of the tests (the application uses 60 s)
	constexpr std::int64_t StillTimeoutMs = 20000;
	//! Clouds above this size take the LOD path (the application default is 50 million)
	constexpr unsigned MinLODCloudSize = 1000;
	//! The main cloud: 2 million points, above MAX_POINT_COUNT_PER_LOD_RENDER_PASS (1,048,576), so the full picture needs several LOD passes
	std::unique_ptr<ccPointCloud> MainCloud()
	{
		return GridCloud("lodTestCloud", 250, 32);
	}

	//! A cloud of 'count' points on the x axis (the vertices of a small shown object)
	ccPointCloud* PointsOnX(const QString& name, unsigned count)
	{
		ccPointCloud* vertices = new ccPointCloud(name);
		if (!vertices->reserve(count))
		{
			delete vertices;
			return nullptr;
		}
		for (unsigned i = 0; i < count; ++i)
		{
			vertices->addPoint(CCVector3(static_cast<PointCoordinateType>(i), static_cast<PointCoordinateType>(i % 2), 0));
		}
		return vertices;
	}

	//! A mesh of one triangle; it owns its vertices (a child) (#280)
	std::unique_ptr<ccMesh> OneTriangleMesh()
	{
		ccPointCloud* vertices = PointsOnX("mesh vertices", 3);
		if (!vertices)
		{
			return {};
		}
		std::unique_ptr<ccMesh> mesh = std::make_unique<ccMesh>(vertices);
		mesh->setName("mesh of the test");
		mesh->addChild(vertices);
		if (!mesh->reserve(1))
		{
			return {};
		}
		mesh->addTriangle(0, 1, 2);
		return mesh;
	}

	//! A polyline of two points; it owns its vertices (a child) (#280)
	std::unique_ptr<ccPolyline> TwoPointPolyline()
	{
		ccPointCloud* vertices = PointsOnX("polyline vertices", 2);
		if (!vertices)
		{
			return {};
		}
		std::unique_ptr<ccPolyline> polyline = std::make_unique<ccPolyline>(vertices);
		polyline->setName("polyline of the test");
		polyline->addChild(vertices);
		if (!polyline->addPointIndex(0, 2))
		{
			return {};
		}
		return polyline;
	}

	//! A cloud whose LOD structure a test can mark as broken: the state after a build that failed (no memory)
	class BreakableCloud : public ccPointCloud
	{
	  public:
		using ccPointCloud::ccPointCloud;

		//! \return whether the cloud had a structure to mark
		bool breakLOD()
		{
			// the state setter of the structure is protected: a derived class may name it
			struct Access : ccPointCloudLOD
			{
				static void Break(ccPointCloudLOD& lod)
				{
					(lod.*(&Access::setState))(ccPointCloudLOD::BROKEN);
				}
			};
			if (!m_lod)
			{
				return false;
			}
			Access::Break(*m_lod);
			return m_lod->isBroken();
		}
	};

	//! A GL filter that changes nothing: the picture of the scene is its result
	class PassThroughFilter : public ccGlFilter
	{
	  public:
		PassThroughFilter()
		    : ccGlFilter("pass-through filter of the test")
		{
		}

		ccGlFilter* clone() const override
		{
			return new PassThroughFilter;
		}

		bool init(unsigned, unsigned, const QString&, QString&, bool, std::function<void()>&) override
		{
			setValid(true);
			return true;
		}

		void shade(unsigned, unsigned texColor, ViewportParameters&) override
		{
			m_texture = texColor;
		}

		unsigned getTexture() override
		{
			return m_texture;
		}

	  private:
		unsigned m_texture = 0;
	};

	//! The kinds of change of the scene that come from outside the 3D view (#94)
	enum class SceneChange
	{
		ObjectDisabled,   //!< the check box of the DB tree
		ObjectNotVisible, //!< the property 'Visible'
		ObjectSelected,   //!< a click in the DB tree
		ObjectAdded,      //!< a new object in the view
		LODBoxOff,        //!< the property 'Use LOD Rendering' of a cloud
		ColorsToggled,    //!< the property 'Colors'
		SFToggled,        //!< the property 'Scalar field'
		NormalsToggled,   //!< the property 'Normals'
		NameShown,        //!< the property 'Show name (in 3D)'
		GLTransformation, //!< a temporary transformation of an object (a tool of the main window)
		TempColor,        //!< a temporary colour of an object (a tool of the main window)
		NoDisplay,        //!< the object leaves the view
		LightPosition,    //!< the position of the custom light
		DisplaySetting,   //!< a display setting
		Shader,           //!< a shader of the view
		GLFilter,         //!< a GL filter of the view
		SunLight,         //!< the sun light
		CustomLight,      //!< the custom light
		Resize,           //!< the size of the view
		// #264: the states that the scene of #94 did not hold
		PointsChanged,          //!< the notice of new point coordinates (a tool that moves the points)
		ColorsChanged,          //!< the notice of new colours
		VisibilityChanged,      //!< a write access to the table of the visible points (the segmentation tool)
		PointSize,              //!< the property 'Point size' of a cloud
		ClipPlane,              //!< a clipping plane of an object (the cross section tool)
		GLTransformationValues, //!< other values of a temporary transformation that is on (a drag of the transformation tool)
		TempColorValue,         //!< another temporary colour while one is on
		SunLightPosition,       //!< the position of the sun light
		NameWhileShown,         //!< another name of an object that shows its name in 3D
		SelectionBehavior,      //!< the kind of the selection box of an object
		LODStructure,           //!< the LOD structure of a cloud is gone
		NormalsChanged,         //!< the notice of new normals
		NormalsAsLines,         //!< the normals drawn as lines
		SFValuesChanged,        //!< the notice of new values of the displayed scalar field
		SFDisplayedChanged,     //!< another displayed scalar field
		SFColorScale,           //!< the colour scale of the displayed scalar field
		// #280: the classes of a mesh, a polyline, a label, and the view itself
		MeshWireframe,   //!< the property 'Wireframe' of a mesh
		PolylineWidth,   //!< the property 'Line width' of a polyline
		LabelIn2D,       //!< the property 'Show 2D label' of a label
		LabelName,       //!< another name of a label (a rename in the DB tree): its title shows the name
		PivotVisibility, //!< the pivot visibility of the view (the toolbar button 'Pivot always visible')
		InteractionMode, //!< the interaction mode of the view (Edit > Translate/Rotate: the labels draw nothing then)
		// #288: the classes of a coordinate system, of a plane and of a facet; the primitives and the circles (pins)
		CoordinateSystemAxisLines,    //!< the property 'Axis Lines Visible' of a coordinate system
		CoordinateSystemAxisPlanes,   //!< the property 'Planes Visible' of a coordinate system
		CoordinateSystemAxisWidth,    //!< the property 'Axis width' of a coordinate system
		CoordinateSystemDisplayScale, //!< the property 'Display scale' of a coordinate system
		PlaneNormalVector,            //!< the property 'Show normal vector' of a plane
		FacetNormalVector,            //!< the property 'Show normal vector' of a facet
		PrimitivePrecision,           //!< the property 'Drawing precision' of a primitive (a sphere)
		CircleRadius,                 //!< the property 'Radius' of a circle
		CircleResolution,             //!< the property 'Drawing precision' of a circle (its resolution)
		MeshTextureFile,              //!< a new image in the texture file of a shown mesh (the file watcher of ccMaterialDB: #288 review)
		//! Control only (TestWindowLODFrameRateStateOutsideControl): a state that the scene of the view does not hold
		//! (the name of an object that does not show its name). It is the look-alike of a display state that the scene misses
		StateOutsideTheScene
	};

	//! The view of the tests: a ccGLWindow that records its paints while an LOD frame-rate test runs
	class TestWindow : public ccGLWindow
	{
	  public:
		//! One paint of the test
		struct Frame
		{
			Phase         phase;      //!< phase of the test during the paint
			bool          mouseMoved; //!< 'mouse moved' state during the paint
			ccGLMatrixd   viewMat;    //!< view matrix of the paint
			CCVector3d    pivot;      //!< pivot of the view at the start of the paint
			ccGLDrawStats stats;      //!< draw statistics of the paint
		};

		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		bool hasShader() const
		{
			return m_activeShader != nullptr;
		}

		//! Auto-pick requests that the paints started, in all (also with no test)
		std::uint64_t pickRequestsStarted = 0;
		//! The poll of the auto-pick is held; the paint of the test with this frame number frees it, then polls (-1: none)
		int freeAutoPickPollAtFrame = -1;

		void holdAutoPickPoll(bool state)
		{
			ccGLWindowTestAccess::HoldAutoPickPoll(*this, state);
		}

		//! Moves the sun light (the view has no command for it: the scene holds the position for the code that gets one)
		void moveSunLight(float dx)
		{
			m_sunLightPos[0] += dx;
		}

		//! Called once, after the paint that starts the still phase of a test; then cleared
		std::function<void()> afterStillStart;

		//! The messages that the view shows
		int messageCount() const
		{
			return static_cast<int>(m_messagesToDisplay.size());
		}

		static TestWindow* Create()
		{
			QSurfaceFormat format = TestWindowFormat();
			return new TestWindow(&format);
		}

		//! One redraw request while a test runs
		struct Redraw
		{
			Phase phase;     //!< phase of the test at the request
			bool  fromTimer; //!< the request comes from a turn of a QTimer (the timer of the moving phase)
		};

		std::vector<Frame> frames;
		//! The redraw requests while a test runs
		std::vector<Redraw> redraws;
		//! Redraw requests in all (also with no test)
		int redrawRequests = 0;
		//! The paints do nothing (the test of a view that the system does not paint)
		bool dropPaints = false;
		//! Called once, before the next queued call (QEvent::MetaCall) reaches the view; then cleared
		std::function<void()> beforeNextQueuedCall;
		//! Queued calls in a row that each made exactly one redraw request from the timer (reset by another queued call)
		int timerTurnsInARow = 0;

		void startTest(std::int64_t movingMs, std::int64_t stillTimeoutMs, ccLODFrameRateTest::Clock clock = {})
		{
			startLODFrameRateTest(movingMs, stillTimeoutMs, std::move(clock));
		}

		//! The phase of the test that runs (none: no test)
		std::optional<Phase> phaseNow() const
		{
			return m_lodFrameRateTest ? std::optional<Phase>(m_lodFrameRateTest->phase()) : std::nullopt;
		}

		int redrawsFromTimer(Phase phase) const
		{
			int count = 0;
			for (const Redraw& redraw : redraws)
			{
				count += (redraw.phase == phase && redraw.fromTimer) ? 1 : 0;
			}
			return count;
		}

		void redraw(bool only2D = false, bool resetLOD = true) override
		{
			++redrawRequests;
			if (m_lodFrameRateTest)
			{
				// a slot that a QTimer calls: the timer is the sender (also for a queued call)
				redraws.push_back({m_lodFrameRateTest->phase(), qobject_cast<QTimer*>(sender()) != nullptr});
			}
			ccGLWindow::redraw(only2D, resetLOD);
		}

		QString refusal() const
		{
			return lodFrameRateTestRefusal();
		}

		//! The scene of the view for the LOD test (each turn of the moving phase and each paint read it)
		ccStateSnapshot scene() const
		{
			return lodFrameRateTestScene();
		}

		const std::optional<ccLODFrameRateTestResult>& lastResult() const
		{
			return m_lastLODFrameRateTestResult;
		}

		bool mouseMovedState() const
		{
			return m_mouseMoved;
		}

		//! Display parameters of this view only: LOD for small clouds, and "decimate clouds on move"
		void setLODParameters(bool decimateCloudOnMove, unsigned minLODCloudSize = MinLODCloudSize)
		{
			ccGui::ParamStruct params  = ccGui::Parameters();
			params.minLoDCloudSize     = minLODCloudSize;
			params.decimateCloudOnMove = decimateCloudOnMove;
			setDisplayParameters(params, true);
		}

	  protected:
		bool event(QEvent* evt) override
		{
			if (evt->type() != QEvent::MetaCall)
			{
				return ccGLWindow::event(evt);
			}
			if (beforeNextQueuedCall)
			{
				const std::function<void()> hook = std::move(beforeNextQueuedCall);
				beforeNextQueuedCall             = nullptr;
				hook();
			}
			const std::size_t redrawsBefore = redraws.size();
			const bool        result        = ccGLWindow::event(evt);
			const bool        oneTimerTurn  = (redraws.size() == redrawsBefore + 1 && redraws.back().fromTimer);
			timerTurnsInARow                = oneTimerTurn ? timerTurnsInARow + 1 : 0;
			return result;
		}

		void paintGL() override
		{
			if (dropPaints)
			{
				return;
			}
			const bool running = (m_lodFrameRateTest != nullptr);
			if (running && freeAutoPickPollAtFrame == static_cast<int>(frames.size()))
			{
				freeAutoPickPollAtFrame = -1;
				ccGLWindowTestAccess::HoldAutoPickPoll(*this, false);
			}
			Frame frame{running ? m_lodFrameRateTest->phase() : Phase::Finished, m_mouseMoved, getBaseViewMat(), m_viewportParams.getPivotPoint(), {}};
			ccGLWindow::paintGL();
			if (running && frame.phase == Phase::Moving && m_lodFrameRateTest && m_lodFrameRateTest->phase() == Phase::Still && afterStillStart)
			{
				const std::function<void()> hook = std::move(afterStillStart);
				afterStillStart                  = nullptr;
				hook();
			}
			pickRequestsStarted += lastDrawStats().pickRequestsStarted;
			if (running)
			{
				frame.stats = lastDrawStats();
				frames.push_back(frame);
			}
		}
	};

	bool SameMatrix(const ccGLMatrixd& a, const ccGLMatrixd& b)
	{
		for (int i = 0; i < 16; ++i)
		{
			if (a.data()[i] != b.data()[i])
			{
				return false;
			}
		}
		return true;
	}
} // namespace

//! LOD frame-rate test of a 3D view (needs an OpenGL context)
class TestWindowLODFrameRate : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir                 m_settingsDir;
	TestWindow*                   m_win = nullptr;
	std::unique_ptr<ccPointCloud> m_cloud;

	//! The view rule; then the LOD test with the short durations; waits for its end
	/** \return empty when the test ran to its end, else the reason
	 **/
	QString runTest(std::int64_t stillTimeoutMs = StillTimeoutMs)
	{
		const QString why = FitViewToObjects(*m_win);
		if (!why.isEmpty())
		{
			return "View rule: " + why;
		}
		m_win->frames.clear();
		m_win->startTest(MovingMs, stillTimeoutMs);
		if (!m_win->isLODFrameRateTestInProgress())
		{
			return "the test did not start: " + m_win->refusal();
		}
		if (!QTest::qWaitFor([this]()
		                     { return !m_win->isLODFrameRateTestInProgress(); },
		                     static_cast<int>(MovingMs + stillTimeoutMs) + WaitMs))
		{
			return "the test did not end";
		}
		if (!m_win->lastResult())
		{
			return "no result";
		}
		return {};
	}

	static std::vector<TestWindow::Frame> FramesOf(const std::vector<TestWindow::Frame>& frames, Phase phase)
	{
		std::vector<TestWindow::Frame> result;
		for (const TestWindow::Frame& frame : frames)
		{
			if (frame.phase == phase)
			{
				result.push_back(frame);
			}
		}
		return result;
	}

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowLODFrameRate"));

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
		// the view is shown on the screen: it needs a desktop (#79)
		CC_NEED_DESKTOP(desktop);

		ccGLDrawStatsSink::OpenMemory(0); // the statistics on; the tests read the record of the view, not the lines

		m_win = TestWindow::Create();
		m_win->setWindowFlag(Qt::FramelessWindowHint, true);
		m_win->resize(ViewWidth, ViewHeight);
		m_win->move(0, 0);
		// auto-pick would move the pivot after the still phase
		m_win->setAutoPickPivotAtCenter(false);
		m_win->setLODParameters(true);

		m_cloud = MainCloud();
		QVERIFY(m_cloud);
		m_win->addToOwnDB(m_cloud.get());

		QVERIFY(ShownTestWindow::OnScreen(desktop, *m_win, WaitMs));
		m_win->doMakeCurrent();
		QCOMPARE(GLString(GL_RENDERER), harnessRenderer);

		// the LOD structure is built in a thread
		QVERIFY2(WaitForLOD(*m_win, *m_cloud, WaitMs), "the LOD structure is not ready");
	}

	void init()
	{
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		if (m_win)
		{
			m_win->setLODParameters(true);
		}
	}

	void cleanup()
	{
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	}

	void cleanupTestCase()
	{
		if (m_win)
		{
			m_win->doMakeCurrent();
			m_win->removeFromOwnDB(m_cloud.get());
			m_cloud.reset();
			delete m_win;
			m_win = nullptr;
		}
		ccGLDrawStatsSink::Close();
	}

	//! The view never has the keyboard focus of the desktop, so a key that the person at the computer types cannot cancel a test (#222)
	/** The system sends the keys to the active window only. The checks of the other tests depend on this one.
	 **/
	void viewTakesNoKeyboardFocus()
	{
		QVERIFY(m_win);
		QVERIFY(m_win->isVisible());
		QVERIFY2(!m_win->isActiveWindow(), "the view is the active window: it gets the keys that the person types");
		QVERIFY(QGuiApplication::focusWindow() == nullptr);
	}

	//! A displayed cloud above the LOD minimum with no ready LOD structure: no start, no change of the view
	void lodTestRefusesWithoutLODStructure()
	{
		QVERIFY(m_win);
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));

		std::unique_ptr<ccPointCloud> other = GridCloud("cloudWithoutLOD", 50, 10);
		QVERIFY(other);
		m_win->addToOwnDB(other.get());
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();

		const QString refusal = m_win->refusal();
		QVERIFY2(refusal.contains("cloudWithoutLOD"), qPrintable(refusal));
		m_win->startTest(MovingMs, StillTimeoutMs);
		QVERIFY(!m_win->isLODFrameRateTestInProgress());
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));
		QVERIFY(!m_win->mouseMovedState());

		// positive control: the same view starts the test once the structure is ready
		QVERIFY(WaitForLOD(*m_win, *other, WaitMs));
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));

		m_win->doMakeCurrent();
		m_win->removeFromOwnDB(other.get());
	}

	//! "decimate clouds on move" off: no start (LOD would not run)
	void lodTestRefusesWithDecimationOff()
	{
		QVERIFY(m_win);
		m_win->setLODParameters(false);
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();
		QVERIFY2(m_win->refusal().contains("decimate"), qPrintable(m_win->refusal()));
		m_win->startTest(MovingMs, StillTimeoutMs);
		QVERIFY(!m_win->isLODFrameRateTestInProgress());
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));

		// positive control
		m_win->setLODParameters(true);
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));
	}

	//! No displayed cloud above the LOD minimum has "Use LOD Rendering" on: no start (the result would not be an LOD result) (#94)
	void lodTestRefusesWhenNoCloudUsesLOD()
	{
		QVERIFY(m_win);
		QVERIFY(m_cloud->useLODRendering());
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));

		m_cloud->setLODRendering(false);
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();
		const QString     refusal = m_win->refusal();
		m_win->startTest(MovingMs, StillTimeoutMs);
		const bool started = m_win->isLODFrameRateTestInProgress();
		if (started)
		{
			// the other tests need a view with no test
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}
		m_cloud->setLODRendering(true);

		QVERIFY2(refusal.contains("Use LOD Rendering"), qPrintable("refusal: '" + refusal + "'"));
		QVERIFY(!started);
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));

		// positive control: the box on again
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));
	}

	//! No displayed cloud above the LOD minimum: no cloud draws LOD, so no start (#94, owner 2026-12-10)
	void lodTestRefusesWithNoCloudAboveLODMinimum()
	{
		QVERIFY(m_win);
		// the cloud of the tests is the only one, and it is at the minimum, not above it
		m_win->setLODParameters(true, m_cloud->size());
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();
		const QString     refusal = m_win->refusal();
		m_win->startTest(MovingMs, StillTimeoutMs);
		const bool started = m_win->isLODFrameRateTestInProgress();
		if (started)
		{
			// the other tests need a view with no test
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}

		QVERIFY2(refusal.contains("more points than the LOD minimum"), qPrintable("refusal: '" + refusal + "'"));
		QVERIFY(!started);
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));

		// positive control: one point less in the minimum, and the same cloud is above it
		m_win->setLODParameters(true, m_cloud->size() - 1);
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));
	}

	//! A cloud with "Use LOD Rendering" off draws no LOD: its missing LOD structure stops no test (#94)
	/** The draw never builds the structure of such a cloud: the old message waited for a console line that never comes.
	 **/
	void lodTestSkipsCloudWithLODRenderingOff()
	{
		QVERIFY(m_win);
		std::unique_ptr<ccPointCloud> other = GridCloud("cloudWithLODOff", 50, 10);
		QVERIFY(other);
		QVERIFY(other->size() > MinLODCloudSize);
		other->setLODRendering(false);
		m_win->addToOwnDB(other.get());
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		QVERIFY(!other->hasUsableLOD());

		const QString refusal = m_win->refusal();

		// positive control: with its box on, the same cloud stops the test (its structure is not ready)
		other->setLODRendering(true);
		const QString refusalWithBoxOn = m_win->refusal();

		m_win->doMakeCurrent();
		m_win->removeFromOwnDB(other.get());

		QVERIFY2(refusal.isEmpty(), qPrintable(refusal));
		QVERIFY2(refusalWithBoxOn.contains("'cloudWithLODOff' has no ready LOD structure"), qPrintable(refusalWithBoxOn));
	}

	//! A broken LOD structure: no start, and a message that does not ask to wait (the structure never becomes ready) (#94)
	void lodTestRefusesWithBrokenLOD()
	{
		QVERIFY(m_win);
		std::unique_ptr<BreakableCloud> broken = GridCloud<BreakableCloud>("cloudWithBrokenLOD", 50, 10);
		QVERIFY(broken);
		m_win->addToOwnDB(broken.get());
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const bool    ready             = WaitForLOD(*m_win, *broken, WaitMs);
		const QString refusalWhileReady = m_win->refusal();
		const bool    marked            = ready && broken->breakLOD();
		const QString refusal           = m_win->refusal();
		m_win->startTest(MovingMs, StillTimeoutMs);
		const bool started = m_win->isLODFrameRateTestInProgress();

		m_win->doMakeCurrent();
		m_win->removeFromOwnDB(broken.get());

		QVERIFY(ready);
		// positive control: the same cloud stops no test while its structure is ready
		QVERIFY2(refusalWhileReady.isEmpty(), qPrintable(refusalWhileReady));
		QVERIFY(marked);
		QVERIFY2(refusal.contains("'cloudWithBrokenLOD'") && refusal.contains("broken"), qPrintable(refusal));
		QVERIFY2(!refusal.contains("wait"), qPrintable(refusal));
		QVERIFY(!started);
	}

	//! Every frame of the moving phase is a moving frame: the 'mouse moved' state, and level 0 in the statistics
	/** The cloud is cached: level 0 of a moving frame is a stride-decimated draw of its GPU cache, not an LOD pass (#65).
	 **/
	void lodTestRunsLevel0WhileMoving()
	{
		QVERIFY(m_win);
		{
			const QString why = runTest();
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}

		const std::vector<TestWindow::Frame> moving = FramesOf(m_win->frames, Phase::Moving);
		qInfo("lodTestRunsLevel0WhileMoving: %d moving frames, %d frames in all", static_cast<int>(moving.size()), static_cast<int>(m_win->frames.size()));
		QVERIFY2(moving.size() >= 5, qPrintable(QString("%1 moving frames").arg(moving.size())));
		for (const TestWindow::Frame& frame : moving)
		{
			QVERIFY(frame.mouseMoved);
			QVERIFY2(frame.stats.pointsSent > 0, "a moving frame drew no point");
			QCOMPARE(frame.stats.lodPasses, std::uint64_t(0));
			QCOMPARE(frame.stats.lodVisibilityNs, std::int64_t(0));
			QCOMPARE(frame.stats.lodLevel, std::uint32_t(0));
		}
		QCOMPARE(m_win->lastResult()->moving.count(), moving.size());

		// the still phase: the camera is still and the budget has room, so its first paint draws every point
		// of the cache (#112, owner 2026-11-29)
		const std::vector<TestWindow::Frame> still = FramesOf(m_win->frames, Phase::Still);
		QVERIFY(!still.empty());
		QVERIFY(!still.front().mouseMoved);
		QCOMPARE(still.front().stats.lodPasses, std::uint64_t(0));
		QCOMPARE(still.front().stats.pointsSent, std::uint64_t(m_cloud->size()));

		// positive control: with the cache switch off, the moving frames are LOD passes, so the checks above can fail
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
		{
			const QString why = runTest();
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		bool movingLODPass = false;
		for (const TestWindow::Frame& frame : FramesOf(m_win->frames, Phase::Moving))
		{
			movingLODPass = movingLODPass || (frame.stats.lodPasses > 0);
		}
		QVERIFY2(movingLODPass, "no moving frame is an LOD pass with the cache switch off");
	}

	//! The still phase ends when the LOD cycle reports the full picture
	/** The cloud is cached and fits the budget: one paint of every point from the cache (#112, owner 2026-11-29).
	    With the cache switch off: several LOD passes (the cloud is above one LOD pass).
	**/
	void lodTestReachesFullPicture()
	{
		QVERIFY(m_win);
		{
			const QString why = runTest();
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		{
			const ccLODFrameRateTestResult result = *m_win->lastResult();
			qInfo("lodTestReachesFullPicture (cached): %s", qPrintable(result.toLogLine()));
			QCOMPARE(result.outcome(), Outcome::FullPicture);
			QVERIFY(result.reachedStill);
			QVERIFY2(result.stillPasses == 1, qPrintable(result.toLogLine()));
			QVERIFY(result.stillNs > 0);
			QVERIFY(result.toLogLine().contains("; still: full picture in "));
			const std::vector<TestWindow::Frame> still = FramesOf(m_win->frames, Phase::Still);
			QVERIFY(!still.empty());
			QCOMPARE(still.front().stats.lodPasses, std::uint64_t(0));
			QCOMPARE(still.front().stats.pointsSent, std::uint64_t(m_cloud->size()));
		}

		// the cache switch off: the LOD cycle of the still phase takes several passes
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
		{
			const QString why = runTest();
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		const ccLODFrameRateTestResult result = *m_win->lastResult();
		qInfo("lodTestReachesFullPicture (cache off): %s", qPrintable(result.toLogLine()));
		QCOMPARE(result.outcome(), Outcome::FullPicture);
		QVERIFY(result.reachedStill);
		QVERIFY2(result.stillPasses >= 2, qPrintable(result.toLogLine()));
		QVERIFY(result.stillNs > 0);

		// the passes are the LOD paints of the still phase
		unsigned stillLODPaints = 0;
		for (const TestWindow::Frame& frame : FramesOf(m_win->frames, Phase::Still))
		{
			if (frame.stats.lodPasses > 0)
			{
				++stillLODPaints;
			}
		}
		QCOMPARE(stillLODPaints, result.stillPasses);

		// positive control: with no time for the cycle, the still phase is incomplete
		{
			const QString why = runTest(1);
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::Incomplete);
		QVERIFY(m_win->lastResult()->toLogLine().contains("; still: incomplete after "));
	}

	//! The end restores the view matrix and the 'mouse moved' state; the test does not move the pivot
	void lodTestRestoresView()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();
		const CCVector3d  pivot   = m_win->getViewportParameters().getPivotPoint();
		{
			const QString why = runTest();
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));
		QCOMPARE((m_win->getViewportParameters().getPivotPoint() - pivot).norm(), 0.0);
		QVERIFY(!m_win->mouseMovedState());

		// positive control: the view turned during the moving phase
		bool turned = false;
		for (const TestWindow::Frame& frame : FramesOf(m_win->frames, Phase::Moving))
		{
			turned = turned || !SameMatrix(frame.viewMat, viewMat);
		}
		QVERIFY(turned);
		// and it stopped in the still phase
		const std::vector<TestWindow::Frame> still = FramesOf(m_win->frames, Phase::Still);
		QVERIFY(!still.empty());
		for (const TestWindow::Frame& frame : still)
		{
			QVERIFY(SameMatrix(frame.viewMat, still.front().viewMat));
		}
	}

	//! A turn of the timer that was queued before the end of the moving phase makes no redraw in the still phase (#94)
	/** A redraw restarts the LOD cycle at level 0: the still phase would measure a cycle that started twice.
	    The test makes the case: at a turn of the timer that waits in the queue, the moving phase ends (the clock of the
	    test steps over its duration, and the view paints now), then the turn reaches the view.
	**/
	void lodTestTimerTurnOfStillPhaseMakesNoRedraw()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		constexpr int          TurnsInARow = 20;
		constexpr std::int64_t Moving      = 1000;
		SteppedClock           time;
		m_win->frames.clear();
		m_win->redraws.clear();
		m_win->timerTurnsInARow = 0;
		m_win->startTest(Moving, StillTimeoutMs, time.clock());
		QVERIFY(m_win->isLODFrameRateTestInProgress());

		// positive control: the redraw requests of the moving phase come from the timer, one for each queued call
		// (the next queued call is then a turn of the timer too)
		QVERIFY(QTest::qWaitFor([this]()
		                        { return m_win->timerTurnsInARow >= TurnsInARow; },
		                        WaitMs));
		QCOMPARE(m_win->phaseNow(), std::optional<Phase>(Phase::Moving));
		QVERIFY(m_win->redrawsFromTimer(Phase::Moving) >= TurnsInARow);

		std::optional<Phase> phaseAtTurn;
		bool                 hookRan = false;
		m_win->beforeNextQueuedCall  = [&]()
		{
			time.stepMs(Moving);
			// a paint now, not at the next turn of the event loop (QOpenGLWidget::grabFramebuffer calls paintGL)
			m_win->grabFramebuffer();
			phaseAtTurn = m_win->phaseNow();
			hookRan     = true;
		};
		QVERIFY(QTest::qWaitFor([&hookRan]()
		                        { return hookRan; },
		                        WaitMs));
		const bool ended            = QTest::qWaitFor([this]()
                                           { return !m_win->isLODFrameRateTestInProgress(); },
                                           static_cast<int>(StillTimeoutMs) + WaitMs);
		m_win->beforeNextQueuedCall = nullptr;
		QVERIFY(ended);

		// the case was made: the queued turn reached the view in the still phase
		QCOMPARE(phaseAtTurn, std::optional<Phase>(Phase::Still));
		QCOMPARE(m_win->redrawsFromTimer(Phase::Still), 0);
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::FullPicture);
	}

	//! A view that is hidden in the moving phase ends its test: cancelled, with no turn of the timer after it (#94)
	/** A hidden view paints no frame, so no paint ends the moving phase. The timer ran for ever, and the other views
	    refused the test.
	**/
	void lodTestEndsWhenViewIsHidden()
	{
		CC_NEED_DESKTOP(desktop);
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();
		// the clock of the test stands still: the time limit of the moving phase ends nothing here
		SteppedClock time;
		m_win->frames.clear();
		m_win->redraws.clear();
		m_win->startTest(60000, StillTimeoutMs, time.clock());
		QVERIFY(m_win->isLODFrameRateTestInProgress());
		// positive control of the count below: the turns of the timer are redraw requests
		QVERIFY(QTest::qWaitFor([this]()
		                        { return m_win->frames.size() >= 3 && m_win->redrawsFromTimer(Phase::Moving) >= 3; },
		                        WaitMs));

		m_win->hide();
		const int  redrawsAtHide = m_win->redrawRequests;
		const bool ended         = QTest::qWaitFor([this]()
                                           { return !m_win->isLODFrameRateTestInProgress(); },
                                           2000);
		const int  redrawsAtEnd  = m_win->redrawRequests;
		// more turns of the event loop: a timer that still runs shows here
		QTest::qWait(200);
		const int redrawsLater = m_win->redrawRequests;

		// the other tests need a shown view with no test
		if (!ended)
		{
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}
		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, *m_win, WaitMs);
		QVERIFY(shown);
		QVERIFY2(shown->keyboardFocusFault().isEmpty(), qPrintable(shown->keyboardFocusFault()));

		QVERIFY2(ended, qPrintable(QString("the test still runs; %1 redraw requests since the view is hidden").arg(redrawsAtEnd - redrawsAtHide)));
		// one redraw request: the end of the test asks for the picture of the restored view
		QCOMPARE(redrawsAtEnd - redrawsAtHide, 1);
		QCOMPARE(redrawsLater, redrawsAtEnd);
		QVERIFY(m_win->lastResult());
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::Cancelled);
		QVERIFY2(m_win->lastResult()->toLogLine().startsWith("LOD test: cancelled (the view is not visible); moving median "), qPrintable(m_win->lastResult()->toLogLine()));
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));
		QVERIFY(!m_win->mouseMovedState());
		// the timer is free: the view can start a test again
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));
	}

	//! A shown view that paints no frame: the moving phase ends at its time limit (twice its duration), incomplete (#94)
	/** The behaviour is a time limit, so the test is about time: it steps the clock of the LOD test, and waits for nothing.
	    The view of the test is on the screen, and its paints do nothing (a minimized window is such a view).
	**/
	void lodTestMovingPhaseEndsAtItsTimeLimit()
	{
		QVERIFY(m_win);
		constexpr std::int64_t Moving = 1000;
		constexpr int          Turns  = 50;
		SteppedClock           time;
		m_win->frames.clear();
		m_win->redraws.clear();
		m_win->dropPaints = true;
		m_win->startTest(Moving, StillTimeoutMs, time.clock());
		const bool started = m_win->isLODFrameRateTestInProgress();

		// the turns of the timer come, and the time does not pass: no end
		const auto turnsFrom = [this](int from)
		{
			return QTest::qWaitFor([this, from]()
			                       { return m_win->redrawsFromTimer(Phase::Moving) >= from + Turns; },
			                       WaitMs);
		};
		const bool turnsAtStart = started && turnsFrom(0);
		const bool runsAtStart  = m_win->isLODFrameRateTestInProgress();
		// 1 ms before the limit (2 x 1000 ms): no end
		time.stepMs(2 * Moving - 1);
		const bool turnsBeforeLimit = started && turnsFrom(m_win->redrawsFromTimer(Phase::Moving));
		const bool runsBeforeLimit  = m_win->isLODFrameRateTestInProgress();
		// the limit
		time.stepMs(1);
		const bool ended        = QTest::qWaitFor([this]()
                                           { return !m_win->isLODFrameRateTestInProgress(); },
                                           2000);
		const int  redrawsAtEnd = m_win->redrawRequests;
		// more turns of the event loop: a timer that still runs shows here
		QTest::qWait(200);
		const int redrawsLater = m_win->redrawRequests;

		// the other tests need a view that paints, with no test
		m_win->dropPaints = false;
		if (!ended)
		{
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}
		m_win->redraw();

		QVERIFY(started);
		// positive controls: the timer turns (the count sees a timer that runs), and time alone ends the phase
		QVERIFY(turnsAtStart);
		QVERIFY(runsAtStart);
		QVERIFY(turnsBeforeLimit);
		QVERIFY(runsBeforeLimit);
		QVERIFY2(ended, "the test still runs after the time limit of its moving phase");
		QCOMPARE(redrawsLater, redrawsAtEnd);
		QVERIFY(m_win->lastResult());
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::Incomplete);
		QVERIFY(!m_win->lastResult()->reachedStill);
		QCOMPARE(m_win->lastResult()->moving.count(), std::size_t(0));
		QVERIFY2(m_win->lastResult()->toLogLine().startsWith("LOD test: incomplete (the view painted no frame to end the moving phase); moving median "), qPrintable(m_win->lastResult()->toLogLine()));
		QVERIFY(!m_win->mouseMovedState());
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));
	}

	//! A change of the view parameters that does not come from the test cancels it (#94)
	/** A command of the main window (a shortcut, a menu) changes the view with no event of the 3D view.
	    The measures of a view that changed are not the measures of the test.
	    A new view matrix stays (the command of the user wins). Another change: the start matrix comes back.
	**/
	void lodTestCancelsOnViewChangeFromOutside_data()
	{
		QTest::addColumn<bool>("changeMatrix");
		QTest::newRow("view orientation") << true;
		QTest::newRow("camera position") << false;
	}

	void lodTestCancelsOnViewChangeFromOutside()
	{
		QFETCH(bool, changeMatrix);
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const ccGLMatrixd startMat = m_win->getBaseViewMat();
		// the clock of the test stands still: the moving phase does not end by itself
		SteppedClock time;
		m_win->frames.clear();
		m_win->redraws.clear();
		m_win->startTest(60000, StillTimeoutMs, time.clock());
		QVERIFY(m_win->isLODFrameRateTestInProgress());
		QVERIFY(QTest::qWaitFor([this]()
		                        { return m_win->frames.size() >= 3; },
		                        WaitMs));
		// positive control: with no change from outside, the test runs on (the turns of the view are its own changes)
		QVERIFY(m_win->isLODFrameRateTestInProgress());
		QVERIFY(!SameMatrix(m_win->getBaseViewMat(), startMat));

		// the command of a main-window shortcut: a method of the view, no event
		const CCVector3d cameraBefore = m_win->getViewportParameters().getCameraCenter();
		if (changeMatrix)
		{
			m_win->setView(CC_FRONT_VIEW);
		}
		else
		{
			m_win->setCameraPos(cameraBefore + CCVector3d(1, 0, 0));
		}
		const ccGLMatrixd matAfterCommand = m_win->getBaseViewMat();
		const bool        ended           = QTest::qWaitFor([this]()
                                           { return !m_win->isLODFrameRateTestInProgress(); },
                                           2000);
		if (!ended)
		{
			// the other tests need a view with no test
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}

		QVERIFY2(ended, "the test still runs after a change of the view from outside");
		QVERIFY(m_win->lastResult());
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::Cancelled);
		QVERIFY2(m_win->lastResult()->toLogLine().startsWith("LOD test: cancelled (view change from outside the 3D view); moving median "), qPrintable(m_win->lastResult()->toLogLine()));
		QVERIFY(!m_win->mouseMovedState());
		if (changeMatrix)
		{
			QVERIFY(!SameMatrix(matAfterCommand, startMat));
			QVERIFY2(SameMatrix(m_win->getBaseViewMat(), matAfterCommand), "the end of the test replaced the view matrix of the command");
		}
		else
		{
			QVERIFY2(SameMatrix(m_win->getBaseViewMat(), startMat), "the start matrix is not back");
			QCOMPARE((m_win->getViewportParameters().getCameraCenter() - (cameraBefore + CCVector3d(1, 0, 0))).norm(), 0.0);
		}
	}

	//! The pivot that the view picks by itself in the still phase is no change from outside: the test reaches its end (#94)
	/** "Auto-pick rotation center" is on in the application. The view then moves its pivot (and its camera centre)
	    at the paint of the full picture of the still view. The pick of the test reads the depth in that paint
	    (the application does so in stereo mode, and with CC_ASYNC_AUTOPICK=0).
	**/
	void lodTestRunsWithAutoPickPivot()
	{
		QVERIFY(m_win);
		m_win->setAutoPickPivotAtCenter(true);
		ccGLWindowInterface::SetAsyncAutoPickEnabled(false);
		const QString why = runTest();
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		m_win->setAutoPickPivotAtCenter(false);
		const CCVector3d pivotAfter = m_win->getViewportParameters().getPivotPoint();

		QVERIFY2(why.isEmpty(), qPrintable(why));
		// positive control: the view moved its pivot during the test (the turned view has another point at its centre)
		QVERIFY(!m_win->frames.empty());
		QVERIFY2((pivotAfter - m_win->frames.front().pivot).norm() > 0.1, "the view did not move its pivot: the test proves nothing");
		QVERIFY2(m_win->lastResult()->outcome() == Outcome::FullPicture, qPrintable(m_win->lastResult()->toLogLine()));
	}

	//! A change of the scene that does not come from the test cancels it (#94, owner 2026-12-10; #264)
	/** The DB tree, the display settings, a shader, a light and the size of the view change the picture with no event
	    of the 3D view, and with no change of the view parameters. The measures of such a picture are not the measures
	    of the test.
	    #264: also the data of a cloud (the notices of new points, colours, normals, visible points, scalar field
	    values), its point size, the clipping planes, and the values behind a flag that is on (the temporary
	    transformation, the temporary colour, the name shown in 3D).
	**/
	void lodTestCancelsOnSceneChangeFromOutside_data()
	{
		QTest::addColumn<int>("change");
		QTest::newRow("object disabled") << static_cast<int>(SceneChange::ObjectDisabled);
		QTest::newRow("object not visible") << static_cast<int>(SceneChange::ObjectNotVisible);
		QTest::newRow("object selected") << static_cast<int>(SceneChange::ObjectSelected);
		QTest::newRow("object added") << static_cast<int>(SceneChange::ObjectAdded);
		QTest::newRow("LOD box off") << static_cast<int>(SceneChange::LODBoxOff);
		QTest::newRow("colors toggled") << static_cast<int>(SceneChange::ColorsToggled);
		QTest::newRow("scalar field toggled") << static_cast<int>(SceneChange::SFToggled);
		QTest::newRow("normals toggled") << static_cast<int>(SceneChange::NormalsToggled);
		QTest::newRow("name shown") << static_cast<int>(SceneChange::NameShown);
		QTest::newRow("GL transformation") << static_cast<int>(SceneChange::GLTransformation);
		QTest::newRow("temporary colour") << static_cast<int>(SceneChange::TempColor);
		QTest::newRow("no display") << static_cast<int>(SceneChange::NoDisplay);
		QTest::newRow("light position") << static_cast<int>(SceneChange::LightPosition);
		QTest::newRow("display setting") << static_cast<int>(SceneChange::DisplaySetting);
		QTest::newRow("shader") << static_cast<int>(SceneChange::Shader);
		QTest::newRow("GL filter") << static_cast<int>(SceneChange::GLFilter);
		QTest::newRow("sun light") << static_cast<int>(SceneChange::SunLight);
		QTest::newRow("custom light") << static_cast<int>(SceneChange::CustomLight);
		QTest::newRow("resize") << static_cast<int>(SceneChange::Resize);
		QTest::newRow("points changed") << static_cast<int>(SceneChange::PointsChanged);
		QTest::newRow("colors changed") << static_cast<int>(SceneChange::ColorsChanged);
		QTest::newRow("visibility changed") << static_cast<int>(SceneChange::VisibilityChanged);
		QTest::newRow("point size") << static_cast<int>(SceneChange::PointSize);
		QTest::newRow("clip plane") << static_cast<int>(SceneChange::ClipPlane);
		QTest::newRow("GL transformation values") << static_cast<int>(SceneChange::GLTransformationValues);
		QTest::newRow("temporary colour value") << static_cast<int>(SceneChange::TempColorValue);
		QTest::newRow("sun light position") << static_cast<int>(SceneChange::SunLightPosition);
		QTest::newRow("name while shown") << static_cast<int>(SceneChange::NameWhileShown);
		QTest::newRow("selection behavior") << static_cast<int>(SceneChange::SelectionBehavior);
		QTest::newRow("LOD structure") << static_cast<int>(SceneChange::LODStructure);
		QTest::newRow("normals changed") << static_cast<int>(SceneChange::NormalsChanged);
		QTest::newRow("normals as lines") << static_cast<int>(SceneChange::NormalsAsLines);
		QTest::newRow("scalar field values changed") << static_cast<int>(SceneChange::SFValuesChanged);
		QTest::newRow("scalar field displayed changed") << static_cast<int>(SceneChange::SFDisplayedChanged);
		QTest::newRow("scalar field colour scale") << static_cast<int>(SceneChange::SFColorScale);
		QTest::newRow("mesh wireframe") << static_cast<int>(SceneChange::MeshWireframe);
		QTest::newRow("polyline width") << static_cast<int>(SceneChange::PolylineWidth);
		QTest::newRow("label shown in 2D") << static_cast<int>(SceneChange::LabelIn2D);
		QTest::newRow("label name") << static_cast<int>(SceneChange::LabelName);
		QTest::newRow("pivot visibility") << static_cast<int>(SceneChange::PivotVisibility);
		QTest::newRow("interaction mode") << static_cast<int>(SceneChange::InteractionMode);
		QTest::newRow("coordinate system axis lines") << static_cast<int>(SceneChange::CoordinateSystemAxisLines);
		QTest::newRow("coordinate system axis planes") << static_cast<int>(SceneChange::CoordinateSystemAxisPlanes);
		QTest::newRow("coordinate system axis width") << static_cast<int>(SceneChange::CoordinateSystemAxisWidth);
		QTest::newRow("coordinate system display scale") << static_cast<int>(SceneChange::CoordinateSystemDisplayScale);
		QTest::newRow("plane normal vector") << static_cast<int>(SceneChange::PlaneNormalVector);
		QTest::newRow("facet normal vector") << static_cast<int>(SceneChange::FacetNormalVector);
		QTest::newRow("primitive drawing precision") << static_cast<int>(SceneChange::PrimitivePrecision);
		QTest::newRow("circle radius") << static_cast<int>(SceneChange::CircleRadius);
		QTest::newRow("circle resolution") << static_cast<int>(SceneChange::CircleResolution);
		QTest::newRow("mesh texture file") << static_cast<int>(SceneChange::MeshTextureFile);
		if (TestControl::Is("state-outside-the-scene"))
		{
			QTest::newRow("state outside the scene") << static_cast<int>(SceneChange::StateOutsideTheScene);
		}
	}

	void lodTestCancelsOnSceneChangeFromOutside()
	{
		QFETCH(int, change);
		const SceneChange kind = static_cast<SceneChange>(change);
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const ccGLMatrixd             startMat = m_win->getBaseViewMat();
		std::unique_ptr<ccPointCloud> added    = GridCloud("addedCloud", 10, 2);
		QVERIFY(added);
		const bool       sunLight    = m_win->sunLightEnabled();
		const bool       customLight = m_win->customLightEnabled();
		const bool       colors      = m_cloud->colorsShown();
		const bool       sf          = m_cloud->sfShown();
		const bool       normals     = m_cloud->normalsShown();
		const CCVector3f lightPos    = m_win->getCustomLightPosition();
		const QString    name        = m_cloud->getName();
		const auto       selectionBehavior = m_cloud->getSelectionBehavior();

		// the state of the start of some changes (#264): the change is then a change of values only
		// a small cloud with normals and two scalar fields, for the changes of these data
		ccScalarField::Shared   sf1, sf2;
		const bool              dataCloud = (kind == SceneChange::NormalsChanged || kind == SceneChange::NormalsAsLines || kind == SceneChange::SFValuesChanged || kind == SceneChange::SFDisplayedChanged || kind == SceneChange::SFColorScale);
		bool                    setUp     = true;
		if (dataCloud)
		{
			setUp = added->reserveTheNormsTable();
			sf1   = std::make_shared<ccScalarField>("first");
			sf2   = std::make_shared<ccScalarField>("second");
			for (unsigned i = 0; setUp && i < added->size(); ++i)
			{
				added->addNorm(CCVector3(0, 0, 1));
				sf1->addElement(static_cast<ScalarType>(i));
				sf2->addElement(static_cast<ScalarType>(2 * i));
			}
			sf1->computeMinAndMax();
			sf2->computeMinAndMax();
			setUp = setUp && added->addScalarField(sf1) == 0 && added->addScalarField(sf2) == 1;
			added->setCurrentDisplayedScalarField(0);
			added->showNormals(true);
			added->showSF(true);
			m_win->addToOwnDB(added.get());
		}
		// #280: the shown mesh, polyline or label of a change of one of them, in the view before the start
		std::unique_ptr<ccHObject> shown;
		ccMesh*                    mesh            = nullptr;
		ccPolyline*                polyline        = nullptr;
		cc2DLabel*                 label           = nullptr;
		ccCoordinateSystem*        coordinates     = nullptr;
		ccPlanarEntityInterface*   planar          = nullptr;
		ccSphere*                  sphere          = nullptr;
		ccCircle*                  circle          = nullptr;
		QTemporaryDir              textureDir;
		const QString              textureFile = textureDir.filePath("texture of the test.png");
		const auto                 pivotVisibility = m_win->getPivotVisibility();
		const auto                 interactionMode = m_win->getInteractionMode();
		switch (kind)
		{
		case SceneChange::MeshWireframe:
		{
			std::unique_ptr<ccMesh> made = OneTriangleMesh();
			mesh                         = made.get();
			shown                        = std::move(made);
			break;
		}
		case SceneChange::PolylineWidth:
		{
			std::unique_ptr<ccPolyline> made = TwoPointPolyline();
			polyline                         = made.get();
			shown                            = std::move(made);
			break;
		}
		case SceneChange::LabelIn2D:
		case SceneChange::LabelName:
		{
			std::unique_ptr<cc2DLabel> made = std::make_unique<cc2DLabel>("label of the test");
			setUp                           = setUp && made->addPickedPoint(m_cloud.get(), 0);
			made->setDisplayedIn2D(true);
			label = made.get();
			shown = std::move(made);
			break;
		}
		// #288
		case SceneChange::CoordinateSystemAxisLines:
		case SceneChange::CoordinateSystemAxisPlanes:
		case SceneChange::CoordinateSystemAxisWidth:
		case SceneChange::CoordinateSystemDisplayScale:
		{
			std::unique_ptr<ccCoordinateSystem> made = std::make_unique<ccCoordinateSystem>(1, ccCoordinateSystem::AXIS_DEFAULT_WIDTH);
			setUp                                    = setUp && made->axisLinesAreShown() && made->axisPlanesAreShown();
			coordinates                              = made.get();
			shown                                    = std::move(made);
			break;
		}
		case SceneChange::PlaneNormalVector:
		{
			std::unique_ptr<ccPlane> made = std::make_unique<ccPlane>(1, 1);
			planar                        = made.get();
			shown                         = std::move(made);
			break;
		}
		case SceneChange::FacetNormalVector:
		{
			// 4 points in the plane z = 0, not on one line; the facet owns them
			ccPointCloud* points = PointsOnX("facet points", 4);
			setUp                = setUp && points;
			ccFacet* made        = points ? ccFacet::Create(points, 0, true) : nullptr;
			setUp                = setUp && made && made->getContour();
			planar               = made;
			shown.reset(made);
			break;
		}
		case SceneChange::PrimitivePrecision:
		{
			std::unique_ptr<ccSphere> made = std::make_unique<ccSphere>(1);
			sphere                         = made.get();
			shown                          = std::move(made);
			break;
		}
		case SceneChange::MeshTextureFile:
		{
			// a mesh of one triangle with a texture that comes from a file (as an OBJ file with a texture gives one)
			std::unique_ptr<ccMesh> made = OneTriangleMesh();
			QImage                  red(4, 4, QImage::Format_RGB32);
			red.fill(Qt::red);
			setUp = setUp && made && textureDir.isValid() && red.save(textureFile);
			if (setUp)
			{
				auto material = std::make_shared<ccMaterial>("material of the test");
				setUp         = material->loadAndSetTexture(textureFile);
				auto set      = std::make_shared<ccMaterialSet>("materials of the test");
				set->addMaterial(material);
				made->setMaterialSet(set);
				TextureCoordsContainer::Shared texCoords = std::make_shared<TextureCoordsContainer>();
				setUp                                    = setUp && texCoords->reserveSafe(3);
				if (setUp)
				{
					texCoords->emplace_back(TexCoords2D(0, 0));
					texCoords->emplace_back(TexCoords2D(1, 0));
					texCoords->emplace_back(TexCoords2D(0, 1));
					made->setTexCoordinatesTable(texCoords);
				}
				setUp = setUp && made->reservePerTriangleTexCoordIndexes() && made->reservePerTriangleMtlIndexes();
				if (setUp)
				{
					made->addTriangleTexCoordIndexes(0, 1, 2);
					made->addTriangleMtlIndex(0);
					made->showMaterials(true);
				}
				setUp = setUp && made->hasMaterials() && made->hasTextures();
			}
			mesh  = made.get();
			shown = std::move(made);
			break;
		}
		case SceneChange::CircleRadius:
		case SceneChange::CircleResolution:
		{
			std::unique_ptr<ccCircle> made = std::make_unique<ccCircle>(1.0, 48);
			circle                         = made.get();
			shown                          = std::move(made);
			break;
		}
		default:
			break;
		}
		if (shown)
		{
			setUp = setUp && (mesh || polyline || label || coordinates || planar || sphere || circle);
			m_win->addToOwnDB(shown.get());
		}
		switch (kind)
		{
		case SceneChange::GLTransformationValues:
		{
			ccGLMatrix shift;
			shift.setTranslation(CCVector3(0.01f, 0, 0));
			m_cloud->setGLTransformation(shift);
			break;
		}
		case SceneChange::TempColorValue:
			m_cloud->setTempColor(ccColor::Rgba(255, 0, 0, 255), true);
			break;
		case SceneChange::NameWhileShown:
			m_cloud->showNameIn3D(true);
			break;
		default:
			break;
		}

		// the clock of the test stands still: the moving phase does not end by itself
		SteppedClock time;
		m_win->frames.clear();
		m_win->redraws.clear();
		m_win->startTest(60000, StillTimeoutMs, time.clock());
		QVERIFY(m_win->isLODFrameRateTestInProgress());
		QVERIFY(QTest::qWaitFor([this]()
		                        { return m_win->frames.size() >= 3; },
		                        WaitMs));
		// positive control: with no change from outside, the test runs on
		QVERIFY(m_win->isLODFrameRateTestInProgress());

		// the change: methods of the objects and of the view, no event of the view
		bool changeDone = true;
		switch (kind)
		{
		case SceneChange::ObjectDisabled:
			m_cloud->setEnabled(false);
			break;
		case SceneChange::ObjectNotVisible:
			m_cloud->setVisible(false);
			break;
		case SceneChange::ObjectSelected:
			m_cloud->setSelected(true);
			break;
		case SceneChange::ObjectAdded:
			m_win->addToOwnDB(added.get());
			break;
		case SceneChange::LODBoxOff:
			m_cloud->setLODRendering(false);
			break;
		case SceneChange::ColorsToggled:
			m_cloud->showColors(!colors);
			break;
		case SceneChange::SFToggled:
			m_cloud->showSF(!sf);
			break;
		case SceneChange::NormalsToggled:
			m_cloud->showNormals(!normals);
			break;
		case SceneChange::NameShown:
			m_cloud->showNameIn3D(true);
			break;
		case SceneChange::GLTransformation:
			m_cloud->enableGLTransformation(true);
			break;
		case SceneChange::TempColor:
			m_cloud->enableTempColor(true);
			break;
		case SceneChange::NoDisplay:
			m_cloud->setDisplay(nullptr);
			break;
		case SceneChange::LightPosition:
			m_win->setCustomLightPosition(lightPos + CCVector3f(1, 0, 0));
			break;
		case SceneChange::DisplaySetting:
		{
			ccGui::ParamStruct params = m_win->getDisplayParameters();
			params.drawRoundedPoints  = !params.drawRoundedPoints;
			m_win->setDisplayParameters(params, true);
			break;
		}
		case SceneChange::Shader:
		{
			// a program that draws the colours as they are
			m_win->doMakeCurrent();
			ccShader* shader = new ccShader;
			if (shader->addShaderFromSourceCode(QOpenGLShader::Vertex, "void main() { gl_Position = ftransform(); gl_FrontColor = gl_Color; }")
			    && shader->addShaderFromSourceCode(QOpenGLShader::Fragment, "void main() { gl_FragColor = gl_Color; }")
			    && shader->link())
			{
				m_win->setShader(shader);
			}
			else
			{
				delete shader;
			}
			break;
		}
		case SceneChange::GLFilter:
			m_win->setGlFilter(new PassThroughFilter);
			break;
		case SceneChange::SunLight:
			m_win->setSunLight(!sunLight);
			break;
		case SceneChange::CustomLight:
			m_win->setCustomLight(!customLight);
			break;
		case SceneChange::Resize:
			m_win->resize(ViewWidth + 40, ViewHeight);
			break;
		case SceneChange::PointsChanged:
			m_cloud->pointsHaveChanged();
			break;
		case SceneChange::ColorsChanged:
			m_cloud->colorsHaveChanged();
			break;
		case SceneChange::VisibilityChanged:
			// the write access is the notice of a change of the table
			m_cloud->getTheVisibilityArray();
			break;
		case SceneChange::PointSize:
			m_cloud->setPointSize(3);
			break;
		case SceneChange::ClipPlane:
		{
			// all the points are on the kept side: z + 100 >= 0
			ccClipPlane plane;
			plane.equation = Tuple4Tpl<double>(0, 0, 1, 100);
			changeDone     = m_cloud->addClipPlanes(plane);
			break;
		}
		case SceneChange::GLTransformationValues:
		{
			ccGLMatrix shift;
			shift.setTranslation(CCVector3(0.02f, 0, 0));
			m_cloud->setGLTransformation(shift);
			break;
		}
		case SceneChange::TempColorValue:
			m_cloud->setTempColor(ccColor::Rgba(0, 0, 255, 255), false);
			break;
		case SceneChange::SunLightPosition:
			m_win->moveSunLight(1);
			break;
		case SceneChange::NameWhileShown:
			m_cloud->setName(name + " (shown)");
			break;
		case SceneChange::SelectionBehavior:
			m_cloud->setSelectionBehavior(selectionBehavior == ccHObject::SELECTION_IGNORED ? ccHObject::SELECTION_AA_BBOX : ccHObject::SELECTION_IGNORED);
			break;
		case SceneChange::LODStructure:
			m_cloud->clearLOD();
			changeDone = !m_cloud->hasUsableLOD();
			break;
		case SceneChange::NormalsChanged:
			added->normalsHaveChanged();
			break;
		case SceneChange::NormalsAsLines:
			added->showNormalsAsLines(true);
			changeDone = added->normalsAreDrawn();
			break;
		case SceneChange::SFValuesChanged:
			sf1->setValue(0, 1000);
			sf1->computeMinAndMax();
			break;
		case SceneChange::SFDisplayedChanged:
			added->setCurrentDisplayedScalarField(1);
			changeDone = (added->getCurrentDisplayedScalarFieldIndex() == 1);
			break;
		case SceneChange::SFColorScale:
			added->showSFColorsScale(true);
			changeDone = added->sfColorScaleShown();
			break;
		case SceneChange::MeshWireframe:
			mesh->showWired(!mesh->isShownAsWire());
			break;
		case SceneChange::PolylineWidth:
			polyline->setWidth(polyline->getWidth() + 2);
			break;
		case SceneChange::LabelIn2D:
			label->setDisplayedIn2D(false);
			break;
		case SceneChange::LabelName:
			label->setName("label of the test (renamed)");
			break;
		case SceneChange::PivotVisibility:
			m_win->setPivotVisibility(pivotVisibility == ccGLWindowInterface::PIVOT_ALWAYS_SHOW ? ccGLWindowInterface::PIVOT_HIDE : ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
			changeDone = (m_win->getPivotVisibility() != pivotVisibility);
			break;
		case SceneChange::InteractionMode:
			// what ccGraphicalTransformationTool::start sets
			m_win->setInteractionMode(ccGLWindowInterface::MODE_TRANSFORM_ENTITIES);
			changeDone = (m_win->getInteractionMode() != interactionMode);
			break;
		case SceneChange::CoordinateSystemAxisLines:
			coordinates->showAxisLines(false);
			break;
		case SceneChange::CoordinateSystemAxisPlanes:
			coordinates->showAxisPlanes(false);
			break;
		case SceneChange::CoordinateSystemAxisWidth:
			coordinates->setAxisWidth(ccCoordinateSystem::AXIS_DEFAULT_WIDTH + 2);
			changeDone = (coordinates->getAxisWidth() == ccCoordinateSystem::AXIS_DEFAULT_WIDTH + 2);
			break;
		case SceneChange::CoordinateSystemDisplayScale:
			coordinates->setDisplayScale(2);
			changeDone = (coordinates->getDisplayScale() == 2);
			break;
		case SceneChange::PlaneNormalVector:
		case SceneChange::FacetNormalVector:
			planar->showNormalVector(true);
			break;
		case SceneChange::PrimitivePrecision:
		{
			const unsigned precision = sphere->getDrawingPrecision();
			changeDone               = sphere->setDrawingPrecision(precision / 2) && sphere->getDrawingPrecision() != precision;
			break;
		}
		case SceneChange::CircleRadius:
			circle->setRadius(2.0);
			changeDone = (circle->getRadius() == 2.0);
			break;
		case SceneChange::CircleResolution:
			circle->setResolution(24);
			changeDone = (circle->getResolution() == 24);
			break;
		case SceneChange::MeshTextureFile:
		{
			// the user saves an edited image into the file; the slot of the file watcher of the texture DB loads it.
			// The slot is called here: the signal of the watcher comes at a time that the test does not set
			const QImage before = mesh->getMaterialSet()->at(0)->getTexture();
			QImage       blue(4, 4, QImage::Format_RGB32);
			blue.fill(Qt::blue);
			changeDone = blue.save(textureFile);
			ccMaterial::GetTextureDB()->onFileChanged(textureFile);
			changeDone = changeDone && mesh->getMaterialSet()->at(0)->getTexture() != before;
			break;
		}
		case SceneChange::StateOutsideTheScene:
			m_cloud->setName(name + " (control)");
			break;
		}
		const bool    changeTaken = changeDone && (kind != SceneChange::Shader || m_win->hasShader()) && (kind != SceneChange::GLFilter || m_win->getGlFilter() != nullptr);
		const bool    ended       = QTest::qWaitFor([this]()
                                           { return !m_win->isLODFrameRateTestInProgress(); },
                                           2000);
		const QString line        = (ended && m_win->lastResult()) ? m_win->lastResult()->toLogLine() : QString();
		const bool    matrixBack  = SameMatrix(m_win->getBaseViewMat(), startMat);

		// the other tests need the scene of the start, with no test
		if (!ended)
		{
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}
		m_win->doMakeCurrent();
		m_cloud->setEnabled(true);
		m_cloud->setVisible(true);
		m_cloud->setSelected(false);
		m_cloud->setLODRendering(true);
		m_cloud->showColors(colors);
		m_cloud->showSF(sf);
		m_cloud->showNormals(normals);
		m_cloud->showNameIn3D(false);
		m_cloud->enableGLTransformation(false);
		m_cloud->enableTempColor(false);
		m_cloud->setDisplay(m_win);
		m_cloud->setName(name);
		m_cloud->setPointSize(0);
		m_cloud->removeAllClipPlanes();
		m_cloud->resetGLTransformation();
		m_cloud->setSelectionBehavior(selectionBehavior);
		if (kind == SceneChange::SunLightPosition)
		{
			m_win->moveSunLight(-1);
		}
		m_win->setCustomLightPosition(lightPos);
		if (kind == SceneChange::ObjectAdded || dataCloud)
		{
			m_win->removeFromOwnDB(added.get());
		}
		if (shown)
		{
			m_win->removeFromOwnDB(shown.get());
			shown.reset();
		}
		m_win->setPivotVisibility(pivotVisibility);
		m_win->setInteractionMode(interactionMode);
		// the LOD structure of the main cloud, for the other tests (the draw builds it again)
		const bool lodBack = WaitForLOD(*m_win, *m_cloud, WaitMs);
		m_win->setLODParameters(true);
		m_win->setShader(nullptr);
		m_win->setGlFilter(nullptr);
		m_win->setSunLight(sunLight);
		m_win->setCustomLight(customLight);
		m_win->resize(ViewWidth, ViewHeight);
		m_win->redraw();
		QVERIFY(QTest::qWaitFor([this]()
		                        { return m_win->QWidget::width() == ViewWidth; },
		                        WaitMs));

		QVERIFY2(lodBack, "the LOD structure of the main cloud did not come back");
		QVERIFY2(setUp, "the state of the start of the change is not there: the test proves nothing");
		QVERIFY2(changeTaken, "the view did not take the change: the test proves nothing");
		QVERIFY2(ended, "the test still runs after a change of the scene from outside");
		QVERIFY2(line.startsWith("LOD test: cancelled (scene change from outside the 3D view); moving median "), qPrintable(line));
		QVERIFY2(matrixBack, "the start matrix is not back");
		QVERIFY(!m_win->mouseMovedState());
		QVERIFY2(m_win->refusal().isEmpty(), qPrintable(m_win->refusal()));
	}

	//! The share of the read of the scene in a moving frame of a usual LOD scene (a number for the report, no limit: #280 review)
	/** The scene: the main cloud (2 million points), a mesh, a polyline and a label. The moving phase reads the scene
	    twice per frame (the turn and the paint), inside the measured frame time. **/
	void sceneReadShareOfAMovingFrame()
	{
		QVERIFY(m_win);
		std::unique_ptr<ccMesh>     mesh     = OneTriangleMesh();
		std::unique_ptr<ccPolyline> polyline = TwoPointPolyline();
		cc2DLabel                   label("label of the test");
		QVERIFY(mesh && polyline && label.addPickedPoint(m_cloud.get(), 0));
		m_win->addToOwnDB(mesh.get());
		m_win->addToOwnDB(polyline.get());
		m_win->addToOwnDB(&label);

		std::vector<std::int64_t> ns;
		for (int run = 0; run < 201; ++run)
		{
			QElapsedTimer timer;
			timer.start();
			const ccStateSnapshot scene = m_win->scene();
			ns.push_back(timer.nsecsElapsed());
		}
		std::sort(ns.begin(), ns.end());
		const QString why = runTest();

		m_win->doMakeCurrent();
		m_win->removeFromOwnDB(&label);
		m_win->removeFromOwnDB(polyline.get());
		m_win->removeFromOwnDB(mesh.get());
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const double readMs   = ns[ns.size() / 2] / 1.0e6;
		const double movingMs = m_win->lastResult()->moving.median() / 1.0e6;
		qInfo("sceneReadShareOfAMovingFrame: scene read median %.4f ms (201 reads); moving frame median %.3f ms; 2 reads = %.3f %% of a frame",
		      readMs, movingMs, 200.0 * readMs / movingMs);
	}

	//! The changes of the view itself during a test cancel nothing: the test reaches the full picture (#94)
	/** The positive control of the checks of the view parameters and of the scene. During the test:
	    - the view turns, and its LOD cycle runs several passes (the cache switch is off);
	    - a paint polls a pending request of the auto-pick (the request of a paint before the test);
	    - a message of the view ends, and a paint removes it.
	    The pivot that the auto-pick moves in a paint of the test: lodTestRunsWithAutoPickPivot.
	**/
	void lodTestRunsWithTheChangesOfTheViewItself()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		constexpr std::int64_t Moving    = 2500;
		constexpr int          PollFrame = 3;
		ccGLCacheTestAccess::SetCloudCacheEnabled(false);

		// a request of the auto-pick that is pending at the start of the test: its poll is held
		m_win->holdAutoPickPoll(true);
		const std::uint64_t requestsBefore = m_win->pickRequestsStarted;
		m_win->setAutoPickPivotAtCenter(true);
		const bool pending = QTest::qWaitFor([this, requestsBefore]()
		                                     { return m_win->pickRequestsStarted > requestsBefore; },
		                                     WaitMs);

		m_win->frames.clear();
		m_win->redraws.clear();
		// a message that ends in the moving phase (1 s)
		m_win->displayNewMessage("message of the test", ccGLWindowInterface::LOWER_LEFT_MESSAGE, false, 1);
		m_win->freeAutoPickPollAtFrame = PollFrame;
		m_win->startTest(Moving, StillTimeoutMs);
		const bool started = m_win->isLODFrameRateTestInProgress();
		// the messages of the test: at its start (with its own message), and just before its end
		const int  messagesAtStart     = m_win->messageCount();
		int        messagesAtEnd       = messagesAtStart;
		const bool ended               = QTest::qWaitFor([this, &messagesAtEnd]()
                                           {
			                                             if (m_win->isLODFrameRateTestInProgress())
			                                             {
				                                             messagesAtEnd = m_win->messageCount();
				                                             return false;
			                                             }
			                                             return true; },
                                           static_cast<int>(Moving + StillTimeoutMs) + WaitMs);
		m_win->freeAutoPickPollAtFrame = -1;
		m_win->holdAutoPickPoll(false);
		m_win->setAutoPickPivotAtCenter(false);
		if (!ended)
		{
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}
		QVERIFY(pending);
		QVERIFY(started);
		QVERIFY(ended);
		QVERIFY(static_cast<int>(m_win->frames.size()) > PollFrame);
		qInfo("lodTestRunsWithTheChangesOfTheViewItself: poll of %lld ns in frame %d, messages %d -> %d; %s",
		      static_cast<long long>(m_win->frames[PollFrame].stats.pickPollNs),
		      PollFrame,
		      messagesAtStart,
		      messagesAtEnd,
		      qPrintable(m_win->lastResult()->toLogLine()));

		// the view made its own changes during the test
		QCOMPARE(m_win->frames[PollFrame].phase, Phase::Moving);
		QVERIFY2(m_win->frames[PollFrame].stats.pickPollNs > 0, "no poll of the auto-pick in the test: the test proves nothing for it");
		QVERIFY2(messagesAtEnd < messagesAtStart, "no message ended during the test: the test proves nothing for it");
		QVERIFY(m_win->lastResult()->stillPasses >= 2);
		QVERIFY2(m_win->lastResult()->outcome() == Outcome::FullPicture, qPrintable(m_win->lastResult()->toLogLine()));
	}

	//! The still phase ends at its time limit on the clock of the test (#264)
	/** The clock of the test stands still, then steps over the limit at the start of the still phase: the test ends
	    there, with the time of the limit and no pass. A limit on another clock (a timer of the view) does not come
	    in the time of this test: the LOD cycle reaches the full picture first.
	**/
	void lodTestStillPhaseEndsAtItsTimeLimitOnTheTestClock()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		constexpr std::int64_t Moving     = 10;
		constexpr std::int64_t StillLimit = 600000; // 10 minutes of the clock of the test

		SteppedClock time;
		m_win->frames.clear();
		m_win->afterStillStart = [&time]()
		{ time.stepMs(StillLimit); };
		m_win->startTest(Moving, StillLimit, time.clock());
		const bool started = m_win->isLODFrameRateTestInProgress();
		const bool painted = QTest::qWaitFor([this]()
		                                     { return m_win->frames.size() >= 3; },
		                                     WaitMs);
		// positive control: the clock stands still, and the test is in its moving phase
		const bool moving = (m_win->phaseNow() == Phase::Moving);
		time.stepMs(Moving);
		const bool ended = QTest::qWaitFor([this]()
		                                   { return !m_win->isLODFrameRateTestInProgress(); },
		                                   WaitMs);
		const bool hookCalled  = !m_win->afterStillStart;
		m_win->afterStillStart = nullptr;
		if (!ended)
		{
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		}
		QVERIFY(started);
		QVERIFY(painted);
		QVERIFY(moving);
		QVERIFY(ended);
		QVERIFY2(hookCalled, "no paint started the still phase: the test proves nothing");
		QVERIFY(m_win->lastResult());
		const QString line = m_win->lastResult()->toLogLine();
		QVERIFY2(line.endsWith("; still: incomplete after 600000.000, 0 passes"), qPrintable(line));
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::Incomplete);
	}

	//! User input cancels the test; the view comes back
	void lodTestCancelsOnInput()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		const ccGLMatrixd viewMat = m_win->getBaseViewMat();
		m_win->frames.clear();
		m_win->startTest(60000, StillTimeoutMs);
		QVERIFY(m_win->isLODFrameRateTestInProgress());
		QVERIFY(QTest::qWaitFor([this]()
		                        { return m_win->frames.size() >= 3; },
		                        WaitMs));

		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));
		QVERIFY(!m_win->isLODFrameRateTestInProgress());
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, QPoint(ViewWidth / 2, ViewHeight / 2));

		QVERIFY(m_win->lastResult());
		QCOMPARE(m_win->lastResult()->outcome(), Outcome::Cancelled);
		QVERIFY(m_win->lastResult()->toLogLine().startsWith("LOD test: cancelled"));
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));
		QVERIFY(!m_win->mouseMovedState());
	}
};

QTEST_MAIN(TestWindowLODFrameRate)
#include "TestWindowLODFrameRate.moc"
