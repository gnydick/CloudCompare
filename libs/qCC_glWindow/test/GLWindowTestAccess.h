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

// qCC_glWindow
#include <ccGLWindowInterface.h>

//! The route of the tests to the hold of the auto-pick poll of a 3D view (#83) and to the count of the views (#33); test code only
/** A test holds the poll to keep a request pending over a paint, as when the GPU is behind, and frees it before
    it ends. ccGLWindowInterface names this type as a friend and does not define it. This file is the only
    definition. It is in the test folder, which is no include path of product code, and the test
    TestOnlyNamesGLWindow fails when a product file has the name.
**/
struct ccGLWindowTestAccess
{
	//! While held, the polls of the view do not test its pending request (it stays pending)
	static void HoldAutoPickPoll(ccGLWindowInterface& window, bool state)
	{
		window.holdAutoPickPollForTest(state);
	}

	//! Number of 3D views that exist in the process: the views that ccGLWindowInterface::ReleaseGLCachesOfEveryDB walks
	static std::size_t LiveViewCount()
	{
		return ccGLWindowInterface::LiveViewCount();
	}
};
