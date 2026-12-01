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
#include <limits>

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
    The one place where a limit gives a step; the only constructors are None(), Of(), CachedMesh() and CachedCloud().
    The draws build their moving limit with CachedMesh / CachedCloud from the one setting of both paths (task 15).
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

	//! The limit of a moving frame of a cached mesh: "When moved, decimate meshes over" x ccGLCachedMeshMovingFactor
	/** 'decimateMeshesOver' is CC_DRAW_CONTEXT::minLODTriangleCount (the setting of the slow path). The product
	    saturates at the largest unsigned (no wrap); 0 is taken as 1 (as Of).
	**/
	static constexpr ccGLMovingLimit CachedMesh(unsigned decimateMeshesOver);
	//! The limit of a moving frame of a cached cloud: "When moved, decimate clouds over" x ccGLCachedCloudMovingFactor
	/** 'decimateCloudsOver' is CC_DRAW_CONTEXT::minLODPointCount (the setting of the slow path). Same rules as CachedMesh.
	**/
	static constexpr ccGLMovingLimit CachedCloud(unsigned decimateCloudsOver);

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
	//! 'setting' x 'factor', saturated at the largest unsigned
	static constexpr ccGLMovingLimit Scaled(unsigned setting, unsigned factor)
	{
		const std::uint64_t product = static_cast<std::uint64_t>(setting) * factor;
		return Of(static_cast<unsigned>(std::min<std::uint64_t>(product, std::numeric_limits<unsigned>::max())));
	}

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

//! How many times more triangles a moving frame of a cached mesh draws than "When moved, decimate meshes over" (task 15)
/** One setting for both draw paths (owner, 2026-11-30): the slow path decimates a mesh over the setting; the cached path
    draws at most setting x this factor.
    Measured (libs/qCC_db/test/MeasureMovingFactor.sh, RTX 4090, 2026-12-01, machine in use: indicative): the slow-path
    moving frame of a 3M-triangle mesh at the default 2.5M (8.5 ms) equals a cached frame of 71M to 115M triangles
    (two runs: factors 28 and 46). The lower one is kept: the cached frame stays at or below the slow-path frame.
**/
constexpr unsigned ccGLCachedMeshMovingFactor = 28;

//! How many times more points a moving frame of a cached cloud draws than "When moved, decimate clouds over" (task 15)
/** Same rule as ccGLCachedMeshMovingFactor. Measured as above (indicative): the slow-path moving frame (the LOD pass of
    level 0) of a 55M-point cloud at the default 50M takes 70 to 76 ms; a cached frame of 125M points (the largest one
    that fits the budget) takes 11 to 17 ms. The equal-time count, 729M to 912M points (two runs: factors 14 and 18),
    is EXTRAPOLATED far beyond the largest cached cloud. The lower one is kept.
**/
constexpr unsigned ccGLCachedCloudMovingFactor = 14;

constexpr ccGLMovingLimit ccGLMovingLimit::CachedMesh(unsigned decimateMeshesOver)
{
	return Scaled(decimateMeshesOver, ccGLCachedMeshMovingFactor);
}

constexpr ccGLMovingLimit ccGLMovingLimit::CachedCloud(unsigned decimateCloudsOver)
{
	return Scaled(decimateCloudsOver, ccGLCachedCloudMovingFactor);
}
