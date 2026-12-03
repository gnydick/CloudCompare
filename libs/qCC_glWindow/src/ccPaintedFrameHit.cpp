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

#include "ccPaintedFrameHit.h"

// qCC_db
#include <ccBBox.h>
#include <ccGenericGLDisplay.h>
#include <ccIncludeGL.h>

// System
#include <algorithm>
#include <cmath>

namespace
{
	bool IsFinite(const CCVector3d& v)
	{
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}
} // namespace

bool ccPaintedFrameHit::RayToPixel(const ccGLCameraParameters& painted, const CCVector3d& origin, const CCVector3d& direction, CCVector2i& pixel)
{
	const int width  = painted.viewport[2];
	const int height = painted.viewport[3];
	if (width <= 0 || height <= 0)
	{
		return false;
	}

	if (!IsFinite(origin) || !IsFinite(direction))
	{
		return false;
	}
	const double dirNorm = direction.norm();
	if (!(dirNorm > 0.0))
	{
		return false;
	}
	const CCVector3d d = direction / dirNorm;

	// general inverse: the model-view matrix carries a scale that is not uniform (computeScaleMatrix)
	ccGLMatrixd inv;
	if (!ccGL::InvertMatrix(painted.modelViewMat.data(), inv.data()))
	{
		return false;
	}
	const double* im = inv.data();
	if (!std::isfinite(im[15]) || im[15] == 0.0)
	{
		return false;
	}
	// inverse * (0,0,0,1) and inverse * (0,0,-1,0), column-major
	const CCVector3d eye(im[12] / im[15], im[13] / im[15], im[14] / im[15]);
	CCVector3d       viewDir(-im[8], -im[9], -im[10]);
	const double     viewNorm = viewDir.norm();
	if (!IsFinite(eye) || !std::isfinite(viewNorm) || !(viewNorm > 0.0))
	{
		return false;
	}
	viewDir /= viewNorm;

	// a ray that points out of the view has no pixel
	if (!(d.dot(viewDir) > 0.0))
	{
		return false;
	}

	CCVector3d pointOnRay;
	if (painted.perspective)
	{
		const CCVector3d eyeToOrigin = origin - eye;
		const double     distance    = eyeToOrigin.norm();
		// distance from the eye to the ray line
		if (eyeToOrigin.cross(d).norm() > ccPaintedFrameHit::RayFitTolerance * std::max(1.0, distance))
		{
			return false;
		}
		// each point in front of the eye on that line projects to the same pixel
		pointOnRay = eye + d * std::max(1.0, distance);
	}
	else
	{
		if (d.cross(viewDir).norm() > ccPaintedFrameHit::RayFitTolerance)
		{
			return false;
		}
		pointOnRay = origin;
	}

	CCVector3d window;
	if (!painted.project(pointOnRay, window) || !std::isfinite(window.x) || !std::isfinite(window.y))
	{
		return false;
	}

	const double x = std::floor(window.x);
	const double y = std::floor(window.y);
	if (x < 0.0 || y < 0.0 || x >= width || y >= height)
	{
		return false;
	}

	pixel = CCVector2i(static_cast<int>(x), static_cast<int>(y));
	return true;
}

int ccPaintedFrameHit::WindowHalfSize(double aperture, double volumeWidth, int viewportWidth)
{
	if (!std::isfinite(volumeWidth) || !(volumeWidth > 0.0) || viewportWidth <= 0 || std::isnan(aperture))
	{
		return MinHalfSize;
	}

	const double halfSize = std::ceil(aperture * viewportWidth / volumeWidth / 2.0);
	// clamp in double first: an infinite value never reaches the cast to int
	return static_cast<int>(std::clamp(halfSize, static_cast<double>(MinHalfSize), static_cast<double>(MaxHalfSize)));
}

bool ccPaintedFrameHit::AcceptHit(const CCVector3d& origin, const CCVector3d& direction, const CCVector3d& hit, const ccBBox* selectionBox)
{
	if (!IsFinite(origin) || !IsFinite(direction) || !IsFinite(hit))
	{
		return false;
	}

	if (!((hit - origin).dot(direction) > 0.0))
	{
		return false;
	}

	if (selectionBox)
	{
		if (!selectionBox->isValid())
		{
			return false;
		}
		// compare in double: no rounding of the hit to the box type
		const CCVector3d mn = selectionBox->minCorner().toDouble();
		const CCVector3d mx = selectionBox->maxCorner().toDouble();
		if (hit.x < mn.x || hit.y < mn.y || hit.z < mn.z || hit.x > mx.x || hit.y > mx.y || hit.z > mx.z)
		{
			return false;
		}
	}

	return true;
}

CCVector2i ccPaintedFrameHit::CursorToGLPixel(const QPoint& localPos, qreal devicePixelRatio, int glHeight)
{
	const int x = static_cast<int>(std::floor(localPos.x() * devicePixelRatio));
	const int y = static_cast<int>(std::floor(localPos.y() * devicePixelRatio));
	return CCVector2i(x, glHeight - 1 - y);
}
