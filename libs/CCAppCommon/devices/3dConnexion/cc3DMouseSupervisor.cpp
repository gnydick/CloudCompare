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

#include "cc3DMouseSupervisor.h"

#include "cc3DMouseLog.h"

// Qt
#include <QAction>
#include <QActionGroup>
#include <QIcon>
#include <QMenu>
#include <QMetaObject>
#include <QSettings>
#include <QTimer>

// System
#include <algorithm>

using cc3DMouse::BackEndKind;
using cc3DMouse::OpenOutcome;
using cc3DMouse::Platform;
using cc3DMouse::Selection;
using cc3DMouse::Setting;
using cc3DMouse::WarningCause;

namespace
{
	const QString LinePrefix = QStringLiteral("[3D Mouse] ");

	//! The outcome of a replace, from the selection and the kind that the slot holds after it
	OpenOutcome OutcomeOf(const Selection& selection, BackEndKind opened)
	{
		if (selection.kind() == BackEndKind::None)
		{
			return OpenOutcome::Open;
		}
		if (opened != BackEndKind::None)
		{
			// macOS Auto: the driver client failed, then HID opened
			return (selection.kind() == BackEndKind::MacDriverClientThenHID && opened == BackEndKind::HID)
			           ? OpenOutcome::HIDOpenedAfterClientFailed
			           : OpenOutcome::Open;
		}
		switch (selection.kind())
		{
		case BackEndKind::Navlib:
			return OpenOutcome::NavlibOpenFailed;
		case BackEndKind::HID:
		case BackEndKind::MacDriverClientThenHID: // the client failed, then HID failed
			return OpenOutcome::HIDOpenFailed;
		case BackEndKind::MacDriverClient:
		case BackEndKind::Old3DxWare: // no connection to the 3Dconnexion driver
			return OpenOutcome::DriverClientFailed;
		case BackEndKind::None:
			break;
		}
		return OpenOutcome::Open;
	}

	//! A warning line for the double input, and for "inactive" while "Enable" is on; a print line otherwise
	cc3DMouseLog::Level LevelOf(const Selection& selection, OpenOutcome outcome)
	{
		if (selection.warning())
		{
			return cc3DMouseLog::Level::Warning;
		}
		switch (outcome)
		{
		case OpenOutcome::HIDOpenFailed:
		case OpenOutcome::NavlibOpenFailed:
		case OpenOutcome::DriverClientFailed:
			return cc3DMouseLog::Level::Warning;
		case OpenOutcome::Open:
		case OpenOutcome::HIDOpenedAfterClientFailed:
			break;
		}
		return (selection.kind() == BackEndKind::None && selection.reason() == cc3DMouse::NoneReason::DriverNotRunning)
		           ? cc3DMouseLog::Level::Warning
		           : cc3DMouseLog::Level::Print;
	}

	//! Sets a flag for the life of a run, also when the run throws
	class RunFlag
	{
	  public:
		explicit RunFlag(bool& flag)
		    : m_flag(flag)
		{
			m_flag = true;
		}
		~RunFlag()
		{
			m_flag = false;
		}
		RunFlag(const RunFlag&)            = delete;
		RunFlag& operator=(const RunFlag&) = delete;

	  private:
		bool& m_flag;
	};
} // namespace

// ---------------------------------------------------------------------------
// Slot

cc3DMouseSupervisor::Slot::Slot(cc3DMouseBackEndFactory* factory)
    : m_factory(factory)
{
}

cc3DMouseSupervisor::Slot::~Slot()
{
	clear();
}

void cc3DMouseSupervisor::Slot::clear()
{
	// Out of the slot first: a nested timer run during the close sees an empty slot
	std::unique_ptr<cc3DMouseBackEnd> old = std::move(m_backEnd);
	if (old)
	{
		old->close();
		// Deleted now, not later: the input that it queued is dropped with it
		old.reset();
	}
}

long cc3DMouseSupervisor::Slot::replace(const Selection& selection)
{
	clear();
	if (selection.kind() == BackEndKind::None || m_factory == nullptr)
	{
		return 0;
	}

	cc3DMouseOpenResult result = m_factory->open(selection);
	if (result.backEnd)
	{
		// The slot is the only owner: a parent would delete the back end a second time
		result.backEnd->setParent(nullptr);
	}
	m_backEnd = std::move(result.backEnd);
	return m_backEnd ? 0 : result.errorCode;
}

BackEndKind cc3DMouseSupervisor::Slot::kind() const
{
	return m_backEnd ? m_backEnd->kind() : BackEndKind::None;
}

void cc3DMouseSupervisor::Slot::supervise()
{
	if (m_backEnd)
	{
		m_backEnd->supervise();
	}
}

// ---------------------------------------------------------------------------
// Supervisor

