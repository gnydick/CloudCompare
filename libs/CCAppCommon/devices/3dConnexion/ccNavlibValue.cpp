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

#include "ccNavlibValue.h"

// System
#include <cstring>
#include <type_traits>
#include <variant>

using ccNav::Property;
using ccNav::Result;
using ccNav::Value;

namespace
{
	//! The 16 members of a navlib matrix, in declaration order (index i of ccGLMatrixd::data() goes to member i)
	constexpr double navlib::matrix_t::*MatrixMembers[16] = {&navlib::matrix_t::m00, &navlib::matrix_t::m01, &navlib::matrix_t::m02, &navlib::matrix_t::m03,
	                                                         &navlib::matrix_t::m10, &navlib::matrix_t::m11, &navlib::matrix_t::m12, &navlib::matrix_t::m13,
	                                                         &navlib::matrix_t::m20, &navlib::matrix_t::m21, &navlib::matrix_t::m22, &navlib::matrix_t::m23,
	                                                         &navlib::matrix_t::m30, &navlib::matrix_t::m31, &navlib::matrix_t::m32, &navlib::matrix_t::m33};

	//! The SDK table entry of a property, or nullptr (the SDK table is the one source of the type and the access)
	const navlib::propertyDescription_t* Description(Property property)
	{
		const char* name = ccNavlibPropertyName(property);
		for (const navlib::propertyDescription_t& description : navlib::propertyDescription)
		{
			if (std::strcmp(description.name, name) == 0)
			{
				return &description;
			}
		}
		return nullptr;
	}

	bool IsReal(navlib::propertyType_t type)
	{
		return type == navlib::float_type || type == navlib::double_type;
	}

	CCVector3d ToVector(double x, double y, double z)
	{
		return CCVector3d(x, y, z);
	}
} // namespace

const std::array<Property, ccNavlibPropertyCount>& ccNavlibProperties()
{
	// each value once: TestNavlibAdapter::tableHoldsEachPropertyOfTheDesign checks the count and each value
	static const std::array<Property, ccNavlibPropertyCount> Properties{Property::CoordinateSystem,
	                                                                    Property::ViewsFront,
	                                                                    Property::Motion,
	                                                                    Property::Transaction,
	                                                                    Property::ViewAffine,
	                                                                    Property::ViewExtents,
	                                                                    Property::ViewFov,
	                                                                    Property::ViewFrustum,
	                                                                    Property::ViewPerspective,
	                                                                    Property::ViewRotatable,
	                                                                    Property::ViewFocusDistance,
	                                                                    Property::ModelExtents,
	                                                                    Property::SelectionExtents,
	                                                                    Property::SelectionEmpty,
	                                                                    Property::PivotPosition,
	                                                                    Property::PivotUser,
	                                                                    Property::PivotVisible,
	                                                                    Property::HitLookFrom,
	                                                                    Property::HitDirection,
	                                                                    Property::HitAperture,
	                                                                    Property::HitLookAt,
	                                                                    Property::HitSelectionOnly,
	                                                                    Property::PointerPosition};
	return Properties;
}

const char* ccNavlibPropertyName(Property property)
{
	switch (property)
	{
	case Property::CoordinateSystem:
		return navlib::coordinate_system_k;
	case Property::ViewsFront:
		return navlib::views_front_k;
	case Property::Motion:
		return navlib::motion_k;
	case Property::Transaction:
		return navlib::transaction_k;
	case Property::ViewAffine:
		return navlib::view_affine_k;
	case Property::ViewExtents:
		return navlib::view_extents_k;
	case Property::ViewFov:
		return navlib::view_fov_k;
	case Property::ViewFrustum:
		return navlib::view_frustum_k;
	case Property::ViewPerspective:
		return navlib::view_perspective_k;
	case Property::ViewRotatable:
		return navlib::view_rotatable_k;
	case Property::ViewFocusDistance:
		return navlib::view_focusDistance_k;
	case Property::ModelExtents:
		return navlib::model_extents_k;
	case Property::SelectionExtents:
		return navlib::selection_extents_k;
	case Property::SelectionEmpty:
		return navlib::selection_empty_k;
	case Property::PivotPosition:
		return navlib::pivot_position_k;
	case Property::PivotUser:
		return navlib::pivot_user_k;
	case Property::PivotVisible:
		return navlib::pivot_visible_k;
	case Property::HitLookFrom:
		return navlib::hit_lookfrom_k;
	case Property::HitDirection:
		return navlib::hit_direction_k;
	case Property::HitAperture:
		return navlib::hit_aperture_k;
	case Property::HitLookAt:
		return navlib::hit_lookat_k;
	case Property::HitSelectionOnly:
		return navlib::hit_selectionOnly_k;
	case Property::PointerPosition:
		return navlib::pointer_position_k;
	}
	// unreachable for a valid enum value (the switch has each case)
	return "";
}

std::optional<Property> ccNavlibPropertyFromName(const char* name)
{
	if (!name)
	{
		return std::nullopt;
	}
	for (Property property : ccNavlibProperties())
	{
		if (std::strcmp(ccNavlibPropertyName(property), name) == 0)
		{
			return property;
		}
	}
	return std::nullopt;
}

