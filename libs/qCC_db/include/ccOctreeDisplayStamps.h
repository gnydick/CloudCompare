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
#include "qCC_db.h"

// System
#include <cstdint>

class ccOctree;
class ccPointCloud;

//! Where the color of a cell comes from
enum class ccOctreeCellColor
{
	None, //!< one color for all the cells (the current GL color)
	Rgb,  //!< the average of the RGB colors of the points of the cell
	SF    //!< the color of the mean value of the displayed scalar field over the points of the cell
};

//! Values of the change stamps that the picture of the cells of an octree display is made from (#176, #230)
/** The one reader of these stamps, for the GPU buffers (ccOctreeGLCache) and for the display list of the old path
    (ccOctree::draw): two equal values mean the same cells, positions, normals and cell colors.
**/
struct QCC_DB_LIB_API ccOctreeDisplayStamps
{
	std::uint64_t structure   = 0; //!< ccOctree::structureStamp
	std::uint64_t points      = 0; //!< the points of the cloud
	std::uint64_t normals     = 0; //!< the normals of the cloud
	std::uint64_t colorSource = 0; //!< the colors stamp (Rgb) or the stamp of the displayed SF (SF); else 0
	std::uint64_t colorValues = 0; //!< SF: the stamp of the SF whose values give the mean of a cell (the output SF of the cloud); else 0
	int               level = 0;
	ccOctreeCellColor color = ccOctreeCellColor::None;
	//! Whether the cloud can give the cell colors of 'color' (always true for None)
	bool colorsAvailable = true;

	//! Reads every stamp (a caller reads them before any source: a change that lands later gives one more build)
	static ccOctreeDisplayStamps Read(const ccOctree& octree, const ccPointCloud& cloud, int level, ccOctreeCellColor color);

	bool operator==(const ccOctreeDisplayStamps& other) const
	{
		return structure == other.structure && points == other.points && normals == other.normals && colorSource == other.colorSource && colorValues == other.colorValues && level == other.level && color == other.color && colorsAvailable == other.colorsAvailable;
	}
	bool operator!=(const ccOctreeDisplayStamps& other) const
	{
		return !(*this == other);
	}
};
