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
#include <functional>
#include <optional>
#include <type_traits>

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

	class Selection;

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
	/** Private fields: only Select makes a result with a back end, a permit or a warning,
	    so a permit cannot be copied into a result that Select did not give.
	    The default value is "none, disabled", with no permit (the state before the first selection).
	**/
	class Selection
	{
	  public:
		Selection() {}

		//! The platform of the selection (the status text and the warning texts depend on it)
		Platform platform() const
		{
			return m_platform;
		}

		BackEndKind kind() const
		{
			return m_kind;
		}

		NoneReason reason() const
		{
			return m_reason;
		}

		//! The HID permit, or nullptr (the input of HIDOpenAllowed and of the HID open)
		const HIDPermit* permit() const
		{
			return m_permit ? &*m_permit : nullptr;
		}

		bool warning() const
		{
			return m_warning;
		}

	  private:
		friend Selection Select(Platform, const BuildOptions&, bool, const EffectiveSetting&, bool);

		Platform                 m_platform = Platform::Windows;
		BackEndKind              m_kind     = BackEndKind::None;
		NoneReason               m_reason   = NoneReason::Disabled;
		std::optional<HIDPermit> m_permit;
		bool                     m_warning = false;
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

	//! The bool form takes only a bool: a probe (a function pointer, a lambda) would convert to "true" here
	/** A call with any other type does not compile. A probe goes to HIDOpenAllowedByProbe.
	**/
	template <class DriverRuns, class = std::enable_if_t<!std::is_same_v<std::decay_t<DriverRuns>, bool>>>
	bool HIDOpenAllowed(Platform platform, DriverRuns&& driverRuns, const HIDPermit* permit) = delete;

	//! The same rule, with the probe as input: it asks driverRuns only where the answer depends on it
	/** Windows with no permit only (the HID open: a permit, or macOS and Linux, start no probe).
	    The one home of the rule: the bool form calls this form.
	**/
	bool HIDOpenAllowedByProbe(Platform platform, const std::function<bool()>& driverRuns, const HIDPermit* permit);

	//! The result of the open of the selected back end
	enum class OpenOutcome
	{
		Open,                       //!< the selected back end opened (macOS Auto: the driver client)
		HIDOpenFailed,              //!< no HID device opened (macOS Auto: the client failed, then HID failed)
		NavlibOpenFailed,           //!< no Navlib session (the error code is the NlCreate result)
		HIDOpenedAfterClientFailed, //!< macOS Auto: the driver client failed, then HID opened
		DriverClientFailed          //!< macOS "3Dconnexion driver": the driver client registration failed
	};

	//! The text of the status item: the open back end, or the reason for none (translated, context "cc3DMouse")
	/** The warning wording depends on selection.platform(). errorCode is used only for NavlibOpenFailed.
	**/
	QString StatusText(const Selection& selection, OpenOutcome outcome, long errorCode);

	//! The text of the Direct HID dialog. Linux: empty (no dialog)
	QString DoubleInputDialogText(Platform platform);

	//! True only for the macOS Auto fallback: the client failed, HID opened, and the helper runs
	/** Select sets no warning flag for MacDriverClientThenHID, so the status line does not warn there:
	    the open writes HelperRunsText as its one warning line (spec, "Their warning stays").
	    Each other case: the status line is the only warning, or there is none.
	**/
	bool HelperLineAfterFallback(Platform platform, BackEndKind wanted, BackEndKind opened, bool driverRuns);

	//! The exact name of the process of the macOS driver helper (letter case counts: the probe compares it exactly)
	/** The one place of the name: the driver probe (pgrep -x), the Direct HID dialog, the helper line and the
	    warning of the HID reader (NoHIDReportsText) read it.
	**/
	inline constexpr char MacHelperProcessName[] = "3DconnexionHelper";

	//! The macOS helper line (today's text)
	QString HelperRunsText();

	//! The warning of the HID reader when no report comes (not translated, as before)
	/** It names the driver. 'namesHelper': it also names the helper application, with MacHelperProcessName
	    (the HID reader asks for it on each platform but Windows).
	**/
	QString NoHIDReportsText(bool namesHelper);
} // namespace cc3DMouse
