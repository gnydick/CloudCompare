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
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)

// qCC_glWindow
#include <ccGLUtils.h>
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGuiParameters.h>
#include <ccLODFrameRateTest.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>
#include <ccPointCloudLOD.h>

// qCC_db tests
#include <GLCacheTestAccess.h>
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "SteppedClock.h"
#include "WindowTestHelpers.h"

// Qt
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

// System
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
			Frame      frame{running ? m_lodFrameRateTest->phase() : Phase::Finished, m_mouseMoved, getBaseViewMat(), m_viewportParams.getPivotPoint(), {}};
			ccGLWindow::paintGL();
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

		ccGLDrawStats::SetEnabled(true);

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

		QVERIFY(ShownTestWindow::OnScreen(*m_win, WaitMs));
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
		ccGLDrawStats::SetEnabled(false);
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
		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(*m_win, WaitMs);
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
