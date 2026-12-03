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

// The 3D mouse supervisor with a fake factory (spec, "Tests", list "Reconcile, with a fake factory").
// No test shows a window, opens a dialog or changes the user's store.

// CCAppCommon (3D mouse core)
#include <cc3DMouseBackEnd.h>
#include <cc3DMouseBackEndSetting.h>
#include <cc3DMouseLog.h>
#include <cc3DMouseSelection.h>
#include <cc3DMouseSupervisor.h>

// Qt
#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QTimer>

// System
#include <algorithm>
#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

// Test helpers
#include "Fake3DMouse.h"
#include "Test3DMouseCommon.h"

using cc3DMouse::BackEndKind;
using cc3DMouse::BuildOptions;
using cc3DMouse::OpenOutcome;
using cc3DMouse::Platform;
using cc3DMouse::Setting;
using cc3DMouseLog::Level;
using cc3DMouseTest::FakeFactory;
using cc3DMouseTest::FakePresenter;
using cc3DMouseTest::FakeProbe;
using cc3DMouseTest::FakeRecord;
using cc3DMouseTest::HidBuild;
using cc3DMouseTest::KindName;
using cc3DMouseTest::LogCapture;
using cc3DMouseTest::SavedThenRead;
using cc3DMouseTest::TestStore;
using cc3DMouseTest::WindowsHidOnly;
using cc3DMouseTest::WindowsNavlib;
using cc3DMouseTest::WindowsOld3DxWare;

Q_DECLARE_METATYPE(cc3DMouse::BackEndKind)

// An open result closes what it deletes: a back end that the factory builds and then drops is never deleted unclosed
static_assert(std::is_same_v<decltype(cc3DMouseOpenResult::backEnd), cc3DMouseBackEndPtr>, "the open result holds a closing pointer");
static_assert(std::is_same_v<cc3DMouseBackEndPtr::deleter_type, cc3DMouseBackEndCloser>, "the closing pointer closes, then deletes");

namespace
{
	//! The fakes of one supervisor, and the supervisor
	struct Rig
	{
		TestStore     test;
		FakeRecord    record;
		FakeFactory   factory{record};
		FakeProbe     probe;
		FakePresenter presenter{record};
		int           depth = 0;

		cc3DMouseSupervisor::Config config(Platform platform, const BuildOptions& build)
		{
			cc3DMouseSupervisor::Config config;
			config.platform      = platform;
			config.build         = build;
			config.store         = &test.store();
			config.factory       = &factory;
			config.driverProbe   = probe.function();
			config.presenter     = presenter.function();
			config.callbackDepth = [this]()
			{ return depth; };
			config.runTimer = false;
			return config;
		}

		//! A supervisor on the store of this rig, with an optional saved value first
		std::unique_ptr<cc3DMouseSupervisor> make(Platform platform, const BuildOptions& build, std::optional<Setting> saved = {})
		{
			if (saved)
			{
				cc3DMouse::WriteSetting(test.store(), *saved);
			}
			return std::make_unique<cc3DMouseSupervisor>(config(platform, build), nullptr);
		}
	};

	//! Windows, Navlib built, Auto: HID with no driver, Navlib with the driver, none with "Enable" off
	void GoTo(Rig& rig, cc3DMouseSupervisor& supervisor, BackEndKind kind)
	{
		rig.probe.state.runs = (kind == BackEndKind::Navlib);
		supervisor.enableAction()->setChecked(kind != BackEndKind::None);
		supervisor.tick();
	}

	//! The expected status text of the inputs (each saved value goes through the settings reader)
	QString ExpectedStatus(Platform platform, const BuildOptions& build, bool enabled, Setting saved, bool driverRuns, OpenOutcome outcome, long errorCode)
	{
		const cc3DMouse::Selection selection = cc3DMouse::Select(platform, build, enabled, SavedThenRead(saved, platform, build), driverRuns);
		return cc3DMouse::StatusText(selection, outcome, errorCode);
	}

	//! The input source of a release back end: a move signal and a release signal (as Mouse3DInput)
	class FakeInputSource : public QObject
	{
		Q_OBJECT

	  Q_SIGNALS:
		void moved(std::vector<float>& motion);
		void released();
	};

	//! A release back end on a fake source: the base of the HID, macOS client and old 3DxWare back end
	class FakeReleaseBackEnd final : public cc3DMouseReleaseBackEnd
	{
	  public:
		FakeReleaseBackEnd(const FakeInputSource& source, QStringList& events)
		    : cc3DMouseReleaseBackEnd(&source, &FakeInputSource::moved, &FakeInputSource::released, [&events]()
		                              { events << QStringLiteral("motionEnd"); })
		    , m_events(events)
		{
		}

