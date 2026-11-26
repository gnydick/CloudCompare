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
#include <ccSerializableObject.h>

//! Helpers shared by the stamp tests (file round trips)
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
} // namespace StampTestHelpers
