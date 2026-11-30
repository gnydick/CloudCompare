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
    'count' elements draws every step(count)-th one: ccGLDecimStepExact(count, limit), so at most 'limit' of them.
    The one place where a limit gives a step; the only constructors are None() and Of().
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

	//! The step of a sequence of 'count' elements: ccGLDecimStepExact(count, limit), 1 with no limit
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

//! Default of the most points one frame of a moving cloud draws (the "Points drawn while moving" setting)
/** Measured on the owner's scene (414.7M points, #65, 2026-11-28): drawing every point while moving
    takes 6.8 ms, under the 10 ms goal. 400M is the largest round count at or below that measured draw.
**/
constexpr unsigned ccGLDefaultMovingCloudPointCount = 400000000;

//! Default of the most triangles one frame of a moving mesh draws (the "Triangles drawn while moving" setting, #118)
/** Provisional: no measurement of the owner's scene sets it yet. **/
constexpr unsigned ccGLDefaultMovingMeshTriangleCount = 100000000;

//! Most points of the decimated pass of a cloud that is not resident on the GPU (#71): 4 LOD passes of 1,048,576 points
/** Such a cloud draws every d-th point, d = ccGLDecimStepExact(size, ccGLNotResidentCloudPointCount),
    copied by the CPU and uploaded alone through the stream buffers.
**/
constexpr unsigned ccGLNotResidentCloudPointCount = 4u * 1048576u;
