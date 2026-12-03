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
// ##########################################################################

#include "ccViewVolume.h"

// qCC_db
#include <ccFiniteValues.h>

// CCCoreLib
#include <CCMath.h>

// System
#include <cmath>
#include <limits>

namespace
{
	constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
} // namespace

bool ccViewVolume::FromProjection(const ccGLMatrixd& projection, bool perspective, double scaleX, double scaleY, ccViewVolume& out)
{
	if (!std::isfinite(scaleX) || !std::isfinite(scaleY) || scaleX == 0.0 || scaleY == 0.0)
	{
		return false;
	}

	if (!ccFinite::IsFinite(projection))
	{
		return false;
	}

	const double* m = projection.data();

	// column-major: m[0] = (0,0), m[5] = (1,1), m[8] = (0,2), m[9] = (1,2), m[10] = (2,2), m[12] = (0,3), m[13] = (1,3), m[14] = (2,3)
	ccViewVolume v;
	v.perspective = perspective;
	if (perspective)
	{
		// inverse of ccGL::Frustum
		v.zNear  = m[14] / (m[10] - 1.0);
		v.zFar   = m[14] / (m[10] + 1.0);
		v.left   = v.zNear * (m[8] - 1.0) / m[0];
		v.right  = v.zNear * (m[8] + 1.0) / m[0];
		v.bottom = v.zNear * (m[9] - 1.0) / m[5];
		v.top    = v.zNear * (m[9] + 1.0) / m[5];
	}
	else
	{
		// inverse of ccGL::Ortho
		v.zNear  = (m[14] + 1.0) / m[10];
		v.zFar   = (m[14] - 1.0) / m[10];
		v.left   = -(1.0 + m[12]) / m[0];
		v.right  = (1.0 - m[12]) / m[0];
		v.bottom = -(1.0 + m[13]) / m[5];
		v.top    = (1.0 - m[13]) / m[5];
	}

	v.left /= scaleX;
	v.right /= scaleX;
	v.bottom /= scaleY;
	v.top /= scaleY;

	// a division by 0 above (a degenerate matrix) gives an infinite value or NaN: refused here
	for (double value : {v.left, v.right, v.bottom, v.top, v.zNear, v.zFar})
	{
		if (!std::isfinite(value))
		{
			return false;
		}
	}

	// a depth range that no view gives: ccGL::Ortho returns the identity for a width or height of 0 (zFar < zNear)
	if (!(v.zFar > v.zNear) || (perspective && !(v.zNear > 0.0)))
	{
		return false;
	}

	out = v;
	return true;
}

double ccViewVolume::verticalFov_rad() const
{
	if (!perspective)
	{
		return NaN;
	}
	return 2.0 * std::atan((top - bottom) / (2.0 * zNear));
}

double ccViewVolume::FovDegFromVertical(double verticalFov_rad, double heightOverWidth, double scaleY)
{
	if (!std::isfinite(verticalFov_rad) || !std::isfinite(heightOverWidth) || !std::isfinite(scaleY) || heightOverWidth == 0.0 || scaleY == 0.0)
	{
		return NaN;
	}

	const double tanHalfFov = std::tan(verticalFov_rad / 2.0) * scaleY / heightOverWidth;
	return CCCoreLib::RadiansToDegrees(2.0 * std::atan(tanHalfFov));
}

double ccViewVolume::FocalFromOrthoHalfWidth(double halfWidth, double fov_deg, double scaleX)
{
	const double tanHalfFov = std::tan(CCCoreLib::DegreesToRadians(fov_deg / 2.0));
	if (!std::isfinite(halfWidth) || !std::isfinite(scaleX) || !std::isfinite(tanHalfFov) || tanHalfFov == 0.0 || scaleX == 0.0)
	{
		return NaN;
	}

	return std::abs(halfWidth * scaleX / tanHalfFov);
}

double ccViewVolume::OrthoHalfWidthFromFocal(double focalDistance, double fov_deg, double scaleX)
{
	const double tanHalfFov = std::tan(CCCoreLib::DegreesToRadians(fov_deg / 2.0));
	if (!std::isfinite(focalDistance) || !std::isfinite(scaleX) || !std::isfinite(tanHalfFov) || scaleX == 0.0)
	{
		return NaN;
	}

	return std::abs(focalDistance) * tanHalfFov / scaleX;
}
