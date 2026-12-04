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

// qCC_db
#include <ccGLMatrix.h>

// CCCoreLib
#include <CCGeom.h>

// System
#include <variant>

//! The own types of the Navlib session core: properties, results and values (no SDK)
/** The adapter (ccNavlib* files) converts between these types and the SDK types.
**/
namespace ccNav
{
	//! The navlib properties that the session core answers
	enum class Property
	{
		CoordinateSystem,
		ViewsFront,
		Motion,
		Transaction,
		ViewAffine,
		ViewExtents,
		ViewFov,
		ViewFrustum,
		ViewPerspective,
		ViewRotatable,
		ViewFocusDistance,
		ModelExtents,
		SelectionExtents,
		SelectionEmpty,
		PivotPosition,
		PivotUser,
		PivotVisible,
		HitLookFrom,
		HitDirection,
		HitAperture,
		HitLookAt,
		HitSelectionOnly,
		PointerPosition
	};

	//! The result of an accessor call (the adapter gives the navlib error code of each)
	enum class Result
	{
		Ok,
		InvalidOperation,
		NoDataAvailable,
		InvalidArgument,
		Failed
	};

	struct Point
	{
		CCVector3d p;
	};

	struct Vector
	{
		CCVector3d v;
	};

	struct Box
	{
		CCVector3d min;
		CCVector3d max;
	};

	struct Frustum
	{
		double left, right, bottom, top, zNear, zFar;
	};

	//! The value of a property
	using Value = std::variant<std::monostate, bool, long, double, Point, Vector, Box, Frustum, ccGLMatrixd>;

	//! The coordinateSystem matrix: the rotation of ccGLUtils::GenerateViewMat(CC_FRONT_VIEW) with vertical +Z
	/** Values, in ccGLMatrixd::data() order: {1,0,0,0, 0,0,-1,0, 0,1,0,0, 0,0,0,1} (spec, "Camera mapping").
	**/
	const ccGLMatrixd& CoordinateSystem();

	//! The views.front matrix: the inverse of CoordinateSystem()
	const ccGLMatrixd& ViewsFront();
} // namespace ccNav
