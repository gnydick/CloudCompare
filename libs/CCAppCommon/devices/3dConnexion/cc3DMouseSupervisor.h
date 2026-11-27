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
    - the slot is a private type that holds one back end or nothing;
    - its only mutator, replace, closes and deletes the held back end before it calls the factory;
    - the slot is the only caller of the factory, and the only owner of what the factory gives;
    - one private reconcile function is the only caller of replace.
    The reconcile function shows no dialog and writes no error-level line: it posts a queued dialog request.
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
		int                                      timerPeriod_ms   = 2000;
		int                                      maxRetryDelay_ms = 32000;
		bool                                     runTimer         = true; // tests pass false and call tick()
	};

	//! Reads the store one time (the effective setting)
	cc3DMouseSupervisor(const Config& config, QObject* parent);
	//! Closes the open back end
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
	//! The one back-end slot: one open back end, or nothing
	/** No member gives the held pointer: no code outside the slot can close, delete or keep the back end.
	**/
	class Slot
	{
	  public:
		explicit Slot(cc3DMouseBackEndFactory* factory);
		//! Closes and deletes the held back end
		~Slot();

		Slot(const Slot&)            = delete;
		Slot& operator=(const Slot&) = delete;

		//! Closes and deletes the held back end, then opens the back end of the selection
		/** The slot is empty while the old back end closes and while the factory runs.
		    None opens nothing. Returns the error code of the open (0 for None and for a success).
		**/
		long replace(const cc3DMouse::Selection& selection);

		//! The kind of the open back end, or None
		cc3DMouse::BackEndKind kind() const;

		//! One timer run of the open back end
		void supervise();

	  private:
		//! Takes the back end out of the slot, then closes and deletes it
		void clear();

		cc3DMouseBackEndFactory* const    m_factory;
		std::unique_ptr<cc3DMouseBackEnd> m_backEnd;
	};

	//! The only caller of Slot::replace (callers: start, "Enable", the radio items, the timer, its queued call)
	void reconcile(cc3DMouse::WarningCause cause);
	//! Runs the waiting calls; at callback depth > 0 it posts one queued call of itself
	void drive();
	//! One run: selection, compare with the last result, replace, status and log line, dialog request
	void runOnce(cc3DMouse::WarningCause cause);
	//! The handler of a radio item: store, read the effective setting, reconcile
	void pick(cc3DMouse::Setting setting);
	void setStatus(const cc3DMouse::Selection& selection, cc3DMouse::OpenOutcome outcome, long errorCode);
	void requestDialog();
	void postDialog();
	void setupMenu();

	const Config m_config;
	//! The timer runs of a Navlib retry: one, doubled after each failure, up to maxRetryDelay_ms
	const int m_maxRetryRuns;

	cc3DMouse::EffectiveSetting m_setting;
	Slot                        m_slot;

	//! The last result
	cc3DMouse::Selection   m_last;
	cc3DMouse::OpenOutcome m_lastOutcome   = cc3DMouse::OpenOutcome::Open;
	long                   m_lastError     = 0;
	quint64                m_lastProcessId = 0;
	QString                m_statusText;

	//! Navlib retry (m_retryRuns 0: no failure)
	quint64 m_tickCount    = 0;
	quint64 m_nextNavlibTry = 0;
	int     m_retryRuns    = 0;

	//! Re-entry: a call during a run, or at callback depth > 0, waits as one pending call
	bool                    m_started      = false;
	bool                    m_running      = false;
	bool                    m_pending      = false;
	bool                    m_queued       = false;
	cc3DMouse::WarningCause m_pendingCause = cc3DMouse::WarningCause::Timer;

	//! Dialog request
	bool m_mainWindowReady = false;
	bool m_dialogWaiting   = false;
	bool m_dialogQueued    = false;

	std::unique_ptr<QMenu>                          m_menu;
	QAction*                                        m_enableAction = nullptr;
	std::vector<std::pair<cc3DMouse::Setting, QAction*>> m_settingActions;
	QAction*                                        m_statusAction = nullptr;
	QTimer*                                         m_timer        = nullptr;
};
