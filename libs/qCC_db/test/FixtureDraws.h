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

// The deterministic numbers of the test fixtures: the same numbers, in the same places, with every compiler (#214)

// System
#include <array>
#include <cstddef>
#include <cstdint>

namespace FixtureDraws
{
	//! A stream of numbers in [0, 1), the same for a given seed on every platform
	/** state = state x 1664525 + 1013904223 modulo 2^32; a number is the high 24 bits of the new state / 2^24.
	    The only way to draw is next(), which fills an array in index order and returns nothing: a call cannot stand
	    inside an argument list or an expression, where the compiler chooses the order of the calls.
	    No copy: a copy would give the same numbers again.
	**/
	class Stream
	{
	  public:
		explicit Stream(std::uint32_t seed)
		    : m_state(seed)
		{
		}

		Stream(const Stream&)            = delete;
		Stream& operator=(const Stream&) = delete;

		//! Fills 'out' with the next N numbers of the stream: out[0] is drawn first
		template <std::size_t N>
		void next(std::array<double, N>& out)
		{
			for (double& value : out)
			{
				m_state = m_state * 1664525u + 1013904223u;
				value   = static_cast<double>(m_state >> 8) / static_cast<double>(1u << 24);
			}
		}

	  private:
		std::uint32_t m_state;
	};
} // namespace FixtureDraws
