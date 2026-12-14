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
#include "qCC_db.h"

// Qt
#include <qopengl.h>

class QOpenGLFunctions_2_1;
struct ccGLDrawStats;

//! Reads one depth value of the bound read framebuffer without waiting for the GPU. Generic.
/** start() puts a glReadPixels into a pixel pack buffer (PBO), then one GL query (GL_SAMPLES_PASSED)
    directly after it. poll() tests GL_QUERY_RESULT_AVAILABLE of that query without waiting for it:
    the PBO is read (glGetBufferSubData) only when the GPU has passed the query.
    That read still waits for the GPU work queued after the marker (measured, NVIDIA driver).
    Unchecked caller rule: poll before queuing more draws, e.g. at the start of the next frame,
    before its scene. Then poll() does not make the CPU wait for the frame it just submitted.
    The PBO and the query are private, and poll() is the only code that reads the PBO.

    The caller binds the depth source (read framebuffer); the class binds no FBO.
    Unchecked caller rules for start() (the class reads no GL state to test them):
    - the bound read framebuffer has a depth buffer (else glReadPixels gives GL_INVALID_OPERATION);
    - GL_PACK_ROW_LENGTH, GL_PACK_SKIP_PIXELS and GL_PACK_SKIP_ROWS are 0 (the GL defaults);
    - start() while a request is Pending drops that request and replaces it (no result for it).
    start() and poll() leave the GL_PIXEL_PACK_BUFFER binding at 0.
    The GL objects are created by the first start() and belong to its context.
    releaseGL() deletes them (that context current). The destructor makes no GL call:
    without releaseGL() the objects stay until their context is destroyed.
    All calls on the thread of the context.
**/
class QCC_DB_LIB_API ccGLAsyncDepthRead
{
  public:
	enum class State
	{
		Idle,
		Pending
	};

	ccGLAsyncDepthRead() = default;

	ccGLAsyncDepthRead(const ccGLAsyncDepthRead&)            = delete;
	ccGLAsyncDepthRead& operator=(const ccGLAsyncDepthRead&) = delete;

	//! Starts glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT) into the PBO, then the query
	/** Reads the bound read framebuffer. A pending request is dropped and replaced.
	    Counts stats->pickRequestsStarted on success (stats may be nullptr).
	    \return false when the PBO or the query is not available (no functions, no GL object,
	            or a GL_SAMPLES_PASSED query of the caller is active); then nothing is pending
	**/
	bool start(QOpenGLFunctions_2_1* gl, int x, int y, ccGLDrawStats* stats);

	//! Tests GL_QUERY_RESULT_AVAILABLE without waiting. When ready, reads the PBO, returns true, state Idle.
	/** \return false when nothing is pending or the GPU has not passed the query; 'depth' is then unchanged
	 **/
	bool poll(QOpenGLFunctions_2_1* gl, GLfloat& depth, ccGLDrawStats* stats);

	//! Drops a pending request: state Idle; no GL call
	void cancel();

	//! Deletes the PBO and the query; state Idle. The context of the first start() must be current.
	void releaseGL(QOpenGLFunctions_2_1* gl);

	State state() const;

  private:
	//! Creates the PBO and the query if they do not exist yet. False if one cannot be created.
	bool createGL(QOpenGLFunctions_2_1* gl);

	State  m_state = State::Idle;
	GLuint m_pbo   = 0;
	GLuint m_query = 0;
};
