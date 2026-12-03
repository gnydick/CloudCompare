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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

#include "ccSceneSelection.h"

namespace
{
	void Collect(ccHObject* entity, ccHObject::Container& selected)
	{
		if (entity->isSelected())
		{
			selected.push_back(entity);
		}
		for (unsigned i = 0; i < entity->getChildrenNumber(); ++i)
		{
			Collect(entity->getChild(i), selected);
		}
	}
} // namespace

ccHObject::Container ccSceneSelection::Selected(ccHObject* root)
{
	ccHObject::Container selected;
	if (root)
	{
		Collect(root, selected);
	}
	return selected;
}

ccHObject* ccSceneSelection::First(ccHObject* root)
{
	const ccHObject::Container selected = Selected(root);
	return selected.empty() ? nullptr : selected.front();
}

void ccSceneSelection::SelectOnly(ccHObject* root, ccHObject* toSelect)
{
	if (root)
	{
		root->setSelected_recursive(false);
	}
	if (toSelect)
	{
		toSelect->setSelected(true);
	}
}

unsigned ccSceneSelection::DeleteSelectedBelow(ccHObject* root)
{
	if (!root)
	{
		return 0;
	}

	unsigned count = 0;

	// from the last child: removeChild moves the next ones
	for (unsigned i = root->getChildrenNumber(); i-- > 0;)
	{
		ccHObject* child = root->getChild(i);
		if (child->isSelected())
		{
			root->addDependency(child, ccHObject::DP_DELETE_OTHER); // we force deletion!
			root->removeChild(child);
			++count;
		}
		else
		{
			count += DeleteSelectedBelow(child);
		}
	}

	return count;
}
