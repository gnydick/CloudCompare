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

#include "cc3DMouseView.h"

class ccGLWindowInterface;

//! The view interface of the session core over one 3D view, for one call (no SDK)
/** Each function calls one function of the window, or one shared helper of a 3D mouse motion.
    The object keeps the window pointer for its one call only: the session core keeps no view object.
**/
class cc3DMouseGLView final : public cc3DMouseView
{
  public:
	//! win is not null and outlives the object
	explicit cc3DMouseGLView(ccGLWindowInterface* win);

	int                         uniqueID() const override;
	bool                        usable() const override;
	const ccViewportParameters& viewportParameters() const override;
	bool                        viewVolume(ccViewVolume& volume) override;
	double                      heightOverWidth() const override;
	double                      scaleX() const override;
	double                      scaleY() const override;
	bool                        bubbleViewMode() const override;
	bool                        rotationAxisLocked() const override;
	CCVector3d                  lockedRotationAxis() const override;
	ccBBox                      visibleObjectsBox() const override;
	bool                        hitTest(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit) override;
	bool                        cursorOnNearPlane(CCVector3d& P) override;
	void                        setPivotPoint(const CCVector3d& P) override;
	void                        setBaseViewMat(const ccGLMatrixd& mat) override;
	void                        setLockedRotationAngles(double vertAngle_rad, double orthoAngle_rad) override;
	void                        setCameraPos(const CCVector3d& C) override;
	void                        setFocalDistance(double f) override;
	void                        setFov(float fov_deg) override;
	void                        beginMotion() override;
	void                        markMotionFrame() override;
	void                        endMotion() override;
	void                        showPivotSymbol(bool state) override;
	void                        redraw() override;

  private:
	ccGLWindowInterface* const m_win;
};
