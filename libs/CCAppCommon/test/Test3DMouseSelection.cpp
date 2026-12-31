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

// CCAppCommon (3D mouse core)
#include <cc3DMouseBackEndSetting.h>
#include <cc3DMouseSelection.h>

// Qt
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTest>

// System
#include <functional>
#include <type_traits>
#include <utility>
#include <vector>

// Test helpers
#include "Test3DMouseCommon.h"

using cc3DMouse::BackEndKind;
using cc3DMouse::BuildOptions;
using cc3DMouse::NoneReason;
using cc3DMouse::OpenOutcome;
using cc3DMouse::Platform;
using cc3DMouse::Selection;
using cc3DMouse::Setting;
using cc3DMouse::WarningCause;
using cc3DMouse::WarningForm;
using cc3DMouseTest::HidBuild;
using cc3DMouseTest::Name;
using cc3DMouseTest::SavedThenRead;
using cc3DMouseTest::WindowsHidOnly;
using cc3DMouseTest::WindowsNavlib;
using cc3DMouseTest::WindowsOld3DxWare;

Q_DECLARE_METATYPE(cc3DMouse::BackEndKind)
Q_DECLARE_METATYPE(cc3DMouse::NoneReason)
Q_DECLARE_METATYPE(cc3DMouse::WarningCause)
Q_DECLARE_METATYPE(cc3DMouse::WarningForm)
Q_DECLARE_METATYPE(cc3DMouse::OpenOutcome)

// A HID permit has no public constructor. C++17 makes a class with a private "= default"
// constructor an aggregate, and "HIDPermit{}" then compiles from any code: the type must not be one.
static_assert(!std::is_default_constructible_v<cc3DMouse::HIDPermit>, "only Select makes a HID permit");
static_assert(!std::is_aggregate_v<cc3DMouse::HIDPermit>, "HIDPermit{} must not compile outside Select");
// A selection with a permit comes only from Select: no aggregate and no field to copy a permit into
static_assert(!std::is_aggregate_v<cc3DMouse::Selection>, "Selection{...} must not compile outside Select");

// The bool form of the HID open rule takes only a bool: a probe would convert to "true" there (a function
// pointer, or a lambda through its function pointer). The probe has its own name, HIDOpenAllowedByProbe.
namespace
{
	template <class DriverRuns, class = void>
	struct BoolFormTakes : std::false_type
	{
	};
	template <class DriverRuns>
	struct BoolFormTakes<DriverRuns, std::void_t<decltype(cc3DMouse::HIDOpenAllowed(Platform::Windows, std::declval<DriverRuns>(), nullptr))>> : std::true_type
	{
	};

	[[maybe_unused]] bool ProbeFunction()
	{
		return false;
	}
	[[maybe_unused]] const auto ProbeLambda = []()
	{ return false; };
} // namespace
static_assert(BoolFormTakes<bool>::value, "the bool form takes a bool");
static_assert(BoolFormTakes<bool&>::value, "the bool form takes a bool variable");
static_assert(!BoolFormTakes<decltype(&ProbeFunction)>::value, "a function pointer does not convert to the bool form");
static_assert(!BoolFormTakes<decltype(ProbeLambda)>::value, "a lambda does not convert to the bool form");
static_assert(!BoolFormTakes<std::function<bool()>>::value, "a probe goes to HIDOpenAllowedByProbe");

namespace
{
	//! One row of "Back-end selection": the saved value, the inputs and the expected result
	struct SelectionRow
	{
		const char*  name;
		Platform     platform;
		BuildOptions build;
		Setting      saved;
		bool         driverRuns;
		BackEndKind  kind;
		NoneReason   reason;
		bool         permit;
		bool         warning;
	};

