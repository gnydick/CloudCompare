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

#include "cc3DMouseManager.h"

// Local
#include "Mouse3DInput.h"
#include "cc3DMouseBackEnd.h"
#include "cc3DMouseDriverProbe.h"
#include "cc3DMouseLog.h"
#include "cc3DMouseSelection.h"
#include "cc3DMouseSupervisor.h"
#include "cc3DMouseViewHelpers.h"
#include "ccNavSessionCore.h"

// CCCoreLib
#include <CCPlatform.h>

// CCPluginAPI
#include <ccMainAppInterface.h>

// qCC_glWindow
#include <ccGLWindowInterface.h>

// Qt
#include <QGuiApplication>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>

// System
#include <utility>

//! Returns whether CloudCompare is the active application
/** The hidapi backend reads the device directly, so it keeps receiving input
    while another application is in front.
**/
static bool IsApplicationActive()
{
	return QGuiApplication::applicationState() == Qt::ApplicationActive;
}

//! The platform of this build
static cc3DMouse::Platform ThisPlatform()
{
#if defined(CC_WINDOWS)
	return cc3DMouse::Platform::Windows;
#elif defined(CC_MAC_OS)
	return cc3DMouse::Platform::MacOS;
#else
	return cc3DMouse::Platform::Linux;
#endif
}

//! The 3D mouse options of this build
/** This file builds only in a 3D mouse build: the HID branch or the old 3DxWare branch of the CMake file.
**/
static cc3DMouse::BuildOptions ThisBuild()
{
	cc3DMouse::BuildOptions build;
#ifdef CC_3DMOUSE_HID
	build.hid = true;
#else
	build.old3DxWare = true;
#endif
#ifdef CC_3DMOUSE_NAVLIB
	build.navlib = true;
#endif
	return build;
}

// ---------------------------------------------------------------------------
// Back end of the wrapper Mouse3DInput

//! HID, the macOS driver client, or old 3DxWare: one Mouse3DInput, deleted with the back end
/** The worker's queued input ends at the Mouse3DInput (HIDWorker's constructor), and the unique_ptr deletes it
    at once with the back end (no deleteLater): the input that it queued moves no view.
    Its six signals go to the handlers of the manager in a direct call.
**/
class cc3DMouseManager::InputBackEnd : public cc3DMouseBackEnd
{
  public:
	//! The only maker: a back end exists only for a wrapper that connected
	static cc3DMouseOpenResult Open(cc3DMouseManager& manager, const cc3DMouse::Selection& selection)
	{
		auto input = std::make_unique<Mouse3DInput>(nullptr);
		if (!input->connect(manager.m_config.app->getMainWindow(), manager.m_config.hidName, selection))
		{
			return {}; // the wrapper and HIDWorker have written the reason
		}

		cc3DMouseOpenResult result;
		result.backEnd = cc3DMouseMakeBackEnd<InputBackEnd>(manager, std::move(input));
		return result;
	}

	//! Use Open (the type is private to the manager: no other code can name it)
	InputBackEnd(cc3DMouseManager& manager, std::unique_ptr<Mouse3DInput> input)
	    : m_manager(manager)
	    , m_input(std::move(input))
	    , m_kind(m_input->openKind())
	{
		Mouse3DInput* source = m_input.get();
		connect(source, &Mouse3DInput::sigMove3d, &manager, &cc3DMouseManager::on3DMouseMove, Qt::DirectConnection);
		connect(source, &Mouse3DInput::sigReleased, &manager, &cc3DMouseManager::on3DMouseReleased, Qt::DirectConnection);
		connect(source, &Mouse3DInput::sigOn3DMouseKeyDown, &manager, &cc3DMouseManager::on3DMouseKeyDown, Qt::DirectConnection);
		connect(source, &Mouse3DInput::sigOn3DMouseKeyUp, &manager, &cc3DMouseManager::on3DMouseKeyUp, Qt::DirectConnection);
		connect(source, &Mouse3DInput::sigOn3DMouseCMDKeyDown, &manager, &cc3DMouseManager::on3DMouseCMDKeyDown, Qt::DirectConnection);
		connect(source, &Mouse3DInput::sigOn3DMouseCMDKeyUp, &manager, &cc3DMouseManager::on3DMouseCMDKeyUp, Qt::DirectConnection);

		// The motion state, for the motion end of a close (after the handlers)
		connect(
		    source, &Mouse3DInput::sigMove3d, this, [this](std::vector<float>&)
		    { m_inMotion = true; },
		    Qt::DirectConnection);
		connect(
		    source, &Mouse3DInput::sigReleased, this, [this]()
		    { m_inMotion = false; },
		    Qt::DirectConnection);
	}

