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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

// Local
#include "CCAppCommon.h"

// Qt
#include <QString>

//! The 3D mouse SDK credit for the About box (3DxWare SDK license, section 2: attribution to 3Dconnexion)
/** \return the credit text in a build with OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB (CC_3DMOUSE_NAVLIB), else an empty text
**/
CCAPPCOMMON_LIB_API QString cc3DMouseSdkCredit();
