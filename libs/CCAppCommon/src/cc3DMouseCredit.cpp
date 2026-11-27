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

#include "../include/cc3DMouseCredit.h"

QString cc3DMouseSdkCredit()
{
#ifdef CC_3DMOUSE_NAVLIB
	// the text that the SDK license gives (spec, "SDK license and the public contribution")
	return QStringLiteral("3D input device development tools and related technology are provided under license from 3Dconnexion. "
	                      "\u00A9 3Dconnexion 1992 - 2025. All rights reserved.");
#else
	// a build with no 3Dconnexion SDK part
	return {};
#endif
}
