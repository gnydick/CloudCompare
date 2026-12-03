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

// Local
#include "CCAppCommon.h"

// Qt
#include <QObject>
#include <QString>

// System
#include <functional>
#include <memory>
#include <vector>

class QMenu;
class QSettings;

class ccGLWindowInterface;
class ccMainAppInterface;
class cc3DMouseSupervisor;

//! The data that each application gives the 3D mouse manager (spec, "ccViewer")
struct cc3DMouseAppConfig
{
	ccMainAppInterface*                             app = nullptr; //!< not owned; must outlive the manager
	QString                                         hidName;       //!< "CloudCompare" or "ccViewer" (HID and macOS driver client)
	QString                                         navlibName;    //!< "CloudCompare3DAccel" or "ccViewer3DAccel" (Navlib driver profile)
	std::function<ccGLWindowInterface*(int viewID)> viewFinder;    //!< the open view with this ID, else nullptr
};

//! The 3D mouse of an application: one supervisor (the back-end slot, the menu, the timer), its store and its factory
/** The supervisor dies first (the destructor deletes it before any other member),
    so the open back end closes while the store, the factory and the handlers still exist.
**/
class CCAPPCOMMON_LIB_API cc3DMouseManager : public QObject
{
	Q_OBJECT

  public:
	//! Builds the supervisor and runs its first reconcile (the open of the selected back end)
	cc3DMouseManager(const cc3DMouseAppConfig& config, QObject* parent);
	~cc3DMouseManager() override;

	//! Gets the menu associated with the 3D mouse
	QMenu* menu();

	//! The main window is visible and the splash screen is closed: a waiting Direct HID dialog can show
	void mainWindowReady();

  private:
	//! The back end of the wrapper Mouse3DInput (HID, macOS driver client, old 3DxWare); defined in the .cpp
	class InputBackEnd;
	//! The factory of the supervisor; defined in the .cpp
	class Factory;

	void on3DMouseKeyUp(int key);
	void on3DMouseCMDKeyUp(int cmd);
	void on3DMouseKeyDown(int key);
	void on3DMouseCMDKeyDown(int cmd);
	void on3DMouseMove(std::vector<float>& vec);
	void on3DMouseReleased();

	const cc3DMouseAppConfig m_config;

	// Member order: the supervisor is the last member, so it would also die first.
	// The destructor deletes it explicitly before the body ends all the same.
	std::unique_ptr<QSettings>           m_store;
	std::unique_ptr<Factory>             m_factory;
	std::unique_ptr<cc3DMouseSupervisor> m_supervisor;
};
