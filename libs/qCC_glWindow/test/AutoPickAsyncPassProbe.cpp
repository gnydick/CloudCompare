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


// A view class with a second builder of the proof of the asynchronous read of the auto-pick (#83, #274).
// No test program has this file: the tests build it, and the compiler must refuse it (CheckCompileRefused.cmake).
// CC_PROBE_SECOND_BUILDER 1: the class builds an AutoPickAsyncPass from the proof of a paint, as only
// ccGLWindowInterface::autoPickAfterScene can. 0: the same class with no builder (the control, which compiles):
// every other name that the builder uses is one that a view class can use.

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>

class AutoPickAsyncPassProbe : public ccGLWindow
{
  public:
	using ccGLWindow::ccGLWindow;

	//! A render path of a derived view: it has the proof of the paint, by the rendering parameters
	bool renderPathOfTheProbe(const RenderingParams& renderingParams)
	{
		const AutoPickPaintTurn* const turn = renderingParams.autoPickTurn;
		if (!turn)
		{
			return false;
		}
#if CC_PROBE_SECOND_BUILDER
		const AutoPickAsyncPass pass(*turn);
		Q_UNUSED(pass);
		return true;
#else
		return true;
#endif
	}
};

bool AutoPickAsyncPassProbeCall(AutoPickAsyncPassProbe& view)
{
	return view.autoPickPivotAtCenter() && sizeof(&AutoPickAsyncPassProbe::renderPathOfTheProbe) != 0;
}
