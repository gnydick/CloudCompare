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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

#include "cc3DMouseBackEndSetting.h"

// Qt
#include <QString>

// System
#include <optional>

//! The 3D mouse back-end selection, the HID permit, the warning form and the status texts (no SDK, no GL)
/** All functions are pure: the platform, the build options and "driver runs" are inputs,
    so that each platform row runs in the tests on Windows.
**/
namespace cc3DMouse
{
	//! The back end that a selection names (one back end, or none)
	/** MacDriverClientThenHID is one open operation with one result (macOS, Auto).
	**/
	enum class BackEndKind
	{
		None,
		Navlib,
		HID,
		MacDriverClient,
		MacDriverClientThenHID,
		Old3DxWare
	};

	//! The reason of a "none" result (NotNone for each other result)
	enum class NoneReason
	{
		NotNone,
		Disabled,
		DriverNotRunning
	};

	struct Selection;

	//! The only maker of a HIDPermit
	/** Gives the wanted back end for the inputs (spec, "Back-end selection").
	    A permit only for the effective setting Direct HID, and for Auto in a build with no Navlib.
	    The warning flag only for a HID result while the driver runs, on Windows and macOS.
	**/
	Selection Select(Platform platform, const BuildOptions& build, bool enabled, const EffectiveSetting& setting, bool driverRuns);

	//! The right to open the HID device while the 3Dconnexion driver runs (Windows)
	/** No public constructor: only Select makes one.
	    The constructor is user-provided ("{}", not "= default"): in C++17 a class with a defaulted
	    constructor is an aggregate, and "HIDPermit{}" then compiles from any code.
	**/
	class HIDPermit
	{
		HIDPermit() {}
		friend Selection Select(Platform, const BuildOptions&, bool, const EffectiveSetting&, bool);
	};

	//! The result of Select
	struct Selection
	{
		BackEndKind              kind    = BackEndKind::None;
		NoneReason               reason  = NoneReason::Disabled;
		std::optional<HIDPermit> permit;
		bool                     warning = false;
	};

	//! The form of the double input warning
	enum class WarningForm
	{
		Nothing,
		LineOnly,
		DialogAndLine
	};

	//! What opens the back end: a user action or the start (Open), or the supervisor timer (Timer)
	enum class WarningCause
	{
		Open,
		Timer
	};

	//! The warning form for the effective setting (spec, "Direct HID dialog")
	/** Direct HID on Windows or macOS: Open gives DialogAndLine, Timer gives LineOnly.
	    Auto on Windows in a build with no Navlib: LineOnly for both causes. Each other case: Nothing.
	    The form is not Nothing exactly where Select, with the driver running, sets the warning flag.
	**/
	WarningForm WarningFormFor(Platform platform, const BuildOptions& build, const EffectiveSetting& setting, WarningCause cause);

	//! Pure part of the HID open rule: false only on Windows with the driver running and no permit
	bool HIDOpenAllowed(Platform platform, bool driverRuns, const HIDPermit* permit);

	//! The result of the open of the selected back end
	enum class OpenOutcome
	{
		Open,
		HIDOpenFailed,
		NavlibOpenFailed
	};

	//! The text of the status item: the open back end, or the reason for none (translated, context "cc3DMouse")
	/** errorCode is used only for NavlibOpenFailed.
	**/
	QString StatusText(const Selection& selection, OpenOutcome outcome, long errorCode);

	//! The double input warning line: "[3D Mouse]" and the first two sentences of the dialog text
	/** macOS keeps the line of the HID worker. Linux: empty (the design knows no driver there).
	**/
	QString DoubleInputLine(Platform platform);

	//! The text of the Direct HID dialog. Linux: empty (no dialog)
	QString DoubleInputDialogText(Platform platform);
} // namespace cc3DMouse
