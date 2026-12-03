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

#include "qCC_db.h"

class ccHObject;

//! Releases the GPU caches of every mesh and every point cloud in the tree of 'root' ('root' included)
/** Each mesh, sub-mesh and primitive releases what it owns, through ccGenericMesh::releaseGLCache:
    a sub-mesh keeps the vertex buffers of its parent. The next draw of a mesh builds its buffers again.
    Each ccPointCloud releases its whole-cloud GPU cache (ccPointCloud::releaseGLCache), in the same walk.
    It makes no GL call and needs no current context: QOpenGLBuffer frees each buffer
    when a context of its share group is current again (at the latest, the next draw).
    \param root the top of the tree (nullptr: nothing is done)
    \return the number of meshes found (the clouds are not counted)
**/
QCC_DB_LIB_API unsigned ccReleaseMeshGLCaches(ccHObject* root);
