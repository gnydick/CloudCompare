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
#include <cc3DMouseLog.h>

// CCPluginAPI
#include <ccPersistentSettings.h>

// Qt
#include <QObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

// System
#include <memory>
#include <vector>

using cc3DMouse::BuildOptions;
using cc3DMouse::Platform;
using cc3DMouse::Setting;

Q_DECLARE_METATYPE(cc3DMouse::Platform)
Q_DECLARE_METATYPE(cc3DMouse::BuildOptions)
Q_DECLARE_METATYPE(cc3DMouse::Setting)
Q_DECLARE_METATYPE(std::vector<cc3DMouse::Setting>)

namespace
{
	const BuildOptions WindowsNavlib{/*hid*/ true, /*navlib*/ true, /*old3DxWare*/ false};
	const BuildOptions WindowsHidOnly{/*hid*/ true, /*navlib*/ false, /*old3DxWare*/ false};
	const BuildOptions WindowsOld3DxWare{/*hid*/ false, /*navlib*/ false, /*old3DxWare*/ true};
	const BuildOptions HidBuild{/*hid*/ true, /*navlib*/ false, /*old3DxWare*/ false};

	//! One row of "Back-end setting and menu": platform, build options and the expected list
	struct OfferedRow
	{
		const char*          name;
		Platform             platform;
		BuildOptions         build;
		std::vector<Setting> expected;
	};

	const std::vector<OfferedRow>& OfferedRows()
	{
		static const std::vector<OfferedRow> rows{
		    {"Windows Navlib", Platform::Windows, WindowsNavlib, {Setting::Auto, Setting::Driver, Setting::DirectHID}},
		    {"Windows HID only", Platform::Windows, WindowsHidOnly, {Setting::Auto, Setting::DirectHID}},
		    {"Windows old 3DxWare", Platform::Windows, WindowsOld3DxWare, {Setting::Driver}},
		    {"macOS", Platform::MacOS, HidBuild, {Setting::Auto, Setting::Driver, Setting::DirectHID}},
		    {"Linux", Platform::Linux, HidBuild, {Setting::DirectHID}},
		};
		return rows;
	}

	const char* Name(Setting setting)
	{
		switch (setting)
		{
		case Setting::Auto:
			return "auto";
		case Setting::Driver:
			return "driver";
		case Setting::DirectHID:
			return "hid";
		}
		return "?";
	}

	//! A test store: an INI file in a temporary folder (never the user's store)
	class TestStore
	{
	  public:
		TestStore()
		    : m_store(m_dir.filePath(QStringLiteral("test.ini")), QSettings::IniFormat)
		{
		}

		QSettings& store()
		{
			return m_store;
		}

		bool valid() const
		{
			return m_dir.isValid();
		}

	  private:
		QTemporaryDir m_dir;
		QSettings     m_store;
	};
} // namespace

class Test3DMouseSetting : public QObject
{
	Q_OBJECT

  private slots:
	void offeredSettings_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::addColumn<std::vector<Setting>>("expected");

