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
#include "ccGLAsyncDepthRead.h"
#include "ccGenericGLDisplay.h"

//! Reads the 3D point under one pixel without waiting for the GPU. Generic.
/** A ccGLAsyncDepthRead of the pixel, plus the camera of the frame that it reads.
    poll() unprojects the depth with the camera given to start(), never with another one:
    the camera and the pixel are private, and start() is the only code that sets them.
    The caller rules of ccGLAsyncDepthRead apply (read framebuffer, poll before the next scene,
    GL objects, thread).
**/
class QCC_DB_LIB_API ccGLAsyncPointRead
{
  public:
	//! Result of a poll
	enum class PollResult
	{
		NotPending, //!< no request is pending
		NotReady,   //!< the GPU has not passed the request yet; it is still pending
		NoPoint,    //!< the request is done: no geometry at the pixel (depth 1.0), or no unprojection
		Point       //!< the request is done: 'point' is the 3D point at the pixel
	};

	ccGLAsyncPointRead() = default;

	ccGLAsyncPointRead(const ccGLAsyncPointRead&)            = delete;
	ccGLAsyncPointRead& operator=(const ccGLAsyncPointRead&) = delete;

	//! Starts the read of the GL pixel (x, y) (origin: lower left) of the bound read framebuffer
	/** 'camera' is the camera of the frame in that framebuffer. A pending request is dropped and replaced.
	    \return false when ccGLAsyncDepthRead::start fails; then nothing is pending
	**/
	bool start(QOpenGLFunctions_2_1* gl, int x, int y, const ccGLCameraParameters& camera, ccGLDrawStats* stats);

	//! Tests the pending request without waiting (see PollResult). 'point' changes only with PollResult::Point.
	PollResult poll(QOpenGLFunctions_2_1* gl, CCVector3d& point, ccGLDrawStats* stats);

	//! Drops a pending request; no GL call
	void cancel();

	//! Deletes the GL objects (see ccGLAsyncDepthRead::releaseGL)
	void releaseGL(QOpenGLFunctions_2_1* gl);

	//! Whether a request is pending
	bool pending() const;

  private:
	ccGLAsyncDepthRead   m_read;
	ccGLCameraParameters m_camera;
	int                  m_x = 0;
	int                  m_y = 0;
};
