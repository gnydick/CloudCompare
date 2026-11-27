#pragma once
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
// ##########################################################################

#include "qCC_glWindow.h"

// CCCoreLib
#include <CCGeom.h>

// Qt
#include <QPoint>

class ccBBox;
struct ccGLCameraParameters;

//! Hit math against the camera of the last painted frame (pure, no GL)
namespace ccPaintedFrameHit
{
	//! Relative tolerance of the ray fit
	constexpr double RayFitTolerance = 1.0e-4;
	//! Smallest half size of the depth window, in pixels (a point cloud has empty pixels between its points)
	constexpr int MinHalfSize = 2;
	//! Largest half size of the depth window, in pixels
	constexpr int MaxHalfSize = 16;

	//! Pixel (GL coordinates) of a ray that fits the painted camera
	/** The painted eye is inverse(modelViewMat) * (0,0,0). The view direction is the rotated (0,0,-1), as a unit vector.
	    Perspective fit: the distance from the eye to the ray line is at most RayFitTolerance * max(1, |eye - origin|).
	    Orthographic fit: |direction x viewDir| is at most RayFitTolerance (unit vectors).
	    In both modes the direction must point into the view (direction . viewDir > 0).
	    The pixel is relative to the viewport origin, as ccGL::Project gives it.
	    \return false: no fit, outside the viewport, or a viewport of size 0; pixel is then not written
	**/
	[[nodiscard]] CCGLWINDOW_LIB_API bool RayToPixel(const ccGLCameraParameters& painted, const CCVector3d& origin, const CCVector3d& direction, CCVector2i& pixel);

	//! clamp(ceil(aperture * viewportWidth / volumeWidth / 2), MinHalfSize, MaxHalfSize)
	/** A value that is not finite, or a volume or viewport width that is not positive, gives MinHalfSize.
	**/
	CCGLWINDOW_LIB_API int WindowHalfSize(double aperture, double volumeWidth, int viewportWidth);

	//! In front of the origin, and inside selectionBox when it is not null
	/** An invalid selection box contains no point.
	**/
	[[nodiscard]] CCGLWINDOW_LIB_API bool AcceptHit(const CCVector3d& origin, const CCVector3d& direction, const CCVector3d& hit, const ccBBox* selectionBox);

	//! Widget position to GL pixel: x * ratio, glHeight - 1 - y * ratio
	/** Each product is rounded down (std::floor).
	**/
	CCGLWINDOW_LIB_API CCVector2i CursorToGLPixel(const QPoint& localPos, qreal devicePixelRatio, int glHeight);
} // namespace ccPaintedFrameHit
