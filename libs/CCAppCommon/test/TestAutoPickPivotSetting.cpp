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

// The auto-pick state of a 3D view in the persistent settings (#236): the keys of the application, the values
// that former versions stored, and the state of a view (the view is not shown: no GL context)

#include <ccAutoPickPivotSetting.h>

// CCPluginAPI
#include <ccPersistentSettings.h>

// qCC_glWindow
#include <ccGLWindow.h>

// Qt
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>

// system
#include <memory>

namespace
{
	using Mode  = ccGLWindowInterface::AutoPickPivotMode;
	using State = ccAutoPickPivotSetting::State;

	//! The keys in the store of the users, as text: a change of a key loses the choice of the users
	const QString OnKey   = "AutoPickRotationCenter";
	const QString ModeKey = "AutoPickRotationCenterMode";

	//! Every state of a view
	const State AllStates[] = {{true, Mode::OnlyOnObject}, {true, Mode::Always}, {false, Mode::OnlyOnObject}, {false, Mode::Always}};

	QString StateText(const State& state)
	{
		return QString("%1 / %2").arg(state.on ? "on" : "off", ccGLWindowInterface::AutoPickPivotModeSettingText(state.mode));
	}

	//! The settings that the test and the view write (QSettings) go to 'dir', not to the store of the user
	bool IsolateSettings(const QTemporaryDir& dir)
	{
		if (!dir.isValid())
		{
			return false;
		}
		QCoreApplication::setOrganizationName("CCTestAutoPickPivotSetting");
		QCoreApplication::setApplicationName("TestAutoPickPivotSetting");
		QSettings::setDefaultFormat(QSettings::IniFormat);
		QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
		return QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(dir.path()));
	}

	//! A 3D view that is never shown
	std::unique_ptr<ccGLWindow> NewView()
	{
		QSurfaceFormat format = QSurfaceFormat::defaultFormat();
		return std::make_unique<ccGLWindow>(&format, nullptr, true);
	}
} // namespace

