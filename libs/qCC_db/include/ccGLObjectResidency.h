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

// Local
#include "ccGLMemoryResidency.h"
#include "qCC_db.h"

// System
#include <unordered_map>
#include <vector>

class ccHObject;

//! The object that holds the GPU priority of an object of the DB tree (#112)
/** A cloud and a mesh hold their own; a sub-mesh is part of its parent mesh (owner ruling "Part of parent");
    any other object holds none (nullptr).
**/
QCC_DB_LIB_API ccHObject* ccGLPriorityHolderOf(ccHObject* object);

//! One walk of a DB tree: its objects that hold a GPU priority, and every object by its key of the residency
struct ccGLTreeIndex
{
	//! The objects for which ccGLPriorityHolderOf is the object itself, in the order of the tree: one per place in the list
	std::vector<ccHObject*> priorityObjects;
	//! Every object of the tree (the root included) by the name of its key (ccHObject::glResidencyKey, #267)
	/** A key is of one object only, so no two objects of the tree take one entry (two objects can have one unique ID). **/
	std::unordered_map<ccGLResidencyKey::Id, ccHObject*> byKey;
};

//! Indexes the tree under 'root' (the root included) in one walk; an empty index for nullptr
QCC_DB_LIB_API ccGLTreeIndex ccGLIndexTree(ccHObject* root);

//! Where the data of an object is drawn from (#112): VRAM, or RAM with the reason
/** One value: a VRAM object has no reason, and a RAM object has exactly one. **/
enum class ccGLResidencyState
{
	Vram,          //!< its holders hold GPU bytes
	RamOverBudget, //!< refused by the budget, or released for a more important object
	RamGpuError,   //!< the GL allocation failed
	RamCopyOff,    //!< the setting of the GPU copies of its kind is off
	RamNotDrawn,   //!< hidden, or not painted yet
	RamNoFastPath  //!< drawn, and its draw uses no GPU buffer (a slow path: materials, a colour override, no shader...)
};

//! The residency state of 'object', from its owner entry in the residency (nullptr: it has no holder)
/** The order (controller ruling, Task 8 fix round 1): bytes held: Vram. Else: the GPU copies of its kind are off
    (a cloud: 'cloudCopiesOn', the "use VBOs" display setting; a mesh: ccGenericMesh::IsGLCacheEnabled): RamCopyOff.
    Hidden, or no holder drawn: RamNotDrawn. Else the latest outcome event of its holders: OverBudget, GpuError;
    a draw with no GPU buffer, or no event that explains the 0 bytes: RamNoFastPath.
**/
QCC_DB_LIB_API ccGLResidencyState ccGLResidencyStateOf(const ccHObject& object, const ccGLMemoryResidency::OwnerInfo* owner, bool cloudCopiesOn);