		BackEndKind kind() const override
		{
			return BackEndKind::HID;
		}

		void supervise() override {}

	  protected:
		void closeSource() override
		{
			m_events << QStringLiteral("closeSource");
		}

	  private:
		QStringList& m_events;
	};
} // namespace

class Test3DMouseSupervisor : public QObject
{
	Q_OBJECT

  private:
	std::unique_ptr<LogCapture> m_log;

  private Q_SLOTS:
	void init()
	{
		m_log = std::make_unique<LogCapture>();
	}

	//! noErrorLevelLine: the log helper records only print and warning lines in each test
	void cleanup()
	{
		for (const LogCapture::Line& line : m_log->lines)
		{
			QVERIFY2(line.first == Level::Print || line.first == Level::Warning, qPrintable(line.second));
			QVERIFY2(line.second.startsWith(cc3DMouseLog::Prefix()), qPrintable(line.second));
		}
		m_log.reset();
	}

	void switchClosesOldBeforeOpenNew_data()
	{
		QTest::addColumn<BackEndKind>("from");
		QTest::addColumn<BackEndKind>("to");

		const std::vector<BackEndKind> kinds{BackEndKind::HID, BackEndKind::Navlib, BackEndKind::None};
		for (BackEndKind from : kinds)
		{
			for (BackEndKind to : kinds)
			{
				if (from != to)
				{
					QTest::addRow("%s to %s", qPrintable(KindName(from)), qPrintable(KindName(to))) << from << to;
				}
			}
		}
	}

	void switchClosesOldBeforeOpenNew()
	{
		QFETCH(BackEndKind, from);
		QFETCH(BackEndKind, to);

		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		GoTo(rig, *supervisor, from);
		QCOMPARE(supervisor->openKind(), from);

		rig.record.events.clear();
		GoTo(rig, *supervisor, to);
		QCOMPARE(supervisor->openKind(), to);

		const qsizetype closeAt = rig.record.events.indexOf(QStringLiteral("close:") + KindName(from));
		const qsizetype openAt  = rig.record.events.indexOf(QStringLiteral("open:") + KindName(to));
		if (from != BackEndKind::None)
		{
			QVERIFY2(closeAt >= 0, qPrintable(rig.record.events.join(',')));
		}
		if (to != BackEndKind::None)
		{
			QVERIFY2(openAt >= 0, qPrintable(rig.record.events.join(',')));
		}
		if (from != BackEndKind::None && to != BackEndKind::None)
		{
			QVERIFY2(closeAt < openAt, qPrintable(rig.record.events.join(',')));
		}
		QCOMPARE(rig.record.liveAtOpen, 0);
	}

	void neverMoreThanOneOpen()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();

		const std::vector<BackEndKind> path{BackEndKind::HID, BackEndKind::Navlib, BackEndKind::HID, BackEndKind::None,
		                                    BackEndKind::Navlib, BackEndKind::None, BackEndKind::HID, BackEndKind::Navlib};
		for (BackEndKind kind : path)
		{
			GoTo(rig, *supervisor, kind);
			QCOMPARE(supervisor->openKind(), kind);
			QVERIFY(rig.record.live <= 1);
		}
		// A pick of each item, and a new driver process, also replace the back end
		supervisor->settingAction(Setting::DirectHID)->trigger();
		supervisor->settingAction(Setting::Driver)->trigger();
		rig.probe.state.processId = 42;
		supervisor->tick();
		supervisor->settingAction(Setting::Auto)->trigger();

		QVERIFY(rig.factory.opens.size() >= path.size());
		QCOMPARE(rig.record.liveAtOpen, 0);
		QCOMPARE(rig.record.maxLive, 1);
		QCOMPARE(rig.record.maxOpenDepth, 1);

