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
#include <optional>
#include <vector>

class QOpenGLFunctions_2_1;

//! Bounding boxes of the blocks of a point array, the clip-space frustum test of a box, and the merge of visible blocks into draw ranges
/** Plain CPU code, except ViewTest::FromGL (it reads the GL state of the draw).
    Each result has one source: a box table comes from Compute(), a visibility decision from MayBeVisible(),
    a range list from MergeVisible(), the margin of a draw from ViewTest, the blocks that a draw sends from Selection.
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
	/** 'boxes' is replaced. The table is equal in Serial and Parallel mode. A block with a NaN coordinate has a box of NaN values.
	    No box (in debug and release builds alike) when count or blockSize is 0.
	    May throw std::bad_alloc (then 'boxes' is untouched).
	**/
	QCC_DB_LIB_API void Compute(const CCVector3* points, std::size_t count, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode);

	//! One box per block of blockSize triangles: block b covers the triangles [b * blockSize, min((b + 1) * blockSize, triangleCount))
	/** The box of a block holds the 3 vertices of each of its triangles (the same scan as Compute: one source for both).
	    'triangleVertices': 3 vertex numbers per triangle, in sequence order (3 * triangleCount entries).
	    Unchecked: each vertex number must be below the size of 'points' (a mesh cache checks it first, as for its fills).
	    'boxes' is replaced. The table is equal in Serial and Parallel mode. A block with a NaN coordinate has a box of NaN values.
	    No box (in debug and release builds alike) when triangleCount or blockSize is 0.
	    May throw std::bad_alloc (then 'boxes' is untouched).
	**/
	QCC_DB_LIB_API void ComputeTriangles(const CCVector3* points, const unsigned* triangleVertices, std::size_t triangleCount, std::size_t blockSize, std::vector<Box>& boxes, ccParallel::Mode mode);

	//! True when the box can hold a visible point (false only when it cannot)
	/** 'mvp' is column-major (OpenGL order).
	    The 8 corners are moved to clip space (x, y, z, w). The box is skipped only when all 8 corners fail the same test:
	      - left:   x + (1 + marginX) w < 0
	      - right:  (1 + marginX) w - x < 0
	      - bottom: y + (1 + marginY) w < 0
	      - top:    (1 + marginY) w - y < 0
	    Each test is linear in the position: if it fails at all 8 corners, it fails in the whole box, whatever the sign of w.
	    So a box behind the camera or crossing the eye plane is never wrongly skipped.
	    Each test is evaluated at its largest corner only: it fails at all 8 corners exactly when it fails there.
	    A NaN corner value or matrix value keeps the box.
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

	//! The GL 2.1 state that sets the size of a point, as a draw holds it
	struct PointSizeState
	{
		float size             = 1.0f;               //!< GL_POINT_SIZE
		float sizeMin          = 0.0f;               //!< GL_POINT_SIZE_MIN
		float sizeMax          = 1.0f;               //!< GL_POINT_SIZE_MAX
		float attenuation[3]   = {1.0f, 0.0f, 0.0f}; //!< GL_POINT_DISTANCE_ATTENUATION
		bool  programPointSize = false;              //!< GL_VERTEX_PROGRAM_POINT_SIZE is enabled (the shader can write gl_PointSize)
	};

	//! The largest size (pixels) that a point of a draw with this state can have; none when it is not known
	/** - GL_VERTEX_PROGRAM_POINT_SIZE enabled: the shader can write any size: none.
	    - A value it reads that is not finite: none.
	    - Else GL derives clamp(size * sqrt(1 / (a + b d + c d^2)), sizeMin, sizeMax):
	      with the default attenuation (1, 0, 0) at most max(size, sizeMin); with another one at most max(size, sizeMin, sizeMax).
	    The clamp of GL to its own range (GL_ALIASED_POINT_SIZE_RANGE) only makes a point smaller: it is not read.
	**/
	QCC_DB_LIB_API std::optional<double> LargestPointSize(const PointSizeState& state);

	//! The margin (pixels) of the view test of a triangle draw
	/** A triangle covers no pixel outside its own extent; the pixel holds the rounding of the edges to the pixel grid. **/
	constexpr double TriangleMarginPixels = 1.0;

	//! The margin (pixels) of the view test of a wire draw: half the line width plus one pixel; none when the width is not finite
	/** 'lineWidth': GL_LINE_WIDTH of the draw. GL clamps it to its own range, which only makes a line thinner. **/
	QCC_DB_LIB_API std::optional<double> WireMarginPixels(float lineWidth);

	//! The view test of the blocks of one draw: the matrices, the viewport and the margin of the draw
	/** The only route from a draw state to the margins of MayBeVisible. No ViewTest: no block may be skipped.
	    Points (Make, FromGL): a ViewTest exists only when the largest point size is known (LargestPointSize)
	    and the viewport has a size. Margin: half the largest size plus one pixel. The extra pixel holds the
	    rounding of an aliased point to a whole width (at most + 0.5, so + 0.25 on each side) and the snap of its centre
	    to the pixel grid (at most 0.5).
	    Triangles and wire (MakeForPixels, FromGLForPixels): the margin of the caller, in pixels
	    (TriangleMarginPixels, WireMarginPixels). A ViewTest exists only when the margin is finite and not negative
	    and the viewport has a size.
	    A margin of p pixels is p * 2 / width in NDC on x, p * 2 / height on y.
	**/
	class QCC_DB_LIB_API ViewTest
	{
	  public:
		//! From values: column-major matrices, viewport = x, y, width, height
		static std::optional<ViewTest> Make(const double projection[16], const double modelView[16], const int viewport[4], const PointSizeState& points);
		//! From the state of the current GL context: GL_VIEWPORT, GL_PROJECTION_MATRIX, GL_MODELVIEW_MATRIX and the point state
		static std::optional<ViewTest> FromGL(QOpenGLFunctions_2_1* gl);
		//! From values, with a margin in pixels (see the class)
		static std::optional<ViewTest> MakeForPixels(const double projection[16], const double modelView[16], const int viewport[4], double marginPixels);
		//! From the GL_VIEWPORT, GL_PROJECTION_MATRIX and GL_MODELVIEW_MATRIX of the current GL context, with a margin in pixels
		static std::optional<ViewTest> FromGLForPixels(QOpenGLFunctions_2_1* gl, double marginPixels);

		//! MayBeVisible with the matrices and margins of this draw (the same decision; its 4 tests are made once, here)
		bool mayBeVisible(const Box& box) const;
		double marginX() const
		{
			return m_marginX;
		}
		double marginY() const
		{
			return m_marginY;
		}

	  private:
		ViewTest() = default;

		//! The view of the current GL context: GL_VIEWPORT, GL_PROJECTION_MATRIX and GL_MODELVIEW_MATRIX
		struct GLView
		{
			double projection[16];
			double modelView[16];
			int    viewport[4];
		};
		static GLView ReadGLView(QOpenGLFunctions_2_1* gl);

		double m_mvp[16] = {};
		//! The 4 linear tests of MayBeVisible for m_mvp and the margins (one source: MakeTests)
		double m_tests[4][4] = {};
		double m_marginX = 0.0;
		double m_marginY = 0.0;
	};

	//! The blocks that one draw sends: one source for the draw and for its counts
	/** A block that is not drawn is one whose box the ViewTest of the draw rejects. Every other way to build one draws every block. **/
	class QCC_DB_LIB_API Selection
	{
	  public:
		//! Every block of 'blockCount'
		static Selection All(std::size_t blockCount);
		//! The blocks whose box may be visible
		/** Every block when 'boxes' does not hold one box per block (blockCount), or when the flags cannot be allocated. **/
		static Selection InView(const std::vector<Box>& boxes, std::size_t blockCount, const ViewTest& test);

		std::size_t blockCount() const
		{
			return m_blockCount;
		}
		std::size_t drawnCount() const
		{
			return m_drawnCount;
		}
		bool drawsAll() const
		{
			return m_drawnCount == m_blockCount;
		}
		bool isDrawn(std::size_t block) const
		{
			return m_visible.empty() ? block < m_blockCount : (block < m_visible.size() && m_visible[block] != 0);
		}
		//! The draw ranges of the drawn blocks (MergeVisible). 'ranges' is replaced. May throw std::bad_alloc.
		/** Every block: one range of 'total' points (none when RangesFit(total) is false, as MergeVisible). **/
		void ranges(std::size_t blockSize, std::size_t total, std::vector<Range>& out) const;

	  private:
		Selection() = default;

		std::size_t       m_blockCount = 0;
		std::size_t       m_drawnCount = 0;
		std::vector<char> m_visible; //!< one flag per block; empty: every block
	};
} // namespace ccBlockBoxes
