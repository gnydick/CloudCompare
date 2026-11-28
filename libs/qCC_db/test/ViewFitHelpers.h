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
#include <ccGLMatrix.h>
#include <ccGenericGLDisplay.h>
#include <ccIncludeGL.h>

// Qt
#include <QString>

// System
#include <algorithm>
#include <cmath>

//! Checks the view rule on a camera (matrices and viewport) and its pivot. Empty string: the rule holds; else the reason.
/** The body of CheckViewHoldsObjects, for a view that has no window (a test that builds its own matrices).
    'outOfView' (optional) is true when only condition 2 fails.
**/
inline QString CheckCameraHoldsBox(const ccGLCameraParameters& camera, const CCVector3d& pivot, const ccBBox& box, bool* outOfView = nullptr)
{
	if (outOfView)
	{
		*outOfView = false;
	}
	if (!box.isValid())
	{
		return QStringLiteral("no displayed object");
	}

	const CCVector3d center    = box.getCenter();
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

//! Checks the view rule on a 3D view. Empty string: the rule holds; else the reason.
/** 1. The pivot is the centre of the bounding box of the displayed objects.
    2. The 8 corners of that box project inside the viewport, between the near and the far planes.
    'Window' is a 3D view (ccGLWindowInterface): a template, because qCC_db does not know the window library.
    'outOfView' (optional) is true when only condition 2 fails.
**/
template <class Window>
QString CheckViewHoldsObjects(Window& win, bool* outOfView = nullptr)
{
	ccBBox box;
	win.getVisibleObjectsBB(box);
	ccGLCameraParameters camera;
	win.getGLCameraParameters(camera);
	return CheckCameraHoldsBox(camera, win.getViewportParameters().getPivotPoint(), box, outOfView);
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

//! The orthographic view volume of an offscreen render, in world coordinates (see GLTestHarness::render)
struct OrthoViewVolume
{
	CCVector3d minCorner{0, 0, 0};
	CCVector3d maxCorner{0, 0, 0};
	bool       valid = false;
};

//! The orthographic projection of a view volume: the one that glOrtho gives in GLTestHarness::render (looking down -Z)
inline ccGLMatrixd OrthoProjectionOf(const OrthoViewVolume& view)
{
	return ccGL::Ortho(view.minCorner.x, view.maxCorner.x, view.minCorner.y, view.maxCorner.y, -view.maxCorner.z, -view.minCorner.z);
}

//! The view volume zoomed in toward the pivot: the centre is kept, the X and Y extents are scaled by 'factor' (0 < factor <= 1)
/** The only change that a partial-view test makes to a fit view (view rule: zoom in toward the pivot only).
    The Z range is kept, so the depth of the view does not cut the objects.
**/
inline OrthoViewVolume ZoomedTowardPivot(const OrthoViewVolume& view, double factor)
{
	OrthoViewVolume zoomed = view;
	const CCVector3d center = (view.minCorner + view.maxCorner) / 2.0;
	const CCVector3d half   = (view.maxCorner - view.minCorner) / 2.0;
	zoomed.minCorner.x = center.x - half.x * factor;
	zoomed.maxCorner.x = center.x + half.x * factor;
	zoomed.minCorner.y = center.y - half.y * factor;
	zoomed.maxCorner.y = center.y + half.y * factor;
	return zoomed;
}

//! The fit view of a box: the box with a margin of 5 % of its extent on each side (at least 1e-3), looking down -Z
/** The one source of the fit view: GLTestHarness::render uses it, and a test that fits a box the harness does not see
    (the box of an entity with a GL transformation) uses it too.
**/
inline OrthoViewVolume OrthoFitVolume(const ccBBox& box)
{
	OrthoViewVolume view;
	if (!box.isValid())
	{
		return view;
	}
	const CCVector3 minCorner = box.minCorner();
	const CCVector3 maxCorner = box.maxCorner();
	const double    marginX   = std::max(0.05 * (static_cast<double>(maxCorner.x) - minCorner.x), 1.0e-3);
	const double    marginY   = std::max(0.05 * (static_cast<double>(maxCorner.y) - minCorner.y), 1.0e-3);
	const double    marginZ   = std::max(0.05 * (static_cast<double>(maxCorner.z) - minCorner.z), 1.0e-3);
	view.minCorner            = CCVector3d(minCorner.x - marginX, minCorner.y - marginY, minCorner.z - marginZ);
	view.maxCorner            = CCVector3d(maxCorner.x + marginX, maxCorner.y + marginY, maxCorner.z + marginZ);
	view.valid                = true;
	return view;
}

//! A perspective view: the camera on the +Z side of the pivot, looking down -Z at it, with a square field of view
struct PerspectiveView
{
	CCVector3d pivot{0, 0, 0};
	double     distance = 1.0; //!< from the camera to the pivot
	double     tanHalf  = 1.0; //!< tangent of half the field of view
	double     zNear    = 0.1;
	double     zFar     = 10.0;

	ccGLMatrixd projection() const
	{
		return ccGL::Frustum(-zNear * tanHalf, zNear * tanHalf, -zNear * tanHalf, zNear * tanHalf, zNear, zFar);
	}

	ccGLMatrixd modelView() const
	{
		ccGLMatrixd m;
		m.setTranslation(CCVector3d(-pivot.x, -pivot.y, -pivot.z - distance));
		return m;
	}

	//! The camera of this view, for CheckCameraHoldsBox
	ccGLCameraParameters camera(int viewportSize) const
	{
		ccGLCameraParameters c;
		c.projectionMat = projection();
		c.modelViewMat  = modelView();
		c.viewport[2]   = viewportSize;
		c.viewport[3]   = viewportSize;
		c.perspective   = true;
		return c;
	}
};

//! The perspective fit view of a box: pivot at the box centre, the camera 3 box diagonals away, the field of view holds the box with 10 % to spare
inline PerspectiveView PerspectiveFitView(const ccBBox& box)
{
	PerspectiveView  view;
	const CCVector3d half(box.getDiagVec().x / 2.0, box.getDiagVec().y / 2.0, box.getDiagVec().z / 2.0);
	const double     diag = std::max(static_cast<double>(box.getDiagNorm()), 1.0e-3);
	view.pivot            = box.getCenter();
	view.distance         = 3.0 * diag;
	const double front    = view.distance - half.z; // distance from the camera to the nearest face
	view.tanHalf          = 1.1 * std::max(half.x, half.y) / front;
	view.zNear            = 0.5 * front;
	view.zFar             = view.distance + half.z + diag;
	return view;
}

//! The perspective view zoomed in toward the pivot: the camera and the pivot are kept, the field of view is scaled by 'factor' (0 < factor <= 1)
inline PerspectiveView ZoomedTowardPivot(const PerspectiveView& view, double factor)
{
	PerspectiveView zoomed = view;
	zoomed.tanHalf         = view.tanHalf * factor;
	return zoomed;
}

//! Checks the view rule on an orthographic view volume. Empty string: the rule holds; else the reason.
/** 1. The pivot (the centre of the volume) is the centre of the bounding box of the displayed objects.
    2. The volume holds the whole box (zoomed out enough).
    The offscreen harness has no camera object, so it reports its volume; this is the same rule as
    CheckViewHoldsObjects, for that view.
**/
inline QString CheckOrthoViewHoldsBox(const OrthoViewVolume& view, const ccBBox& box)
{
	if (!view.valid)
	{
		return QStringLiteral("no view was set");
	}
	if (!box.isValid())
	{
		return QStringLiteral("no displayed object");
	}
	const CCVector3d center    = box.getCenter();
	const CCVector3d pivot     = (view.minCorner + view.maxCorner) / 2.0;
	const double     tolerance = 1.0e-6 * std::max(1.0, static_cast<double>(box.getDiagNorm()));
	if ((pivot - center).norm() > tolerance)
	{
		return QStringLiteral("view centre (%1, %2, %3) is not the box centre (%4, %5, %6)")
		    .arg(pivot.x)
		    .arg(pivot.y)
		    .arg(pivot.z)
		    .arg(center.x)
		    .arg(center.y)
		    .arg(center.z);
	}
	const CCVector3 lo = box.minCorner();
	const CCVector3 hi = box.maxCorner();
	if (lo.x < view.minCorner.x || lo.y < view.minCorner.y || lo.z < view.minCorner.z
	    || hi.x > view.maxCorner.x || hi.y > view.maxCorner.y || hi.z > view.maxCorner.z)
	{
		return QStringLiteral("the box is not inside the view volume");
	}
	return {};
}