	// Windows: setting x driver runs x Navlib built (12 rows).
	// The two rows "driver, Navlib not built" give the result of Auto (the effective setting is Auto).
	const std::vector<SelectionRow>& WindowsRows()
	{
		static const std::vector<SelectionRow> rows{
		    {"Navlib, auto, driver", Platform::Windows, WindowsNavlib, Setting::Auto, true, BackEndKind::Navlib, NoneReason::NotNone, false, false},
		    {"Navlib, auto, no driver", Platform::Windows, WindowsNavlib, Setting::Auto, false, BackEndKind::HID, NoneReason::NotNone, false, false},
		    {"Navlib, driver, driver", Platform::Windows, WindowsNavlib, Setting::Driver, true, BackEndKind::Navlib, NoneReason::NotNone, false, false},
		    {"Navlib, driver, no driver", Platform::Windows, WindowsNavlib, Setting::Driver, false, BackEndKind::None, NoneReason::DriverNotRunning, false, false},
		    {"Navlib, hid, driver", Platform::Windows, WindowsNavlib, Setting::DirectHID, true, BackEndKind::HID, NoneReason::NotNone, true, true},
		    {"Navlib, hid, no driver", Platform::Windows, WindowsNavlib, Setting::DirectHID, false, BackEndKind::HID, NoneReason::NotNone, true, false},
		    {"HID only, auto, driver", Platform::Windows, WindowsHidOnly, Setting::Auto, true, BackEndKind::HID, NoneReason::NotNone, true, true},
		    {"HID only, auto, no driver", Platform::Windows, WindowsHidOnly, Setting::Auto, false, BackEndKind::HID, NoneReason::NotNone, true, false},
		    {"HID only, driver, driver", Platform::Windows, WindowsHidOnly, Setting::Driver, true, BackEndKind::HID, NoneReason::NotNone, true, true},
		    {"HID only, driver, no driver", Platform::Windows, WindowsHidOnly, Setting::Driver, false, BackEndKind::HID, NoneReason::NotNone, true, false},
		    {"HID only, hid, driver", Platform::Windows, WindowsHidOnly, Setting::DirectHID, true, BackEndKind::HID, NoneReason::NotNone, true, true},
		    {"HID only, hid, no driver", Platform::Windows, WindowsHidOnly, Setting::DirectHID, false, BackEndKind::HID, NoneReason::NotNone, true, false},
		};
		return rows;
	}

	// macOS: setting x driver runs (6 rows). Auto is "driver client, then HID": HID can open, so it holds a permit.
	const std::vector<SelectionRow>& MacRows()
	{
		static const std::vector<SelectionRow> rows{
		    {"macOS, auto, driver", Platform::MacOS, HidBuild, Setting::Auto, true, BackEndKind::MacDriverClientThenHID, NoneReason::NotNone, true, false},
		    {"macOS, auto, no driver", Platform::MacOS, HidBuild, Setting::Auto, false, BackEndKind::MacDriverClientThenHID, NoneReason::NotNone, true, false},
		    {"macOS, driver, driver", Platform::MacOS, HidBuild, Setting::Driver, true, BackEndKind::MacDriverClient, NoneReason::NotNone, false, false},
		    {"macOS, driver, no driver", Platform::MacOS, HidBuild, Setting::Driver, false, BackEndKind::MacDriverClient, NoneReason::NotNone, false, false},
		    {"macOS, hid, driver", Platform::MacOS, HidBuild, Setting::DirectHID, true, BackEndKind::HID, NoneReason::NotNone, true, true},
		    {"macOS, hid, no driver", Platform::MacOS, HidBuild, Setting::DirectHID, false, BackEndKind::HID, NoneReason::NotNone, true, false},
		};
		return rows;
	}

	// Linux and the old 3DxWare build: one offered value each
	const std::vector<SelectionRow>& OtherRows()
	{
		static const std::vector<SelectionRow> rows{
		    {"Linux, hid, driver", Platform::Linux, HidBuild, Setting::DirectHID, true, BackEndKind::HID, NoneReason::NotNone, true, false},
		    {"Linux, hid, no driver", Platform::Linux, HidBuild, Setting::DirectHID, false, BackEndKind::HID, NoneReason::NotNone, true, false},
		    {"old 3DxWare, driver, driver", Platform::Windows, WindowsOld3DxWare, Setting::Driver, true, BackEndKind::Old3DxWare, NoneReason::NotNone, false, false},
		    {"old 3DxWare, driver, no driver", Platform::Windows, WindowsOld3DxWare, Setting::Driver, false, BackEndKind::Old3DxWare, NoneReason::NotNone, false, false},
		};
		return rows;
	}

	std::vector<SelectionRow> AllRows()
	{
		std::vector<SelectionRow> rows = WindowsRows();
		rows.insert(rows.end(), MacRows().begin(), MacRows().end());
		rows.insert(rows.end(), OtherRows().begin(), OtherRows().end());
		return rows;
	}