class TestAutoPickPivotSetting : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir m_settingsDir;

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir));
	}

	void init()
	{
		QSettings settings;
		settings.clear();
	}

	//! The functions use the keys of ccPersistentSettings.h, and these are the keys of the store of the users
	void keysOfTheApplication()
	{
		QCOMPARE(ccPS::AutoPickRotationCenter(), OnKey);
		QCOMPARE(ccPS::AutoPickRotationCenterMode(), ModeKey);
	}

	//! Save writes both keys, in the form that the versions before this function wrote
	void saveWritesBothKeys()
	{
		{
			QSettings settings;
			ccAutoPickPivotSetting::Save(settings, {false, Mode::Always});
		}
		{
			QSettings settings;
			QVERIFY(settings.contains(OnKey));
			QCOMPARE(settings.value(OnKey).toBool(), false);
			QCOMPARE(settings.value(ModeKey).toString(), QString("Always"));

			ccAutoPickPivotSetting::Save(settings, {true, Mode::OnlyOnObject});
		}
		QSettings settings;
		QCOMPARE(settings.value(OnKey).toBool(), true);
		QCOMPARE(settings.value(ModeKey).toString(), QString("OnlyOnObject"));
	}

	//! No key (first start): the auto-pick is on, with the default mode
	void loadWithNoKey()
	{
		QSettings settings;
		QVERIFY(!settings.contains(OnKey) && !settings.contains(ModeKey));
		const State state = ccAutoPickPivotSetting::Load(settings);
		QVERIFY2(state == (State{true, Mode::OnlyOnObject}), qPrintable(StateText(state)));
	}

	void loadStoredValues_data()
	{
		QTest::addColumn<QVariant>("on");
		QTest::addColumn<QVariant>("mode");
		QTest::addColumn<bool>("expectedOn");
		QTest::addColumn<Mode>("expectedMode");
		// before #236: the on/off key only
		QTest::newRow("on key only, off") << QVariant(false) << QVariant() << false << Mode::OnlyOnObject;
		QTest::newRow("on key only, on") << QVariant(true) << QVariant() << true << Mode::OnlyOnObject;
		// the text form of a bool in an INI file
		QTest::newRow("on key as text") << QVariant("false") << QVariant() << false << Mode::OnlyOnObject;
		// the mode key only (the mode menu of #236 was used, the on/off button never)
		QTest::newRow("mode key only") << QVariant() << QVariant("Always") << true << Mode::Always;
		QTest::newRow("off, Always") << QVariant(false) << QVariant("Always") << false << Mode::Always;
		QTest::newRow("on, Always") << QVariant(true) << QVariant("Always") << true << Mode::Always;
		QTest::newRow("on, OnlyOnObject") << QVariant(true) << QVariant("OnlyOnObject") << true << Mode::OnlyOnObject;
		QTest::newRow("unknown mode text") << QVariant(false) << QVariant("Sometimes") << false << Mode::OnlyOnObject;
	}

	//! The values that the application stored before this function: each one loads as the state it meant
	void loadStoredValues()
	{
		QFETCH(QVariant, on);
		QFETCH(QVariant, mode);
		QFETCH(bool, expectedOn);
		QFETCH(Mode, expectedMode);
		{
			QSettings settings;
			if (on.isValid())
			{
				settings.setValue(OnKey, on);
			}
			if (mode.isValid())
			{
				settings.setValue(ModeKey, mode);
			}
		}
		QSettings   settings;
		const State state = ccAutoPickPivotSetting::Load(settings);
		QVERIFY2(state == (State{expectedOn, expectedMode}), qPrintable(StateText(state)));
	}

	//! Each state comes back from the store (a new QSettings object: what a restart reads)
	void saveThenLoad()
	{
		for (const State& state : AllStates)
		{
			{
				QSettings settings;
				ccAutoPickPivotSetting::Save(settings, state);
			}
			QSettings   settings;
			const State loaded = ccAutoPickPivotSetting::Load(settings);
			QVERIFY2(loaded == state, qPrintable(StateText(loaded) + ", saved " + StateText(state)));
		}
	}

	//! Apply gives each state to a view, and Of reads it back
	void applyAndOf()
	{
		std::unique_ptr<ccGLWindow> win = NewView();
		for (const State& state : AllStates)
		{
			ccAutoPickPivotSetting::Apply(*win, state);
			QCOMPARE(win->autoPickPivotAtCenter(), state.on);
			QCOMPARE(win->autoPickPivotMode(), state.mode);
			const State read = ccAutoPickPivotSetting::Of(*win);
			QVERIFY2(read == state, qPrintable(StateText(read) + ", applied " + StateText(state)));
		}
	}

	//! Of reads the view, not a copy: a change made on the view itself shows
	void ofReadsTheView()
	{
		std::unique_ptr<ccGLWindow> win = NewView();
		win->setAutoPickPivotAtCenter(false);
		win->setAutoPickPivotMode(Mode::Always);
		State read = ccAutoPickPivotSetting::Of(*win);
		QVERIFY2(read == (State{false, Mode::Always}), qPrintable(StateText(read)));
		win->setAutoPickPivotAtCenter(true);
		win->setAutoPickPivotMode(Mode::OnlyOnObject);
		read = ccAutoPickPivotSetting::Of(*win);
		QVERIFY2(read == (State{true, Mode::OnlyOnObject}), qPrintable(StateText(read)));
	}

	//! The path of the application: a view saves its state, a new view (after a restart) gets it
	void aNewViewGetsTheSavedState()
	{
		for (const State& state : AllStates)
		{
			{
				std::unique_ptr<ccGLWindow> first = NewView();
				ccAutoPickPivotSetting::Apply(*first, state);
				QSettings settings;
				ccAutoPickPivotSetting::Save(settings, ccAutoPickPivotSetting::Of(*first));
			}
			std::unique_ptr<ccGLWindow> second = NewView();
			QSettings                   settings;
			ccAutoPickPivotSetting::Apply(*second, ccAutoPickPivotSetting::Load(settings));
			QCOMPARE(second->autoPickPivotAtCenter(), state.on);
			QCOMPARE(second->autoPickPivotMode(), state.mode);
		}
	}
};

QTEST_MAIN(TestAutoPickPivotSetting)
#include "TestAutoPickPivotSetting.moc"
