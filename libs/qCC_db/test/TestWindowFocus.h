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
// A test that puts a window on the screen shows it with ShowWithoutKeyboardFocus. Every test that shows a window
// checks the rule with KeyboardFocusFault.
// Qt only: a test of any library can include this file.

// Qt
#include <QGuiApplication>
#include <QString>
#include <QTest>
#include <QWidget>
#include <QWindow>

//! Shows a test window that never takes the keyboard focus of the desktop, and waits until it is on the screen
/** A window shown with QWidget::show alone becomes the active window. The events that a test sends to the
    window (QTest) do not need the focus.
    A window with Qt::WA_DontShowOnScreen never comes on the screen and never takes the focus (measured, #255):
    QWidget::show is correct for it.
    \return whether the window is on the screen
**/
inline bool ShowWithoutKeyboardFocus(QWidget& view, int waitMs)
{
	view.setAttribute(Qt::WA_ShowWithoutActivating, true);
	view.setWindowFlag(Qt::WindowDoesNotAcceptFocus, true);
	view.show();
	return QTest::qWaitForWindowExposed(&view, waitMs);
}

//! Checks the keyboard focus rule on a shown test window. Empty string: the rule holds; else the reason.
/** The activation of a window comes through the event loop: the check lets the events run for 'settleMs'
    before its answer, so a window that takes the focus a moment after its show is seen.
**/
inline QString KeyboardFocusFault(const QWidget& view, int settleMs = 250)
{
	if (!view.isVisible())
	{
		return QStringLiteral("the window is not shown: the check proves nothing");
	}
	const bool tookFocus = QTest::qWaitFor([&view]()
	                                       { return view.isActiveWindow() || QGuiApplication::focusWindow() != nullptr; },
	                                       settleMs);
	if (!tookFocus)
	{
		return {};
	}
	if (view.isActiveWindow())
	{
		return QStringLiteral("the window is the active window: it gets the keys that the person types");
	}
	const QWindow* focus = QGuiApplication::focusWindow();
	return QStringLiteral("a window of the test has the keyboard focus: '%1'").arg(focus ? focus->objectName() : QString());
}
