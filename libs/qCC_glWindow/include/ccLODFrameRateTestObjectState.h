#pragma once
// ##########################################################################
// #                                                                        #
// #                            CLOUDCOMPARE                                #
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

#include "qCC_glWindow.h"

// qCC_db
#include <ccStateSnapshot.h>

// Qt
#include <QString>
#include <QStringList>

class ccHObject;

//! The display state of the objects of a view, for the scene of the LOD frame-rate test (#264)
/** The scene of a view (ccGLWindowInterface::lodFrameRateTestScene) holds each state that changes the picture.
    For the objects, the state comes from one list per class: each data member of the class is in the list, with
    the read that puts it into the scene, or with the reason why no picture depends on it. The read of a member is
    its entry: a member with no entry has no read, and the checks of the lists find it (see the source file).
    The classes with a list: ListedClasses (the classes of a cloud, of a mesh, of a polyline and of a label, and the
    view itself: #280; the class of a coordinate system, and the normal vector of a plane and of a facet: #288).
    A class of another object (a sub-mesh, a sphere, a circle, the own members of a plane or of a facet) has no list:
    the scene holds the state of its base classes only.
**/
class CCGLWINDOW_LIB_API ccLODFrameRateTestObjectState
{
  public:
	//! Adds the display state of an object and of its children to a scene
	static void AddTo(ccStateSnapshot& scene, const ccHObject& object);

	//! Adds a text to a scene: its length, then each character
	static void AddText(ccStateSnapshot& scene, const QString& text);

	//! The classes with a list of data members
	static QStringList ListedClasses();

	//! The data members in the list of a class: read into the scene, or left out with a reason (none: the class has no list)
	static QStringList ListedMembers(const QString& className);
};
