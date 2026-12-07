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
// The release of a double-click ends the moving state too, with or without a drag (#106).
// Kept as upstream on purpose, and pinned: after a double-click drag the closed-hand cursor and the pivot of "show on
// move" stay until the next click (#106).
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
#include <QApplication>
#include <QMouseEvent>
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

		bool mouseMoved() const
		{
			return m_mouseMoved;
		}
		bool mouseButtonPressed() const
		{
			return m_mouseButtonPressed;
		}
		bool pivotSymbolShown() const
		{
			return m_pivotSymbolShown;
		}
		//! Whether the single-click picking waits for its start; stops it
		bool takeDeferredPicking()
		{
			const bool active = m_deferredPickingTimer.isActive();
			m_deferredPickingTimer.stop();
			return active;
		}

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

	//! The double-click event of the left button, as Qt sends it after the second press
	void SendDoubleClick(TestWindow& win, const QPoint& pos)
	{
		QMouseEvent event(QEvent::MouseButtonDblClick, QPointF(pos), QPointF(win.mapToGlobal(pos)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(&win, &event);
	}

	//! The presses of a double-click of the left button, as Qt sends them to a widget; the button stays pressed
	void PressDoubleClick(TestWindow& win, const QPoint& pos)
	{
		QTest::mousePress(&win, Qt::LeftButton, Qt::NoModifier, pos);
		QTest::mouseRelease(&win, Qt::LeftButton, Qt::NoModifier, pos);
		QTest::mousePress(&win, Qt::LeftButton, Qt::NoModifier, pos);
		SendDoubleClick(win, pos);
	}

	//! Mouse moves of one drag
	constexpr int DragMoves = 3;

	//! The mouse position after 'moves' moves of a drag from 'from'
	QPoint DragPos(const QPoint& from, int moves)
	{
		return from + QPoint(4 * moves, 2 * moves);
	}

	//! A drag of the pressed left button from 'from': DragMoves moves, with one paint after each; false when a paint did not come
	bool Drag(TestWindow& win, const QPoint& from)
	{
		for (int i = 1; i <= DragMoves; ++i)
		{
			const size_t before = win.frames.size();
			QTest::mouseMove(&win, DragPos(from, i));
			if (!WaitForFrame(win, before, WaitMs))
			{
				return false;
			}
		}
		return true;
	}

	//! A click of the left button with no move; the single-click picking that it starts is stopped
	void Click(TestWindow& win, const QPoint& pos)
	{
		QTest::mousePress(&win, Qt::LeftButton, Qt::NoModifier, pos);
		QTest::mouseRelease(&win, Qt::LeftButton, Qt::NoModifier, pos);
		win.takeDeferredPicking();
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

		QVERIFY(ShowWithoutKeyboardFocus(*m_win, WaitMs));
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

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		QVERIFY(m_win);
		const QString why = KeyboardFocusFault(*m_win);
		QVERIFY2(why.isEmpty(), qPrintable(why));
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

	//! The release of a double-click with a drag ends the moving state: the next frame draws every point (#106)
	void doubleClickDragEndsMovingState()
	{
		QVERIFY(m_win);
		{
			const QString why = FitViewToObjects(*m_win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		m_win->setLODEnabled(true);

		// as Qt sends a double-click to a widget: press, release, press, double-click
		const QPoint center(ViewWidth / 2, ViewHeight / 2);
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		SendDoubleClick(*m_win, center);

		// the drag before the release: its frames are stride draws (positive control)
		m_win->frames.clear();
		for (int i = 1; i <= 5; ++i)
		{
			const size_t before = m_win->frames.size();
			QTest::mouseMove(m_win, center + QPoint(4 * i, 2 * i));
			QVERIFY2(WaitForFrame(*m_win, before, WaitMs), "no paint after a mouse move");
		}
		QVERIFY(m_win->mouseMoved());
		{
			const TestWindow::Frame& moving = m_win->frames.back();
			QVERIFY(moving.mouseMoved);
			QVERIFY2(moving.stats.pointsSent > 0 && moving.stats.pointsSent < m_cloud->size(), "the drag frame is not a stride draw");
		}

		const size_t before = m_win->frames.size();
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center + QPoint(20, 10));
		qInfo("doubleClickDragEndsMovingState: after the release: cursor shape %d, pivot symbol shown: %s, pivot visibility %d",
		      static_cast<int>(m_win->cursor().shape()),
		      m_win->pivotSymbolShown() ? "yes" : "no",
		      static_cast<int>(m_win->getPivotVisibility()));
		const bool movedAfter   = m_win->mouseMoved();
		const bool pressedAfter = m_win->mouseButtonPressed();
		const bool picking      = m_win->takeDeferredPicking();
		const bool painted      = WaitForFrame(*m_win, before, UnaskedPaintMs);

		// the state of the view must not stay in the next test: a click with no double-click
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center);
		m_win->takeDeferredPicking();

		QVERIFY2(!movedAfter, "the view is still in moving mode after the release of the double-click");
		QVERIFY2(!pressedAfter, "the mouse button is still 'pressed' after the release of the double-click");
		QVERIFY2(!picking, "the release of a double-click started the single-click picking");
		QVERIFY2(painted, "no paint after the release of the double-click");
		{
			const TestWindow::Frame& next = m_win->frames[before];
			QVERIFY(!next.mouseMoved);
			QVERIFY2(next.stats.pointsSent == m_cloud->size(), "the first frame after the release of the double-click does not draw every point");
		}
	}

	//! The release of a double-click with no drag ends the 'button pressed' state, and starts no picking (#106)
	void doubleClickEndsButtonPressed()
	{
		QVERIFY(m_win);
		const QPoint center(ViewWidth / 2, ViewHeight / 2);

		// positive control: the release of a single click starts the single-click picking
		QVERIFY(m_win->getDisplayParameters().singleClickPicking);
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QVERIFY(m_win->mouseButtonPressed());
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QVERIFY(!m_win->mouseButtonPressed());
		QVERIFY2(m_win->takeDeferredPicking(), "the release of a single click started no picking");

		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		SendDoubleClick(*m_win, center);
		QVERIFY(m_win->mouseButtonPressed());
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center);
		qInfo("doubleClickEndsButtonPressed: after the release: cursor shape %d", static_cast<int>(m_win->cursor().shape()));
		const bool pressedAfter = m_win->mouseButtonPressed();
		const bool picking      = m_win->takeDeferredPicking();

		// the state of the view must not stay after the test
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, center);
		m_win->takeDeferredPicking();

		QVERIFY2(!pressedAfter, "the mouse button is still 'pressed' after the release of the double-click");
		QVERIFY2(!picking, "the release of a double-click started the single-click picking");
	}

	//! Kept as upstream on purpose (#106): after a double-click drag the closed-hand cursor stays until the next click
	/** A regression pin of the upstream behaviour, not a wanted design. Upstream 6147c051, ccGLWindowInterface.cpp:
	    the release handler returns for m_ignoreMouseReleaseEvent (:6881-6885) before setWindowCursor(m_defaultCursorShape)
	    (:6893); HEAD returns at the same place.
	**/
	void doubleClickDragKeepsClosedHandCursor()
	{
		QVERIFY(m_win);
		const QPoint center(ViewWidth / 2, ViewHeight / 2);
		const QPoint dragEnd = DragPos(center, DragMoves);

		// the setup: the left button rotates the view, and the cursor of the idle view is not the closed hand
		QVERIFY(m_win->getInteractionMode() & ccGLWindowInterface::INTERACT_ROTATE);
		const Qt::CursorShape idle = m_win->cursor().shape();
		QVERIFY(idle != Qt::ClosedHandCursor);

		// positive control: the drag of a single click. The press gives the closed hand and its release the idle cursor:
		// the cursor shape read below sees a reset by a release
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		const Qt::CursorShape pressed    = m_win->cursor().shape();
		const bool            singleDrag = Drag(*m_win, center);
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, dragEnd);
		const Qt::CursorShape afterSingleDrag = m_win->cursor().shape();

		// the double-click drag
		PressDoubleClick(*m_win, center);
		const bool doubleDrag = Drag(*m_win, center);
		const bool movedInDrag = m_win->mouseMoved();
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, dragEnd);
		const Qt::CursorShape afterDoubleDrag = m_win->cursor().shape();

		// the next click (it also leaves the view idle for the next test)
		Click(*m_win, center);
		const Qt::CursorShape afterNextClick = m_win->cursor().shape();

		QVERIFY2(singleDrag && doubleDrag, "no paint after a mouse move");
		QVERIFY(movedInDrag);
		QCOMPARE(pressed, Qt::ClosedHandCursor);
		QCOMPARE(afterSingleDrag, idle);
		// the pin
		QCOMPARE(afterDoubleDrag, Qt::ClosedHandCursor);
		QCOMPARE(afterNextClick, idle);
	}

	//! Kept as upstream on purpose (#106): with "show pivot on move", the pivot stays shown after a double-click drag,
	//! until the next click
	/** A regression pin of the upstream behaviour, not a wanted design. Upstream 6147c051, ccGLWindowInterface.cpp:
	    the release handler returns for m_ignoreMouseReleaseEvent (:6881-6885) before
	    showPivotSymbol(m_pivotVisibility == PIVOT_ALWAYS_SHOW) (:6909); HEAD returns at the same place.
	**/
	void doubleClickDragKeepsPivotShown()
	{
		QVERIFY(m_win);
		const QPoint center(ViewWidth / 2, ViewHeight / 2);
		const QPoint dragEnd = DragPos(center, DragMoves);

		// the setup: "show pivot on move", the left button rotates the view, no pivot shown in the idle view
		m_win->setPivotVisibility(ccGLWindowInterface::PIVOT_SHOW_ON_MOVE);
		QCOMPARE(m_win->getPivotVisibility(), ccGLWindowInterface::PIVOT_SHOW_ON_MOVE);
		QVERIFY(m_win->getInteractionMode() & ccGLWindowInterface::INTERACT_ROTATE);
		QVERIFY(!m_win->pivotSymbolShown());

		// positive control: the drag of a single click shows the pivot, and its release hides it:
		// the state read below sees a pivot hidden by a release
		QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
		const bool singleDrag        = Drag(*m_win, center);
		const bool shownInSingleDrag = m_win->pivotSymbolShown();
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, dragEnd);
		const bool shownAfterSingleDrag = m_win->pivotSymbolShown();

		// the double-click drag
		PressDoubleClick(*m_win, center);
		const bool doubleDrag        = Drag(*m_win, center);
		const bool shownInDoubleDrag = m_win->pivotSymbolShown();
		QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, dragEnd);
		const bool shownAfterDoubleDrag = m_win->pivotSymbolShown();

		// the next click (it also leaves the view idle)
		Click(*m_win, center);
		const bool shownAfterNextClick = m_win->pivotSymbolShown();

		QVERIFY2(singleDrag && doubleDrag, "no paint after a mouse move");
		QVERIFY(shownInSingleDrag);
		QVERIFY(!shownAfterSingleDrag);
		QVERIFY(shownInDoubleDrag);
		// the pin
		QVERIFY2(shownAfterDoubleDrag, "the pivot is hidden after the release of a double-click drag: not the upstream behaviour");
		QVERIFY(!shownAfterNextClick);
	}
};

QTEST_MAIN(TestWindowCloudLOD)
#include "TestWindowCloudLOD.moc"