	cc3DMouse::BackEndKind kind() const override
	{
		return m_kind;
	}

	//! No timer work: the HID worker and the driver client end a motion with their own release signal
	void supervise() override {}

  protected:
	void doClose() override
	{
		// A close during a motion runs the motion end first
		if (m_inMotion)
		{
			m_inMotion = false;
			m_manager.on3DMouseReleased();
		}
		// The worker thread stops and joins here, before the next open
		m_input->disconnectDriver();
	}

  private:
	cc3DMouseManager&                   m_manager;
	const std::unique_ptr<Mouse3DInput> m_input;
	const cc3DMouse::BackEndKind        m_kind;
	bool                                m_inMotion = false;
};

// ---------------------------------------------------------------------------
// Factory

//! Opens the back end of a selection (the supervisor's slot is its only caller)
class cc3DMouseManager::Factory : public cc3DMouseBackEndFactory
{
  public:
	explicit Factory(cc3DMouseManager& manager)
	    : m_manager(manager)
	{
	}

	cc3DMouseOpenResult open(const cc3DMouse::Selection& selection) override
	{
		switch (selection.kind())
		{
		case cc3DMouse::BackEndKind::None: // the slot opens nothing for None
			return {};
		case cc3DMouse::BackEndKind::Navlib:
		{
			// Not yet a Navlib back end (#53 plan, Task 11 replaces this open): a failed open with the code of
			// ccNavlibPort::LibraryMissing (that header includes the SDK, so this file does not include it)
			cc3DMouseOpenResult result;
			result.errorCode = -2;
			return result;
		}
		case cc3DMouse::BackEndKind::HID:
		case cc3DMouse::BackEndKind::MacDriverClient:
		case cc3DMouse::BackEndKind::MacDriverClientThenHID:
		case cc3DMouse::BackEndKind::Old3DxWare:
			return InputBackEnd::Open(m_manager, selection);
		}
		return {};
	}

  private:
	cc3DMouseManager& m_manager;
};

// ---------------------------------------------------------------------------
// Manager

cc3DMouseManager::cc3DMouseManager(const cc3DMouseAppConfig& config, QObject* parent)
    : QObject(parent)
    , m_config(config)
    , m_store(std::make_unique<QSettings>())
    , m_factory(std::make_unique<Factory>(*this))
{
	cc3DMouseSupervisor::Config supervisorConfig;
	supervisorConfig.platform    = ThisPlatform();
	supervisorConfig.build       = ThisBuild();
	supervisorConfig.store       = m_store.get();
	supervisorConfig.factory     = m_factory.get();
	supervisorConfig.driverProbe = &cc3DMouseDriverProbe;

	ccMainAppInterface* app        = m_config.app;
	supervisorConfig.presenter     = [app](const QString& text)
	{ QMessageBox::warning(app->getMainWindow(), tr("3D mouse"), text); };
	supervisorConfig.callbackDepth = &ccNavSessionCore::CallbackDepth;

	// No QObject parent: a child would die after the store and the factory (in ~QObject)
	m_supervisor = std::make_unique<cc3DMouseSupervisor>(supervisorConfig, nullptr);
	m_supervisor->start();
}

cc3DMouseManager::~cc3DMouseManager()
{
	// The supervisor first: it closes the open back end, whose close reads the factory's slot,
	// calls the handlers of this manager and stops the HID worker; the store and the factory still exist.
	m_supervisor.reset();
}

QMenu* cc3DMouseManager::menu()
{
	return m_supervisor->menu();
}

