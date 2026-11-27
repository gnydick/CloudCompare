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

#include "ccCameraPose.h"

// Local
#include "ccBBox.h"
#include "ccViewportParameters.h"

// System
#include <algorithm>
#include <cmath>

namespace
{
	//! Row r of the 3x3 part of a matrix (column-major storage)
	CCVector3d RotationRow(const ccGLMatrixd& mat, unsigned r)
	{
		const double* m = mat.data();
		return CCVector3d(m[r], m[4 + r], m[8 + r]);
	}

	//! The 3x3 part of a matrix, transposed, with no translation
	ccGLMatrixd TransposedRotation(const ccGLMatrixd& mat)
	{
		return ccGLMatrixd(RotationRow(mat, 0), RotationRow(mat, 1), RotationRow(mat, 2), CCVector3d(0, 0, 0));
	}

	//! Camera center that puts the eye at 'eye' with the world-to-camera rotation 'viewMat'
	/** The only place that knows the rules of each mode; FromCameraToWorld and CameraCenterForPivot both call it.
	**/
	CCVector3d CameraCenterFor(const ccGLMatrixd&          viewMat,
	                           const CCVector3d&           eye,
	                           const ccViewportParameters& params,
	                           const CCVector3d&           pivot,
	                           double                      focalDistance)
	{
		if (!params.objectCenteredView)
		{
			if (params.perspectiveView)
			{
				return eye;
			}
			// orthographic: keep the depth of the current camera center along the camera Z axis
			const CCVector3d  b  = RotationRow(viewMat, 2); // camera +Z in world
			const CCVector3d& C0 = params.getCameraCenter();
			return eye - b * (eye - C0).dot(b);
		}

		CCVector3d C = eye - pivot;
		viewMat.applyRotation(C);
		C += pivot;
		if (!params.perspectiveView)
		{
			// orthographic: the depth comes from the focal distance, not from the eye
			C.z = pivot.z + focalDistance;
		}
		return C;
	}

	//! The box of the scene, or the box from -0.5 to 0.5 for an empty scene
	/** The only home of the empty-scene rule (same fallback box as ccGLWindowInterface::computeProjectionMatrix).
	    An invalid box and a valid box of size 0 (e.g. a one-point cloud) are both an empty scene (owner ruling, 2026-11-26).
	**/
	ccBBox SceneBoxOrFallback(const ccBBox& visibleBox)
	{
		if (visibleBox.isValid() && visibleBox.getDiagNormd() > 0.0)
		{
			return visibleBox;
		}
		const CCVector3 minusHalf(-CCCoreLib::PC_ONE / 2, -CCCoreLib::PC_ONE / 2, -CCCoreLib::PC_ONE / 2);
		const CCVector3 plusHalf(CCCoreLib::PC_ONE / 2, CCCoreLib::PC_ONE / 2, CCCoreLib::PC_ONE / 2);
		return ccBBox(minusHalf, plusHalf, true);
	}
} // namespace

CCVector3d ccCameraPose::Eye(const ccViewportParameters& params)
{
	// V maps X to R X + t, so the eye (V E = 0) is -R^T t
	const ccGLMatrixd V = params.computeViewMatrix();
	const CCVector3d  t = V.getTranslationAsVec3D();
	return CCVector3d(-V.getColumnAsVec3D(0).dot(t),
	                  -V.getColumnAsVec3D(1).dot(t),
	                  -V.getColumnAsVec3D(2).dot(t));
}

ccGLMatrixd ccCameraPose::CameraToWorld(const ccViewportParameters& params)
{
	ccGLMatrixd cameraToWorld = TransposedRotation(params.computeViewMatrix());
	cameraToWorld.setTranslation(Eye(params));
	return cameraToWorld;
}

ccCameraPose::OrthoEye ccCameraPose::ReportedOrthoEye(const ccViewportParameters& params, const ccBBox& visibleBox)
{
	const ccBBox box = SceneBoxOrFallback(visibleBox);

	const ccGLMatrixd V        = params.computeViewMatrix();
	const CCVector3&  bbMin    = box.minCorner();
	const CCVector3&  bbMax    = box.maxCorner();
	double            minDepth = 0.0;
	double            maxDepth = 0.0;
	for (unsigned i = 0; i < 8; ++i)
	{
		const CCVector3d corner((i & 1) ? bbMax.x : bbMin.x, (i & 2) ? bbMax.y : bbMin.y, (i & 4) ? bbMax.z : bbMin.z);
		const double     depth = -(V * corner).z; // the camera looks toward -Z
		minDepth               = (i == 0 ? depth : std::min(minDepth, depth));
		maxDepth               = (i == 0 ? depth : std::max(maxDepth, depth));
	}

	const double back = std::max(0.0, 0.1 * box.getDiagNormd() - minDepth);

	OrthoEye result;
	result.eye      = Eye(params) + RotationRow(V, 2) * back;
	result.farDepth = maxDepth + back;
	return result;
}

bool ccCameraPose::IsRigid(const ccGLMatrixd& mat, double tolerance /*=1.0e-6*/)
{
	const double* m = mat.data();
	for (unsigned i = 0; i < 16; ++i)
	{
		if (!std::isfinite(m[i]))
		{
			return false;
		}
	}

	if (std::abs(m[3]) > tolerance || std::abs(m[7]) > tolerance || std::abs(m[11]) > tolerance || std::abs(m[15] - 1.0) > tolerance)
	{
		return false;
	}

	const CCVector3d columns[3] = {mat.getColumnAsVec3D(0), mat.getColumnAsVec3D(1), mat.getColumnAsVec3D(2)};
	for (unsigned i = 0; i < 3; ++i)
	{
		for (unsigned j = i; j < 3; ++j)
		{
			const double expected = (i == j ? 1.0 : 0.0);
			if (std::abs(columns[i].dot(columns[j]) - expected) > tolerance)
			{
				return false;
			}
		}
	}

	const double det = columns[0].dot(columns[1].cross(columns[2]));
	return std::abs(det - 1.0) <= tolerance;
}

bool ccCameraPose::FromCameraToWorld(const ccGLMatrixd&          cameraToWorld,
                                     const ccViewportParameters& params,
                                     const CCVector3d&           pivot,
                                     double                      focalDistance,
                                     CameraWrite&                out)
{
	if (!IsRigid(cameraToWorld))
	{
		return false;
	}

	const ccGLMatrixd viewMat = TransposedRotation(cameraToWorld); // Rn^T
	const CCVector3d  eye     = cameraToWorld.getTranslationAsVec3D();

	out.cameraCenter = CameraCenterFor(viewMat, eye, params, pivot, focalDistance);
	out.viewMat      = viewMat;
	return true;
}

CCVector3d ccCameraPose::CameraCenterForPivot(const ccViewportParameters& params, const CCVector3d& newPivot, double focalDistance)
{
	// CameraCenterFor reads the 3x3 part only
	return CameraCenterFor(params.computeViewMatrix(), Eye(params), params, newPivot, focalDistance);
}
