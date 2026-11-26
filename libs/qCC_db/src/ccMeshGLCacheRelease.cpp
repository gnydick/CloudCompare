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

#include "../include/ccMeshGLCacheRelease.h"

// Local
#include "../include/ccGenericMesh.h"
#include "../include/ccHObject.h"
#include "../include/ccHObjectCaster.h"

unsigned ccReleaseMeshGLCaches(ccHObject* root)
{
	if (!root)
	{
		return 0;
	}

	ccHObject::Container meshes;
	if (root->isKindOf(CC_TYPES::MESH))
	{
		meshes.push_back(root);
	}
	root->filterChildren(meshes, true, CC_TYPES::MESH, false);

	for (ccHObject* object : meshes)
	{
		ccHObjectCaster::ToGenericMesh(object)->releaseGLCache();
	}

	return static_cast<unsigned>(meshes.size());
}