		for (const OfferedRow& row : OfferedRows())
		{
			QTest::newRow(row.name) << row.platform << row.build << row.expected;
		}
	}

	void offeredSettings()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);
		QFETCH(std::vector<Setting>, expected);

		const std::vector<Setting> offered = cc3DMouse::OfferedSettings(platform, build);
		QVERIFY(!offered.empty());
		QVERIFY(offered == expected);
	}

	void settingTextRoundTrip()
	{
		for (Setting setting : {Setting::Auto, Setting::Driver, Setting::DirectHID})
		{
			const QString text = cc3DMouse::SettingToText(setting);
			QCOMPARE(text, QString::fromLatin1(Name(setting)));
			const std::optional<Setting> back = cc3DMouse::SettingFromText(text);
			QVERIFY(back.has_value());
			QVERIFY(*back == setting);
		}

		QVERIFY(!cc3DMouse::SettingFromText(QStringLiteral("AUTO")).has_value());
		QVERIFY(!cc3DMouse::SettingFromText(QStringLiteral(" hid")).has_value());
		QVERIFY(!cc3DMouse::SettingFromText(QString()).has_value());
	}

	void offeredValueIsItsOwnEffectiveSetting_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::addColumn<Setting>("stored");

		for (const OfferedRow& row : OfferedRows())
		{
			for (Setting setting : row.expected)
			{
				QTest::addRow("%s, %s", row.name, Name(setting)) << row.platform << row.build << setting;
			}
		}
	}

	void offeredValueIsItsOwnEffectiveSetting()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);
		QFETCH(Setting, stored);

		TestStore test;
		QVERIFY(test.valid());
		cc3DMouse::WriteSetting(test.store(), stored);
		QCOMPARE(test.store().value(ccPS::Mouse3DBackEnd()).toString(), cc3DMouse::SettingToText(stored));

		const cc3DMouse::EffectiveSetting effective = cc3DMouse::ReadEffectiveSetting(test.store(), platform, build);
		QVERIFY(effective.value() == stored);
	}

	void notOfferedValueGivesPlatformDefault_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::addColumn<QString>("storedText");
		QTest::addColumn<Setting>("expected");

		QTest::newRow("driver on Windows HID only") << Platform::Windows << WindowsHidOnly << QStringLiteral("driver") << Setting::Auto;
		QTest::newRow("auto on Linux") << Platform::Linux << HidBuild << QStringLiteral("auto") << Setting::DirectHID;
		QTest::newRow("hid on Windows old 3DxWare") << Platform::Windows << WindowsOld3DxWare << QStringLiteral("hid") << Setting::Driver;
	}

	void notOfferedValueGivesPlatformDefault()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);
		QFETCH(QString, storedText);
		QFETCH(Setting, expected);

		TestStore test;
		QVERIFY(test.valid());
		test.store().setValue(ccPS::Mouse3DBackEnd(), storedText);

		QVERIFY(cc3DMouse::ReadEffectiveSetting(test.store(), platform, build).value() == expected);
	}

	void emptyStoreAndUnknownTextGiveDefault()
	{
		for (const OfferedRow& row : OfferedRows())
		{
			const Setting platformDefault = row.expected.front();

			TestStore empty;
			QVERIFY(empty.valid());
			QVERIFY2(cc3DMouse::ReadEffectiveSetting(empty.store(), row.platform, row.build).value() == platformDefault, row.name);

			TestStore unknown;
			QVERIFY(unknown.valid());
			unknown.store().setValue(ccPS::Mouse3DBackEnd(), QStringLiteral("navlib"));
			QVERIFY2(cc3DMouse::ReadEffectiveSetting(unknown.store(), row.platform, row.build).value() == platformDefault, row.name);
		}

		// The default is Auto on Windows (HID or Navlib) and macOS, and Direct HID on Linux
		TestStore empty;
		QVERIFY(empty.valid());
		QVERIFY(cc3DMouse::ReadEffectiveSetting(empty.store(), Platform::Windows, WindowsNavlib).value() == Setting::Auto);
		QVERIFY(cc3DMouse::ReadEffectiveSetting(empty.store(), Platform::Windows, WindowsHidOnly).value() == Setting::Auto);
		QVERIFY(cc3DMouse::ReadEffectiveSetting(empty.store(), Platform::MacOS, HidBuild).value() == Setting::Auto);
		QVERIFY(cc3DMouse::ReadEffectiveSetting(empty.store(), Platform::Linux, HidBuild).value() == Setting::DirectHID);
	}

	void notOfferedValueStaysInStore()
	{
		TestStore test;
		QVERIFY(test.valid());
		cc3DMouse::WriteSetting(test.store(), Setting::Driver);

		QVERIFY(cc3DMouse::ReadEffectiveSetting(test.store(), Platform::Windows, WindowsHidOnly).value() == Setting::Auto);
		QCOMPARE(test.store().value(ccPS::Mouse3DBackEnd()).toString(), QStringLiteral("driver"));
	}

	void settingKeyHasNoGroup()
	{
		QCOMPARE(ccPS::Mouse3DBackEnd(), QStringLiteral("3DMouseBackEnd"));

		TestStore test;
		QVERIFY(test.valid());
		cc3DMouse::WriteSetting(test.store(), Setting::DirectHID);
		QCOMPARE(test.store().allKeys(), QStringList{QStringLiteral("3DMouseBackEnd")});
	}

	void logHelperHasTwoLevels()
	{
		std::vector<std::pair<cc3DMouseLog::Level, QString>> lines;
		cc3DMouseLog::SetSink([&lines](cc3DMouseLog::Level level, const QString& line)
		                      { lines.emplace_back(level, line); });

		cc3DMouseLog::Print(QStringLiteral("print line"));
		cc3DMouseLog::Warning(QStringLiteral("warning line"));

		// Put back the default sink before the checks: a failed check returns at once
		cc3DMouseLog::SetSink({});

		QCOMPARE(lines.size(), size_t(2));
		QVERIFY(lines[0].first == cc3DMouseLog::Level::Print);
		QCOMPARE(lines[0].second, QStringLiteral("print line"));
		QVERIFY(lines[1].first == cc3DMouseLog::Level::Warning);
		QCOMPARE(lines[1].second, QStringLiteral("warning line"));
	}
};

QTEST_GUILESS_MAIN(Test3DMouseSetting)
#include "Test3DMouseSetting.moc"
