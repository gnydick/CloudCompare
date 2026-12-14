#pragma once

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

// Keyboard focus rule of the tests that show a window (#222, #255):
// a test window never takes the keyboard focus of the desktop. The system sends the keys to the active window only,
// so the keys that the person at the computer types stay in their own program and cannot change a test result.
// Mouse input rule (#255): a test window on the screen takes no mouse input of the desktop either. A click of the
// person goes to the window below the test window.
// ShownTestWindow is the one route of a test to a shown window, and the one place of the check of the focus rule.
// Desktop rule (#79): a window on the screen needs a desktop. ShownTestWindow::OnScreen takes the proof of one
// (TestDesktop, TestMachine.h): a test function gets it with CC_NEED_DESKTOP, and on a machine with no desktop the
// function is skipped there with the text of the lack (it fails with CC_TEST_REQUIRE_GL=1). A window that is not on
// the screen (ShownTestWindow::OffScreen) needs no desktop.
// Qt only: a test of any library can include this file.

// Local (TestDesktop)
#include "TestMachine.h"

// Qt
#include <QGuiApplication>
#include <QPointer>
#include <QString>
#include <QTest>
#include <QWidget>
#include <QWindow>

// System
#include <optional>

//! A test window that is shown by the keyboard focus rule
/** The two static routes are the only way to an object of the type, and the type gives no access to its window:
    an object is the proof that the rule was applied at the show. The check of the rule exists on an object only.
    A route refuses (no object, no show):
    - a widget inside another one: the rule is a rule of top-level windows;
    - a window that is shown already: another route showed it.
**/
class ShownTestWindow final
{
  public:
	//! Shows a window on the screen that never takes the keyboard focus of the desktop, and waits until it is there
	/** A window shown with QWidget::show alone becomes the active window. The events that a test sends to the
	    window (QTest, QApplication::sendEvent) do not need the focus, and do not come from the system:
	    Qt::WindowTransparentForInput stops the mouse input of the desktop only (on Windows, the styles
	    WS_EX_LAYERED and WS_EX_TRANSPARENT of the system window).
	    \param desktop the proof that the machine has a desktop (CC_NEED_DESKTOP, #79): with no desktop, the window
	        would not have the focus behaviour of a window on a screen, and the test has no call to make here
	    \return no object when the window is refused, or is not on the screen after 'waitMs'
	**/
	[[nodiscard]] static std::optional<ShownTestWindow> OnScreen(const TestDesktop& desktop, QWidget& window, int waitMs)
	{
		Q_UNUSED(desktop);
		if (!MayShow(window))
		{
			return std::nullopt;
		}
		window.setAttribute(Qt::WA_ShowWithoutActivating, true);
		window.setWindowFlag(Qt::WindowDoesNotAcceptFocus, true);
		window.setWindowFlag(Qt::WindowTransparentForInput, true);
		window.show();
		if (!QTest::qWaitForWindowExposed(&window, waitMs))
		{
			return std::nullopt;
		}
		return ShownTestWindow(window);
	}

	//! Shows a window that is not on the screen (Qt::WA_DontShowOnScreen): Qt paints it, the system shows no window
	/** A window that never comes on the screen never takes the focus (measured, #255).
	    \return no object when the window is refused
	**/
	[[nodiscard]] static std::optional<ShownTestWindow> OffScreen(QWidget& window)
	{
		if (!MayShow(window))
		{
			return std::nullopt;
		}
		window.setAttribute(Qt::WA_DontShowOnScreen, true);
		window.show();
		return ShownTestWindow(window);
	}

	//! Checks the keyboard focus rule on the window. Empty string: the rule holds; else the reason.
	/** The activation of a window comes through the event loop: the check lets the events run for 'settleMs'
	    before its answer, so a window that takes the focus a moment after its show is seen.
	**/
	QString keyboardFocusFault(int settleMs = 250) const
	{
		const QPointer<QWidget>& window = m_window;
		if (window && window->isVisible())
		{
			// the state after the wait gives the answer, not the result of the wait
			static_cast<void>(QTest::qWaitFor([&window]()
			                                  { return !window || window->isActiveWindow() || QGuiApplication::focusWindow() != nullptr; },
			                                  settleMs));
		}
		const QWindow* focus = QGuiApplication::focusWindow();
		return FaultOf(!window.isNull(),
		               window && window->isVisible(),
		               window && window->isActiveWindow(),
		               focus ? focus->objectName() : QString(),
		               focus != nullptr);
	}

	//! The answer of the check for one state of the window and of the test program. Empty string: the rule holds.
	/** \param exists the window is not deleted
	    \param visible Qt holds the window as shown
	    \param active the window is the active window of the desktop
	    \param focusWindowName the name of the window of the test program that has the keyboard focus
	    \param testHasFocus a window of the test program has the keyboard focus
	**/
	static QString FaultOf(bool exists, bool visible, bool active, const QString& focusWindowName, bool testHasFocus)
	{
		if (!exists)
		{
			return QStringLiteral("the window is deleted: the check proves nothing");
		}
		if (!visible)
		{
			return QStringLiteral("the window is not shown: the check proves nothing");
		}
		if (active)
		{
			return QStringLiteral("the window is the active window: it gets the keys that the person types");
		}
		if (testHasFocus)
		{
			return QStringLiteral("a window of the test has the keyboard focus: '%1'").arg(focusWindowName);
		}
		return {};
	}

  private:
	explicit ShownTestWindow(QWidget& window)
	    : m_window(&window)
	{
	}

	//! Whether a route may show the window
	static bool MayShow(const QWidget& window)
	{
		return window.isWindow() && !window.isVisible();
	}

	//! The test owns the window: it can delete it while this object lives
	QPointer<QWidget> m_window;
};
