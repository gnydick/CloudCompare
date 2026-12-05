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

#include "ccAutoPickPivotControl.h"

// Qt
#include <QAction>
#include <QActionGroup>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>

// System
#include <cassert>

ccAutoPickPivotControl::Choice ccAutoPickPivotControl::ChoiceOf(const ccAutoPickPivotSetting::State& state)
{
	if (!state.on)
	{
		return Choice::Never;
	}
	switch (state.mode)
	{
	case ccGLWindowInterface::AutoPickPivotMode::OnlyOnObject:
		return Choice::OnCenter;
	case ccGLWindowInterface::AutoPickPivotMode::Always:
		return Choice::Always;
	}
	assert(false);
	return Choice::Never;
}

ccAutoPickPivotSetting::State ccAutoPickPivotControl::WithChoice(const ccAutoPickPivotSetting::State& state, Choice choice)
{
	switch (choice)
	{
	case Choice::Never:
		return {false, state.mode};
	case Choice::OnCenter:
		return {true, ccGLWindowInterface::AutoPickPivotMode::OnlyOnObject};
	case Choice::Always:
		return {true, ccGLWindowInterface::AutoPickPivotMode::Always};
	}
	assert(false);
	return state;
}

QString ccAutoPickPivotControl::ChoiceText(Choice choice)
{
	switch (choice)
	{
	case Choice::Never:
		return tr("Never");
	case Choice::OnCenter:
		return tr("On Center");
	case Choice::Always:
		return tr("Always");
	}
	assert(false);
	return {};
}

namespace
{
	QString ChoiceToolTip(ccAutoPickPivotControl::Choice choice)
	{
		using Choice = ccAutoPickPivotControl::Choice;
		switch (choice)
		{
		case Choice::Never:
			return ccAutoPickPivotControl::tr("The rotation center does not move by itself");
		case Choice::OnCenter:
			return ccAutoPickPivotControl::tr("The rotation center moves only when an object is at the middle of the screen");
		case Choice::Always:
			return ccAutoPickPivotControl::tr("With no object at the middle of the screen, the rotation center moves to the middle of the screen and keeps its depth");
		}
		assert(false);
		return {};
	}
} // namespace

ccAutoPickPivotControl::ccAutoPickPivotControl(QAction& toggle, QToolButton* button, const ccAutoPickPivotSetting::State& state, QObject* parent)
    : QObject(parent)
    , m_state(state)
    , m_toggle(toggle)
    , m_menu(new QMenu)
    , m_items(new QActionGroup(this))
{
	for (Choice choice : Choices())
	{
		QAction* item = m_menu->addAction(ChoiceText(choice));
		item->setToolTip(ChoiceToolTip(choice));
		item->setStatusTip(item->toolTip());
		item->setCheckable(true);
		item->setData(static_cast<int>(choice));
		m_items->addAction(item);
		// 'triggered' comes from the user only (not from setChecked)
		connect(item, &QAction::triggered, this, [this, choice]()
		        { choose(WithChoice(m_state, choice)); });
	}
	m_menu->setToolTipsVisible(true);

	// the on/off action (its shortcut). show() sets its check too: a check that is the state is not a choice
	connect(&m_toggle, &QAction::toggled, this, [this](bool on)
	        {
		        if (on != m_state.on)
		        {
			        choose({on, m_state.mode});
		        }
	        });

	if (button)
	{
		// as the "set current view mode" button: a press opens the menu and does not trigger the action of the
		// button; the style draws the small arrow of a button with a menu
		button->setMenu(m_menu.get());
		button->setPopupMode(QToolButton::InstantPopup);
	}

	show(state);
}

ccAutoPickPivotControl::~ccAutoPickPivotControl() = default;

void ccAutoPickPivotControl::show(const ccAutoPickPivotSetting::State& state)
{
	m_state = state;

	// the highlight of the button: the check of its action
	m_toggle.setChecked(state.on);

	const Choice shown = ChoiceOf(state);
	for (QAction* item : m_items->actions())
	{
		item->setChecked(item->data().toInt() == static_cast<int>(shown));
	}
}

void ccAutoPickPivotControl::choose(const ccAutoPickPivotSetting::State& state)
{
	show(state);
	Q_EMIT stateChosen(state);
}
