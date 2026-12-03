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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

#include "cc3DMouseViewHelpers.h"

// qCC_glWindow
#include <ccGLWindowInterface.h>

// Qt
#include <QGuiApplication>

void cc3DMouseBeginMotion(ccGLWindowInterface* win)
{
	if (win == nullptr)
	{
		return;
	}

	// LOD on: large clouds draw at a reduced level while the view moves.
	// The flag sets the internal 'mouse moved' state: meshes are decimated, as with a mouse drag.
	win->setLODEnabled(true);
	win->set3DMouseActive(true);
}

void cc3DMouseEndMotion(ccGLWindowInterface* win)
{
	if (win == nullptr)
	{
		return;
	}

	// The 3D mouse no longer drives the view: clear the 'mouse moved' flag so that the LOD
	// refinement cycle can resume and restore full rendering quality.
	win->set3DMouseActive(false);

	if (win->getPivotVisibility() == ccGLWindowInterface::PIVOT_SHOW_ON_MOVE)
	{
		// we have to hide the pivot symbol!
		win->showPivotSymbol(false);
		win->redraw();
	}
	else if (win->isLODEnabled())
	{
		win->redraw(); // we must redraw in case of LoD in progress to finish the LoD iterations!
	}
}

bool cc3DMouseApplicationActive()
{
	return QGuiApplication::applicationState() == Qt::ApplicationActive;
}

ccBBox cc3DMouseSelectionBox(const ccHObject::Container& selected, const ccGLWindowInterface* win)
{
	if (win == nullptr)
	{
		return {};
	}

	// The same group as MainWindow::zoomOnSelectedEntities (qCC/mainwindow.cpp:7942-7972): the entities of the view
	// as children with no parent link (DP_NONE); the group's display box is the union of their boxes.
	// The group deletes no child (DP_NONE), and it leaves each entity as it found it (detachAllChildren).
	struct Group
	{
		ccHObject object{QStringLiteral("3DMouseSelection")};
		~Group()
		{
			object.detachAllChildren();
		}
	} group;

	for (ccHObject* entity : selected)
	{
		if (entity != nullptr && entity->getDisplay() == win)
		{
			group.object.addChild(entity, ccHObject::DP_NONE);
		}
	}

	if (group.object.getChildrenNumber() == 0)
	{
		return {};
	}
	return group.object.getDisplayBB_recursive(false, win);
}
