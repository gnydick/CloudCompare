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

#include "cc3DMouseGLView.h"

// Local
#include "cc3DMouseViewHelpers.h"

// qCC_glWindow
#include <ccGLWindowInterface.h>

// Qt
#include <QWidget>

cc3DMouseGLView::cc3DMouseGLView(ccGLWindowInterface* win)
    : m_win(win)
{
}

int cc3DMouseGLView::uniqueID() const
{
	return m_win->getUniqueID();
}

bool cc3DMouseGLView::usable() const
{
	const QWidget* widget = m_win->asWidget();
	return widget != nullptr && widget->isVisible() && widget->isEnabled();
}

const ccViewportParameters& cc3DMouseGLView::viewportParameters() const
{
	return m_win->getViewportParameters();
}

bool cc3DMouseGLView::viewVolume(ccViewVolume& volume)
{
	return m_win->getViewVolume(volume);
}

double cc3DMouseGLView::heightOverWidth() const
{
	// the aspect ratio of the projection (ccGLWindowInterface.cpp:1649); 0 for a view of width 0 (no division)
	const int width = m_win->glWidth();
	return width > 0 ? static_cast<double>(m_win->glHeight()) / width : 0.0;
}

double cc3DMouseGLView::scaleX() const
{
	// the model-view scale matrix that getViewVolume divides by
	return m_win->computeModelViewScaleMatrix().data()[0];
}

double cc3DMouseGLView::scaleY() const
{
	return m_win->computeModelViewScaleMatrix().data()[5];
}

bool cc3DMouseGLView::bubbleViewMode() const
{
	return m_win->bubbleViewModeEnabled();
}

bool cc3DMouseGLView::rotationAxisLocked() const
{
	return m_win->isRotationAxisLocked();
}

CCVector3d cc3DMouseGLView::lockedRotationAxis() const
{
	// the axis that setLockedRotationAngles rebuilds the view with (ccGLWindowInterface.cpp:3508)
	return m_win->getDefaultVertDir();
}

ccBBox cc3DMouseGLView::visibleObjectsBox() const
{
	ccBBox box;
	m_win->getVisibleObjectsBB(box);
	return box;
}

bool cc3DMouseGLView::hitTest(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit)
{
	return m_win->hitTestPaintedFrame(origin, direction, aperture, selectionBox, hit);
}

bool cc3DMouseGLView::cursorOnNearPlane(CCVector3d& P)
{
	return m_win->getCursorPosOnNearPlane(P);
}

void cc3DMouseGLView::setPivotPoint(const CCVector3d& P)
{
	m_win->setPivotPoint(P, false, false);
}

void cc3DMouseGLView::setBaseViewMat(const ccGLMatrixd& mat)
{
	ccGLMatrixd viewMat = mat; // the window takes a non-const reference
	m_win->setBaseViewMat(viewMat);
}

void cc3DMouseGLView::setLockedRotationAngles(double vertAngle_rad, double orthoAngle_rad)
{
	m_win->setLockedRotationAngles(vertAngle_rad, orthoAngle_rad);
}

void cc3DMouseGLView::setCameraPos(const CCVector3d& C)
{
	m_win->setCameraPos(C);
}

void cc3DMouseGLView::setFocalDistance(double f)
{
	m_win->setFocalDistance(f);
}

void cc3DMouseGLView::setFov(float fov_deg)
{
	m_win->setFov(fov_deg);
}

void cc3DMouseGLView::beginMotion()
{
	cc3DMouseBeginMotion(m_win);
}

void cc3DMouseGLView::markMotionFrame()
{
	// as the HID path (Mouse3DInput.cpp): a mouse press or release clears the flag during a cap move
	m_win->set3DMouseActive(true);
	m_win->redraw(false, true);
}

void cc3DMouseGLView::endMotion()
{
	cc3DMouseEndMotion(m_win);
}

void cc3DMouseGLView::showPivotSymbol(bool state)
{
	m_win->showPivotSymbol(state);
}

void cc3DMouseGLView::redraw()
{
	m_win->redraw();
}
