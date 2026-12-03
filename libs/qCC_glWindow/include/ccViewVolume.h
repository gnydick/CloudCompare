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

// qCC_db
#include <ccGLMatrix.h>

//! View volume of a projection matrix, in the units of the model-view matrix before its scale (pure, no GL)
/** left, right, bottom and top are on the near plane in perspective mode.
    A value read from a volume that FromProjection refused is not defined.
**/
struct CCGLWINDOW_LIB_API ccViewVolume
{
	double left = 0, right = 0, bottom = 0, top = 0, zNear = 0, zFar = 0;
	bool   perspective = false;

	//! Reads the six values of a ccGL::Frustum (perspective) or ccGL::Ortho matrix
	/** left/right are divided by scaleX, bottom/top by scaleY.
	    A zero-width or zero-height view gives such a matrix (ccGL::Ortho then returns the identity, so zFar < zNear).
	    \return false for a value that is not finite, a scale of 0, zFar <= zNear, or a perspective zNear <= 0; out is then not written
	**/
	[[nodiscard]] static bool FromProjection(const ccGLMatrixd& projection, bool perspective, double scaleX, double scaleY, ccViewVolume& out);

	//! 2 atan((top - bottom) / (2 zNear))
	/** \return the vertical angle of a perspective volume; NaN for an orthographic volume (it has no angle)
	**/
	double verticalFov_rad() const;

	//! Inverse of ccGLWindowInterface.cpp:1670-1672: tan(fov/2) = tan(vertical/2) * scaleY / heightOverWidth
	/** \return fov_deg, or NaN when an input is not finite, heightOverWidth is 0 or scaleY is 0
	**/
	static double FovDegFromVertical(double verticalFov_rad, double heightOverWidth, double scaleY);

	//! |f| = halfWidth * scaleX / tan(fov/2) (ccGLWindowInterface.cpp:1716-1719)
	/** \return |f|, or NaN when an input is not finite, tan(fov/2) is 0 or scaleX is 0
	**/
	static double FocalFromOrthoHalfWidth(double halfWidth, double fov_deg, double scaleX);

	//! halfWidth = |f| * tan(fov/2) / scaleX: the inverse of FocalFromOrthoHalfWidth
	/** \return the half width, or NaN when an input is not finite or scaleX is 0
	**/
	static double OrthoHalfWidthFromFocal(double focalDistance, double fov_deg, double scaleX);
};
