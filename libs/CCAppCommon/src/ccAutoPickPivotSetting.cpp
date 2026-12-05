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

#include "ccAutoPickPivotSetting.h"

// CCPluginAPI
#include <ccPersistentSettings.h>

// Qt
#include <QSettings>

ccAutoPickPivotSetting::State ccAutoPickPivotSetting::Load(const QSettings& settings)
{
	return {settings.value(ccPS::AutoPickRotationCenter(), true).toBool(),
	        ccGLWindowInterface::AutoPickPivotModeFromSettingText(settings.value(ccPS::AutoPickRotationCenterMode()).toString())};
}

void ccAutoPickPivotSetting::Save(QSettings& settings, const State& state)
{
	settings.setValue(ccPS::AutoPickRotationCenter(), state.on);
	settings.setValue(ccPS::AutoPickRotationCenterMode(), ccGLWindowInterface::AutoPickPivotModeSettingText(state.mode));
}

ccAutoPickPivotSetting::State ccAutoPickPivotSetting::Of(const ccGLWindowInterface& win)
{
	return {win.autoPickPivotAtCenter(), win.autoPickPivotMode()};
}

void ccAutoPickPivotSetting::Apply(ccGLWindowInterface& win, const State& state)
{
	win.setAutoPickPivotMode(state.mode);
	win.setAutoPickPivotAtCenter(state.on);
}
