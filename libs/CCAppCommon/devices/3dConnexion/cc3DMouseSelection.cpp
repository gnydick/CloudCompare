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
	static_assert(!std::is_aggregate_v<Selection>, "Selection{...} must not compile outside Select");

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

		//! The translation of a source text that QT_TRANSLATE_NOOP("cc3DMouse", ...) marks for lupdate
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
				return {Tr(QT_TRANSLATE_NOOP("cc3DMouse", "The 3Dconnexion driver also sends input.")),
				        Tr(QT_TRANSLATE_NOOP("cc3DMouse", "It sends scroll-wheel steps, so the zoom is doubled.")),
				        Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Stop the 3Dconnexion service, or pick \"Auto\" in the 3D mouse menu."))};
			case Platform::MacOS:
				return {Tr(QT_TRANSLATE_NOOP("cc3DMouse", "The 3Dconnexion driver helper can hold the device.")),
				        Tr(QT_TRANSLATE_NOOP("cc3DMouse", "The cap can then move nothing.")),
				        Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Quit %1, or pick \"Auto\" in the 3D mouse menu.")).arg(QLatin1String(MacHelperProcessName))};
			case Platform::Linux:
				return {};
			}
			return {};
		}
	} // namespace

	Selection Select(Platform platform, const BuildOptions& build, bool enabled, const EffectiveSetting& setting, bool driverRuns)
	{
		Selection selection;
		selection.m_platform = platform;
		if (!enabled)
		{
			selection.m_kind   = BackEndKind::None;
			selection.m_reason = NoneReason::Disabled;
			return selection;
		}

		const Wanted wanted = WantedFor(platform, build, setting.value(), driverRuns);
		selection.m_kind    = wanted.kind;
		selection.m_reason  = wanted.reason;
		selection.m_warning = wanted.warning;
		if (wanted.permit)
		{
			selection.m_permit = HIDPermit();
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
		return HIDOpenAllowedByProbe(
		    platform, [driverRuns]()
		    { return driverRuns; },
		    permit);
	}

	bool HIDOpenAllowedByProbe(Platform platform, const std::function<bool()>& driverRuns, const HIDPermit* permit)
	{
		// The order of the terms: the probe runs last, and only when the first two hold
		return !(platform == Platform::Windows && permit == nullptr && driverRuns && driverRuns());
	}

	QString StatusText(const Selection& selection, OpenOutcome outcome, long errorCode)
	{
		switch (outcome)
		{
		case OpenOutcome::HIDOpenFailed:
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Inactive: no 3D mouse found (HID)"));
		case OpenOutcome::NavlibOpenFailed:
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Inactive: no Navlib connection (error %1)")).arg(errorCode);
		case OpenOutcome::DriverClientFailed:
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Inactive: no connection to the 3Dconnexion driver"));
		case OpenOutcome::HIDOpenedAfterClientFailed:
			// macOS Auto: HID is the open back end (Auto sets no warning flag)
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: Direct HID"));
		case OpenOutcome::Open:
			break;
		}

		switch (selection.kind())
		{
		case BackEndKind::None:
			switch (selection.reason())
			{
			case NoneReason::DriverNotRunning:
				return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Inactive: the 3Dconnexion driver does not run"));
			case NoneReason::Disabled:
			case NoneReason::NotNone: // Select never gives None with NotNone
				return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Inactive: disabled"));
			}
			break;
		case BackEndKind::Navlib:
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: 3Dconnexion driver (Navlib)"));
		case BackEndKind::HID:
			if (!selection.warning())
			{
				return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: Direct HID"));
			}
			switch (selection.platform())
			{
			case Platform::Windows:
				return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: Direct HID. The 3Dconnexion driver also runs: it sends scroll-wheel steps, so the zoom is doubled"));
			case Platform::MacOS:
				return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: Direct HID. The 3Dconnexion driver helper runs: it can hold the device"));
			case Platform::Linux: // Select never sets the warning flag on Linux
				return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: Direct HID"));
			}
			break;
		case BackEndKind::MacDriverClient:
		case BackEndKind::MacDriverClientThenHID: // "Open": the driver client opened
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: 3Dconnexion driver"));
		case BackEndKind::Old3DxWare:
			return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Active: 3Dconnexion driver (3DxWare)"));
		}

		// Not reached: each switch above has a case for each value (MSVC warns on a missing return)
		return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "Inactive: disabled"));
	}

	QString DoubleInputDialogText(Platform platform)
	{
		return DialogSentences(platform).join(' ');
	}

	bool HelperLineAfterFallback(Platform platform, BackEndKind wanted, BackEndKind opened, bool driverRuns)
	{
		return platform == Platform::MacOS && wanted == BackEndKind::MacDriverClientThenHID && opened == BackEndKind::HID && driverRuns;
	}

	QString HelperRunsText()
	{
		return Tr(QT_TRANSLATE_NOOP("cc3DMouse", "%1 application is running and may intercept the device. "
		                                         "If so, quit it (System Settings -> General -> Login Items / Background) to use the HID path."))
		    .arg(QLatin1String(MacHelperProcessName));
	}

	QString NoHIDReportsText(bool namesHelper)
	{
		const QString helper = namesHelper ? QStringLiteral("(%1 application) ").arg(QLatin1String(MacHelperProcessName)) : QString();
		return QStringLiteral("No HID reports received yet. "
		                      "If you have moved the cap and nothing happens, "
		                      "you may want to try stopping the 3DConnexion driver "
		                      "%1"
		                      "as it can intercept the device and prevent the HID "
		                      "path from seeing reports.")
		    .arg(helper);
	}
} // namespace cc3DMouse
