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

// View rule of the GL tests and measurements (owner, 2026-11-27):
// "any tests need to make sure that the objects in the scene are centered on the view pivot point
//  and zoomed out enough to hold the objects".
// Every test of a 3D view calls FitViewToObjects before it measures or compares.
// A partial-view test starts from that view and zooms in toward the pivot only.

// qCC_db
#include <ccBBox.h>
#include <ccGenericGLDisplay.h>

// Qt
#include <QString>

// System
#include <algorithm>
#include <cmath>

//! Checks the view rule on a 3D view. Empty string: the rule holds; else the reason.
/** 1. The pivot is the centre of the bounding box of the displayed objects.
    2. The 8 corners of that box project inside the viewport, between the near and the far planes.
    'Window' is a 3D view (ccGLWindowInterface): a template, because qCC_db does not know the window library.
    'outOfView' (optional) is true when only condition 2 fails.
**/
template <class Window>
QString CheckViewHoldsObjects(Window& win, bool* outOfView = nullptr)
{
	if (outOfView)
	{
		*outOfView = false;
	}

	ccBBox box;
	win.getVisibleObjectsBB(box);
	if (!box.isValid())
	{
		return QStringLiteral("no displayed object");
	}

	const CCVector3d center    = box.getCenter();
	const CCVector3d pivot     = win.getViewportParameters().getPivotPoint();
	const double     tolerance = 1.0e-6 * std::max(1.0, static_cast<double>(box.getDiagNorm()));
	if ((pivot - center).norm() > tolerance)
	{
		return QStringLiteral("pivot (%1, %2, %3) is not the box centre (%4, %5, %6)")
		    .arg(pivot.x)
		    .arg(pivot.y)
		    .arg(pivot.z)
		    .arg(center.x)
		    .arg(center.y)
		    .arg(center.z);
	}

	ccGLCameraParameters camera;
	win.getGLCameraParameters(camera);
	const CCVector3 corners[2] = {box.minCorner(), box.maxCorner()};
	for (int i = 0; i < 8; ++i)
	{
		const CCVector3d corner(corners[i & 1].x, corners[(i >> 1) & 1].y, corners[(i >> 2) & 1].z);
		CCVector3d       window;
		if (!camera.project(corner, window))
		{
			return QStringLiteral("corner %1 does not project").arg(i);
		}
		const bool inside = window.x >= camera.viewport[0] && window.x <= camera.viewport[0] + camera.viewport[2]
		                    && window.y >= camera.viewport[1] && window.y <= camera.viewport[1] + camera.viewport[3]
		                    && window.z >= 0.0 && window.z <= 1.0;
		if (!inside)
		{
			if (outOfView)
			{
				*outOfView = true;
			}
			return QStringLiteral("corner %1 (%2, %3, %4) is out of the view (window %5, %6, depth %7)")
			    .arg(i)
			    .arg(corner.x)
			    .arg(corner.y)
			    .arg(corner.z)
			    .arg(window.x)
			    .arg(window.y)
			    .arg(window.z);
		}
	}
	return {};
}

//! Applies the view rule: pivot at the box centre of the displayed objects, zoom out until they are all in view
/** zoomGlobal sets the pivot and fits the box diagonal to the view width. That is not always enough
    (a box corner near the camera, or a view wider than high), so the camera then moves back
    from the pivot (1.25 times the distance per step) until every corner is in view.
    \return CheckViewHoldsObjects: an empty string when the rule holds
**/
template <class Window>
QString FitViewToObjects(Window& win)
{
	win.zoomGlobal();
	constexpr int MaxSteps = 32;
	QString       why;
	for (int step = 0; step < MaxSteps; ++step)
	{
		bool outOfView = false;
		why            = CheckViewHoldsObjects(win, &outOfView);
		if (!outOfView)
		{
			return why;
		}
		const ccViewportParameters& params = win.getViewportParameters();
		const CCVector3d            pivot  = params.getPivotPoint();
		win.setCameraPos(pivot + (params.getCameraCenter() - pivot) * 1.25);
	}
	return why;
}
