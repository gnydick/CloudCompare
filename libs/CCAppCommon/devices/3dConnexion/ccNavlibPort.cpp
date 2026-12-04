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

#include "ccNavlibPort.h"

#include "ccNavSessionCore.h"
#include "ccNavlibValue.h"

// Qt
#include <QByteArray>

// System
#include <map>
#include <variant>

using ccNav::Property;
using ccNav::Result;
using ccNav::Value;

namespace
{
	//! The port of each cookie with a navlib instance (GUI thread only)
	/** The get entry reads it to convert a double with the getType answer of its port. It reads it only after
	    ccNavSessionCore::Get gave Ok, so only on the GUI thread (the guard refuses each other thread).
	    create registers before the navlib create (a callback can arrive inside it); close and the destructor unregister.
	**/
	std::map<quint64, const ccNavlibPort*>& Ports()
	{
		static std::map<quint64, const ccNavlibPort*> ports;
		return ports;
	}

	//! A getType answer: float_type or double_type; another answer gives the SDK table type
	navlib::propertyType_t RealType(const ccNavlibFunctions& functions, Property property)
	{
		const navlib::propertyType_t type = functions.getType(ccNavlibPropertyName(property));
		return (type == navlib::float_type || type == navlib::double_type) ? type : ccNavlibSdkType(property);
	}
} // namespace

ccNavlibPort::ccNavlibPort(const ccNavlibFunctions& functions)
    : m_functions(functions)
{
}

ccNavlibPort::~ccNavlibPort()
{
	close();
}

std::vector<navlib::accessor_t> ccNavlibPort::AccessorTable(quint64 cookie)
{
	std::vector<navlib::accessor_t> table;
	table.reserve(ccNavlibPropertyCount);
	for (Property property : ccNavlibProperties())
	{
		table.push_back({ccNavlibPropertyName(property),
		                 &ccNavlibPort::GetEntry,
		                 ccNavlibHasSetter(property) ? &ccNavlibPort::SetEntry : nullptr,
		                 static_cast<navlib::param_t>(cookie)});
	}
	return table;
}

long ccNavlibPort::create(const QString& applicationName, quint64 cookie)
{
	// each path below starts with no instance: an open one closes first
	close();

	// Review Focus 1: no navlib create runs when TDxNavLib.dll does not load
	if (!m_functions.libraryPresent())
	{
		return LibraryMissing;
	}

	m_fovType           = RealType(m_functions, Property::ViewFov);
	m_focusDistanceType = RealType(m_functions, Property::ViewFocusDistance);
	m_apertureType      = RealType(m_functions, Property::HitAperture);

	m_table = AccessorTable(cookie);
	Ports()[cookie] = this;
	m_cookie        = cookie;

	const QByteArray              name = applicationName.toUtf8();
	const navlib::nlCreateOptions_t options{static_cast<uint32_t>(sizeof(navlib::nlCreateOptions_t)), false, navlib::none};
	navlib::nlHandle_t            handle = INVALID_NAVLIB_HANDLE;
	long                          result = m_functions.create(&handle, name.constData(), m_table.data(), m_table.size(), &options);
	if (result == 0 && handle == INVALID_NAVLIB_HANDLE)
	{
		result = ccNavlibResultCode(Result::Failed); // success with no handle
	}
	if (result != 0)
	{
		close(); // no instance: unregister
		return result;
	}

	m_handle = handle;
	return 0;
}

void ccNavlibPort::close()
{
	if (m_handle != INVALID_NAVLIB_HANDLE)
	{
		const navlib::nlHandle_t handle = m_handle;
		m_handle                        = INVALID_NAVLIB_HANDLE;
		m_functions.close(handle);
	}
	if (m_cookie)
	{
		Ports().erase(*m_cookie);
		m_cookie.reset();
	}
	m_table.clear();
}

long ccNavlibPort::write(Property property, const Value& value)
{
	if (m_handle == INVALID_NAVLIB_HANDLE)
	{
		return ccNavlibResultCode(Result::InvalidOperation);
	}
	if (std::holds_alternative<std::monostate>(value))
	{
		return ccNavlibResultCode(Result::InvalidArgument);
	}
	navlib::value_t wire;
	ccNavlibFromCore(value, wireType(property), wire);
	return m_functions.write(m_handle, ccNavlibPropertyName(property), &wire);
}

navlib::propertyType_t ccNavlibPort::wireType(Property property) const
{
	switch (property)
	{
	case Property::ViewFov:
		return m_fovType;
	case Property::ViewFocusDistance:
		return m_focusDistanceType;
	case Property::HitAperture:
		return m_apertureType;
	case Property::CoordinateSystem:
	case Property::ViewsFront:
	case Property::Motion:
	case Property::Transaction:
	case Property::ViewAffine:
	case Property::ViewExtents:
	case Property::ViewFrustum:
	case Property::ViewPerspective:
	case Property::ViewRotatable:
	case Property::ModelExtents:
	case Property::SelectionExtents:
	case Property::SelectionEmpty:
	case Property::PivotPosition:
	case Property::PivotUser:
	case Property::PivotVisible:
	case Property::HitLookFrom:
	case Property::HitDirection:
	case Property::HitLookAt:
	case Property::HitSelectionOnly:
	case Property::PointerPosition:
		// one SDK type
		break;
	}
	return ccNavlibSdkType(property);
}

long ccNavlibPort::GetEntry(navlib::param_t param, navlib::property_t name, navlib::value_t* value) noexcept
{
	const std::optional<Property> property = ccNavlibPropertyFromName(name);
	if (!property)
	{
		return navlib::make_result_code(navlib::navlib_errc::property_not_found);
	}
	if (!value)
	{
		return ccNavlibResultCode(Result::InvalidArgument);
	}

	Value        result;
	const Result status = ccNavSessionCore::Get(param, *property, result);
	if (status != Result::Ok)
	{
		return ccNavlibResultCode(status);
	}

	// after Ok: the GUI thread and a live cookie
	const auto port = Ports().find(param);
	if (port == Ports().end() || std::holds_alternative<std::monostate>(result))
	{
		return ccNavlibResultCode(Result::Failed);
	}
	ccNavlibFromCore(result, port->second->wireType(*property), *value);
	return 0;
}

long ccNavlibPort::SetEntry(navlib::param_t param, navlib::property_t name, const navlib::value_t* value) noexcept
{
	const std::optional<Property> property = ccNavlibPropertyFromName(name);
	if (!property)
	{
		return navlib::make_result_code(navlib::navlib_errc::property_not_found);
	}

	Value converted;
	if (!value || !ccNavlibToCore(*value, *property, converted))
	{
		return ccNavlibResultCode(Result::InvalidArgument);
	}
	return ccNavlibResultCode(ccNavSessionCore::Set(param, *property, converted));
}