		supervisor.reset();
		QCOMPARE(rig.record.live, 0);
	}

	//! Positive control of neverMoreThanOneOpen: the record sees a second back end at an open
	void fakeRecordSeesSecondBackEnd()
	{
		Rig                          rig;
		cc3DMouseTest::FakeBackEnd   extra(rig.record, BackEndKind::HID);
		auto                         supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QCOMPARE(rig.record.liveAtOpen, 1);
		QCOMPARE(rig.record.maxLive, 2);
	}

	void warningFlagChangeOpensNothing()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->mainWindowReady();
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
		QCoreApplication::processEvents();
		m_log->lines.clear();
		rig.record.events.clear();

		rig.probe.state.runs = true;
		supervisor->tick();
		QCoreApplication::processEvents();

		QCOMPARE(m_log->count(Level::Warning), 1);
		QCOMPARE(rig.presenter.texts.size(), 0);
		QCOMPARE(rig.factory.opens.size(), size_t(1));
		QCOMPARE(rig.record.events.size(), 0);
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
	}

	void tenTicksWithSameInputsLogOnce()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		for (int i = 0; i < 10; ++i)
		{
			supervisor->tick();
		}
		QCOMPARE(m_log->size(), 1);
		QCOMPARE(rig.factory.opens.size(), size_t(1));
		QCOMPARE(rig.record.closes, 0);
	}

	void failedHIDOpenIsNotRetriedByTimer()
	{
		Rig rig;
		rig.factory.otherwise = 0;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QCOMPARE(rig.factory.count(BackEndKind::HID), 1);
		for (int i = 0; i < 40; ++i)
		{
			supervisor->tick();
		}
		QCOMPARE(rig.factory.count(BackEndKind::HID), 1);
		QCOMPARE(supervisor->openKind(), BackEndKind::None);
	}

	void pickOfSameItemRetriesHID()
	{
		Rig rig;
		rig.factory.otherwise = 0;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		supervisor->tick();
		QCOMPARE(rig.factory.count(BackEndKind::HID), 1);

		rig.factory.otherwise.reset();
		supervisor->settingAction(Setting::Auto)->trigger();
		QCOMPARE(rig.factory.count(BackEndKind::HID), 2);
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
	}

	void failedNavlibOpenIsRetriedWithGrowingDelay()
	{
		Rig rig;
		rig.factory.otherwise = 5;
		rig.probe.state.runs  = true;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QCOMPARE(rig.factory.opens.size(), size_t(1));

		std::vector<int> tries;
		for (int tick = 1; tick <= 62; ++tick)
		{
			const size_t before = rig.factory.opens.size();
			supervisor->tick();
			if (rig.factory.opens.size() != before)
			{
				tries.push_back(tick);
			}
		}
		// The delay starts at one timer run, doubles, and stops at 32000 ms / 2000 ms = 16 runs
		QCOMPARE(tries, (std::vector<int>{1, 3, 7, 15, 31, 47}));
		QCOMPARE(rig.factory.count(BackEndKind::HID), 0);
		QCOMPARE(m_log->size(), 1);
		QCOMPARE(m_log->count(Level::Warning), 1);
	}

	void navlibOpenAtThirdTry()
	{
		Rig rig;
		rig.factory.script   = {5, 5, std::nullopt};
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		supervisor->tick();
		supervisor->tick();
		QCOMPARE(supervisor->openKind(), BackEndKind::None);
		supervisor->tick();

		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
		QCOMPARE(rig.factory.count(BackEndKind::Navlib), 3);
		QCOMPARE(rig.factory.count(BackEndKind::HID), 0);
	}

	void failedNavlibOpenLeavesSlotEmpty_data()
	{
		QTest::addColumn<Setting>("saved");
		QTest::newRow("auto") << Setting::Auto;
		QTest::newRow("driver") << Setting::Driver;
	}

	void failedNavlibOpenLeavesSlotEmpty()
	{
		QFETCH(Setting, saved);

		Rig rig;
		rig.factory.otherwise = 5;
		rig.probe.state.runs  = true;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, saved);
		supervisor->start();
		for (int i = 0; i < 20; ++i)
		{
			supervisor->tick();
		}
		QCOMPARE(supervisor->openKind(), BackEndKind::None);
		QCOMPARE(rig.record.live, 0);
		QCOMPARE(rig.factory.count(BackEndKind::HID), 0);
		QVERIFY(rig.factory.count(BackEndKind::Navlib) > 1);
	}

	void navlibErrorCodeChangeLogsOneMoreLine()
	{
		Rig rig;
		rig.factory.script    = {5, 7};
		rig.factory.otherwise = 7;
		rig.probe.state.runs  = true;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QCOMPARE(m_log->size(), 1);
		supervisor->tick(); // try at tick 1: error 7
		QCOMPARE(m_log->size(), 2);
		supervisor->tick();
		supervisor->tick(); // try at tick 3: error 7 again
		QCOMPARE(rig.factory.opens.size(), size_t(3));
		QCOMPARE(m_log->size(), 2);
		QCOMPARE(m_log->count(Level::Warning), 2);
	}

	void navlibSuccessAfterFailureLogsOneLine()
	{
		Rig rig;
		rig.factory.script   = {5};
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QCOMPARE(m_log->size(), 1);
		supervisor->tick();
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
		QCOMPARE(m_log->size(), 2);
		QCOMPARE(m_log->lines.back().first, Level::Print);
		for (int i = 0; i < 5; ++i)
		{
			supervisor->tick();
		}
		QCOMPARE(m_log->size(), 2);
	}

	void driverProcessIdChangeReopensSession()
	{
		Rig rig;
		rig.probe.state = {true, 100};
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		supervisor->tick();
		QCOMPARE(rig.factory.opens.size(), size_t(1));

		rig.record.events.clear();
		rig.probe.state.processId = 200;
		supervisor->tick();
		QCOMPARE(rig.record.events, (QStringList{QStringLiteral("close:Navlib"), QStringLiteral("open:Navlib")}));
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
		supervisor->tick();
		QCOMPARE(rig.factory.opens.size(), size_t(2));
	}

	void callDuringRunRepeatsOnce()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		int  innerCalls = 0;
		rig.factory.duringOpen = [&]()
		{
			if (innerCalls++ == 0)
			{
				supervisor->tick();
				supervisor->tick();
			}
		};
		supervisor->start();

		// The two inner calls give one more run; the same inputs open nothing again
		QCOMPARE(rig.probe.calls, 2);
		QCOMPARE(rig.factory.opens.size(), size_t(1));
		QCOMPARE(rig.record.maxOpenDepth, 1);
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
	}

	void callDuringRunSeesNewInputs()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		int  innerCalls = 0;
		rig.factory.duringOpen = [&]()
		{
			if (innerCalls++ == 0)
			{
				rig.probe.state.runs = true; // the driver starts during the HID open
				supervisor->tick();
			}
		};
		supervisor->start();

		QCOMPARE(rig.factory.opens, (std::vector<BackEndKind>{BackEndKind::HID, BackEndKind::Navlib}));
		QCOMPARE(rig.record.events.indexOf(QStringLiteral("close:HID")), 1);
		QCOMPARE(rig.record.maxOpenDepth, 1);
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
	}

	void callAtCallbackDepthOneIsQueued()
	{
		Rig rig;
		rig.depth       = 1;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		supervisor->tick();
		supervisor->tick();
		QCOMPARE(rig.factory.opens.size(), size_t(0));
		QCOMPARE(rig.probe.calls, 0);

		rig.depth = 0;
		QCoreApplication::processEvents();
		QCOMPARE(rig.factory.opens.size(), size_t(1));
		QCOMPARE(rig.probe.calls, 1);
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);

		QCoreApplication::processEvents();
		QCOMPARE(rig.probe.calls, 1);
	}

	void callAtCallbackDepthOneClosesNothing()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);

		rig.depth            = 1;
		rig.probe.state.runs = true;
		supervisor->tick();
		QCOMPARE(rig.record.closes, 0);
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);

		rig.depth = 0;
		QCoreApplication::processEvents();
		QCOMPARE(rig.record.closes, 1);
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
	}

	void directHIDWithDriverAsksPresenterOnceAfterOpen()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->mainWindowReady();
		supervisor->start();
		QCoreApplication::processEvents();

		QCOMPARE(rig.presenter.texts, QStringList{cc3DMouse::DoubleInputDialogText(Platform::Windows)});
		const qsizetype openAt    = rig.record.events.indexOf(QStringLiteral("open:HID"));
		const qsizetype presentAt = rig.record.events.indexOf(QStringLiteral("present"));
		QVERIFY(openAt >= 0);
		QVERIFY(openAt < presentAt);
		QCOMPARE(m_log->count(Level::Warning), 1);

		for (int i = 0; i < 5; ++i)
		{
			supervisor->tick();
		}
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 1);
	}

	void autoWithoutNavlibAsksPresenterNever()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsHidOnly, Setting::Auto);
		supervisor->mainWindowReady();
		supervisor->start();
		QCoreApplication::processEvents();

		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
		QCOMPARE(rig.presenter.texts.size(), 0);
		QCOMPARE(m_log->count(Level::Warning), 1);
	}

	void reconcileReturnsBeforePresenterRuns()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->mainWindowReady();
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);

		supervisor->settingAction(Setting::DirectHID)->trigger();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
		QCOMPARE(rig.presenter.texts.size(), 0);

		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 1);
	}

	void startRequestWaitsForMainWindowReady()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->start();
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 0);

		supervisor->mainWindowReady();
		QCOMPARE(rig.presenter.texts.size(), 0);
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 1);
	}

	void driverStartWhileHIDOpenWritesLineOnly()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->mainWindowReady();
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);

		rig.probe.state.runs = true;
		supervisor->tick();
		QCoreApplication::processEvents();
		QCOMPARE(m_log->count(Level::Warning), 1);
		QCOMPARE(rig.presenter.texts.size(), 0);
	}

	void noneLeavesEnableChecked()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Driver);
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::None);
		QVERIFY(supervisor->enableAction()->isChecked());
		QCOMPARE(m_log->count(Level::Warning), 1);
	}

	void driverStartOpensNavlibWithNoUserAction()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Driver);
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::None);

		rig.probe.state.runs = true;
		supervisor->tick();
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
		QVERIFY(supervisor->enableAction()->isChecked());
	}

	void manualEnableWithFailedOpenWarnsOnce()
	{
		Rig rig;
		rig.factory.otherwise = 0;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->enableAction()->setChecked(false);
		supervisor->start();
		QCOMPARE(rig.factory.opens.size(), size_t(0));
		m_log->lines.clear();

		supervisor->enableAction()->trigger();
		QCoreApplication::processEvents();

		QVERIFY(supervisor->enableAction()->isChecked());
		QCOMPARE(m_log->size(), 1);
		QCOMPARE(m_log->count(Level::Warning), 1);
		const QString expected = ExpectedStatus(Platform::Windows, WindowsNavlib, true, Setting::Auto, false, OpenOutcome::HIDOpenFailed, 0);
		QCOMPARE(supervisor->statusAction()->text(), expected);
		QVERIFY(m_log->lines.front().second.contains(expected));
		QCOMPARE(rig.presenter.texts.size(), 0);
	}

	void pickStoresTextAndNewSupervisorReadsIt()
	{
		Rig rig;
		{
			auto supervisor = rig.make(Platform::Windows, WindowsNavlib);
			supervisor->start();
			QVERIFY(supervisor->settingAction(Setting::Auto)->isChecked());
			supervisor->settingAction(Setting::DirectHID)->trigger();
			QVERIFY(supervisor->settingAction(Setting::DirectHID)->isChecked());
		}
		QCOMPARE(rig.test.store().value(ccPS::Mouse3DBackEnd()).toString(), QStringLiteral("hid"));

		auto next = rig.make(Platform::Windows, WindowsNavlib);
		QVERIFY(next->settingAction(Setting::DirectHID)->isChecked());
		QVERIFY(!next->settingAction(Setting::Auto)->isChecked());
	}

	void twoStoresKeepTwoValues()
	{
		Rig  first;
		Rig  second;
		auto a = first.make(Platform::Windows, WindowsNavlib);
		auto b = second.make(Platform::Windows, WindowsNavlib);
		a->start();
		b->start();
		a->settingAction(Setting::DirectHID)->trigger();
		b->settingAction(Setting::Driver)->trigger();

		QCOMPARE(first.test.store().value(ccPS::Mouse3DBackEnd()).toString(), QStringLiteral("hid"));
		QCOMPARE(second.test.store().value(ccPS::Mouse3DBackEnd()).toString(), QStringLiteral("driver"));
		QVERIFY(a->settingAction(Setting::DirectHID)->isChecked());
		QVERIFY(b->settingAction(Setting::Driver)->isChecked());
	}

	void enableOffKeepsRadioItemsActive()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		supervisor->enableAction()->trigger(); // off
		QCOMPARE(supervisor->openKind(), BackEndKind::None);
		const size_t opens = rig.factory.opens.size();

		QAction* directHID = supervisor->settingAction(Setting::DirectHID);
		QVERIFY(directHID->isEnabled());
		directHID->trigger();
		QCOMPARE(rig.test.store().value(ccPS::Mouse3DBackEnd()).toString(), QStringLiteral("hid"));
		QCOMPARE(rig.factory.opens.size(), opens);
		QCOMPARE(supervisor->openKind(), BackEndKind::None);

		// The pick acts at the next "Enable"
		supervisor->enableAction()->trigger();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);
	}

	void menuShowsOnlyOfferedItems_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<BuildOptions>("build");
		QTest::newRow("windows navlib") << Platform::Windows << WindowsNavlib;
		QTest::newRow("windows hid only") << Platform::Windows << WindowsHidOnly;
		QTest::newRow("windows old 3DxWare") << Platform::Windows << WindowsOld3DxWare;
		QTest::newRow("macos") << Platform::MacOS << HidBuild;
		QTest::newRow("linux") << Platform::Linux << HidBuild;
	}

	void menuShowsOnlyOfferedItems()
	{
		QFETCH(Platform, platform);
		QFETCH(BuildOptions, build);

		Rig  rig;
		auto supervisor = rig.make(platform, build);
		supervisor->start();

		const std::vector<Setting> offered = cc3DMouse::OfferedSettings(platform, build);
		QMenu*                     menu    = supervisor->menu();
		QVERIFY(menu);
		QCOMPARE(menu->title(), QStringLiteral("3D mouse"));

		// "Enable", a separator, the radio items, a separator, the status item
		const QList<QAction*> actions = menu->actions();
		QCOMPARE(actions.size(), static_cast<qsizetype>(offered.size() + 4));
		QCOMPARE(actions.front(), supervisor->enableAction());
		QVERIFY(actions.at(1)->isSeparator());
		for (size_t i = 0; i < offered.size(); ++i)
		{
			QCOMPARE(actions.at(static_cast<qsizetype>(i + 2)), supervisor->settingAction(offered[i]));
		}
		QVERIFY(actions.at(actions.size() - 2)->isSeparator());
		QCOMPARE(actions.back(), supervisor->statusAction());
		QVERIFY(!supervisor->statusAction()->isEnabled());
		QVERIFY(supervisor->enableAction()->isCheckable());
		QCOMPARE(supervisor->enableAction()->text(), QStringLiteral("Enable"));

		int checked = 0;
		for (Setting setting : {Setting::Auto, Setting::Driver, Setting::DirectHID})
		{
			const bool isOffered = std::find(offered.begin(), offered.end(), setting) != offered.end();
			QAction*   action    = supervisor->settingAction(setting);
			QCOMPARE(action != nullptr, isOffered);
			if (action)
			{
				QVERIFY(action->isCheckable());
				checked += action->isChecked() ? 1 : 0;
			}
		}
		QCOMPARE(checked, 1);
		QVERIFY(supervisor->settingAction(offered.front())->isChecked());
	}

	void itemTexts()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib);
		QCOMPARE(supervisor->settingAction(Setting::Auto)->text(), QStringLiteral("Auto"));
		QCOMPARE(supervisor->settingAction(Setting::Driver)->text(), QStringLiteral("3Dconnexion driver"));
		QCOMPARE(supervisor->settingAction(Setting::DirectHID)->text(), QStringLiteral("Direct HID"));
	}

	void statusItemFollowsResult()
	{
		Rig rig;
		rig.factory.script = {std::nullopt, 9};
		auto supervisor    = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		QAction* status    = supervisor->statusAction();
		supervisor->start();
		QCOMPARE(status->text(), ExpectedStatus(Platform::Windows, WindowsNavlib, true, Setting::Auto, false, OpenOutcome::Open, 0));

		rig.probe.state.runs = true;
		supervisor->tick(); // Navlib fails with error 9
		QCOMPARE(status->text(), ExpectedStatus(Platform::Windows, WindowsNavlib, true, Setting::Auto, true, OpenOutcome::NavlibOpenFailed, 9));

		supervisor->tick(); // the retry succeeds
		QCOMPARE(status->text(), ExpectedStatus(Platform::Windows, WindowsNavlib, true, Setting::Auto, true, OpenOutcome::Open, 0));

		supervisor->settingAction(Setting::DirectHID)->trigger();
		QCOMPARE(status->text(), ExpectedStatus(Platform::Windows, WindowsNavlib, true, Setting::DirectHID, true, OpenOutcome::Open, 0));

		supervisor->enableAction()->trigger(); // off
		QCOMPARE(status->text(), ExpectedStatus(Platform::Windows, WindowsNavlib, false, Setting::DirectHID, true, OpenOutcome::Open, 0));
	}

	void switchDuringMotionClosesOnce()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QVERIFY(rig.factory.lastOpened);
		rig.factory.lastOpened->beginMotion();

		GoTo(rig, *supervisor, BackEndKind::Navlib);
		QCOMPARE(rig.record.motionEnds, 1);
		QCOMPARE(rig.record.count(QStringLiteral("close:HID")), 1);
		QVERIFY(rig.record.events.indexOf(QStringLiteral("motionEnd:HID")) < rig.record.events.indexOf(QStringLiteral("close:HID")));
	}

	//! The base class runs doClose one time: the fake has no once-flag of its own
	void closeRunsOnceThroughTheBase()
	{
		FakeRecord record;
		{
			cc3DMouseTest::FakeBackEnd backEnd(record, BackEndKind::HID);
			backEnd.beginMotion();
			backEnd.close();
			backEnd.close();
			QCOMPARE(record.closes, 1);
			QCOMPARE(record.motionEnds, 1);
		}
		QCOMPARE(record.closes, 1);
	}

	//! A back end that the factory builds and then drops is closed one time by the pointer's deleter
	void discardedOpenResultClosesOnce()
	{
		FakeRecord record;
		{
			cc3DMouseOpenResult result;
			result.backEnd = cc3DMouseMakeBackEnd<cc3DMouseTest::FakeBackEnd>(record, BackEndKind::Navlib);
			static_cast<cc3DMouseTest::FakeBackEnd*>(result.backEnd.get())->beginMotion();
			QCOMPARE(record.live, 1);
		}
		QCOMPARE(record.live, 0);
		QCOMPARE(record.closes, 1);
		QCOMPARE(record.motionEnds, 1);

		// A closed back end is not closed again by the deleter
		{
			cc3DMouseBackEndPtr backEnd = cc3DMouseMakeBackEnd<cc3DMouseTest::FakeBackEnd>(record, BackEndKind::HID);
			backEnd->close();
		}
		QCOMPARE(record.closes, 2);
	}

	//! A close that runs events during the supervisor's destruction opens nothing and touches no dead member
	void destructorRunsNoReconcile()
	{
		Rig                  rig;
		auto                 supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		cc3DMouseSupervisor* raw        = supervisor.get();
		rig.factory.duringClose         = [&rig, raw]()
		{
			rig.probe.state.runs = true; // the next run would want Navlib
			QCOMPARE(raw->openKind(), BackEndKind::None);
			raw->tick();
			raw->settingAction(Setting::Driver)->trigger();
			QCoreApplication::processEvents();
		};
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);

		// A queued run waits when the destruction starts
		rig.depth = 1;
		supervisor->tick();
		rig.depth = 0;

		const size_t opens = rig.factory.opens.size();
		supervisor.reset();
		QCOMPARE(rig.factory.opens.size(), opens);
		QCOMPARE(rig.record.live, 0);
		QCOMPARE(rig.record.closes, 1);
		QCOMPARE(rig.presenter.texts.size(), 0);
	}

	void queuedDialogWaitsForCallbackDepthZero()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->mainWindowReady();
		supervisor->start();

		rig.depth = 1;
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 0);

		rig.depth = 0;
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 1);
	}

	void waitingDialogDropsWhenDriverStops()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->start();
		QCOMPARE(supervisor->openKind(), BackEndKind::HID);

		rig.probe.state.runs = false;
		supervisor->tick();
		supervisor->mainWindowReady();
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 0);
	}

	void queuedDialogDropsWhenBackEndChanges()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->mainWindowReady();
		supervisor->start();
		supervisor->settingAction(Setting::Auto)->trigger(); // Navlib, before the queued request runs
		QCoreApplication::processEvents();
		QCOMPARE(supervisor->openKind(), BackEndKind::Navlib);
		QCOMPARE(rig.presenter.texts.size(), 0);
	}

	void enableOnAsksPresenterOnce()
	{
		Rig rig;
		rig.probe.state.runs = true;
		auto supervisor      = rig.make(Platform::Windows, WindowsNavlib, Setting::DirectHID);
		supervisor->mainWindowReady();
		supervisor->enableAction()->setChecked(false);
		supervisor->start();
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 0);

		supervisor->enableAction()->trigger();
		QCOMPARE(rig.presenter.texts.size(), 0);
		QCoreApplication::processEvents();
		QCOMPARE(rig.presenter.texts.size(), 1);
	}

	void superviseWaitsForCallbackDepthZero()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		rig.depth = 1;
		supervisor->tick();
		QCOMPARE(rig.record.supervises, 0);
		rig.depth = 0;
		supervisor->tick();
		QCOMPARE(rig.record.supervises, 1);
	}

	void queuedSignalOfClosedBackEndMovesNothing()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		QPointer<cc3DMouseTest::FakeBackEnd> backEnd = rig.factory.lastOpened;
		QVERIFY(backEnd);

		QObject receiver;
		int     moves = 0;
		QObject::connect(backEnd.data(), &cc3DMouseTest::FakeBackEnd::motion, &receiver, [&moves]()
		                 { ++moves; });

		// Positive control: a queued motion reaches the receiver while the back end is open
		backEnd->queueMotion();
		QCoreApplication::processEvents();
		QCOMPARE(moves, 1);

		backEnd->queueMotion();
		GoTo(rig, *supervisor, BackEndKind::Navlib);
		QVERIFY(backEnd.isNull());
		QCoreApplication::processEvents();
		QCOMPARE(moves, 1);
	}

	void libraryMissingKeepsInactive()
	{
		Rig rig;
		rig.factory.otherwise = -1;
		rig.probe.state.runs  = true;
		auto supervisor       = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		for (int i = 0; i < 40; ++i)
		{
			supervisor->tick();
		}
		QCOMPARE(supervisor->openKind(), BackEndKind::None);
		QCOMPARE(rig.factory.count(BackEndKind::HID), 0);
		QCOMPARE(m_log->size(), 1);
		QCOMPARE(m_log->count(Level::Warning), 1);
		QVERIFY2(supervisor->statusAction()->text().contains(QStringLiteral("error -1")), qPrintable(supervisor->statusAction()->text()));
	}

	void tickRunsSuperviseOfOpenBackEnd()
	{
		Rig  rig;
		auto supervisor = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
		supervisor->start();
		supervisor->tick();
		supervisor->tick();
		QCOMPARE(rig.record.supervises, 2);
	}

	//! The slot is the only owner: a parent that the factory gave goes, so no second delete can run
	void slotIsTheOnlyOwner()
	{
		Rig rig;
		{
			QObject parent;
			rig.factory.parentForNext = &parent;
			auto supervisor           = rig.make(Platform::Windows, WindowsNavlib, Setting::Auto);
			supervisor->start();
			QVERIFY(rig.factory.lastOpened);
			QCOMPARE(rig.factory.lastOpened->parent(), nullptr);
			QVERIFY(parent.children().isEmpty());
		}
		QCOMPARE(rig.record.live, 0);
	}

	void timerRunsOnlyOnWindows_data()
	{
		QTest::addColumn<Platform>("platform");
		QTest::addColumn<bool>("active");
		QTest::newRow("windows") << Platform::Windows << true;
		QTest::newRow("macos") << Platform::MacOS << false;
		QTest::newRow("linux") << Platform::Linux << false;
	}

	void timerRunsOnlyOnWindows()
	{
		QFETCH(Platform, platform);
		QFETCH(bool, active);

		Rig                         rig;
		cc3DMouseSupervisor::Config config = rig.config(platform, HidBuild);
		config.runTimer                    = true;
		QCOMPARE(config.timerPeriod_ms, 2000);
		QCOMPARE(config.maxRetryDelay_ms, 32000);
		cc3DMouseSupervisor supervisor(config, nullptr);
		supervisor.start();

		const QList<QTimer*> timers = supervisor.findChildren<QTimer*>();
		QCOMPARE(timers.size(), 1);
		QCOMPARE(timers.front()->isActive(), active);
		QCOMPARE(timers.front()->interval(), 2000);
	}

	//! A close during a motion of a release back end runs the motion end first, one time (Task 10 review, Minor 4)
	void releaseBackEndCloseDuringMotionEndsMotionFirst_data()
	{
		QTest::addColumn<QStringList>("inputs");
		QTest::addColumn<QStringList>("expected");
		const QStringList endThenClose{QStringLiteral("motionEnd"), QStringLiteral("closeSource")};
		const QStringList closeOnly{QStringLiteral("closeSource")};
		QTest::newRow("no motion") << QStringList{} << closeOnly;
		QTest::newRow("move") << QStringList{QStringLiteral("move")} << endThenClose;
		QTest::newRow("two moves") << QStringList{QStringLiteral("move"), QStringLiteral("move")} << endThenClose;
		QTest::newRow("move, release") << QStringList{QStringLiteral("move"), QStringLiteral("release")} << closeOnly;
		QTest::newRow("move, release, move") << QStringList{QStringLiteral("move"), QStringLiteral("release"), QStringLiteral("move")} << endThenClose;
	}

	void releaseBackEndCloseDuringMotionEndsMotionFirst()
	{
		QFETCH(QStringList, inputs);
		QFETCH(QStringList, expected);

		FakeInputSource     source;
		QStringList         events;
		cc3DMouseBackEndPtr backEnd = cc3DMouseMakeBackEnd<FakeReleaseBackEnd>(source, events);
		for (const QString& name : inputs)
		{
			if (name == QStringLiteral("move"))
			{
				std::vector<float> motion(6, 0.0f);
				Q_EMIT source.moved(motion);
			}
			else
			{
				Q_EMIT source.released();
			}
		}
		QVERIFY(events.isEmpty());

		backEnd->close();
		QCOMPARE(events, expected);
		backEnd->close(); // a second close does nothing
		backEnd.reset();  // the deleter's close does nothing
		QCOMPARE(events, expected);
	}
};

QTEST_MAIN(Test3DMouseSupervisor)
#include "Test3DMouseSupervisor.moc"
