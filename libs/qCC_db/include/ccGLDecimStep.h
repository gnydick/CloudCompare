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

// System
#include <algorithm>
#include <cstdint>

//! The step of a decimated draw that sends at most 'maxPoints' of 'count' points: ceil(count / maxPoints)
/** Exact integer math: a float quotient loses precision above 16.7M points (#65).
    'maxPoints' 0 is taken as 1 (the fewest points). The result is at least 1 and never wraps
    (the 64-bit quotient is capped at the largest unsigned).
**/
inline unsigned ccGLDecimStepExact(unsigned count, unsigned maxPoints)
{
	const std::uint64_t divisor = std::max(maxPoints, 1u);
	const std::uint64_t step    = (static_cast<std::uint64_t>(count) + divisor - 1) / divisor;
	return static_cast<unsigned>(std::max<std::uint64_t>(step, 1));
}

//! The most elements that one frame of a moving view draws, or no limit (#118): the input of a stride draw
/** None: the draw is not reduced (a still frame, entity picking, the decimation switch off). With a limit, a sequence of
    'count' elements draws every step(count)-th one. The one place where a limit gives a step; the only constructors
    are None() and Of().
    The limit of a cached draw is the setting itself (#198, owner 2026-12-04: "A, remove the factors"): a moving frame
    of a cached mesh draws at most "When moved, decimate meshes over" triangles (CC_DRAW_CONTEXT::minLODTriangleCount),
    of a cached cloud at most "When moved, decimate clouds over" points (CC_DRAW_CONTEXT::minLODPointCount),
    with one exception for a cloud: the stride clamp (last paragraph).
    How the step keeps the limit: step = ceil(count / limit), so step >= count / limit and a stride of that step
    draws at most ceil(count / step) <= limit elements. It is the smallest such step: step - 1 < count / limit draws
    more than the limit. So the drawn count is the closest to the limit that a whole step allows: above limit / 2
    when count > limit, and every element (step 1) when count <= limit.
    Not kept by this class: a draw that clamps the step (the stride clamp of a cloud, ClampedDecimStep of
    ccPointCloud.cpp) draws more than the limit when step(count) is above its clamp (#238): a cloud larger than
    (GL_MAX_VERTEX_ATTRIB_STRIDE / 12) x limit points, 170 x limit at the GL minimum. So "drawn <= limit" is not
    a rule of a cached cloud above that size. Accepted by the owner as won't fix (#238, 2026-12-04: "yes, close it
    as won't fix"). Held by a test only: TestCloudLODCachedDraw::smallThresholdIsClamped pins the clamped count.
**/
class ccGLMovingLimit
{
  public:
	//! No limit: step() is 1
	static constexpr ccGLMovingLimit None()
	{
		return ccGLMovingLimit(0);
	}
	//! At most 'limit' elements; 0 is taken as 1 (as ccGLDecimStepExact)
	static constexpr ccGLMovingLimit Of(unsigned limit)
	{
		return ccGLMovingLimit(limit == 0 ? 1u : limit);
	}

	//! Whether a limit is set
	constexpr bool any() const
	{
		return m_limit != 0;
	}

	//! The step of a sequence of 'count' elements: ccGLDecimStepExact(count, limit) = ceil(count / limit), 1 with no limit
	unsigned step(unsigned count) const
	{
		return any() ? ccGLDecimStepExact(count, m_limit) : 1u;
	}

	constexpr bool operator==(const ccGLMovingLimit& other) const
	{
		return m_limit == other.m_limit;
	}
	constexpr bool operator!=(const ccGLMovingLimit& other) const
	{
		return m_limit != other.m_limit;
	}

  private:
	constexpr explicit ccGLMovingLimit(unsigned limit)
	    : m_limit(limit)
	{
	}

	unsigned m_limit; //!< 0: no limit
};

//! Most points of the decimated pass of a cloud that is not resident on the GPU (#71): 4 LOD passes of 1,048,576 points
/** Such a cloud draws every d-th point, d = ccGLDecimStepExact(size, ccGLNotResidentCloudPointCount),
    copied by the CPU and uploaded alone through the stream buffers.
**/
constexpr unsigned ccGLNotResidentCloudPointCount = 4u * 1048576u;
