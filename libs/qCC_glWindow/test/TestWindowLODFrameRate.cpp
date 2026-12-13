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
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGuiParameters.h>
#include <ccLODFrameRateTest.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLCacheTestAccess.h>
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QTemporaryDir>
#include <QTest>

// System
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

		std::vector<Frame> frames;

		void startTest(std::int64_t movingMs, std::int64_t stillTimeoutMs)
		{
			startLODFrameRateTest(movingMs, stillTimeoutMs);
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
		void setLODParameters(bool decimateCloudOnMove)
		{
			ccGui::ParamStruct params  = ccGui::Parameters();
			params.minLoDCloudSize     = MinLODCloudSize;
			params.decimateCloudOnMove = decimateCloudOnMove;
			setDisplayParameters(params, true);
		}

	  protected:
		void paintGL() override
		{
			const bool running = (m_lodFrameRateTest != nullptr);
			Frame      frame{running ? m_lodFrameRateTest->phase() : Phase::Finished, m_mouseMoved, getBaseViewMat(), {}};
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
			QCOMPARE(result.outcome, Outcome::FullPicture);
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
		QCOMPARE(result.outcome, Outcome::FullPicture);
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
		QCOMPARE(m_win->lastResult()->outcome, Outcome::Incomplete);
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
		QCOMPARE(m_win->lastResult()->outcome, Outcome::Cancelled);
		QVERIFY(m_win->lastResult()->toLogLine().startsWith("LOD test: cancelled"));
		QVERIFY(SameMatrix(m_win->getBaseViewMat(), viewMat));
		QVERIFY(!m_win->mouseMovedState());
	}
};

QTEST_MAIN(TestWindowLODFrameRate)
#include "TestWindowLODFrameRate.moc"
