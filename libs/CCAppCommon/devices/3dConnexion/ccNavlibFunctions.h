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

// Navlib adapter (OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB): SDK types allowed here only

// 3DxWare SDK 4 (the builder's own copy, TDxWare_SDK_DIR)
#include <navlib/navlib.h>

// System
#include <cstddef>

//! The navlib functions that the product port calls
/** The product holds one set: ccNavlibRealFunctions(). The adapter tests give fakes.
**/
struct ccNavlibFunctions
{
	long (*create)(navlib::nlHandle_t*, const char*, const navlib::accessor_t[], size_t, const navlib::nlCreateOptions_t*);
	long (*close)(navlib::nlHandle_t);
	long (*read)(navlib::nlHandle_t, navlib::property_t, navlib::value_t*);
	long (*write)(navlib::nlHandle_t, navlib::property_t, const navlib::value_t*);
	navlib::propertyType_t (*getType)(navlib::property_t);
	bool (*libraryPresent)(); // TDxNavLib.dll loads
};

//! The real navlib functions (the TDxNavLib.lib stub, which loads TDxNavLib.dll)
/** ccNavlibRealFunctions.cpp is the only code that names NlCreate, NlClose, NlReadValue, NlWriteValue and NlGetType.
**/
const ccNavlibFunctions& ccNavlibRealFunctions();
