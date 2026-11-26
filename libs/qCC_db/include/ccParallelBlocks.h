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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// System
#include <algorithm>
#include <cassert>
#include <climits>
#include <cstddef>

//! Block loop for buffer fills
namespace ccParallel
{
	//! How ForBlocks runs the blocks
	enum class Mode
	{
		Parallel, //!< on OpenMP threads (release builds with OpenMP only; serial otherwise)
		Serial    //!< in order, on the calling thread
	};

	//! Default number of elements per block
	constexpr std::size_t DefaultBlockSize = 65536;

	//! Calls fn(begin, end) once per block of [0, count). Blocks do not overlap.
	/** Each block is [b * blockSize, min((b + 1) * blockSize, count)), and is never empty.
	    The block number is an int: MSVC OpenMP needs a signed loop variable,
	    and blocks keep the loop count far below INT_MAX on large inputs.
	    In Parallel mode, fn runs on OpenMP threads: it must not call GL,
	    must write only into its own range, and must not throw.
	**/
	template <class Fn>
	void ForBlocks(std::size_t count, std::size_t blockSize, Fn&& fn, Mode mode = Mode::Parallel)
	{
		if (count == 0)
		{
			return;
		}
		assert(blockSize != 0);

		const std::size_t blockCount = count / blockSize + (count % blockSize != 0 ? 1 : 0);
		assert(blockCount <= static_cast<std::size_t>(INT_MAX));
		const int lastBlock = static_cast<int>(blockCount);

		auto runBlock = [&](int b)
		{
			const std::size_t begin = static_cast<std::size_t>(b) * blockSize;
			const std::size_t end   = std::min(begin + blockSize, count);
			fn(begin, end);
		};

#if defined(_OPENMP) && !defined(_DEBUG)
		if (mode == Mode::Parallel)
		{
#pragma omp parallel for
			for (int b = 0; b < lastBlock; ++b)
			{
				runBlock(b);
			}
		}
		else
#else
		(void)mode;
#endif
		{
			for (int b = 0; b < lastBlock; ++b)
			{
				runBlock(b);
			}
		}
	}
} // namespace ccParallel
