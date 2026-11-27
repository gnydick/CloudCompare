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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

class ccGLWindowInterface;

//! The view steps of a 3D mouse motion (spec, "Redraw and LOD")
/** The HID path and the Navlib path both call these two functions for these steps.
    A null view does nothing.
**/

//! The start of a motion: LOD on, and the "3D mouse active" flag on (the mesh decimation of a move)
void cc3DMouseBeginMotion(ccGLWindowInterface* win);

//! The end of a motion: the flag off (the LOD refinement can run), the pivot symbol hidden, and a redraw
void cc3DMouseEndMotion(ccGLWindowInterface* win);
