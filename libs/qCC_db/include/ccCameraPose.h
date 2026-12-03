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

// Local
#include "ccGLMatrix.h"
#include "qCC_db.h"

// CCCoreLib
#include <CCGeom.h>

class ccBBox;
class ccViewportParameters;

//! Camera pose of the viewport parameters, as a camera-to-world matrix (pure, no GL)
/** The view matrix V = params.computeViewMatrix() maps world to camera.
    The camera looks toward camera -Z, with X right and Y up.
    The getters read V only, so they agree with the paint by construction.
**/
namespace ccCameraPose
{
	//! Eye in world coordinates: P + R^T (C - P) object-centered, C viewer-centered
	QCC_DB_LIB_API CCVector3d Eye(const ccViewportParameters& params);

	//! Inverse of params.computeViewMatrix(); translation = Eye(params)
	QCC_DB_LIB_API ccGLMatrixd CameraToWorld(const ccViewportParameters& params);

	//! True for an empty scene: an invalid box, or a valid box of size 0 (one point)
	/** The only home of the empty-scene rule (owner ruling, 2026-11-26).
	**/
	[[nodiscard]] QCC_DB_LIB_API bool IsEmptyScene(const ccBBox& visibleBox);

	//! Eye that an orthographic view reports, and the depth of the farthest box corner from it
	struct OrthoEye
	{
		CCVector3d eye;
		double     farDepth = 0.0;
	};

	//! Eye moved back along the camera +Z axis until each box corner has a depth >= 0.1 * box diagonal
	/** An empty scene (see IsEmptyScene) uses the box from -0.5 to 0.5, as computeProjectionMatrix does.
	    The eye does not move when every corner is already deep enough.
	**/
	QCC_DB_LIB_API OrthoEye ReportedOrthoEye(const ccViewportParameters& params, const ccBBox& visibleBox);

	//! True when all 16 values are finite, the 3x3 part is a rotation, and the last row is (0, 0, 0, 1)
	/** A rotation has orthonormal columns and a determinant of +1. Each test uses the absolute tolerance.
	**/
	[[nodiscard]] QCC_DB_LIB_API bool IsRigid(const ccGLMatrixd& mat, double tolerance = 1.0e-6);

	//! The two values that a camera write gives to the viewport parameters
	struct CameraWrite
	{
		ccGLMatrixd viewMat;
		CCVector3d  cameraCenter;
	};

	//! Converts a camera-to-world matrix into a view rotation and a camera center
	/** The mode (object or viewer-centered, perspective or orthographic) is read from params.
	    In orthographic mode the eye depth of cameraToWorld has no effect.
	    \return false when cameraToWorld is not rigid (see IsRigid); out is then not written
	**/
	[[nodiscard]] QCC_DB_LIB_API bool FromCameraToWorld(const ccGLMatrixd&          cameraToWorld,
	                                                    const ccViewportParameters& params,
	                                                    const CCVector3d&           pivot,
	                                                    double                      focalDistance,
	                                                    CameraWrite&                out);

	//! Camera center for a new pivot; the eye and the rotation stay
	/** Orthographic object-centered mode keeps the eye x and y only: the depth follows focalDistance.
	**/
	QCC_DB_LIB_API CCVector3d CameraCenterForPivot(const ccViewportParameters& params,
	                                               const CCVector3d&           newPivot,
	                                               double                      focalDistance);
} // namespace ccCameraPose
