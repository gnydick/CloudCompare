#pragma once

// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// Local
#include "ccGLMatrix.h"

// CCCoreLib
#include <CCGeom.h>

// System
#include <algorithm>
#include <cmath>

//! The finite-value tests of vectors and matrices (the one home of these loops)
namespace ccFinite
{
	//! True when x, y and z are finite (no NaN, no infinity)
	inline bool IsFinite(const CCVector3d& P)
	{
		return std::isfinite(P.x) && std::isfinite(P.y) && std::isfinite(P.z);
	}

	//! True when all 16 values are finite (no NaN, no infinity)
	inline bool IsFinite(const ccGLMatrixd& mat)
	{
		const double* m = mat.data();
		return std::all_of(m, m + 16, [](double v)
		                   { return std::isfinite(v); });
	}
} // namespace ccFinite
