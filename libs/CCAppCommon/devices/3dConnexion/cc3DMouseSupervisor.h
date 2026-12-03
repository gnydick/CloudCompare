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

#include "cc3DMouseBackEnd.h"
#include "cc3DMouseBackEndSetting.h"
#include "cc3DMouseSelection.h"
#include "cc3DMouseTiming.h"

// Qt
#include <QObject>
#include <QString>

// System
#include <functional>
#include <memory>
#include <utility>
#include <vector>

class QAction;
class QMenu;
class QSettings;
class QTimer;

//! The 3D mouse supervisor: one back-end slot, the reconcile function, the timer, the menu and the dialog request
/** One back end at a time (spec, "Invariants"):
    - the slot is a private type that holds one back end or nothing, and gives no pointer out;
    - its only opening mutator, replace, is private, with runOnce as its only friend;
    - replace closes and deletes the held back end before it calls the factory;
    - the slot is the only holder and caller of the factory (the stored config has none),
      and the only owner of what the factory gives;
    - no supervisor code can close the back end: the slot closes it in replace and in its own destructor;
    - the destructor raises the run flag and deletes the slot before any other member dies.
    The reconcile code does not hold the presenter: a private dialog-request type owns it
    and shows the dialog only from a queued call, with no run and no navlib callback on the stack.
**/
class cc3DMouseSupervisor : public QObject
{
	Q_OBJECT

  public:
	struct Config
	{
		cc3DMouse::Platform                      platform{};
		cc3DMouse::BuildOptions                  build;
		QSettings*                               store   = nullptr; // not owned; must not be null (unchecked)
		cc3DMouseBackEndFactory*                 factory = nullptr; // not owned; null: each open fails
		std::function<cc3DMouse::DriverState()>  driverProbe;       // empty: the driver does not run
		std::function<void(const QString& text)> presenter;         // shows the Direct HID dialog; empty: no dialog
		std::function<int()>                     callbackDepth;     // navlib callback depth; empty: 0
		int                                      timerPeriod_ms   = cc3DMouse::SupervisorPeriod_ms;
		int                                      maxRetryDelay_ms = 32000;
		bool                                     runTimer         = true; // tests pass false and call tick()
	};

	//! Reads the store one time (the effective setting)
	cc3DMouseSupervisor(const Config& config, QObject* parent);
	//! Stops all runs, then closes the open back end
	~cc3DMouseSupervisor() override;

	QMenu*                 menu() const;
	QAction*               enableAction() const;
	QAction*               settingAction(cc3DMouse::Setting setting) const; // nullptr when not offered
	QAction*               statusAction() const;
	cc3DMouse::BackEndKind openKind() const;

  public Q_SLOTS:
	void start();           // the first reconcile run
	void tick();            // one supervisor timer run
	void mainWindowReady(); // lets a waiting dialog request go

  private:
	//! The one back-end slot (defined in the .cpp): replace is private, and runOnce is its only friend
	class Slot;
	//! The Direct HID dialog request (defined in the .cpp): the only holder of the presenter
	class DialogRequest;

	//! The config without the presenter (the dialog request holds it) and without the factory (the slot holds it)
	static Config Stored(const Config& config);
	//! The kind of the open back end; None while the slot dies
	cc3DMouse::BackEndKind slotKind() const;

	//! Entry of start, "Enable", the radio items, the timer: merges the call, then drive
	void reconcile(cc3DMouse::WarningCause cause);
	//! Runs the waiting calls; at callback depth > 0 it posts one queued call of itself
	void drive();
	//! One run: selection, compare with the last result, replace, status and log line, dialog request
	/** The only caller of Slot::replace.
	**/
	void runOnce(cc3DMouse::WarningCause cause);
	//! The handler of a radio item: store, read the effective setting, reconcile
	void pick(cc3DMouse::Setting setting);
	void setStatus(const cc3DMouse::Selection& selection, cc3DMouse::OpenOutcome outcome, long errorCode);
	void setupMenu();
	int  callbackDepth() const;
	//! No run and no navlib callback on the stack
	bool idle() const;

	const Config m_config;
	//! The timer runs of a Navlib retry: one, doubled after each failure, up to maxRetryDelay_ms
	const int m_maxRetryRuns;

	cc3DMouse::EffectiveSetting    m_setting;
	std::unique_ptr<Slot>          m_slot;
	std::unique_ptr<DialogRequest> m_dialog;

	//! The last result
	cc3DMouse::Selection   m_last;
	cc3DMouse::OpenOutcome m_lastOutcome   = cc3DMouse::OpenOutcome::Open;
	long                   m_lastError     = 0;
	quint64                m_lastProcessId = 0;
	QString                m_statusText;

	//! Navlib retry (m_retryRuns 0: no failure)
	quint64 m_tickCount     = 0;
	quint64 m_nextNavlibTry = 0;
	int     m_retryRuns     = 0;

	//! Re-entry: a call during a run, or at callback depth > 0, waits as one pending call
	bool                    m_started      = false;
	bool                    m_running      = false; // also true for the whole destructor
	bool                    m_pending      = false;
	bool                    m_queued       = false;
	cc3DMouse::WarningCause m_pendingCause = cc3DMouse::WarningCause::Timer;

	std::unique_ptr<QMenu>                               m_menu;
	QAction*                                             m_enableAction = nullptr;
	std::vector<std::pair<cc3DMouse::Setting, QAction*>> m_settingActions;
	QAction*                                             m_statusAction = nullptr;
	QTimer*                                              m_timer        = nullptr;
};
