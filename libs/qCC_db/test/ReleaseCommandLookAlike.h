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

// qCC_db
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccPointCloud.h>

//! Look-alike of the "Refresh GPU cache" command with the fault of before #33 (the controls of #274)
/** The command of before #33 walked DB trees: it released the GPU caches of the meshes and the clouds of those trees,
    and no other. The command of today is ccGLCacheList::ReleaseAll: it needs no tree. A test of the command runs
    its checks on this look-alike in a control: an object in no tree keeps its GPU data, and the check must fail.
**/
namespace ReleaseCommandLookAlike
{
	//! Releases the GPU caches of the meshes and the clouds of one tree
	inline void ReleaseCachesOfTree(ccHObject& object)
	{
		if (object.isKindOf(CC_TYPES::MESH))
		{
			static_cast<ccGenericMesh&>(object).releaseGLCache();
		}
		else if (object.isA(CC_TYPES::POINT_CLOUD))
		{
			const ccPointCloud::FreedGPUBytes freed = static_cast<ccPointCloud&>(object).releaseGPUMemory();
			Q_UNUSED(freed.bytes());
		}
		for (unsigned i = 0; i < object.getChildrenNumber(); ++i)
		{
			ReleaseCachesOfTree(*object.getChild(i));
		}
	}
} // namespace ReleaseCommandLookAlike
