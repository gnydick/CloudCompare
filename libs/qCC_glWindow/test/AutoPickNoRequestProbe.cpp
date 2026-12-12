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

// Code with the access rights of a member function of the view, and what it can do with the asynchronous state of
// the auto-pick (#83, #266, #274).
// No test program has this file: the tests build it, and the compiler must refuse it (CheckCompileRefused.cmake).
// The view names ccGLWindowTestAccess as a friend, so this definition of it reaches every private name of the view,
// as a member function of the view does. It does not reach the private names of the classes inside the view.
// (GLWindowTestAccess.h has the definition of the test programs. This file does not include it.)
// CC_PROBE_NO_REQUEST:
// 0: the route of the view (the control, which compiles): claim gives the proof that no request is pending, and
//    start takes it. Every other name that the cases below use is in this case too.
// 1: start with the proof of the pass, and no proof that no request is pending (the call before #266)
// 2: the code builds the proof that no request is pending by itself
// 3: the code says that a pass waits through skipPass, the function of before #266 that made no test of a pending
//    request. This case shows only that this function stays gone: a new function of another name that sets the
//    mark with no test would pass it. No probe can refuse a function that does not exist yet. What holds the rule
//    is case 4: the mark is a private field of the record, so only a function of AutoPickAsync can set it.
// 4: the code writes the record of the request by itself

// qCC_glWindow
#include <ccGLWindowInterface.h>

// System
#include <optional>
#include <utility>

struct ccGLWindowTestAccess
{
	//! The auto-pick step of a 3D pass with the asynchronous read, as this code would write it
	static bool StepOfTheProbe(ccGLWindowInterface& window, const ccGLWindowInterface::AutoPickAsyncPass& pass, const ccGLCameraParameters& camera)
	{
#if CC_PROBE_NO_REQUEST == 0
		std::optional<ccGLWindowInterface::AutoPickNoRequest> noRequest = window.m_autoPick.claim(pass);
		if (!noRequest)
		{
			return window.m_autoPick.passSkipped();
		}
		return window.m_autoPick.start(std::move(*noRequest), nullptr, 0, 0, camera, nullptr);
#elif CC_PROBE_NO_REQUEST == 1
		return window.m_autoPick.start(pass, nullptr, 0, 0, camera, nullptr);
#elif CC_PROBE_NO_REQUEST == 2
		ccGLWindowInterface::AutoPickNoRequest noRequest(pass.paint());
		return window.m_autoPick.start(std::move(noRequest), nullptr, 0, 0, camera, nullptr);
#elif CC_PROBE_NO_REQUEST == 3
		Q_UNUSED(camera);
		window.m_autoPick.skipPass(pass);
		return window.m_autoPick.passSkipped();
#elif CC_PROBE_NO_REQUEST == 4
		Q_UNUSED(camera);
		Q_UNUSED(pass);
		window.m_autoPick.m_request->passWaits = true;
		return window.m_autoPick.passSkipped();
#else
#error "CC_PROBE_NO_REQUEST is 0, 1, 2, 3 or 4"
#endif
	}
};

bool AutoPickNoRequestProbeCall()
{
	return sizeof(&ccGLWindowTestAccess::StepOfTheProbe) != 0;
}
