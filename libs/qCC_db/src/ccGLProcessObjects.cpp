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

#include "../include/ccGLProcessObjects.h"

// Local
#include "../include/ccGenericMesh.h"
#include "../include/ccMaterial.h"
#include "../include/ccPointCloud.h"

void ccGLProcessObjects::Release()
{
	// the three calls of the application quit of upstream, in its order
	ccMaterial::ReleaseTextures();
	// the shader programs, the normal LUT texture and the per-frame VBOs of the meshes
	ccGenericMesh::ReleaseOpenGLRessources();
	// the per-frame VBOs of the clouds, and the DrawNormals program (and its failure flag)
	ccPointCloud::ReleaseOpenGLRessources();
}
