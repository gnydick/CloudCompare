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

// Navlib adapter (OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB). This header names no SDK type.

#include "cc3DMouseBackEnd.h"

// Qt
#include <QString>

// System
#include <functional>

class QObject;
class ccGLWindowInterface;
class ccMainAppInterface;

//! The application data of the Navlib back end
struct ccNavlibBackEndConfig
{
	ccMainAppInterface*                             app = nullptr; //!< not owned; must outlive the back end
	QString                                         navlibName;    //!< the driver profile name ("CloudCompare3DAccel")
	std::function<ccGLWindowInterface*(int viewID)> viewFinder;    //!< the open view with this ID, else nullptr
};

//! Opens the Navlib back end of the application: the product port (the real navlib functions) and one session
/** An empty backEnd is a failed open; errorCode is the open result (e.g. ccNavlibPort::LibraryMissing).
**/
cc3DMouseOpenResult ccNavlibOpenBackEnd(const ccNavlibBackEndConfig& config, QObject* parent);
