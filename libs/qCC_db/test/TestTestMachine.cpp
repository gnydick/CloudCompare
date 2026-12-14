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

// What a test needs of the machine that runs it, and the one answer of a test whose machine lacks it (#79).
// No GL, and no window: the tests of the functions that read no state, and one function that asks for a desktop.
// TestTestMachineWithoutDesktopSkips and TestTestMachineWithoutDesktopFailsWhenRequired (CheckTestWithoutDesktop.cmake)
// run this program on a machine with no desktop: that function is then skipped, or fails, with the text of the lack.

#include "TestMachine.h"

// Qt
#include <QGuiApplication>
#include <QObject>
#include <QTest>

class TestTestMachine : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! A lack is a skip with the text of the lack
	void lackIsASkipWithItsText()
	{
		const TestMachine::Answer answer = TestMachine::AnswerFor(QStringLiteral("no thing"), false);
		QVERIFY(!answer.fails);
		QCOMPARE(answer.text, QByteArray("no thing"));
	}

	//! On a machine that must have all, a lack is a failure with the text of the lack and the name of the variable
	void lackIsAFailureWhenTheMachineMustHaveAll()
	{
		const TestMachine::Answer answer = TestMachine::AnswerFor(QStringLiteral("no thing"), true);
		QVERIFY(answer.fails);
		QCOMPARE(answer.text, QByteArray("no thing, and CC_TEST_REQUIRE_GL is 1"));
	}

	void machineMustHaveAllOnlyWithTheVariableAtOne_data()
	{
		QTest::addColumn<QByteArray>("value");
		QTest::addColumn<bool>("mustHaveAll");
		QTest::newRow("1") << QByteArray("1") << true;
		QTest::newRow("0") << QByteArray("0") << false;
		QTest::newRow("empty") << QByteArray("") << false;
		QTest::newRow("true") << QByteArray("true") << false;
		QTest::newRow("11") << QByteArray("11") << false;
	}

	//! CC_TEST_REQUIRE_GL=1, and no other value, makes a lack a failure
	void machineMustHaveAllOnlyWithTheVariableAtOne()
	{
		QFETCH(QByteArray, value);
		QFETCH(bool, mustHaveAll);

		const bool       wasSet = qEnvironmentVariableIsSet("CC_TEST_REQUIRE_GL");
		const QByteArray before = qgetenv("CC_TEST_REQUIRE_GL");
		qputenv("CC_TEST_REQUIRE_GL", value);
		const bool withValue = TestMachine::MustHaveAll();
		qunsetenv("CC_TEST_REQUIRE_GL");
		const bool withNoVariable = TestMachine::MustHaveAll();
		if (wasSet)
		{
			qputenv("CC_TEST_REQUIRE_GL", before);
		}

		QCOMPARE(withValue, mustHaveAll);
		QVERIFY(!withNoVariable);
	}

	void desktopIsAPlatformThatShowsWindowsOnAScreen_data()
	{
		QTest::addColumn<QString>("platform");
		QTest::addColumn<bool>("isDesktop");
		QTest::newRow("windows") << QStringLiteral("windows") << true;
		QTest::newRow("direct2d") << QStringLiteral("direct2d") << true;
		QTest::newRow("xcb") << QStringLiteral("xcb") << true;
		QTest::newRow("cocoa") << QStringLiteral("cocoa") << true;
		QTest::newRow("wayland") << QStringLiteral("wayland") << true;
		QTest::newRow("wayland-egl") << QStringLiteral("wayland-egl") << true;
		QTest::newRow("offscreen") << QStringLiteral("offscreen") << false;
		QTest::newRow("minimal") << QStringLiteral("minimal") << false;
		QTest::newRow("minimalegl") << QStringLiteral("minimalegl") << false;
		QTest::newRow("vnc") << QStringLiteral("vnc") << false;
		QTest::newRow("linuxfb") << QStringLiteral("linuxfb") << false;
		QTest::newRow("a name that Qt does not have") << QStringLiteral("windowsx") << false;
	}

	//! The reason names the platform that is no desktop; a desktop platform with a screen has no reason
	void desktopIsAPlatformThatShowsWindowsOnAScreen()
	{
		QFETCH(QString, platform);
		QFETCH(bool, isDesktop);

		const QString why = TestMachine::NoDesktopReasonOf(platform, true);
		if (isDesktop)
		{
			QCOMPARE(why, QString());
		}
		else
		{
			QVERIFY2(why.startsWith(QStringLiteral("no desktop: the Qt platform '%1'").arg(platform)), qPrintable(why));
		}
	}

	//! A test program with no QGuiApplication has no platform: no desktop
	void programWithNoPlatformHasNoDesktop()
	{
		const QString why = TestMachine::NoDesktopReasonOf(QString(), false);
		QVERIFY2(why.startsWith(QStringLiteral("no desktop: ")), qPrintable(why));
		QVERIFY2(why.contains(QStringLiteral("QGuiApplication")), qPrintable(why));
	}

	//! A desktop platform with no screen is no desktop
	void desktopPlatformWithNoScreenIsNoDesktop()
	{
		const QString why = TestMachine::NoDesktopReasonOf(QStringLiteral("windows"), false);
		QVERIFY2(why.startsWith(QStringLiteral("no desktop: the Qt platform 'windows'")), qPrintable(why));
		QVERIFY2(why.contains(QStringLiteral("no screen")), qPrintable(why));
	}

	//! The proof of a desktop exists on a desktop only; with no desktop, the function gets the answer of the lack
	void desktopProofOnlyOnADesktop()
	{
		const QString why = TestMachine::NoDesktopReason();
		QCOMPARE(why, TestMachine::NoDesktopReasonOf(QGuiApplication::platformName(), QGuiApplication::primaryScreen() != nullptr));

		const std::optional<TestDesktop> desktop = TestDesktop::Need(__FILE__, __LINE__);
		if (why.isEmpty())
		{
			QVERIFY2(desktop.has_value(), "a desktop, and no proof of it");
			QVERIFY2(!QTest::currentTestResolved(), "a desktop, and the function has an answer of a lack");
			return;
		}
		// no desktop: the function is skipped, or it failed, with the text of the lack. A failure below is another text.
		if (desktop.has_value())
		{
			QFAIL("no desktop, and a proof of one");
		}
		if (!QTest::currentTestResolved())
		{
			QFAIL("no desktop, and the function has no answer");
		}
	}

	//! The macro of a test function gives the proof on a desktop; with no desktop, the function ends at the macro
	void macroEndsTheFunctionWithNoDesktop()
	{
		const bool hasDesktop = TestMachine::NoDesktopReason().isEmpty();
		CC_NEED_DESKTOP(desktop);
		Q_UNUSED(desktop);
		QVERIFY2(hasDesktop, "no desktop, and the function went on past the macro");
	}
};

QTEST_MAIN(TestTestMachine)
#include "TestTestMachine.moc"
