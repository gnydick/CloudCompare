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

#include "ccNavTypes.h"

// 3DxWare SDK 4 (the builder's own copy, TDxWare_SDK_DIR)
#include <navlib/navlib.h>

// System
#include <array>
#include <optional>

//! The number of ccNav::Property values (CoordinateSystem .. PointerPosition)
constexpr std::size_t ccNavlibPropertyCount = static_cast<std::size_t>(ccNav::Property::PointerPosition) + 1;

//! Each ccNav::Property once (the accessor table has one entry for each)
const std::array<ccNav::Property, ccNavlibPropertyCount>& ccNavlibProperties();

//! The SDK name of a property (an SDK constant of navlib.h)
const char* ccNavlibPropertyName(ccNav::Property property);
//! The property of an SDK name; nullopt for a name that the design does not answer (e.g. pivot.user, events.keyPress)
std::optional<ccNav::Property> ccNavlibPropertyFromName(const char* name);

//! The type of a property in the SDK table (navlib.h propertyDescription)
navlib::propertyType_t ccNavlibSdkType(ccNav::Property property);
//! The SDK table gives the navlib write access to the property (ewrite_access or eread_write_access): the table entry has fnSet
bool ccNavlibHasSetter(ccNav::Property property);

//! Converts a navlib value to the core value of a property
/** float_type and double_type both give a double for a property of either type (the two-type properties).
    \return false (out unchanged) when the value type does not fit the SDK type of the property
**/
bool ccNavlibToCore(const navlib::value_t& in, ccNav::Property property, ccNav::Value& out);
//! Converts a core value to a navlib value
/** wireType chooses float_type or double_type for a double; the other alternatives have one navlib type.
    A matrix keeps the order of ccGLMatrixd::data(): value i goes to member i (m00, m01, ..., m33).
    std::monostate leaves out unchanged.
**/
void ccNavlibFromCore(const ccNav::Value& in, navlib::propertyType_t wireType, navlib::value_t& out);

//! The navlib result code of an accessor result (Ok: 0)
long ccNavlibResultCode(ccNav::Result result);
