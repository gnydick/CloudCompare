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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

// qCC_db
#include <ccBBox.h>
#include <ccGLMatrix.h>
#include <ccViewportParameters.h>

// qCC_glWindow
#include <ccViewVolume.h>

// CCCoreLib
#include <CCGeom.h>

//! The view calls that the session core uses. One object lives for one call.
/** The session core gets a new object from the resolver or the view finder for each call, and keeps none.
    The product object wraps one ccGLWindowInterface (Task 11). The tests use a fake view.
**/
class cc3DMouseView
{
  public:
	virtual ~cc3DMouseView() = default;

	virtual int                         uniqueID() const           = 0;
	virtual bool                        usable() const             = 0; // widget visible and enabled
	virtual const ccViewportParameters& viewportParameters() const = 0;
	//! \return false when the view has no volume (e.g. a zero-width or zero-height view)
	virtual bool   viewVolume(ccViewVolume& volume) = 0;
	virtual double heightOverWidth() const          = 0;
	virtual double scaleX() const                   = 0;
	virtual double scaleY() const                   = 0;
	virtual bool   bubbleViewMode() const           = 0;
	virtual bool   rotationAxisLocked() const       = 0;
	//! The axis that setLockedRotationAngles rebuilds the view with (ccGLWindowInterface::getDefaultVertDir)
	virtual CCVector3d lockedRotationAxis() const = 0;
	virtual ccBBox     visibleObjectsBox() const  = 0;
	virtual bool       hitTest(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit) = 0;
	virtual bool       cursorOnNearPlane(CCVector3d& P)                                                                                        = 0;
	virtual void       setPivotPoint(const CCVector3d& P)                                                                                      = 0; // setPivotPoint(P, false, false)
	virtual void       setBaseViewMat(const ccGLMatrixd& mat)                                                                                  = 0;
	virtual void       setLockedRotationAngles(double vertAngle_rad, double orthoAngle_rad)                                                    = 0;
	virtual void       setCameraPos(const CCVector3d& C)                                                                                       = 0;
	virtual void       setFocalDistance(double f)                                                                                              = 0;
	virtual void       setFov(float fov_deg)                                                                                                   = 0;
	virtual void       beginMotion()                                                                                                           = 0; // start helper
	virtual void       markMotionFrame()                                                                                                       = 0; // set3DMouseActive(true), redraw(false, true)
	virtual void       endMotion()                                                                                                             = 0; // release helper
	virtual void       showPivotSymbol(bool state)                                                                                             = 0;
	virtual void       redraw()                                                                                                                = 0;
};
