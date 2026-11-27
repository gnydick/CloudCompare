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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

#include "cc3DMouseViewHelpers.h"

// qCC_glWindow
#include <ccGLWindowInterface.h>

void cc3DMouseBeginMotion(ccGLWindowInterface* win)
{
	if (win == nullptr)
	{
		return;
	}

	// LOD on: large clouds draw at a reduced level while the view moves.
	// The flag sets the internal 'mouse moved' state: meshes are decimated, as with a mouse drag.
	win->setLODEnabled(true);
	win->set3DMouseActive(true);
}

void cc3DMouseEndMotion(ccGLWindowInterface* win)
{
	if (win == nullptr)
	{
		return;
	}

	// The 3D mouse no longer drives the view: clear the 'mouse moved' flag so that the LOD
	// refinement cycle can resume and restore full rendering quality.
	win->set3DMouseActive(false);

	if (win->getPivotVisibility() == ccGLWindowInterface::PIVOT_SHOW_ON_MOVE)
	{
		// we have to hide the pivot symbol!
		win->showPivotSymbol(false);
		win->redraw();
	}
	else if (win->isLODEnabled())
	{
		win->redraw(); // we must redraw in case of LoD in progress to finish the LoD iterations!
	}
}
