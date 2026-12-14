// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// The one type of a shown test window (#255): what it refuses at compile time, and what its two routes do.
// The windows of this test are plain QWidgets: no OpenGL.

// qCC_db tests
#include "TestWindowFocus.h"

// Qt
#include <QApplication>
#include <QMouseEvent>
#include <QObject>
#include <QString>
#include <QTest>
#include <QWidget>
#include <QWindow>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

// System
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace
{
	constexpr int WaitMs = 5000;

	//! Whether the type has a public member 'show'
	template <typename T, typename = void>
	struct HasShow : std::false_type
	{
	};
	template <typename T>
	struct HasShow<T, std::void_t<decltype(&T::show)>> : std::true_type
	{
	};

	//! Whether the type has a public member 'setVisible'
	template <typename T, typename = void>
	struct HasSetVisible : std::false_type
	{
	};
	template <typename T>
	struct HasSetVisible<T, std::void_t<decltype(&T::setVisible)>> : std::true_type
	{
	};

	//! A widget that counts the mouse events that it gets
	class MouseCounter : public QWidget
	{
	  public:
		int presses      = 0;
		int moves        = 0;
		int releases     = 0;
		int doubleClicks = 0;

	  protected:
		void mousePressEvent(QMouseEvent*) override
		{
			++presses;
		}
		void mouseMoveEvent(QMouseEvent*) override
		{
			++moves;
		}
		void mouseReleaseEvent(QMouseEvent*) override
		{
			++releases;
		}
		void mouseDoubleClickEvent(QMouseEvent*) override
		{
			++doubleClicks;
		}
	};

	//! A look-alike of the type with every route open: the control of the checks below
	struct OpenWindow
	{
		OpenWindow() = default;
		OpenWindow(QWidget&)
		{
		}
		void show()
		{
		}
		void setVisible(bool)
		{
		}
		operator QWidget*() const
		{
			return nullptr;
		}
		operator QWidget&() const;
	};

	// control: each check can see an open route
	static_assert(HasShow<QWidget>::value && HasShow<OpenWindow>::value, "control: show() is seen");
	static_assert(HasSetVisible<QWidget>::value && HasSetVisible<OpenWindow>::value, "control: setVisible is seen");
	static_assert(std::is_default_constructible_v<OpenWindow>, "control: a default constructor is seen");
	static_assert(std::is_constructible_v<OpenWindow, QWidget&>, "control: a constructor from a widget is seen");
	static_assert(std::is_convertible_v<OpenWindow, QWidget*> && std::is_convertible_v<OpenWindow, QWidget&>, "control: a conversion to the widget is seen");

	// the type gives no route to a plain show of its window
	static_assert(!HasShow<ShownTestWindow>::value, "ShownTestWindow has show()");
	static_assert(!HasSetVisible<ShownTestWindow>::value, "ShownTestWindow has setVisible");
	static_assert(!std::is_convertible_v<ShownTestWindow, QWidget*> && !std::is_convertible_v<ShownTestWindow, QWidget&>, "ShownTestWindow gives its widget");
	static_assert(!std::is_convertible_v<const ShownTestWindow&, QWidget*> && !std::is_convertible_v<const ShownTestWindow&, QWidget&>, "ShownTestWindow gives its widget");
	// its two routes are the only way to an object of the type
	static_assert(!std::is_default_constructible_v<ShownTestWindow>, "ShownTestWindow has a default constructor");
	static_assert(!std::is_constructible_v<ShownTestWindow, QWidget&>, "ShownTestWindow has a public constructor from a widget");
	static_assert(!std::is_constructible_v<ShownTestWindow, QWidget*>, "ShownTestWindow has a public constructor from a widget");
	static_assert(!std::is_convertible_v<QWidget&, ShownTestWindow>, "a widget converts to ShownTestWindow");
} // namespace

class TestShownTestWindow : public QObject
{
	Q_OBJECT

  private Q_SLOTS:

