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

#include "../include/ccGLAsyncPointRead.h"

//! Window depth of a pixel with no geometry (the clear depth)
static constexpr GLfloat EmptyDepth = 1.0f;

bool ccGLAsyncPointRead::start(QOpenGLFunctions_2_1* gl, int x, int y, const ccGLCameraParameters& camera, ccGLDrawStats* stats)
{
	if (!m_read.start(gl, x, y, stats))
	{
		return false;
	}
	m_camera = camera;
	m_x      = x;
	m_y      = y;
	return true;
}

ccGLAsyncPointRead::PollResult ccGLAsyncPointRead::poll(QOpenGLFunctions_2_1* gl, CCVector3d& point, ccGLDrawStats* stats)
{
	if (!pending())
	{
		return PollResult::NotPending;
	}
	GLfloat depth = EmptyDepth;
	if (!m_read.poll(gl, depth, stats))
	{
		return PollResult::NotReady;
	}
	if (depth == EmptyDepth)
	{
		return PollResult::NoPoint;
	}
	CCVector3d P3D;
	if (!m_camera.unproject(CCVector3d(m_x, m_y, depth), P3D))
	{
		return PollResult::NoPoint;
	}
	point = P3D;
	return PollResult::Point;
}

void ccGLAsyncPointRead::cancel()
{
	m_read.cancel();
}

void ccGLAsyncPointRead::releaseGL(QOpenGLFunctions_2_1* gl)
{
	m_read.releaseGL(gl);
}

bool ccGLAsyncPointRead::pending() const
{
	return m_read.state() == ccGLAsyncDepthRead::State::Pending;
}
