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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

// The tool bar button of the auto-pick of the rotation center (#236): the menu "Never" / "On Center" / "Always",
// the highlight of the button, the on/off action, and the press on the button (a tool bar on the screen; no GL)

#include <ccAutoPickPivotControl.h>

// qCC_db tests
#include <TestWindowFocus.h>

// Qt
#include <QAction>
#include <QMenu>
#include <QSignalSpy>
#include <QTest>
#include <QToolBar>
#include <QToolButton>

// system
#include <memory>
#include <optional>

namespace
{
	using Mode    = ccGLWindowInterface::AutoPickPivotMode;
	using State   = ccAutoPickPivotSetting::State;
	using Control = ccAutoPickPivotControl;
	using Choice  = ccAutoPickPivotControl::Choice;

	//! Longest wait for the tool bar to come on the screen (ms)
	constexpr int WaitMs = 5000;

	//! Every state of a view
	const State AllStates[] = {{true, Mode::OnlyOnObject}, {true, Mode::Always}, {false, Mode::OnlyOnObject}, {false, Mode::Always}};

	QString StateText(const State& state)
	{
		return QString("%1 / %2").arg(state.on ? "on" : "off", ccGLWindowInterface::AutoPickPivotModeSettingText(state.mode));
	}

	//! Whether the button of the tool bar gets the menu of the control
	enum class ButtonMenu
	{
		//! As the application
		Yes,
		//! The control gets no button: the button stays a plain button of the on/off action
		No
	};

	//! A tool bar with the on/off action, as the tool bar of the application, and the control on its button
	struct Bar
	{
		QToolBar                 toolBar;
		QAction                  toggle{"Auto-pick rotation center"};
		QToolButton*             button = nullptr;
		std::unique_ptr<Control> control;
		std::unique_ptr<QSignalSpy> chosen;

		explicit Bar(const State& state, ButtonMenu buttonMenu = ButtonMenu::Yes)
		{
			toggle.setCheckable(true);
			toggle.setChecked(true);
			toolBar.addAction(&toggle);
			button = qobject_cast<QToolButton*>(toolBar.widgetForAction(&toggle));
			control.reset(new Control(toggle, buttonMenu == ButtonMenu::Yes ? button : nullptr, state));
			chosen.reset(new QSignalSpy(control.get(), &Control::stateChosen));
		}

		//! The checked items of the menu, as their texts joined with a comma
		QString checkedItems() const
		{
			QStringList texts;
			for (QAction* item : control->menu()->actions())
			{
				if (item->isChecked())
				{
					texts << item->text();
				}
			}
			return texts.join(",");
		}

		QAction* item(Choice choice) const
		{
			for (QAction* item : control->menu()->actions())
			{
				if (item->text() == Control::ChoiceText(choice))
				{
					return item;
				}
			}
			return nullptr;
		}

		//! The state of the last stateChosen
		State lastChosen() const
		{
			return chosen->last().at(0).value<State>();
		}
	};
} // namespace

