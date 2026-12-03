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

#include "ccNavPort.h"
#include "ccNavlibFunctions.h"

// Qt
#include <QString>
#include <QtGlobal>

// System
#include <optional>
#include <vector>

//! The product port: the navlib functions behind ccNavPort (spec, "Session life")
/** By construction:
    - create calls no navlib function but close when libraryPresent() is false (Review Focus 1): it closes an open
      instance, then returns LibraryMissing;
    - create passes bMultiThreaded = false and options = none;
    - each accessor table entry points to the one adapter entry pair, and the entries call only
      ccNavSessionCore::Get and Set (the guard); a property that the SDK table gives no navlib write has no fnSet;
    - view.fov, view.focusDistance and hit.aperture convert with the type that getType gives, asked in create
      after the library test and before the navlib create (the answer of the loaded library).
    One instance per session; it closes its navlib instance in close and in its destructor.
**/
class ccNavlibPort final : public ccNavPort
{
  public:
	//! The result of create when TDxNavLib.dll does not load (no navlib create call; an open instance is closed)
	/** It differs from ccNavSessionCore::OpenRefused (-1), so the caller can tell the two reasons apart.
	**/
	static constexpr long LibraryMissing = -2;

	explicit ccNavlibPort(const ccNavlibFunctions& functions);
	//! Closes the navlib instance
	~ccNavlibPort() override;

	ccNavlibPort(const ccNavlibPort&)            = delete;
	ccNavlibPort& operator=(const ccNavlibPort&) = delete;

	//! The accessor table. Each entry points to the one adapter entry pair.
	/** One entry for each ccNav::Property; the cookie is the param of each entry.
	**/
	static std::vector<navlib::accessor_t> AccessorTable(quint64 cookie);

	//! Creates the navlib instance (an open one is closed first)
	long create(const QString& applicationName, quint64 cookie) override;
	//! Closes the navlib instance (no-op when none is open)
	void close() override;
	//! Writes one property to the navlib instance; an error code when none is open or the value is empty
	long write(ccNav::Property property, const ccNav::Value& value) override;

  private:
	//! The adapter entry pair (the accessor table points only to these)
	static long __cdecl GetEntry(navlib::param_t param, navlib::property_t name, navlib::value_t* value) noexcept;
	static long __cdecl SetEntry(navlib::param_t param, navlib::property_t name, const navlib::value_t* value) noexcept;

	//! The navlib type of a property: the getType answer for the three two-type properties, else the SDK table type
	navlib::propertyType_t wireType(ccNav::Property property) const;

	const ccNavlibFunctions m_functions;
	//! The getType answers of view.fov, view.focusDistance and hit.aperture (float_type or double_type)
	navlib::propertyType_t m_fovType           = navlib::float_type;
	navlib::propertyType_t m_focusDistanceType = navlib::float_type;
	navlib::propertyType_t m_apertureType      = navlib::float_type;
	//! The table given to create (kept while the instance is open)
	std::vector<navlib::accessor_t> m_table;
	navlib::nlHandle_t              m_handle = INVALID_NAVLIB_HANDLE;
	//! The cookie of the registration that the adapter get entry reads (see the .cpp); nullopt: not registered
	std::optional<quint64> m_cookie;
};
