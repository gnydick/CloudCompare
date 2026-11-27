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

#include "cc3DMouseSelection.h"

// Qt
#include <QCoreApplication>
#include <QStringList>

// System
#include <type_traits>

namespace cc3DMouse
{
	static_assert(!std::is_default_constructible_v<HIDPermit>, "only Select makes a HID permit");
	static_assert(!std::is_aggregate_v<HIDPermit>, "HIDPermit{} must not compile outside Select");

	namespace
	{
		//! The selection with "Enable" on, before the permit object exists
		struct Wanted
		{
			BackEndKind kind   = BackEndKind::None;
			NoneReason  reason = NoneReason::NotNone;
			bool        permit = false;
			bool        warning = false;
		};

		//! The back end of the rows of "Back-end selection"
		/** The build dispatch follows OfferedSettings: Navlib first, then old 3DxWare, then HID.
		    A value that the build does not offer reaches this function only with a setting that was read
		    for other build options. Each such case gives a result that opens no back end the build lacks.
		**/
		BackEndKind WantedKind(Platform platform, const BuildOptions& build, Setting setting, bool driverRuns, NoneReason& reason)
		{
			reason = NoneReason::NotNone;
			switch (platform)
			{
			case Platform::Linux:
				return BackEndKind::HID;

			case Platform::MacOS:
				switch (setting)
				{
				case Setting::Auto:
					// Today's rule: the driver client; HID when the client registration fails
					return BackEndKind::MacDriverClientThenHID;
				case Setting::Driver:
					return BackEndKind::MacDriverClient;
				case Setting::DirectHID:
					return BackEndKind::HID;
				}
				break;

			case Platform::Windows:
				if (build.navlib)
				{
					switch (setting)
					{
					case Setting::Auto:
						return driverRuns ? BackEndKind::Navlib : BackEndKind::HID;
					case Setting::Driver:
						if (driverRuns)
						{
							return BackEndKind::Navlib;
						}
						reason = NoneReason::DriverNotRunning;
						return BackEndKind::None;
					case Setting::DirectHID:
						return BackEndKind::HID;
					}
					break;
				}
				if (build.old3DxWare)
				{
					// The build has one back end
					return BackEndKind::Old3DxWare;
				}
				// HID built, Navlib not built: Navlib is never detected, Auto opens HID
				return BackEndKind::HID;
			}

			// Not reached: each switch above has a case for each value (MSVC warns on a missing return)
			reason = NoneReason::Disabled;
			return BackEndKind::None;
		}

		//! The one place of the permit, warning and kind rules (Select and WarningFormFor both read it)
		Wanted WantedFor(Platform platform, const BuildOptions& build, Setting setting, bool driverRuns)
		{
			Wanted wanted;
			wanted.kind = WantedKind(platform, build, setting, driverRuns, wanted.reason);

			const bool hidCanOpen = (wanted.kind == BackEndKind::HID || wanted.kind == BackEndKind::MacDriverClientThenHID);
			// The two permit cases of the spec: Direct HID, and Auto in a build with no Navlib
			wanted.permit = hidCanOpen && (setting == Setting::DirectHID || (setting == Setting::Auto && !build.navlib));
			// Linux: the design knows no driver there
			wanted.warning = (wanted.kind == BackEndKind::HID && driverRuns && platform != Platform::Linux);
			return wanted;
		}

		QString Tr(const char* text)
		{
			return QCoreApplication::translate("cc3DMouse", text);
		}

		//! The sentences of the double input dialog. Linux: none
		QStringList DialogSentences(Platform platform)
		{
			switch (platform)
			{
			case Platform::Windows:
				// The owner check before the build: with the 3D mouse off, the driver moves the view
				// with coarse scroll-wheel steps; with HID open, only the zoom is doubled (#53).
				return {Tr("The 3Dconnexion driver also sends input."),
				        Tr("It sends scroll-wheel steps, so the zoom is doubled."),
				        Tr("Stop the 3Dconnexion service, or pick \"Auto\" in the 3D mouse menu.")};
			case Platform::MacOS:
				return {Tr("The 3Dconnexion driver helper can hold the device."),
				        Tr("The cap can then move nothing."),
				        Tr("Quit 3DConnexionHelper, or pick \"Auto\" in the 3D mouse menu.")};
			case Platform::Linux:
				return {};
			}
			return {};
		}

