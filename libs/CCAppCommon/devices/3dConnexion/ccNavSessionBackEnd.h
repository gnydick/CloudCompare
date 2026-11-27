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
#include "ccNavPort.h"

// qCC_db
#include <ccHObject.h>

// Qt
#include <QMetaObject>
#include <QString>
#include <QtGlobal>

// System
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

class ccGLWindowInterface;
class ccNavSessionCore;
class cc3DMouseView;

//! The views and the state that the Navlib session back end reads (no SDK)
struct ccNavSessionBackEndConfig
{
	QString                                         applicationName;  //!< the driver profile name (e.g. "CloudCompare3DAccel")
	std::function<ccGLWindowInterface*()>           activeWindow;     //!< the active 3D view, or nullptr; empty function: no view
	std::function<ccGLWindowInterface*(int viewID)> viewFinder;       //!< the open view with this ID, or nullptr; empty function: none
	std::function<const ccHObject::Container&()>    selectedEntities; //!< empty function: no selection

	//! Test seams. Empty: the product rule.
	std::function<bool()>   applicationActive; //!< empty: cc3DMouseApplicationActive()
	std::function<qint64()> clock_ms;          //!< empty: the session's monotonic clock
};

//! The Navlib back end: one port and one session core over the views of the application (no SDK)
/** By construction:
    - the session core gets each view only through this class: each view that the session core uses
      has its camera signals connected to the session (direct connections, made before the view is returned);
    - the five camera signals go to onExternalCameraChange, aboutToClose to onViewAboutToClose;
      a direct connection runs inside the own-write mark of the session (a queued one would arrive after it);
    - the class keeps the connected view IDs and their connections, and no view pointer;
    - supervise() and QGuiApplication::applicationStateChanged run checkTarget();
    - doClose closes the session (its motion end, then the port close); the session dies before the port.
    The product port is ccNavlibPort (ccNavlibOpenBackEnd). The tests give a fake port.
**/
class ccNavSessionBackEnd final : public cc3DMouseBackEnd
{
	//! Only Open builds the class (cc3DMouseMakeBackEnd needs a public constructor)
	struct Key
	{
		explicit Key() = default;
	};

  public:
	//! Builds the back end and opens the session. An empty backEnd is a failed open (errorCode: the open result).
	static cc3DMouseOpenResult Open(const ccNavSessionBackEndConfig& config, std::unique_ptr<ccNavPort> port, QObject* parent);

	ccNavSessionBackEnd(Key, const ccNavSessionBackEndConfig& config, std::unique_ptr<ccNavPort> port, QObject* parent);
	~ccNavSessionBackEnd() override;

	cc3DMouse::BackEndKind kind() const override;

	//! The supervisor tick: one checkTarget run of the session (a held motion with no frame ends there)
	void supervise() override;

	//! The view IDs whose camera signals reach the session now
	std::set<int> connectedViewIDs() const;

  protected:
	void doClose() override;

  private:
	//! The view object of a window for one call of the session; it connects the window first
	std::unique_ptr<cc3DMouseView> viewOf(ccGLWindowInterface* win);
	//! Connects the camera signals and aboutToClose of a window at the first use of its ID
	void connectView(ccGLWindowInterface& win);
	//! Ends the connections of a view ID (aboutToClose)
	void forgetView(int viewID);

	const ccNavSessionBackEndConfig m_config;
	//! The port lives longer than the session (the session calls it until its close)
	const std::unique_ptr<ccNavPort> m_port;
	//! The connections of each connected view ID
	std::map<int, std::vector<QMetaObject::Connection>> m_connections;
	std::unique_ptr<ccNavSessionCore>                    m_session;
};