class TestAutoPickPivotControl : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! Owner: "the menu has Never, On Center, Always"
	void menuHasTheThreeChoicesInOrder()
	{
		Bar         bar({true, Mode::OnlyOnObject});
		QStringList texts;
		for (QAction* item : bar.control->menu()->actions())
		{
			QVERIFY(item->isCheckable());
			texts << item->text();
		}
		QCOMPARE(texts, QStringList({"Never", "On Center", "Always"}));

		const auto choices = Control::Choices();
		QCOMPARE(Control::ChoiceText(choices[0]), QString("Never"));
		QCOMPARE(Control::ChoiceText(choices[1]), QString("On Center"));
		QCOMPARE(Control::ChoiceText(choices[2]), QString("Always"));
	}

	//! "Never" is the auto-pick off; "On Center" and "Always" are the two modes of the auto-pick on
	void choiceOfAState()
	{
		QCOMPARE(Control::ChoiceOf({true, Mode::OnlyOnObject}), Choice::OnCenter);
		QCOMPARE(Control::ChoiceOf({true, Mode::Always}), Choice::Always);
		QCOMPARE(Control::ChoiceOf({false, Mode::OnlyOnObject}), Choice::Never);
		QCOMPARE(Control::ChoiceOf({false, Mode::Always}), Choice::Never);
	}

	//! A choice gives its state from each state. "Never" keeps the mode.
	void stateOfAChoice()
	{
		for (const State& start : AllStates)
		{
			State state = Control::WithChoice(start, Choice::Never);
			QVERIFY2(state == (State{false, start.mode}), qPrintable(StateText(state) + " from " + StateText(start)));
			state = Control::WithChoice(start, Choice::OnCenter);
			QVERIFY2(state == (State{true, Mode::OnlyOnObject}), qPrintable(StateText(state) + " from " + StateText(start)));
			state = Control::WithChoice(start, Choice::Always);
			QVERIFY2(state == (State{true, Mode::Always}), qPrintable(StateText(state) + " from " + StateText(start)));
		}
	}

	//! The first state, and each state shown later: one checked item, and the highlight of the button
	void showChecksTheItemAndTheButton()
	{
		for (const State& first : AllStates)
		{
			Bar bar(first);
			QVERIFY(bar.button);
			QVERIFY2(bar.control->state() == first, qPrintable(StateText(bar.control->state())));
			QCOMPARE(bar.checkedItems(), Control::ChoiceText(Control::ChoiceOf(first)));
			QCOMPARE(bar.toggle.isChecked(), first.on);
			QCOMPARE(bar.button->isChecked(), first.on);

			for (const State& state : AllStates)
			{
				bar.control->show(state);
				const QString text = StateText(state) + " after " + StateText(first);
				QVERIFY2(bar.control->state() == state, qPrintable(text));
				QVERIFY2(bar.checkedItems() == Control::ChoiceText(Control::ChoiceOf(state)), qPrintable(text + ": " + bar.checkedItems()));
				// owner: "If it's never, the icon is not highlight, if it's On Center or Always the icon get's the shadowy treatment"
				QVERIFY2(bar.toggle.isChecked() == state.on, qPrintable(text));
				QVERIFY2(bar.button->isChecked() == state.on, qPrintable(text));
			}
			// a state that the application shows is not a choice of the user
			QCOMPARE(bar.chosen->count(), 0);
		}
	}

	//! An item of the menu: the state of the choice is sent once, and the control shows it
	void menuItemChoosesItsState()
	{
		for (const State& start : AllStates)
		{
			for (Choice choice : Control::Choices())
			{
				Bar      bar(start);
				QAction* item = bar.item(choice);
				QVERIFY(item);
				item->trigger();

				const State   expected = Control::WithChoice(start, choice);
				const QString text     = Control::ChoiceText(choice) + " from " + StateText(start);
				QVERIFY2(bar.chosen->count() == 1, qPrintable(text));
				QVERIFY2(bar.lastChosen() == expected, qPrintable(text + ": " + StateText(bar.lastChosen())));
				QVERIFY2(bar.control->state() == expected, qPrintable(text));
				QVERIFY2(bar.checkedItems() == Control::ChoiceText(choice), qPrintable(text + ": " + bar.checkedItems()));
				QVERIFY2(bar.toggle.isChecked() == (choice != Choice::Never), qPrintable(text));
				QVERIFY2(bar.button->isChecked() == (choice != Choice::Never), qPrintable(text));
			}
		}
	}

	//! The on/off action (its shortcut): off is "Never", on gives the mode back; the menu and the button follow
	void toggleActionKeepsTheMenuInSync()
	{
		for (Mode mode : ccGLWindowInterface::AutoPickPivotModes())
		{
			Bar           bar({true, mode});
			const QString onText = Control::ChoiceText(Control::ChoiceOf({true, mode}));

			bar.toggle.trigger();
			QCOMPARE(bar.chosen->count(), 1);
			QVERIFY2(bar.lastChosen() == (State{false, mode}), qPrintable(StateText(bar.lastChosen())));
			QCOMPARE(bar.checkedItems(), QString("Never"));
			QVERIFY(!bar.button->isChecked());

			bar.toggle.trigger();
			QCOMPARE(bar.chosen->count(), 2);
			QVERIFY2(bar.lastChosen() == (State{true, mode}), qPrintable(StateText(bar.lastChosen())));
			QCOMPARE(bar.checkedItems(), onText);
			QVERIFY(bar.button->isChecked());
		}
	}

	//! "Never" from the menu, then the on/off action: the mode of before "Never" comes back
	void neverThenToggleGivesTheModeBack()
	{
		Bar bar({true, Mode::Always});
		QAction* never = bar.item(Choice::Never);
		QVERIFY(never);
		never->trigger();
		QCOMPARE(bar.chosen->count(), 1);
		QVERIFY2(bar.lastChosen() == (State{false, Mode::Always}), qPrintable(StateText(bar.lastChosen())));
		bar.toggle.trigger();
		QCOMPARE(bar.chosen->count(), 2);
		QVERIFY2(bar.lastChosen() == (State{true, Mode::Always}), qPrintable(StateText(bar.lastChosen())));
		QCOMPARE(bar.checkedItems(), QString("Always"));
	}

	//! The shown tool bar never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void toolBarTakesNoKeyboardFocus()
	{
		CC_NEED_DESKTOP(desktop);
		Bar bar({true, Mode::Always});
		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, bar.toolBar, WaitMs);
		QVERIFY(shown);
		const QString why = shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	void pressOnTheButtonOnlyOpensTheMenu_data()
	{
		QTest::addColumn<bool>("on");
		QTest::newRow("auto-pick on") << true;
		QTest::newRow("auto-pick off") << false;
	}

	//! Owner: "the icon opens a menu and always opens a menu. there is no other UI mechanic"
	void pressOnTheButtonOnlyOpensTheMenu()
	{
		CC_NEED_DESKTOP(desktop);
		QFETCH(bool, on);
		const State start{on, Mode::Always};
		Bar         bar(start);
		QVERIFY(bar.button);
		QCOMPARE(bar.button->menu(), bar.control->menu());

		// the menu runs its own event loop inside the press: the watch counts the show of the menu at its Show event,
		// then closes the menu, so the press returns
		const std::unique_ptr<WatchedTestPopup> menuWatch = WatchedTestPopup::OffScreen(*bar.control->menu());
		QVERIFY(menuWatch);

		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, bar.toolBar, WaitMs);
		QVERIFY(shown);

		// the middle of the button: not the place of the arrow of a split button
		QTest::mouseClick(bar.button, Qt::LeftButton);

		QCOMPARE(menuWatch->shows(), 1);
		QVERIFY(!bar.control->menu()->isVisible());
		// no toggle of the auto-pick
		QCOMPARE(bar.chosen->count(), 0);
		QCOMPARE(bar.toggle.isChecked(), on);
		QVERIFY2(bar.control->state() == start, qPrintable(StateText(bar.control->state())));
		QCOMPARE(bar.checkedItems(), on ? QString("Always") : QString("Never"));
		// the mode of the "set current view mode" button: no split button, no delay
		QCOMPARE(bar.button->popupMode(), QToolButton::InstantPopup);

		// the menu is a window of the test too: it took no keyboard focus while it was open (#257)
		const QString menuWhy = menuWatch->keyboardFocusFault();
		QVERIFY2(menuWhy.isEmpty(), qPrintable(menuWhy));
		// the press and the menu give the tool bar no keyboard focus (#255)
		const QString why = shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! Control of the test above: the watch can see that a press opens no menu. A button without the menu of the
	//! control is a plain button: the press toggles the auto-pick, and the menu of the control is never shown.
	void pressOnAButtonWithoutTheMenuOpensNoMenu()
	{
		CC_NEED_DESKTOP(desktop);
		const State start{true, Mode::Always};
		Bar         bar(start, ButtonMenu::No);
		QVERIFY(bar.button);
		QVERIFY(!bar.button->menu());

		const std::unique_ptr<WatchedTestPopup> menuWatch = WatchedTestPopup::OffScreen(*bar.control->menu());
		QVERIFY(menuWatch);
		const std::optional<ShownTestWindow> shown = ShownTestWindow::OnScreen(desktop, bar.toolBar, WaitMs);
		QVERIFY(shown);

		QTest::mouseClick(bar.button, Qt::LeftButton);

		QCOMPARE(menuWatch->shows(), 0);
		QVERIFY(menuWatch->keyboardFocusFault().contains("never shown"));
		// the press came to the button: it is the on/off action
		QCOMPARE(bar.chosen->count(), 1);
		QVERIFY2(bar.lastChosen() == (State{false, Mode::Always}), qPrintable(StateText(bar.lastChosen())));
	}
};

QTEST_MAIN(TestAutoPickPivotControl)
#include "TestAutoPickPivotControl.moc"