cc3DMouseSupervisor::cc3DMouseSupervisor(const Config& config, QObject* parent)
    : QObject(parent)
    , m_config(config)
    , m_maxRetryRuns(std::max(1, config.timerPeriod_ms > 0 ? config.maxRetryDelay_ms / config.timerPeriod_ms : 1))
    , m_setting(cc3DMouse::ReadEffectiveSetting(*config.store, config.platform, config.build))
    , m_slot(config.factory)
    , m_statusText(cc3DMouse::StatusText(Selection(), OpenOutcome::Open, 0))
{
	m_timer = new QTimer(this);
	m_timer->setInterval(m_config.timerPeriod_ms);
	connect(m_timer, &QTimer::timeout, this, &cc3DMouseSupervisor::tick);

	setupMenu();
}

cc3DMouseSupervisor::~cc3DMouseSupervisor()
{
	m_timer->stop();
	// m_slot closes the open back end
}

void cc3DMouseSupervisor::setupMenu()
{
	m_menu = std::make_unique<QMenu>(tr("3D mouse"));
	m_menu->setIcon(QIcon(":/CC/images/im3DxLogo.png"));

	// "Enable" shows the user's choice: it is not saved, and a result of none does not clear it
	m_enableAction = new QAction(tr("Enable"), this);
	m_enableAction->setCheckable(true);
	m_enableAction->setChecked(true);
	connect(m_enableAction, &QAction::toggled, this, [this]()
	        { reconcile(WarningCause::Open); });
	m_menu->addAction(m_enableAction);

	m_menu->addSeparator();

	// The radio items come from the offered values only
	QActionGroup* group = new QActionGroup(this);
	group->setExclusive(true);
	for (Setting setting : cc3DMouse::OfferedSettings(m_config.platform, m_config.build))
	{
		QString text;
		switch (setting)
		{
		case Setting::Auto:
			text = tr("Auto");
			break;
		case Setting::Driver:
			text = tr("3Dconnexion driver");
			break;
		case Setting::DirectHID:
			text = tr("Direct HID");
			break;
		}

		QAction* action = new QAction(text, this);
		action->setCheckable(true);
		action->setChecked(setting == m_setting.value());
		group->addAction(action);
		// "triggered", not "toggled": a pick of the checked item runs the handler too (it retries a failed open)
		connect(action, &QAction::triggered, this, [this, setting]()
		        { pick(setting); });
		m_menu->addAction(action);
		m_settingActions.emplace_back(setting, action);
	}

	m_menu->addSeparator();

	m_statusAction = new QAction(m_statusText, this);
	m_statusAction->setEnabled(false);
	m_menu->addAction(m_statusAction);
}

QMenu* cc3DMouseSupervisor::menu() const
{
	return m_menu.get();
}

QAction* cc3DMouseSupervisor::enableAction() const
{
	return m_enableAction;
}

QAction* cc3DMouseSupervisor::settingAction(Setting setting) const
{
	for (const auto& item : m_settingActions)
	{
		if (item.first == setting)
		{
			return item.second;
		}
	}
	return nullptr;
}

QAction* cc3DMouseSupervisor::statusAction() const
{
	return m_statusAction;
}

BackEndKind cc3DMouseSupervisor::openKind() const
{
	return m_slot.kind();
}

void cc3DMouseSupervisor::start()
{
	if (!m_started)
	{
		m_started = true;
		// macOS: the helper test starts a process and waits for it. macOS and Linux reconcile at the start and at each user action.
		if (m_config.runTimer && m_config.platform == Platform::Windows)
		{
			m_timer->start();
		}
	}
	reconcile(WarningCause::Open);
}

void cc3DMouseSupervisor::tick()
{
	++m_tickCount;
	reconcile(WarningCause::Timer);
	m_slot.supervise();
}

void cc3DMouseSupervisor::mainWindowReady()
{
	m_mainWindowReady = true;
	if (m_dialogWaiting)
	{
		m_dialogWaiting = false;
		postDialog();
	}
}

void cc3DMouseSupervisor::pick(Setting setting)
{
	cc3DMouse::WriteSetting(*m_config.store, setting);
	m_setting = cc3DMouse::ReadEffectiveSetting(*m_config.store, m_config.platform, m_config.build);
	for (const auto& item : m_settingActions)
	{
		item.second->setChecked(item.first == m_setting.value());
	}
	reconcile(WarningCause::Open);
}

void cc3DMouseSupervisor::reconcile(WarningCause cause)
{
	// Waiting calls merge into one. A user action (Open) wins over the timer: it retries a failed open.
	if (!m_pending || cause == WarningCause::Open)
	{
		m_pendingCause = cause;
	}
	m_pending = true;
	drive();
}