	//! The result of a row, with the saved value read through a test store
	Selection SelectRow(const SelectionRow& row, bool enabled)
	{
		return cc3DMouse::Select(row.platform, row.build, enabled, SavedThenRead(row.saved, row.platform, row.build), row.driverRuns);
	}

	void AddSelectionColumns()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::addColumn<Setting>("saved");
		QTest::addColumn<bool>("driverRuns");
		QTest::addColumn<BackEndKind>("kind");
		QTest::addColumn<NoneReason>("reason");
		QTest::addColumn<bool>("permit");
		QTest::addColumn<bool>("warning");
	}

	void AddSelectionRows(const std::vector<SelectionRow>& rows)
	{
		for (const SelectionRow& row : rows)
		{
			QTest::newRow(row.name) << row.platform << row.build << row.saved << row.driverRuns
			                        << row.kind << row.reason << row.permit << row.warning;
		}
	}

	void CheckSelectionRow()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);
		QFETCH(Setting, saved);
		QFETCH(bool, driverRuns);
		QFETCH(BackEndKind, kind);
		QFETCH(NoneReason, reason);
		QFETCH(bool, permit);
		QFETCH(bool, warning);

		const Selection selection = cc3DMouse::Select(platform, build, true, SavedThenRead(saved, platform, build), driverRuns);
		QVERIFY(selection.kind() == kind);
		QVERIFY(selection.reason() == reason);
		QCOMPARE((selection.permit() != nullptr), permit);
		QCOMPARE(selection.warning(), warning);
	}

	//! The three Windows dialog sentences (the owner check before the build: "the view moves")
	const QString WindowsFirst  = QStringLiteral("The 3Dconnexion driver also sends input.");
	const QString WindowsSecond = QStringLiteral("It sends scroll-wheel steps, so the zoom is doubled.");
	const QString WindowsThird  = QStringLiteral("Stop the 3Dconnexion service, or pick \"Auto\" in the 3D mouse menu.");
} // namespace

class Test3DMouseSelection : public QObject
{
	Q_OBJECT

  private slots:
	void windowsSelection_data()
	{
		AddSelectionColumns();
		AddSelectionRows(WindowsRows());
	}

	void windowsSelection()
	{
		CheckSelectionRow();
	}

	void disabledGivesNone()
	{
		for (const SelectionRow& row : AllRows())
		{
			const Selection selection = SelectRow(row, /*enabled*/ false);
			QVERIFY2(selection.kind() == BackEndKind::None, row.name);
			QVERIFY2(selection.reason() == NoneReason::Disabled, row.name);
			QVERIFY2(!(selection.permit() != nullptr), row.name);
			QVERIFY2(!selection.warning(), row.name);
		}
	}

	void permitOnlyForDirectHIDAndAutoWithoutNavlib()
	{
		for (const SelectionRow& row : AllRows())
		{
			const cc3DMouse::EffectiveSetting effective = SavedThenRead(row.saved, row.platform, row.build);
			const bool expectPermit = effective.value() == Setting::DirectHID
			                          || (effective.value() == Setting::Auto && !row.build.navlib);
			const Selection selection = cc3DMouse::Select(row.platform, row.build, true, effective, row.driverRuns);
			QVERIFY2((selection.permit() != nullptr) == expectPermit, row.name);
		}
	}

	void warningOnlyForHIDWithDriver()
	{
		for (const SelectionRow& row : AllRows())
		{
			const Selection selection = SelectRow(row, /*enabled*/ true);
			if (selection.warning())
			{
				QVERIFY2(selection.kind() == BackEndKind::HID, row.name);
				QVERIFY2(row.driverRuns, row.name);
			}
		}
	}

	void autoWithNavlibAndNoDriverHasNoPermit()
	{
		const Selection selection = cc3DMouse::Select(Platform::Windows, WindowsNavlib, true, SavedThenRead(Setting::Auto, Platform::Windows, WindowsNavlib), false);
		QVERIFY(selection.kind() == BackEndKind::HID);
		QVERIFY(!(selection.permit() != nullptr));
		QVERIFY(!selection.warning());
	}

