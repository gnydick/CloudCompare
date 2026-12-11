#pragma once

// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// A clock that a test steps (the LOD frame-rate test takes a clock: ccLODFrameRateTest::Clock)

// System
#include <cstdint>
#include <functional>
#include <memory>

//! A clock that the test steps: its time changes only when the test says so
/** A test of a time limit needs no wait: it steps the clock over the limit.
 **/
class SteppedClock
{
  public:
	//! The clock to give to the tested code (it reads the time of this object, also after a copy)
	std::function<std::int64_t()> clock() const
	{
		const std::shared_ptr<std::int64_t> time = m_ns;
		return [time]()
		{ return *time; };
	}

	void stepMs(std::int64_t ms)
	{
		*m_ns += ms * 1000000;
	}

  private:
	std::shared_ptr<std::int64_t> m_ns = std::make_shared<std::int64_t>(0);
};
