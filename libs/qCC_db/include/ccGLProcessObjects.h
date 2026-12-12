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

#include "qCC_db.h"

//! The statics of qCC_db that hold GL objects, and their one release (#262, for #179)
/** The statics, as in upstream: the shader programs, the textures of the materials, the per-frame VBOs of the
    meshes and of the clouds. They are of the share group of the context that was current at their creation.
    Release is their one release: the quit of the application (ccApplicationBase, the signal and the order of
    upstream) and the GL test harness (GLTestHarness) both call it, and name no part of it
    (CheckGLContextEndRelease.cmake).
    The GPU stores of the fork (ccGLCacheList) are not here, and need no call: the end of a share group releases
    the stores that hold a buffer of it (ccGLCacheList::BufferMark).
    Unchecked here: that each code that ends the last context of a share group calls Release, as in upstream. A
    static that stays is a Qt object of a group that ended: Qt has dropped its GL name.
**/
class QCC_DB_LIB_API ccGLProcessObjects
{
  public:
	//! Releases the statics, in the order of upstream: the textures, the statics of the meshes, those of the clouds
	/** Call it from the GUI thread, with a context of the share group current. With no current context the
	    statics stay (each upstream release warns and returns). The next draw builds them again.
	**/
	static void Release();

	ccGLProcessObjects() = delete;
};