	void noneWithEnableOnHoldsReason()
	{
		for (const SelectionRow& row : AllRows())
		{
			const Selection selection = SelectRow(row, /*enabled*/ true);
			if (selection.kind() == BackEndKind::None)
			{
				QVERIFY2(selection.reason() != NoneReason::NotNone, row.name);
				QVERIFY2(selection.reason() != NoneReason::Disabled, row.name);
			}
			else
			{
				QVERIFY2(selection.reason() == NoneReason::NotNone, row.name);
			}
		}
	}

	void macSelection_data()
	{
		AddSelectionColumns();
		AddSelectionRows(MacRows());
	}

	void macSelection()
	{
		CheckSelectionRow();
	}

	void linuxSelection()
	{
		for (bool driverRuns : {true, false})
		{
			const Selection selection = cc3DMouse::Select(Platform::Linux, HidBuild, true, SavedThenRead(Setting::DirectHID, Platform::Linux, HidBuild), driverRuns);
			QVERIFY(selection.kind() == BackEndKind::HID);
			QVERIFY(!selection.warning());
		}
	}

	void old3DxWareSelection()
	{
		for (bool driverRuns : {true, false})
		{
			const Selection selection = cc3DMouse::Select(Platform::Windows, WindowsOld3DxWare, true, SavedThenRead(Setting::Driver, Platform::Windows, WindowsOld3DxWare), driverRuns);
			QVERIFY(selection.kind() == BackEndKind::Old3DxWare);
			QVERIFY(!(selection.permit() != nullptr));
			QVERIFY(!selection.warning());
		}
	}

	void warningForm_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::addColumn<Setting>("saved");
		QTest::addColumn<WarningCause>("cause");
		QTest::addColumn<WarningForm>("expected");

