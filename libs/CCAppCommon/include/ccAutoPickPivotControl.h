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

#pragma once

// Local
#include "CCAppCommon.h"
#include "ccAutoPickPivotSetting.h"

// Qt
#include <QMetaType>
#include <QObject>
#include <QString>

// System
#include <array>
#include <memory>

class QAction;
class QActionGroup;
class QMenu;
class QToolButton;

//! The tool bar button of the auto-pick of the rotation center: a menu, and the highlight of the button (#236)
/** A press on the button opens the menu "Never" / "On Center" / "Always", and does nothing else.
    The button is highlighted (checked) with "On Center" and "Always", not with "Never".
    The control keeps one state (ccAutoPickPivotSetting::State). The check of the on/off action (so the highlight
    of its button) and the check of the menu are written from that state only, in show().
    The two inputs, an item of the menu and the on/off action (its shortcut), both end in stateChosen.
**/
class CCAPPCOMMON_LIB_API ccAutoPickPivotControl : public QObject
{
	Q_OBJECT

  public:
	//! The items of the menu
	enum class Choice
	{
		//! The auto-pick is off
		Never,
		//! The auto-pick is on, with the mode ccGLWindowInterface::AutoPickPivotMode::OnlyOnObject
		OnCenter,
		//! The auto-pick is on, with the mode ccGLWindowInterface::AutoPickPivotMode::Always
		Always
	};

	//! All the choices, in the order of the menu
	static std::array<Choice, 3> Choices()
	{
		return {Choice::Never, Choice::OnCenter, Choice::Always};
	}

	//! The choice that the menu shows for a state
	static Choice ChoiceOf(const ccAutoPickPivotSetting::State& state);

	//! The state after a choice of the menu. "Never" keeps the mode (the on/off action gives it back).
	static ccAutoPickPivotSetting::State WithChoice(const ccAutoPickPivotSetting::State& state, Choice choice);

	//! The text of a choice in the menu
	static QString ChoiceText(Choice choice);

	//! \param toggle the on/off action of the auto-pick (checkable; it keeps its shortcut)
	/** \param button the tool bar button of 'toggle' (nullptr: no button gets the menu)
	    \param state the state to show first
	    \param parent parent object
	**/
	ccAutoPickPivotControl(QAction& toggle, QToolButton* button, const ccAutoPickPivotSetting::State& state, QObject* parent = nullptr);
	~ccAutoPickPivotControl() override;

	//! Shows a state: the check of the on/off action and the check of the menu. stateChosen is not sent.
	void show(const ccAutoPickPivotSetting::State& state);

	//! The state that the control shows
	inline const ccAutoPickPivotSetting::State& state() const
	{
		return m_state;
	}

	//! The menu of the button (the control owns it)
	inline QMenu* menu() const
	{
		return m_menu.get();
	}

  Q_SIGNALS:
	//! The user chose a state (an item of the menu, or the on/off action). The control shows it already.
	void stateChosen(const ccAutoPickPivotSetting::State& state);

  private:
	//! Shows a state of the user, then sends stateChosen
	void choose(const ccAutoPickPivotSetting::State& state);

	ccAutoPickPivotSetting::State m_state;
	QAction&                      m_toggle;
	std::unique_ptr<QMenu>        m_menu;
	//! The items of the menu (data: the choice)
	QActionGroup* m_items;
};

Q_DECLARE_METATYPE(ccAutoPickPivotSetting::State)
