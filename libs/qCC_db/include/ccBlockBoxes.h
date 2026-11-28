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
#include "ccIncludeGL.h"
#include "ccParallelBlocks.h"
#include "qCC_db.h"

// CCCoreLib
#include <CCGeom.h>

// System
#include <cstddef>
#include <vector>

//! Bounding boxes of the blocks of a point array, the clip-space frustum test of a box, and the merge of visible blocks into draw ranges
/** No GL call: every function is plain CPU code.
    Each result has one source: a box table comes from Compute(), a visibility decision from MayBeVisible(),
    a range list from MergeVisible().
**/
namespace ccBlockBoxes
{
	//! Axis-aligned box (the points are floats, so the corner values are exact)
	struct Box
	{
		float min[3];
		float max[3];
	};

	//! One box per block of blockSize points of 'points' (count entries): block b covers [b * blockSize, min((b + 1) * blockSize, count))
	/** 'boxes' is replaced. The table is equal in Serial and Parallel mode.
	    May throw std::bad_alloc (then 'boxes' is untouched).
	**/
	QCC_DB_LIB_API void Compute(const CCVector3* points, std::size_t count, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode);

	//! True when the box can hold a visible point (false only when it cannot)
	/** 'mvp' is column-major (OpenGL order).
	    The 8 corners are moved to clip space (x, y, z, w). The box is skipped only when all 8 corners fail the same test:
	      - left:   x + (1 + marginX) w < 0
	      - right:  (1 + marginX) w - x < 0
	      - bottom: y + (1 + marginY) w < 0
	      - top:    (1 + marginY) w - y < 0
	    Each test is linear in the position: if it fails at all 8 corners, it fails in the whole box, whatever the sign of w.
	    So a box behind the camera or crossing the eye plane is never wrongly skipped.
	    No near, far or user clip plane is tested.
	    \param marginX half the point size in NDC: the point size in pixels over the viewport width (1 pixel is 2 / width in NDC)
	    \param marginY the same, over the viewport height
	**/
	QCC_DB_LIB_API bool MayBeVisible(const Box& box, const double mvp[16], double marginX, double marginY);

	//! Draw range: 'count' points from 'first'
	struct Range
	{
		GLint   first;
		GLsizei count;
	};

	//! Whether a draw range can name every point of an array of 'total' points (the offsets and counts are GLint and GLsizei)
	/** The one test of this limit: MergeVisible gives no range above it, and a cache that builds a box table
	    for the draw ranges builds none above it.
	**/
	QCC_DB_LIB_API bool RangesFit(std::size_t total);

	//! Adjacent visible blocks merge into one range. 'ranges' is replaced.
	/** Block b covers [b * blockSize, min((b + 1) * blockSize, total)). visible[b] != 0 means block b is drawn.
	    No two ranges touch.
	    Entries of 'visible' past the last block of 'total' are ignored.
	    A 'visible' shorter than the block count: the blocks it does not name are not drawn.
	    'ranges' is empty (in debug and release builds alike) when blockSize is 0 or when RangesFit(total) is false.
	**/
	QCC_DB_LIB_API void MergeVisible(const std::vector<char>& visible, std::size_t blockSize, std::size_t total, std::vector<Range>& ranges);
} // namespace ccBlockBoxes