		struct Row
		{
			const char*  name;
			Platform     platform;
			BuildOptions build;
			Setting      saved;
			WarningForm  open;
			WarningForm  timer;
		};
		const std::vector<Row> rows{
		    {"Windows Navlib, hid", Platform::Windows, WindowsNavlib, Setting::DirectHID, WarningForm::DialogAndLine, WarningForm::LineOnly},
		    {"Windows HID only, hid", Platform::Windows, WindowsHidOnly, Setting::DirectHID, WarningForm::DialogAndLine, WarningForm::LineOnly},
		    {"macOS, hid", Platform::MacOS, HidBuild, Setting::DirectHID, WarningForm::DialogAndLine, WarningForm::LineOnly},
		    {"Windows HID only, auto", Platform::Windows, WindowsHidOnly, Setting::Auto, WarningForm::LineOnly, WarningForm::LineOnly},
		    {"Windows Navlib, auto", Platform::Windows, WindowsNavlib, Setting::Auto, WarningForm::Nothing, WarningForm::Nothing},
		    {"Windows Navlib, driver", Platform::Windows, WindowsNavlib, Setting::Driver, WarningForm::Nothing, WarningForm::Nothing},
		    {"macOS, auto", Platform::MacOS, HidBuild, Setting::Auto, WarningForm::Nothing, WarningForm::Nothing},
		    {"macOS, driver", Platform::MacOS, HidBuild, Setting::Driver, WarningForm::Nothing, WarningForm::Nothing},
		    {"Linux, hid", Platform::Linux, HidBuild, Setting::DirectHID, WarningForm::Nothing, WarningForm::Nothing},
		    {"old 3DxWare, driver", Platform::Windows, WindowsOld3DxWare, Setting::Driver, WarningForm::Nothing, WarningForm::Nothing},
		};
		for (const Row& row : rows)
		{
			QTest::addRow("%s, open", row.name) << row.platform << row.build << row.saved << WarningCause::Open << row.open;
			QTest::addRow("%s, timer", row.name) << row.platform << row.build << row.saved << WarningCause::Timer << row.timer;
		}
	}

	void warningForm()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);
		QFETCH(Setting, saved);
		QFETCH(WarningCause, cause);
		QFETCH(WarningForm, expected);

		QVERIFY(cc3DMouse::WarningFormFor(platform, build, SavedThenRead(saved, platform, build), cause) == expected);
	}

	void warningFormOnlyWhenSelectionWarns()
	{
		// A warning form other than "nothing" exists only where the selection with the driver running sets the warning flag
		for (const SelectionRow& row : AllRows())
		{
			const cc3DMouse::EffectiveSetting effective = SavedThenRead(row.saved, row.platform, row.build);
			const bool warns = cc3DMouse::Select(row.platform, row.build, true, effective, /*driverRuns*/ true).warning();
			for (WarningCause cause : {WarningCause::Open, WarningCause::Timer})
			{
				const bool hasForm = cc3DMouse::WarningFormFor(row.platform, row.build, effective, cause) != WarningForm::Nothing;
				QVERIFY2(hasForm == warns, row.name);
			}
		}
	}

	void hidOpenAllowed_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<bool>("driverRuns");
		QTest::addColumn<bool>("withPermit");
		QTest::addColumn<bool>("expected");

		QTest::newRow("Windows, driver, no permit") << Platform::Windows << true << false << false;
		QTest::newRow("Windows, driver, permit") << Platform::Windows << true << true << true;
		QTest::newRow("Windows, no driver, no permit") << Platform::Windows << false << false << true;
		QTest::newRow("Windows, no driver, permit") << Platform::Windows << false << true << true;
		QTest::newRow("macOS, driver, no permit") << Platform::MacOS << true << false << true;
		QTest::newRow("macOS, no driver, no permit") << Platform::MacOS << false << false << true;
		QTest::newRow("Linux, driver, no permit") << Platform::Linux << true << false << true;
		QTest::newRow("Linux, no driver, no permit") << Platform::Linux << false << false << true;
	}

	void hidOpenAllowed()
	{
		QFETCH(Platform, platform);
		QFETCH(bool, driverRuns);
		QFETCH(bool, withPermit);
		QFETCH(bool, expected);

		// The only source of a permit: a selection for Direct HID
		const Selection withHid = cc3DMouse::Select(Platform::Windows, WindowsNavlib, true, SavedThenRead(Setting::DirectHID, Platform::Windows, WindowsNavlib), true);
		QVERIFY(withHid.permit() != nullptr);
		const cc3DMouse::HIDPermit* permit = withPermit ? withHid.permit() : nullptr;

		QCOMPARE(cc3DMouse::HIDOpenAllowed(platform, driverRuns, permit), expected);

		// The probe form gives the same answer, and asks the probe only on Windows without a permit
		int  probes = 0;
		auto probe  = [&probes, driverRuns]()
		{
			++probes;
			return driverRuns;
		};
		QCOMPARE(cc3DMouse::HIDOpenAllowedByProbe(platform, probe, permit), expected);
		QCOMPARE(probes, (platform == Platform::Windows && permit == nullptr) ? 1 : 0);
	}

	void statusTextNamesBackEndOrReason_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::addColumn<bool>("enabled");
		QTest::addColumn<Setting>("saved");
		QTest::addColumn<bool>("driverRuns");
		QTest::addColumn<OpenOutcome>("outcome");
		QTest::addColumn<QString>("expected");

		QTest::newRow("Navlib open") << Platform::Windows << WindowsNavlib << true << Setting::Auto << true << OpenOutcome::Open
		                             << QStringLiteral("Active: 3Dconnexion driver (Navlib)");
		QTest::newRow("HID open") << Platform::Windows << WindowsNavlib << true << Setting::Auto << false << OpenOutcome::Open
		                          << QStringLiteral("Active: Direct HID");
		QTest::newRow("HID open, warning") << Platform::Windows << WindowsNavlib << true << Setting::DirectHID << true << OpenOutcome::Open
		                                   << QStringLiteral("Active: Direct HID. The 3Dconnexion driver also runs: it sends scroll-wheel steps, so the zoom is doubled");
		QTest::newRow("HID open, warning, Auto without Navlib") << Platform::Windows << WindowsHidOnly << true << Setting::Auto << true << OpenOutcome::Open
		                                                        << QStringLiteral("Active: Direct HID. The 3Dconnexion driver also runs: it sends scroll-wheel steps, so the zoom is doubled");
		QTest::newRow("macOS HID open, warning") << Platform::MacOS << HidBuild << true << Setting::DirectHID << true << OpenOutcome::Open
		                                         << QStringLiteral("Active: Direct HID. The 3Dconnexion driver helper runs: it can hold the device");
		QTest::newRow("macOS HID open") << Platform::MacOS << HidBuild << true << Setting::DirectHID << false << OpenOutcome::Open
		                                << QStringLiteral("Active: Direct HID");
		QTest::newRow("macOS driver client") << Platform::MacOS << HidBuild << true << Setting::Driver << false << OpenOutcome::Open
		                                     << QStringLiteral("Active: 3Dconnexion driver");
		QTest::newRow("macOS driver client failed") << Platform::MacOS << HidBuild << true << Setting::Driver << false << OpenOutcome::DriverClientFailed
		                                            << QStringLiteral("Inactive: no connection to the 3Dconnexion driver");
		QTest::newRow("macOS Auto, driver client") << Platform::MacOS << HidBuild << true << Setting::Auto << false << OpenOutcome::Open
		                                           << QStringLiteral("Active: 3Dconnexion driver");
		QTest::newRow("macOS Auto, HID after the client failed") << Platform::MacOS << HidBuild << true << Setting::Auto << false << OpenOutcome::HIDOpenedAfterClientFailed
		                                                         << QStringLiteral("Active: Direct HID");
		QTest::newRow("macOS Auto, client and HID failed") << Platform::MacOS << HidBuild << true << Setting::Auto << false << OpenOutcome::HIDOpenFailed
		                                                   << QStringLiteral("Inactive: no 3D mouse found (HID)");
		QTest::newRow("old 3DxWare") << Platform::Windows << WindowsOld3DxWare << true << Setting::Driver << true << OpenOutcome::Open
		                             << QStringLiteral("Active: 3Dconnexion driver (3DxWare)");
		QTest::newRow("disabled") << Platform::Windows << WindowsNavlib << false << Setting::Auto << true << OpenOutcome::Open
		                          << QStringLiteral("Inactive: disabled");
		QTest::newRow("driver not running") << Platform::Windows << WindowsNavlib << true << Setting::Driver << false << OpenOutcome::Open
		                                    << QStringLiteral("Inactive: the 3Dconnexion driver does not run");
		QTest::newRow("HID open failed") << Platform::Windows << WindowsNavlib << true << Setting::DirectHID << false << OpenOutcome::HIDOpenFailed
		                                 << QStringLiteral("Inactive: no 3D mouse found (HID)");
		QTest::newRow("Navlib open failed") << Platform::Windows << WindowsNavlib << true << Setting::Auto << true << OpenOutcome::NavlibOpenFailed
		                                    << QStringLiteral("Inactive: no Navlib connection (error 42)");
	}

	void statusTextNamesBackEndOrReason()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);
		QFETCH(bool, enabled);
		QFETCH(Setting, saved);
		QFETCH(bool, driverRuns);
		QFETCH(OpenOutcome, outcome);
		QFETCH(QString, expected);

		const Selection selection = cc3DMouse::Select(platform, build, enabled, SavedThenRead(saved, platform, build), driverRuns);
		const QString   text      = cc3DMouse::StatusText(selection, outcome, 42);
		QCOMPARE(text, expected);

		if (selection.kind() == BackEndKind::Navlib && outcome == OpenOutcome::Open)
		{
			QVERIFY(text.contains(QStringLiteral("Navlib")));
		}
		if (selection.kind() == BackEndKind::HID || outcome == OpenOutcome::HIDOpenedAfterClientFailed)
		{
			QVERIFY(text.contains(QStringLiteral("HID")));
		}
	}

	void selectionHoldsPlatform()
	{
		for (const SelectionRow& row : AllRows())
		{
			QVERIFY2(SelectRow(row, true).platform() == row.platform, row.name);
			QVERIFY2(SelectRow(row, false).platform() == row.platform, row.name);
		}
	}

	void defaultSelectionIsNoneWithNoPermit()
	{
		const Selection selection;
		QVERIFY(selection.kind() == BackEndKind::None);
		QVERIFY(selection.reason() == NoneReason::Disabled);
		QVERIFY(selection.permit() == nullptr);
		QVERIFY(!selection.warning());
	}

	//! The name of the process of the macOS driver helper, as the system gives it: a small 'c' in "connexion"
	//! (the probe compares the name exactly: with another letter case, it never finds the helper)
	void macHelperProcessName()
	{
		QCOMPARE(QString::fromLatin1(cc3DMouse::MacHelperProcessName), QStringLiteral("3DconnexionHelper"));
	}

	//! The warning of the HID reader when no report comes: it names the driver; on request (each platform but Windows)
	//! it also names the helper application, with the name of its process (MacHelperProcessName)
	void noHIDReportsTexts()
	{
		const QString windowsText = QStringLiteral("No HID reports received yet. "
		                                           "If you have moved the cap and nothing happens, "
		                                           "you may want to try stopping the 3DConnexion driver "
		                                           "as it can intercept the device and prevent the HID "
		                                           "path from seeing reports.");
		const QString helperText  = QStringLiteral("No HID reports received yet. "
		                                           "If you have moved the cap and nothing happens, "
		                                           "you may want to try stopping the 3DConnexion driver "
		                                           "(3DconnexionHelper application) "
		                                           "as it can intercept the device and prevent the HID "
		                                           "path from seeing reports.");
		QCOMPARE(cc3DMouse::NoHIDReportsText(false), windowsText);
		QCOMPARE(cc3DMouse::NoHIDReportsText(true), helperText);
		// the name is the one of the probe
		QVERIFY(helperText.contains(QLatin1String(cc3DMouse::MacHelperProcessName)));
	}

	void doubleInputTexts()
	{
		// Windows: the dialog has three sentences
		QCOMPARE(cc3DMouse::DoubleInputDialogText(Platform::Windows), QStringList({WindowsFirst, WindowsSecond, WindowsThird}).join(' '));

		// macOS: the dialog names the helper
		QCOMPARE(cc3DMouse::DoubleInputDialogText(Platform::MacOS),
		         QStringLiteral("The 3Dconnexion driver helper can hold the device. The cap can then move nothing. "
		                        "Quit 3DconnexionHelper, or pick \"Auto\" in the 3D mouse menu."));

		// Linux: the design knows no driver there (the warning form is always "nothing")
		QVERIFY(cc3DMouse::DoubleInputDialogText(Platform::Linux).isEmpty());
	}

	//! macOS Auto: the client failed, HID opened, the helper runs. Select sets no warning flag there,
	//! so the open writes today's helper line (spec, "macOS and Linux have no refusal, as before. Their warning stays")
	void helperLineAfterFallback_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BackEndKind>("wanted");
		QTest::addColumn<BackEndKind>("opened");
		QTest::addColumn<bool>("driverRuns");
		QTest::addColumn<bool>("line");

		QTest::newRow("mac fallback, helper runs") << Platform::MacOS << BackEndKind::MacDriverClientThenHID << BackEndKind::HID << true << true;
		QTest::newRow("mac fallback, no helper") << Platform::MacOS << BackEndKind::MacDriverClientThenHID << BackEndKind::HID << false << false;
		QTest::newRow("mac client opened") << Platform::MacOS << BackEndKind::MacDriverClientThenHID << BackEndKind::MacDriverClient << true << false;
		QTest::newRow("mac nothing opened") << Platform::MacOS << BackEndKind::MacDriverClientThenHID << BackEndKind::None << true << false;
		// Direct HID: the warning flag of Select gives the status line; no second line
		QTest::newRow("mac direct HID") << Platform::MacOS << BackEndKind::HID << BackEndKind::HID << true << false;
		QTest::newRow("windows HID") << Platform::Windows << BackEndKind::HID << BackEndKind::HID << true << false;
		QTest::newRow("linux HID") << Platform::Linux << BackEndKind::HID << BackEndKind::HID << true << false;
	}

	void helperLineAfterFallback()
	{
		QFETCH(Platform, platform);
		QFETCH(BackEndKind, wanted);
		QFETCH(BackEndKind, opened);
		QFETCH(bool, driverRuns);
		QFETCH(bool, line);
		QCOMPARE(cc3DMouse::HelperLineAfterFallback(platform, wanted, opened, driverRuns), line);
	}

	void helperLineText()
	{
		// today's line (Mouse3DInput_hid.cpp before #53 Task 10)
		QCOMPARE(cc3DMouse::HelperRunsText(),
		         QStringLiteral("3DconnexionHelper application is running and may intercept the device. "
		                        "If so, quit it (System Settings -> General -> Login Items / Background) to use the HID path."));
	}
};

QTEST_GUILESS_MAIN(Test3DMouseSelection)
#include "Test3DMouseSelection.moc"
