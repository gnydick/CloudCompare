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

#include "../include/ccGLObjectResidency.h"

// Local
#include "../include/ccGenericMesh.h"
#include "../include/ccHObject.h"
#include "../include/ccMesh.h"
#include "../include/ccSubMesh.h"

namespace
{
	void IndexObject(ccHObject* object, ccGLTreeIndex& out)
	{
		out.byKey.emplace(object->glResidencyKey().id(), object);
		if (ccGLPriorityHolderOf(object) == object)
		{
			out.priorityObjects.push_back(object);
		}
		for (unsigned i = 0; i < object->getChildrenNumber(); ++i)
		{
			IndexObject(object->getChild(i), out);
		}
	}
} // namespace

ccHObject* ccGLPriorityHolderOf(ccHObject* object)
{
	if (!object)
	{
		return nullptr;
	}
	if (object->isA(CC_TYPES::SUB_MESH))
	{
		return static_cast<ccSubMesh*>(object)->getAssociatedMesh();
	}
	if (object->isKindOf(CC_TYPES::POINT_CLOUD) || object->isKindOf(CC_TYPES::MESH))
	{
		return object;
	}
	return nullptr;
}

ccGLTreeIndex ccGLIndexTree(ccHObject* root)
{
	ccGLTreeIndex out;
	if (root)
	{
		IndexObject(root, out);
	}
	return out;
}

ccGLResidencyState ccGLResidencyStateOf(const ccHObject& object, const ccGLMemoryResidency::OwnerInfo* owner, bool cloudCopiesOn)
{
	if (owner && owner->bytes > 0)
	{
		return ccGLResidencyState::Vram;
	}
	const bool copiesOn = object.isKindOf(CC_TYPES::POINT_CLOUD) ? cloudCopiesOn
	                      : object.isKindOf(CC_TYPES::MESH)      ? ccGenericMesh::IsGLCacheEnabled()
	                                                             : true;
	if (!copiesOn)
	{
		return ccGLResidencyState::RamCopyOff;
	}
	if (!object.isVisible() || !object.isBranchEnabled() || !owner)
	{
		return ccGLResidencyState::RamNotDrawn;
	}
	switch (owner->outcome)
	{
	case ccGLHolderOutcome::NotDrawn:
		return ccGLResidencyState::RamNotDrawn;
	case ccGLHolderOutcome::OverBudget:
		return ccGLResidencyState::RamOverBudget;
	case ccGLHolderOutcome::GpuError:
		return ccGLResidencyState::RamGpuError;
	case ccGLHolderOutcome::Drawn:      // drawn, and no ask yet
	case ccGLHolderOutcome::Held:       // the latest ask was taken, and the buffers went since (no eviction)
	case ccGLHolderOutcome::NoFastPath: // its draw uses no GPU buffer
		return ccGLResidencyState::RamNoFastPath;
	}
	return ccGLResidencyState::RamNotDrawn; // unreachable: every outcome is handled above (no default: a new outcome warns)
}