void cc3DMouseManager::mainWindowReady()
{
	m_supervisor->mainWindowReady();
}

void cc3DMouseManager::on3DMouseKeyUp(int)
{
	// nothing right now
}

void cc3DMouseManager::on3DMouseCMDKeyUp(int)
{
	// nothing right now
}

void cc3DMouseManager::on3DMouseKeyDown(int key)
{
	if (!IsApplicationActive())
		return;

	switch (key)
	{
		// ccLog::Print(QString("on3DMouseKeyDown Key = %1").arg(key));
	case Mouse3DInput::V3DK_MENU:
		// should be handled by the driver now!
		break;
	case Mouse3DInput::V3DK_FIT:
	{
		if (m_config.app->getSelectedEntities().empty())
		{
			m_config.app->setGlobalZoom();
		}
		else
		{
			m_config.app->zoomOnSelectedEntities();
		}
	}
	break;
	case Mouse3DInput::V3DK_TOP:
		m_config.app->setView(CC_TOP_VIEW);
		break;
	case Mouse3DInput::V3DK_LEFT:
		m_config.app->setView(CC_LEFT_VIEW);
		break;
	case Mouse3DInput::V3DK_RIGHT:
		m_config.app->setView(CC_RIGHT_VIEW);
		break;
	case Mouse3DInput::V3DK_FRONT:
		m_config.app->setView(CC_FRONT_VIEW);
		break;
	case Mouse3DInput::V3DK_BOTTOM:
		m_config.app->setView(CC_BOTTOM_VIEW);
		break;
	case Mouse3DInput::V3DK_BACK:
		m_config.app->setView(CC_BACK_VIEW);
		break;
	case Mouse3DInput::V3DK_ROTATE:
		// should be handled by the driver now!
		break;
	case Mouse3DInput::V3DK_PANZOOM:
		// should be handled by the driver now!
		break;
	case Mouse3DInput::V3DK_ISO1:
		m_config.app->setView(CC_ISO_VIEW_1);
		break;
	case Mouse3DInput::V3DK_ISO2:
		m_config.app->setView(CC_ISO_VIEW_2);
		break;
	case Mouse3DInput::V3DK_PLUS:
		// should be handled by the driver now!
		break;
	case Mouse3DInput::V3DK_MINUS:
		// should be handled by the driver now!
		break;
	case Mouse3DInput::V3DK_DOMINANT:
		// should be handled by the driver now!
		break;
	case Mouse3DInput::V3DK_CW:
	case Mouse3DInput::V3DK_CCW:
	{
		ccGLWindowInterface* activeWin = m_config.app->getActiveGLWindow();
		if (activeWin != nullptr)
		{
			CCVector3d  axis(0, 0, -1);
			CCVector3d  trans(0, 0, 0);
			ccGLMatrixd mat;
			double      angle = M_PI / 2;
			if (key == Mouse3DInput::V3DK_CCW)
			{
				angle = -angle;
			}
			mat.initFromParameters(angle, axis, trans);
			activeWin->rotateBaseViewMat(mat);
			activeWin->redraw();
		}
	}
	break;
	case Mouse3DInput::V3DK_ESC:
	case Mouse3DInput::V3DK_ALT:
	case Mouse3DInput::V3DK_SHIFT:
	case Mouse3DInput::V3DK_CTRL:
	default:
		cc3DMouseLog::Warning(cc3DMouseLog::Prefix() + QStringLiteral("This button is not handled (yet)"));
		// TODO
		break;
	}
}

