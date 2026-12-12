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

// The routes of a test to a window on the screen and to a GL context, with and without the answer of TestMachine (#79).
// No test program has this file: the tests build it, and the compiler must refuse it (CheckCompileRefused.cmake).
// CC_PROBE_ROUTE:
// 0: the window is shown with the proof of a desktop of CC_NEED_DESKTOP, and the result of GLTestHarness::create is
//    read. The compiler must accept it (the control: each other name of the file is one that a test can use).
// 1: the window is shown with no proof of a desktop.
// 2: the window is shown with a proof that the test builds itself.
// 3: the result of GLTestHarness::create is dropped (a test that goes on with no GL context).

#include "GLTestHarness.h"
#include "TestWindowFocus.h"

void TestDesktopProbeShow(QWidget& window)
{
#if CC_PROBE_ROUTE == 0
	CC_NEED_DESKTOP(desktop);
	static_cast<void>(ShownTestWindow::OnScreen(desktop, window, 100));
#elif CC_PROBE_ROUTE == 1
	static_cast<void>(ShownTestWindow::OnScreen(window, 100));
#elif CC_PROBE_ROUTE == 2
	static_cast<void>(ShownTestWindow::OnScreen(TestDesktop{}, window, 100));
#endif
}

void TestDesktopProbeDraw(GLTestHarness& h)
{
#if CC_PROBE_ROUTE == 3
	h.create();
#else
	if (!h.create())
	{
		CC_GL_SKIP();
	}
#endif
}
