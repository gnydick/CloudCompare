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

// Level 0 of a cached cloud in a 3D view while the camera moves (#65): the moving frames are stride draws,
// and the first frame after the camera stops draws every point from the cache when the budget gives it room
// (no LOD pass: lodPasses == 0; #112, owner 2026-11-29).
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QTemporaryDir>
#include <QTest>

// System
#include <memory>
#include <vector>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint, or for an LOD structure (ms)
	constexpr int WaitMs = 30000;
	//! Wait for a paint that nothing asked for (ms)
	constexpr int UnaskedPaintMs = 1000;

	//! A 3D view that records the 'mouse moved' state and the draw statistics of each paint
	class TestWindow : public ccGLWindow
	{
	  public:
		struct Frame
		{
			bool          mouseMoved;
			ccGLDrawStats stats;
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

		//! LOD for small clouds, and "decimate clouds on move", for this view only
		void setLODParameters()
		{
			ccGui::ParamStruct params  = ccGui::Parameters();
			params.minLoDCloudSize     = 1000;
			params.decimateCloudOnMove = true;
			setDisplayParameters(params, true);
		}

	  protected:
		void paintGL() override
		{
			const bool mouseMoved = m_mouseMoved;
			ccGLWindow::paintGL();
			frames.push_back({mouseMoved, lastDrawStats()});
		}
	};

	//! Waits for a paint after the first 'from' frames; true if one came
	bool WaitForFrame(TestWindow& win, size_t from, int waitMs)
	{
		return QTest::qWaitFor([&win, from]()
		                       { return win.frames.size() > from; },
		                       waitMs);
	}
} // namespace

class TestWindowCloudLOD : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir                 m_settingsDir;
	TestWindow*                   m_win = nullptr;
	std::unique_ptr<ccPointCloud> m_cloud;

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowCloudLOD"));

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
		m_win->setAutoPickPivotAtCenter(false); // the pivot stays at the box centre (view rule)
		m_win->setLODParameters();

		m_cloud = GridCloud("cloudLOD", 250, 8); // 500,000 points
		QVERIFY(m_cloud);
		m_win->addToOwnDB(m_cloud.get());

		m_win->show();
		QVERIFY(QTest::qWaitForWindowExposed(m_win, WaitMs));
		m_win->doMakeCurrent();
		QCOMPARE(GLString(GL_RENDERER), harnessRenderer);

		QVERIFY2(WaitForLOD(*m_win, *m_cloud, WaitMs), "the LOD structure is not ready");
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

	//! A mouse drag release, and the stop of the 3D mouse, end the stride frames: the next frame draws every point
	void strideFrameEndsOnStop()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		// mouse drag: the frames of the drag are stride draws
		const QPoint center(ViewWidth / 2, ViewHeight / 2);
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		m_win->frames.clear();
		for (int i = 1; i <= 5; ++i)
		{
			const size_t before = m_win->frames.size();
			QTest::mouseMove(m_win, center + QPoint(4 * i, 2 * i));
			QVERIFY2(WaitForFrame(*m_win, before, WaitMs), "no paint after a mouse move");
		}
		bool strideFrame = false;
		for (const TestWindow::Frame& frame : m_win->frames)
		{
			if (frame.mouseMoved)
			{
				QVERIFY2(frame.stats.pointsSent > 0, "a moving frame drew no point");
				QCOMPARE(frame.stats.lodPasses, std::uint64_t(0));
				QCOMPARE(frame.stats.lodVisibilityNs, std::int64_t(0));
				strideFrame = true;
			}
		}
		QVERIFY2(strideFrame, "the drag painted no moving frame");

		size_t before = m_win->frames.size();
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center + QPoint(20, 10));
		QVERIFY2(WaitForFrame(*m_win, before, WaitMs), "no paint after the mouse release");
		{
			const TestWindow::Frame& next = m_win->frames[before];
			QVERIFY(!next.mouseMoved);
			QCOMPARE(next.stats.lodPasses, std::uint64_t(0));
			QVERIFY2(next.stats.pointsSent == m_cloud->size(), "the first frame after the release does not draw every point");
		}
		{
			const QString why = CheckViewHoldsObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule after the drag: " + why));
		}

		// 3D mouse: as Mouse3DInput::Apply with motion, then with no motion
		m_win->setLODEnabled(true);
		m_win->set3DMouseActive(true);
		before = m_win->frames.size();
		m_win->redraw(false, true);
		QVERIFY2(WaitForFrame(*m_win, before, WaitMs), "no paint with the 3D mouse active");
		{
			const TestWindow::Frame& moving = m_win->frames.back();
			QVERIFY(moving.mouseMoved);
			QCOMPARE(moving.stats.lodPasses, std::uint64_t(0)); // positive control: a stride frame
			QVERIFY(moving.stats.pointsSent > 0);
		}

		// let the paints of the 3D mouse end, then stop it with no redraw request
		QTest::qWait(200);
		before = m_win->frames.size();
		m_win->set3DMouseActive(false);
		const bool unaskedPaint = WaitForFrame(*m_win, before, UnaskedPaintMs);
		qInfo("strideFrameEndsOnStop: a paint follows set3DMouseActive(false) with no redraw: %s", unaskedPaint ? "yes" : "no");
		if (!unaskedPaint)
		{
			// the callers redraw after the stop (Mouse3DInput::Apply, cc3DMouseManager::on3DMouseReleased)
			m_win->redraw();
			QVERIFY2(WaitForFrame(*m_win, before, WaitMs), "no paint after the redraw");
		}
		{
			const TestWindow::Frame& next = m_win->frames[before];
			QVERIFY(!next.mouseMoved);
			QCOMPARE(next.stats.lodPasses, std::uint64_t(0));
			QVERIFY2(next.stats.pointsSent == m_cloud->size(), "the first frame after the 3D mouse stop does not draw every point");
		}
	}
};

QTEST_MAIN(TestWindowCloudLOD)
#include "TestWindowCloudLOD.moc"