navlib::propertyType_t ccNavlibSdkType(Property property)
{
	const navlib::propertyDescription_t* description = Description(property);
	return description ? description->type : navlib::unknown_type;
}

bool ccNavlibHasSetter(Property property)
{
	const navlib::propertyDescription_t* description = Description(property);
	return description && (description->client == navlib::ewrite_access || description->client == navlib::eread_write_access);
}

bool ccNavlibToCore(const navlib::value_t& in, Property property, Value& out)
{
	const navlib::propertyType_t expected = ccNavlibSdkType(property);
	const bool                   fits     = (IsReal(in.type) && IsReal(expected)) || in.type == expected;
	if (!fits)
	{
		return false;
	}

	switch (in.type)
	{
	case navlib::bool_type:
		out = (in.b != 0);
		return true;
	case navlib::long_type:
		out = in.l;
		return true;
	case navlib::float_type:
		out = static_cast<double>(in.f);
		return true;
	case navlib::double_type:
		out = in.d;
		return true;
	case navlib::point_type:
		out = ccNav::Point{ToVector(in.point.x, in.point.y, in.point.z)};
		return true;
	case navlib::vector_type:
		out = ccNav::Vector{ToVector(in.vector.x, in.vector.y, in.vector.z)};
		return true;
	case navlib::box_type:
		out = ccNav::Box{ToVector(in.box.min.x, in.box.min.y, in.box.min.z), ToVector(in.box.max.x, in.box.max.y, in.box.max.z)};
		return true;
	case navlib::frustum_type:
		out = ccNav::Frustum{in.frustum.left, in.frustum.right, in.frustum.bottom, in.frustum.top, in.frustum.nearVal, in.frustum.farVal};
		return true;
	case navlib::matrix_type:
	{
		ccGLMatrixd matrix;
		for (int i = 0; i < 16; ++i)
		{
			matrix.data()[i] = in.matrix.*MatrixMembers[i];
		}
		out = matrix;
		return true;
	}
	default:
		// the SDK types that no property of the design has (strings, planes, images, ...)
		return false;
	}
}

void ccNavlibFromCore(const Value& in, navlib::propertyType_t wireType, navlib::value_t& out)
{
	std::visit(
	    [&](const auto& value)
	    {
		    using T = std::decay_t<decltype(value)>;
		    if constexpr (std::is_same_v<T, std::monostate>)
		    {
			    // no value: out unchanged
		    }
		    else if constexpr (std::is_same_v<T, bool>)
		    {
			    out.type = navlib::bool_type;
			    out.b    = value ? 1 : 0;
		    }
		    else if constexpr (std::is_same_v<T, long>)
		    {
			    out.type = navlib::long_type;
			    out.l    = value;
		    }
		    else if constexpr (std::is_same_v<T, double>)
		    {
			    if (wireType == navlib::float_type)
			    {
				    out.type = navlib::float_type;
				    out.f    = static_cast<float>(value);
			    }
			    else
			    {
				    out.type = navlib::double_type;
				    out.d    = value;
			    }
		    }
		    else if constexpr (std::is_same_v<T, ccNav::Point>)
		    {
			    out.type  = navlib::point_type;
			    out.point = navlib::point_t{value.p.x, value.p.y, value.p.z};
		    }
		    else if constexpr (std::is_same_v<T, ccNav::Vector>)
		    {
			    out.type   = navlib::vector_type;
			    out.vector = navlib::vector_t{value.v.x, value.v.y, value.v.z};
		    }
		    else if constexpr (std::is_same_v<T, ccNav::Box>)
		    {
			    out.type = navlib::box_type;
			    out.box  = navlib::box_t{{value.min.x, value.min.y, value.min.z}, {value.max.x, value.max.y, value.max.z}};
		    }
		    else if constexpr (std::is_same_v<T, ccNav::Frustum>)
		    {
			    out.type    = navlib::frustum_type;
			    out.frustum = navlib::frustum_t{value.left, value.right, value.bottom, value.top, value.zNear, value.zFar};
		    }
		    else if constexpr (std::is_same_v<T, ccGLMatrixd>)
		    {
			    out.type = navlib::matrix_type;
			    for (int i = 0; i < 16; ++i)
			    {
				    out.matrix.*MatrixMembers[i] = value.data()[i];
			    }
		    }
		    else
		    {
			    static_assert(!sizeof(T*), "a ccNav::Value alternative has no navlib conversion");
		    }
	    },
	    in);
}

long ccNavlibResultCode(Result result)
{
	switch (result)
	{
	case Result::Ok:
		return 0;
	case Result::InvalidOperation:
		return navlib::make_result_code(navlib::navlib_errc::invalid_operation);
	case Result::NoDataAvailable:
		return navlib::make_result_code(navlib::navlib_errc::no_data_available);
	case Result::InvalidArgument:
		return navlib::make_result_code(navlib::navlib_errc::invalid_argument);
	case Result::Failed:
		return navlib::make_result_code(navlib::navlib_errc::error);
	}
	// unreachable for a valid enum value (the switch has each case)
	return navlib::make_result_code(navlib::navlib_errc::error);
}
