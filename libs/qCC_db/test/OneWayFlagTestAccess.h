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

// qCC_db
#include <ccOneWayFlag.h>

//! The route of the tests to a new round of a one-way flag (test code only)
/** A test drives a draw context with no window, so it does the part of the window: it starts the round of the flags.
    ccOneWayFlag names this type as a friend and does not define it. This file is the only definition. It is in the
    test folder, which is no include path of product code, and the test TestOnlyNames fails when a product file has
    the name.
**/
struct ccOneWayFlagTestAccess
{
	//! Starts a new round of a flag: no yes yet
	template <class Owner>
	static void NewRound(ccOneWayFlag<Owner>& flag)
	{
		flag.clear();
	}
};
