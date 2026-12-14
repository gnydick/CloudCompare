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

#include "ccLODCycle.h"

// System
#include <atomic>

// the last cycle given (0: the cycle of a context that no view drives, never given by Next)
static std::atomic<std::uint64_t> s_lastCycle{0};

ccLODCycle ccLODCycle::Next()
{
	return ccLODCycle(++s_lastCycle);
}
