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


// What a test needs of the machine that runs it (#79): a desktop for a window on the screen, an OpenGL context for
// a draw. TestMachine is the one owner of the decision and of its text:
// - a test function whose machine lacks a need is skipped, with the text of the lack;
// - with CC_TEST_REQUIRE_GL=1 in the environment, the function fails instead, with the same text and the name of
//   the variable. A machine that must run every test (the one of a developer, with a GPU and a desktop) sets it.
// A desktop: the Qt platform of the test program shows windows on a screen. QT_QPA_PLATFORM=offscreen is a machine
// with no desktop (and on Windows with no OpenGL context): the tests of this file and of its users run with it
// (CheckTestWithoutDesktop.cmake).
// TestDesktop is the proof of a desktop. ShownTestWindow::OnScreen (TestWindowFocus.h) takes one, and
// TestDesktop::Need is the only builder: with no desktop it gives the answer of the test, and no object.
// GLTestHarness::create (GLTestHarness.h) gives the answer of the test when the machine has no usable OpenGL context.
// Qt only: a test of any library can include this file.

// Qt
#include <QByteArray>
#include <QGuiApplication>
#include <QString>
#include <QTest>

// System
#include <optional>

//! The needs of a test that a machine can lack, and the one answer of a test for a lack
class TestMachine final
{
  public:
	TestMachine() = delete;

	//! Whether a lack is a failure and not a skip: the environment variable CC_TEST_REQUIRE_GL is "1"
	/** The one reader of the variable. **/
	static bool MustHaveAll()
	{
		return qgetenv("CC_TEST_REQUIRE_GL") == "1";
	}

	//! The answer of a test for a lack
	struct Answer
	{
		//! The test function fails (else: it is skipped)
		bool fails;
		//! The text of the failure or of the skip (UTF-8)
		QByteArray text;
	};

	//! The answer for a lack. It reads no state: 'mustHaveAll' is MustHaveAll() in a run.
	/** \param lack the text of the lack ("No OpenGL 2.1 compatibility context")
	    \param mustHaveAll a lack is a failure
	**/
	static Answer AnswerFor(const QString& lack, bool mustHaveAll)
	{
		return {mustHaveAll, (mustHaveAll ? lack + QStringLiteral(", and CC_TEST_REQUIRE_GL is 1") : lack).toUtf8()};
	}

	//! Gives the answer for a lack to QTest, for the running test function: a skip, or a failure (MustHaveAll)
	/** One answer for a function: a function that has a failure or a skip already gets no second one.
	    The caller then returns from the test function: the answer does not stop the function.
	    With no running test function (a bench program), it prints the text (qWarning).
	    \param file, line the place that QTest prints with the answer
	**/
	static void Lacks(const QString& lack, const char* file, int line)
	{
		const Answer answer = AnswerFor(lack, MustHaveAll());
		if (!QTest::currentTestFunction())
		{
			qWarning("%s", answer.text.constData());
			return;
		}
		if (QTest::currentTestResolved())
		{
			return;
		}
		if (answer.fails)
		{
			QTest::qFail(answer.text.constData(), file, line);
		}
		else
		{
			QTest::qSkip(answer.text.constData(), file, line);
		}
	}

	//! Why a Qt platform is no desktop. Empty string: it is one. It reads no state.
	/** The desktop platforms are a list of names (Unchecked here: a platform that shows windows on a screen and is
	    not on the list is taken for no desktop; its tests are skipped with its name, or fail with CC_TEST_REQUIRE_GL=1).
	    \param platformName the name of the Qt platform (QGuiApplication::platformName; empty with no QGuiApplication)
	    \param hasScreen the platform has a screen
	**/
	static QString NoDesktopReasonOf(const QString& platformName, bool hasScreen)
	{
		if (platformName.isEmpty())
		{
			return QStringLiteral("no desktop: the test program has no Qt platform (no QGuiApplication)");
		}
		const bool showsWindows = platformName == QLatin1String("windows")
		                          || platformName == QLatin1String("direct2d")
		                          || platformName == QLatin1String("xcb")
		                          || platformName == QLatin1String("cocoa")
		                          || platformName == QLatin1String("wayland")
		                          || platformName.startsWith(QLatin1String("wayland-"));
		if (!showsWindows)
		{
			return QStringLiteral("no desktop: the Qt platform '%1' is not one that shows windows on a screen (windows, direct2d, xcb, wayland, cocoa)").arg(platformName);
		}
		if (!hasScreen)
		{
			return QStringLiteral("no desktop: the Qt platform '%1' has no screen").arg(platformName);
		}
		return {};
	}

	//! Why the machine of this run is no desktop. Empty string: it is one.
	static QString NoDesktopReason()
	{
		return NoDesktopReasonOf(QGuiApplication::platformName(), QGuiApplication::primaryScreen() != nullptr);
	}
};

//! The proof that the machine has a desktop: a window that a test shows comes on a screen
/** Need is the only builder. A copy of an object is a proof too. **/
class TestDesktop final
{
  public:
	//! The proof of a desktop. With no desktop: the answer of the test (TestMachine::Lacks), and no object.
	/** Use: CC_NEED_DESKTOP(desktop); in a test function. **/
	[[nodiscard]] static std::optional<TestDesktop> Need(const char* file, int line)
	{
		const QString why = TestMachine::NoDesktopReason();
		if (!why.isEmpty())
		{
			TestMachine::Lacks(why, file, line);
			return std::nullopt;
		}
		return TestDesktop();
	}

  private:
	// (a constructor with a body: the type is no aggregate, so 'TestDesktop{}' builds no object outside the class)
	TestDesktop()
	{
	}
};

//! Declares 'name', the proof of a desktop (const TestDesktop&), in a test function
/** With no desktop, the function is skipped (TestMachine: it fails with CC_TEST_REQUIRE_GL=1) and returns here. **/
#define CC_NEED_DESKTOP(name) \
	const std::optional<TestDesktop> name##OrNone = TestDesktop::Need(__FILE__, __LINE__); \
	if (!name##OrNone) \
	{ \
		return; \
	} \
	const TestDesktop& name = *name##OrNone
