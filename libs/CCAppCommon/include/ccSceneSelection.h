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

#pragma once

// Local
#include "CCAppCommon.h"

// qCC_db
#include <ccHObject.h>

//! The selection of a scene tree, read from the 'selected' flag of its entities
/** The flags are the one record of the selection: an application with no selection model (ccViewer) keeps
    no pointer to a selected entity, so a deleted entity leaves nothing behind to read.
**/
namespace ccSceneSelection
{
	//! The selected entities of the tree of \p root (root included), a parent before its children
	/** \param root the root of the tree (nullptr: no entity)
	 **/
	CCAPPCOMMON_LIB_API ccHObject::Container Selected(ccHObject* root);

	//! The first entity of Selected(), or nullptr with no selected entity
	CCAPPCOMMON_LIB_API ccHObject* First(ccHObject* root);

	//! Clears the flag of each entity of the tree of \p root, then sets the flag of \p toSelect
	/** Unchecked: an entity outside the tree of \p root gets its flag too, but no reader of the tree finds it.
	    \param root the root of the tree (nullptr: no flag is cleared)
	    \param toSelect the entity to select (nullptr: none)
	**/
	CCAPPCOMMON_LIB_API void SelectOnly(ccHObject* root, ccHObject* toSelect);

	//! Deletes each selected entity below \p root, with its children
	/** Never deletes \p root: the pointer of the caller stays valid.
	    \param root the root of the tree (nullptr: nothing to do)
	    \return the number of deleted selected entities (their children are not counted)
	**/
	CCAPPCOMMON_LIB_API unsigned DeleteSelectedBelow(ccHObject* root);
} // namespace ccSceneSelection