void cc3DMouseSupervisor::drive()
{
	if (!m_started || m_running)
	{
		// Before start: start runs it. During a run: the outer run runs one more time.
		return;
	}

	RunFlag running(m_running);
	while (m_pending)
	{
		const int depth = m_config.callbackDepth ? m_config.callbackDepth() : 0;
		if (depth > 0)
		{
			// No back-end change while a navlib callback is on the stack: one queued call of itself
			if (!m_queued)
			{
				m_queued = true;
				QMetaObject::invokeMethod(
				    this, [this]()
				    {
					    m_queued = false;
					    drive(); },
				    Qt::QueuedConnection);
			}
			return;
		}

		const WarningCause cause = m_pendingCause;
		m_pending                = false;
		runOnce(cause);
	}
}

void cc3DMouseSupervisor::runOnce(WarningCause cause)
{
	const cc3DMouse::DriverState driver  = m_config.driverProbe ? m_config.driverProbe() : cc3DMouse::DriverState{};
	const bool                   enabled = m_enableAction->isChecked();
	const Selection              wanted  = cc3DMouse::Select(m_config.platform, m_config.build, enabled, m_setting, driver.runs);

	const BackEndKind kind             = wanted.kind();
	const bool        held             = (m_slot.kind() != BackEndKind::None);
	const bool        newDriverProcess = (kind == BackEndKind::Navlib && driver.processId != m_lastProcessId);

	bool replace = false;
	if (kind != m_last.kind())
	{
		replace = true; // other back end
	}
	else if (kind == BackEndKind::None)
	{
		replace = false; // the reason or the "Enable" state may differ: status only
	}
	else if (newDriverProcess)
	{
		replace = true; // other driver process: close the session and open it again
	}
	else if (!held)
	{
		// The last open failed. A user action tries again; the timer tries again only a Navlib open, after the delay.
		replace = (cause == WarningCause::Open) || (kind == BackEndKind::Navlib && m_tickCount >= m_nextNavlibTry);
	}
	// Same back end, open: the warning flag may differ, which opens and closes nothing

	OpenOutcome outcome   = m_lastOutcome;
	long        errorCode = m_lastError;
	if (kind == BackEndKind::None)
	{
		outcome   = OpenOutcome::Open;
		errorCode = 0;
	}

	if (replace)
	{
		errorCode = m_slot.replace(wanted);
		outcome   = OutcomeOf(wanted, m_slot.kind());

		const bool opened = (m_slot.kind() != BackEndKind::None);
		if (kind == BackEndKind::Navlib && !opened)
		{
			if (newDriverProcess)
			{
				m_retryRuns = 0; // a new driver process starts a new delay
			}
			m_retryRuns     = (m_retryRuns == 0) ? 1 : std::min(m_retryRuns * 2, m_maxRetryRuns);
			m_nextNavlibTry = m_tickCount + static_cast<quint64>(m_retryRuns);
		}
		else
		{
			m_retryRuns = 0;
		}
		if (kind == BackEndKind::Navlib)
		{
			m_lastProcessId = driver.processId;
		}

		// The dialog only after the open, and never from inside this function
		if (opened && wanted.warning()
		    && cc3DMouse::WarningFormFor(m_config.platform, m_config.build, m_setting, cause) == cc3DMouse::WarningForm::DialogAndLine)
		{
			requestDialog();
		}
	}

	m_last        = wanted;
	m_lastOutcome = outcome;
	m_lastError   = errorCode;
	setStatus(wanted, outcome, errorCode);
}

void cc3DMouseSupervisor::setStatus(const Selection& selection, OpenOutcome outcome, long errorCode)
{
	// A log line and the status item only when the result changes
	const QString text = cc3DMouse::StatusText(selection, outcome, errorCode);
	if (text == m_statusText)
	{
		return;
	}
	m_statusText = text;
	m_statusAction->setText(text);

	const QString line = LinePrefix + text;
	switch (LevelOf(selection, outcome))
	{
	case cc3DMouseLog::Level::Print:
		cc3DMouseLog::Print(line);
		return;
	case cc3DMouseLog::Level::Warning:
		cc3DMouseLog::Warning(line);
		return;
	}
}

void cc3DMouseSupervisor::requestDialog()
{
	if (!m_mainWindowReady)
	{
		m_dialogWaiting = true; // mainWindowReady lets it go
		return;
	}
	postDialog();
}

void cc3DMouseSupervisor::postDialog()
{
	if (m_dialogQueued)
	{
		return; // one request at a time
	}
	m_dialogQueued = true;
	QMetaObject::invokeMethod(
	    this, [this]()
	    {
		    m_dialogQueued = false;
		    if (m_config.presenter)
		    {
			    m_config.presenter(cc3DMouse::DoubleInputDialogText(m_config.platform));
		    } },
	    Qt::QueuedConnection);
}
