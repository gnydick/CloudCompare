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

// qCC_db
#include <ccObject.h>
#include <ccPointCloud.h>
#include <ccSerializableObject.h>

//! Helpers shared by the stamp tests (file round trips, a small cloud)
namespace StampTestHelpers
{
	//! File version of the round trips: the current DB version
	inline short FileVersion()
	{
		return static_cast<short>(ccObject::GetCurrentDBVersion());
	}

	//! Data flags of the round trips: they match the scalar and coordinate types of this build
	inline int FileFlags()
	{
		int flags = ccSerializableObject::DF_SCALAR_VAL_32_BITS;
		if (sizeof(PointCoordinateType) == 8)
		{
			flags |= ccSerializableObject::DF_POINT_COORDS_64_BITS;
		}
		return flags;
	}

	//! Cloud with 4 points, colors and normals
	/** \return false if an allocation fails (the caller asserts it)
	 **/
	inline bool FillCloud(ccPointCloud& cloud)
	{
		if (!cloud.reserve(4) || !cloud.reserveTheRGBTable() || !cloud.reserveTheNormsTable())
		{
			return false;
		}
		for (int i = 0; i < 4; ++i)
		{
			cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(i), 1, 2));
			cloud.addColor(ccColor::Rgba(static_cast<ColorCompType>(10 * i), 0, 0, 255));
			cloud.addNorm(CCVector3(0, 0, 1));
		}
		return true;
	}
} // namespace StampTestHelpers