	//! The route to a window on the screen: the window is there, with the two no-focus settings, and it has no keyboard focus
	void onScreenWindowTakesNoKeyboardFocus()
	{
		CC_NEED_DESKTOP(desktop);
		QWidget window;
		window.setWindowFlag(Qt::FramelessWindowHint, true);
		window.resize(120, 80);
		window.move(0, 0);

		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, window, WaitMs);
		QVERIFY(shown);
		QVERIFY(window.isVisible());
		QVERIFY(window.windowHandle() && window.windowHandle()->isExposed());
		QVERIFY(window.testAttribute(Qt::WA_ShowWithoutActivating));
		QVERIFY(window.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
		// the settings of the test stay
		QVERIFY(window.windowFlags().testFlag(Qt::FramelessWindowHint));
		QCOMPARE(window.size(), QSize(120, 80));

		const QString why = shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! The route to a window that is not on the screen: Qt holds it as shown, the system shows no window
	void offScreenWindowIsNotOnTheScreen()
	{
		QWidget window;
		window.resize(120, 80);

		const std::optional<ShownTestWindow> shown = ShownTestWindow::OffScreen(window);
		QVERIFY(shown);
		QVERIFY(window.isVisible());
		QVERIFY(window.testAttribute(Qt::WA_DontShowOnScreen));
		QVERIFY2(!window.windowHandle() || !window.windowHandle()->isVisible(), "the system window is shown");

		const QString why = shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! A window on the screen takes no mouse input of the desktop: a click of the person goes to the window below it (#255)
	void onScreenWindowTakesNoOutsideMouseInput()
	{
		CC_NEED_DESKTOP(desktop);
		QWidget window;
		window.setWindowFlag(Qt::FramelessWindowHint, true);
		window.resize(120, 80);
		window.move(0, 0);

		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, window, WaitMs);
		QVERIFY(shown);
		QVERIFY(window.windowFlags().testFlag(Qt::WindowTransparentForInput));
		// the other settings stay
		QVERIFY(window.windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus));
		QVERIFY(window.windowFlags().testFlag(Qt::FramelessWindowHint));

#ifdef Q_OS_WIN
		// the system window has the two styles that let the mouse input through
		const HWND     handle = reinterpret_cast<HWND>(window.winId());
		const LONG_PTR style  = GetWindowLongPtr(handle, GWL_EXSTYLE);
		QVERIFY2((style & WS_EX_TRANSPARENT) != 0, "the system window has no WS_EX_TRANSPARENT");
		QVERIFY2((style & WS_EX_LAYERED) != 0, "the system window has no WS_EX_LAYERED");

		// the system gives the point in the middle of the window to another window (a question to the system: no input is sent)
		RECT area{};
		QVERIFY(GetWindowRect(handle, &area));
		const POINT middle{(area.left + area.right) / 2, (area.top + area.bottom) / 2};
		QVERIFY2(WindowFromPoint(middle) != handle, "the system gives the point in the middle of the window to the window");
#endif
	}

	//! The mouse events that a test sends (QTest, QApplication::sendEvent) reach a window on the screen
	void testMouseEventsReachTheWindow()
	{
		CC_NEED_DESKTOP(desktop);
		MouseCounter window;
		window.setWindowFlag(Qt::FramelessWindowHint, true);
		window.resize(120, 80);
		window.move(0, 0);
		QVERIFY(ShownTestWindow::OnScreen(desktop, window, WaitMs));

		const QPoint pos(60, 40);
		QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, pos);
		QTest::mouseMove(&window, pos + QPoint(10, 5));
		QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, pos + QPoint(10, 5));
		QCOMPARE(window.presses, 1);
		QVERIFY(window.moves >= 1);
		QCOMPARE(window.releases, 1);

		QMouseEvent event(QEvent::MouseButtonDblClick, QPointF(pos), QPointF(window.mapToGlobal(pos)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(&window, &event);
		QCOMPARE(window.doubleClicks, 1);

		// control: the counter can see that an event does not come (a disabled widget gets no mouse event)
		window.setEnabled(false);
		QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, pos);
		QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, pos);
		QCOMPARE(window.presses, 1);
		QCOMPARE(window.releases, 1);
	}

	//! The rule is a rule of top-level windows: a widget inside another one gets no object of the type, and is not shown
	void childWidgetIsRefused()
	{
		CC_NEED_DESKTOP(desktop);
		QWidget  parent;
		QWidget* child = new QWidget(&parent);
		QVERIFY(!ShownTestWindow::OnScreen(desktop, *child, WaitMs));
		QVERIFY(!ShownTestWindow::OffScreen(*child));
		QVERIFY(!parent.isVisible());
		QVERIFY(!child->isVisible());
	}

	//! A window that is shown already was shown by another route: it gets no object of the type
	void shownWindowIsRefused()
	{
		CC_NEED_DESKTOP(desktop);
		QWidget window;
		window.resize(120, 80);
		QVERIFY(ShownTestWindow::OffScreen(window));
		QVERIFY(window.isVisible());
		QVERIFY(!ShownTestWindow::OffScreen(window));
		QVERIFY(!ShownTestWindow::OnScreen(desktop, window, WaitMs));
	}

	//! Control: the check of the rule can fail. Each fault has its reason; only a shown window without the focus has none
	void faultCheckCanFail()
	{
		// (window is there, is visible, is the active window, name of the focus window of the test, a window of the test has the focus)
		QVERIFY(ShownTestWindow::FaultOf(true, true, false, QString(), false).isEmpty());

		QVERIFY(ShownTestWindow::FaultOf(false, false, false, QString(), false).contains("deleted"));
		QVERIFY(ShownTestWindow::FaultOf(true, false, false, QString(), false).contains("not shown"));
		QVERIFY(ShownTestWindow::FaultOf(true, true, true, QString(), false).contains("active window"));
		QVERIFY(ShownTestWindow::FaultOf(true, true, true, QString(), true).contains("active window"));
		QVERIFY(ShownTestWindow::FaultOf(true, true, false, QStringLiteral("other"), true).contains("'other'"));
	}

	//! The check on a window that is hidden or deleted after its show proves nothing: it is a fault
	void hiddenOrDeletedWindowIsAFault()
	{
		auto window = std::make_unique<QWidget>();
		window->resize(120, 80);
		const std::optional<ShownTestWindow> shown = ShownTestWindow::OffScreen(*window);
		QVERIFY(shown);
		QVERIFY(shown->keyboardFocusFault(0).isEmpty());

		window->hide();
		QVERIFY(shown->keyboardFocusFault(0).contains("not shown"));

		window.reset();
		QVERIFY(shown->keyboardFocusFault(0).contains("deleted"));
	}
};

QTEST_MAIN(TestShownTestWindow)
#include "TestShownTestWindow.moc"
