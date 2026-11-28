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
#include "../include/ccPointCloud.h"

unsigned ccReleaseMeshGLCaches(ccHObject* root)
{
	if (!root)
	{
		return 0;
	}

	// one walk of the tree: every object, 'root' included
	ccHObject::Container objects;
	objects.push_back(root);
	root->filterChildren(objects, true, CC_TYPES::OBJECT, false);

	unsigned meshCount = 0;
	for (ccHObject* object : objects)
	{
		if (object->isKindOf(CC_TYPES::MESH))
		{
			ccHObjectCaster::ToGenericMesh(object)->releaseGLCache();
			++meshCount;
		}
		else if (object->isA(CC_TYPES::POINT_CLOUD))
		{
			ccHObjectCaster::ToPointCloud(object)->releaseGLCache();
		}
	}

	return meshCount;
}
