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

#include "ccNavlibBackEnd.h"

// Local
#include "ccNavSessionBackEnd.h"
#include "ccNavlibPort.h"

// CCPluginAPI
#include <ccMainAppInterface.h>

// System
#include <memory>

cc3DMouseOpenResult ccNavlibOpenBackEnd(const ccNavlibBackEndConfig& config, QObject* parent)
{
	ccMainAppInterface* app = config.app;

	ccNavSessionBackEndConfig session;
	session.applicationName = config.navlibName;
	session.activeWindow    = [app]()
	{ return app->getActiveGLWindow(); };
	session.viewFinder       = config.viewFinder;
	session.selectedEntities = [app]() -> const ccHObject::Container&
	{ return app->getSelectedEntities(); };
	// applicationActive and clock_ms stay empty: the product rules

	return ccNavSessionBackEnd::Open(session, std::make_unique<ccNavlibPort>(ccNavlibRealFunctions()), parent);
}