void cc3DMouseManager::on3DMouseCMDKeyDown(int cmd)
{
	if (!IsApplicationActive())
		return;

	switch (cmd)
	{
	// ccLog::Print(QString("on3DMouseCMDKeyDown Cmd = %1").arg(cmd));
	case Mouse3DInput::V3DCMD_VIEW_FIT:
	{
		if (m_config.app->getSelectedEntities().empty())
		{
			m_config.app->setGlobalZoom();
		}
		else
		{
			m_config.app->zoomOnSelectedEntities();
		}
	}
	break;
	case Mouse3DInput::V3DCMD_VIEW_TOP:
		m_config.app->setView(CC_TOP_VIEW);
		break;
	case Mouse3DInput::V3DCMD_VIEW_LEFT:
		m_config.app->setView(CC_LEFT_VIEW);
		break;
	case Mouse3DInput::V3DCMD_VIEW_RIGHT:
		m_config.app->setView(CC_RIGHT_VIEW);
		break;
	case Mouse3DInput::V3DCMD_VIEW_FRONT:
		m_config.app->setView(CC_FRONT_VIEW);
		break;
	case Mouse3DInput::V3DCMD_VIEW_BOTTOM:
		m_config.app->setView(CC_BOTTOM_VIEW);
		break;
	case Mouse3DInput::V3DCMD_VIEW_BACK:
		m_config.app->setView(CC_BACK_VIEW);
		break;
	case Mouse3DInput::V3DCMD_VIEW_ISO1:
		m_config.app->setView(CC_ISO_VIEW_1);
		break;
	case Mouse3DInput::V3DCMD_VIEW_ISO2:
		m_config.app->setView(CC_ISO_VIEW_2);
		break;
	case Mouse3DInput::V3DCMD_VIEW_ROLLCW:
	case Mouse3DInput::V3DCMD_VIEW_ROLLCCW:
	{
		ccGLWindowInterface* activeWin = m_config.app->getActiveGLWindow();
		if (activeWin != nullptr)
		{
			CCVector3d  axis(0, 0, -1);
			CCVector3d  trans(0, 0, 0);
			ccGLMatrixd mat;
			double      angle = M_PI / 2;
			if (cmd == Mouse3DInput::V3DCMD_VIEW_ROLLCCW)
			{
				angle = -angle;
			}
			mat.initFromParameters(angle, axis, trans);
			activeWin->rotateBaseViewMat(mat);
			activeWin->redraw();
		}
	}
	break;
	case Mouse3DInput::V3DCMD_VIEW_SPINCW:
	case Mouse3DInput::V3DCMD_VIEW_SPINCCW:
	{
		ccGLWindowInterface* activeWin = m_config.app->getActiveGLWindow();
		if (activeWin != nullptr)
		{
			CCVector3d  axis(0, 1, 0);
			CCVector3d  trans(0, 0, 0);
			ccGLMatrixd mat;
			double      angle = M_PI / 2;
			if (cmd == Mouse3DInput::V3DCMD_VIEW_SPINCCW)
			{
				angle = -angle;
			}
			mat.initFromParameters(angle, axis, trans);
			activeWin->rotateBaseViewMat(mat);
			activeWin->redraw();
		}
	}
	case Mouse3DInput::V3DCMD_VIEW_TILTCW:
	case Mouse3DInput::V3DCMD_VIEW_TILTCCW:
	{
		ccGLWindowInterface* activeWin = m_config.app->getActiveGLWindow();
		if (activeWin != nullptr)
		{
			CCVector3d  axis(1, 0, 0);
			CCVector3d  trans(0, 0, 0);
			ccGLMatrixd mat;
			double      angle = M_PI / 2;
			if (cmd == Mouse3DInput::V3DCMD_VIEW_TILTCCW)
			{
				angle = -angle;
			}
			mat.initFromParameters(angle, axis, trans);
			activeWin->rotateBaseViewMat(mat);
			activeWin->redraw();
		}
	}
	break;
	default:
		cc3DMouseLog::Warning(cc3DMouseLog::Prefix() + QStringLiteral("This button is not handled (yet)"));
		// TODO
		break;
	}
}

void cc3DMouseManager::on3DMouseMove(std::vector<float>& vec)
{
	if (!IsApplicationActive())
		return;

	ccGLWindowInterface* win = m_config.app->getActiveGLWindow();
	if (win == nullptr)
		return;

	Mouse3DInput::Apply(vec, win);
}

void cc3DMouseManager::on3DMouseReleased()
{
	// the release steps (the same helper as the Navlib motion end)
	cc3DMouseEndMotion(m_config.app->getActiveGLWindow());
}