		const QString LinePrefix = QStringLiteral("[3D Mouse] ");
	} // namespace

	Selection Select(Platform platform, const BuildOptions& build, bool enabled, const EffectiveSetting& setting, bool driverRuns)
	{
		Selection selection;
		if (!enabled)
		{
			selection.kind   = BackEndKind::None;
			selection.reason = NoneReason::Disabled;
			return selection;
		}

		const Wanted wanted = WantedFor(platform, build, setting.value(), driverRuns);
		selection.kind      = wanted.kind;
		selection.reason    = wanted.reason;
		selection.warning   = wanted.warning;
		if (wanted.permit)
		{
			selection.permit = HIDPermit();
		}
		return selection;
	}

	WarningForm WarningFormFor(Platform platform, const BuildOptions& build, const EffectiveSetting& setting, WarningCause cause)
	{
		// A warning exists exactly where the selection, with the driver running, sets the warning flag
		if (!WantedFor(platform, build, setting.value(), /*driverRuns*/ true).warning)
		{
			return WarningForm::Nothing;
		}

		// The dialog is about a pick: only Direct HID, and never from the timer
		if (setting.value() == Setting::DirectHID)
		{
			switch (cause)
			{
			case WarningCause::Open:
				return WarningForm::DialogAndLine;
			case WarningCause::Timer:
				return WarningForm::LineOnly;
			}
		}
		return WarningForm::LineOnly;
	}

	bool HIDOpenAllowed(Platform platform, bool driverRuns, const HIDPermit* permit)
	{
		return !(platform == Platform::Windows && driverRuns && permit == nullptr);
	}

	QString StatusText(const Selection& selection, OpenOutcome outcome, long errorCode)
	{
		switch (outcome)
		{
		case OpenOutcome::HIDOpenFailed:
			return Tr("Inactive: no 3D mouse found (HID)");
		case OpenOutcome::NavlibOpenFailed:
			return Tr("Inactive: no Navlib connection (error %1)").arg(errorCode);
		case OpenOutcome::Open:
			break;
		}

		switch (selection.kind)
		{
		case BackEndKind::None:
			switch (selection.reason)
			{
			case NoneReason::DriverNotRunning:
				return Tr("Inactive: the 3Dconnexion driver does not run");
			case NoneReason::Disabled:
			case NoneReason::NotNone: // Select never gives None with NotNone
				return Tr("Inactive: disabled");
			}
			break;
		case BackEndKind::Navlib:
			return Tr("Active: 3Dconnexion driver (Navlib)");
		case BackEndKind::HID:
			return selection.warning ? Tr("Active: Direct HID. The 3Dconnexion driver also runs: each move can arrive twice")
			                         : Tr("Active: Direct HID");
		case BackEndKind::MacDriverClient:
			return Tr("Active: 3Dconnexion driver");
		case BackEndKind::MacDriverClientThenHID:
			// Open question (#53, Task 5 report): the result does not say which of the two opened.
			// This text names the driver client, the first one that the open tries.
			return Tr("Active: 3Dconnexion driver");
		case BackEndKind::Old3DxWare:
			return Tr("Active: 3Dconnexion driver (3DxWare)");
		}

		// Not reached: each switch above has a case for each value (MSVC warns on a missing return)
		return Tr("Inactive: disabled");
	}

	QString DoubleInputLine(Platform platform)
	{
		switch (platform)
		{
		case Platform::Windows:
		{
			const QStringList sentences = DialogSentences(platform);
			return LinePrefix + sentences.mid(0, 2).join(' ');
		}
		case Platform::MacOS:
			// Today's line of the HID worker (Mouse3DInput_hid.cpp)
			return LinePrefix + Tr("3DConnexionHelper application is running and may "
			                       "intercept the device. If so, quit it (System Settings -> "
			                       "General -> Login Items / Background) to use the HID path.");
		case Platform::Linux:
			return {};
		}
		return {};
	}

	QString DoubleInputDialogText(Platform platform)
	{
		return DialogSentences(platform).join(' ');
	}
} // namespace cc3DMouse
