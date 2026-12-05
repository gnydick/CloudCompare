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

// qCC_glWindow
#include <ccGLWindowInterface.h>

class QSettings;

//! The auto-pick of the rotation center of a 3D view, and its place in the persistent settings (#236)
/** The one reader and the one writer of the two keys: ccPS::AutoPickRotationCenter (on or off) and
    ccPS::AutoPickRotationCenterMode (text of the mode). Save writes both keys, so the stored pair is always
    the state of one view.
**/
namespace ccAutoPickPivotSetting
{
	//! The auto-pick state of a 3D view: on or off, and when it moves the pivot
	/** Every pair is a state of a view. The mode is kept while the auto-pick is off.
	 **/
	struct State
	{
		//! ccGLWindowInterface::autoPickPivotAtCenter
		bool on;
		//! ccGLWindowInterface::autoPickPivotMode
		ccGLWindowInterface::AutoPickPivotMode mode;

		bool operator==(const State& other) const
		{
			return on == other.on && mode == other.mode;
		}
		bool operator!=(const State& other) const
		{
			return !(*this == other);
		}
	};

	//! The state in the settings
	/** No on/off key: on. No mode key, or an unknown text: the default mode
	    (ccGLWindowInterface::AutoPickPivotModeFromSettingText).
	**/
	CCAPPCOMMON_LIB_API State Load(const QSettings& settings);

	//! Writes a state to the settings (both keys)
	CCAPPCOMMON_LIB_API void Save(QSettings& settings, const State& state);

	//! The state of a 3D view
	CCAPPCOMMON_LIB_API State Of(const ccGLWindowInterface& win);

	//! Gives a state to a 3D view
	CCAPPCOMMON_LIB_API void Apply(ccGLWindowInterface& win, const State& state);
} // namespace ccAutoPickPivotSetting
