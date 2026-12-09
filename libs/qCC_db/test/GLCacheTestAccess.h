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
#include <ccPointCloud.h>

//! The route of the tests to the switches of the GPU caches (test code only, #211)
/** A test turns a cache off to get the draw of the old (per-frame) path as its reference, and turns it on again
    before it ends. ccPointCloud and ccGenericMesh name this type as a friend and do not define it. This file is the
    only definition. It is in the test folder, which is no include path of product code, and the test
    TestOnlyNamesGLCache fails when a product file has the name.
**/
struct ccGLCacheTestAccess
{
	//! Sets whether clouds draw from their whole-cloud GPU caches
	static void SetCloudCacheEnabled(bool state)
	{
		ccPointCloud::SetGLCacheEnabled(state);
	}

	//! Sets whether meshes draw from their per-mesh GPU caches
	static void SetMeshCacheEnabled(bool state)
	{
		ccGenericMesh::SetGLCacheEnabled(state);
	}
};
