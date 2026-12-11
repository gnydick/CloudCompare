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

#include "../include/ccGLAsyncDepthRead.h"

// Local
#include "../include/ccGLDrawStats.h"

// Qt
#include <QOpenGLFunctions_2_1>

// System
#include <optional>

ccGLAsyncDepthRead::Objects* ccGLAsyncDepthRead::objectsOfCurrentContext(QOpenGLFunctions_2_1* gl)
{
	auto make = [gl]() -> std::optional<Objects>
	{
		Objects objects;
		gl->glGenBuffers(1, &objects.pbo);
		if (objects.pbo == 0)
		{
			return std::nullopt;
		}
		gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, objects.pbo);
		gl->glBufferData(GL_PIXEL_PACK_BUFFER, sizeof(GLfloat), nullptr, GL_STREAM_READ);
		gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
		gl->glGenQueries(1, &objects.query);
		if (objects.query == 0)
		{
			gl->glDeleteBuffers(1, &objects.pbo);
			return std::nullopt;
		}
		return objects;
	};
	return m_objects.currentOrMake(make);
}

bool ccGLAsyncDepthRead::start(QOpenGLFunctions_2_1* gl, int x, int y, ccGLDrawStats* stats)
{
	m_requested = false;
	if (!gl)
	{
		return false;
	}
	const Objects* objects = objectsOfCurrentContext(gl);
	if (!objects)
	{
		return false;
	}

	// a query of the caller on the same target: beginning ours would fail, and our end would end theirs
	GLint activeQuery = 0;
	gl->glGetQueryiv(GL_SAMPLES_PASSED, GL_CURRENT_QUERY, &activeQuery);
	if (activeQuery != 0)
	{
		return false;
	}

	gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, objects->pbo);
	gl->glReadPixels(x, y, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
	gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

	// the marker: the GPU makes its result available only after it has passed the read above
	gl->glBeginQuery(GL_SAMPLES_PASSED, objects->query);
	gl->glEndQuery(GL_SAMPLES_PASSED);
	// sends the commands to the GPU (does not wait), so the marker is passed even if no other command follows
	gl->glFlush();

	m_requested = true;
	if (stats)
	{
		++stats->pickRequestsStarted;
	}
	return true;
}

bool ccGLAsyncDepthRead::poll(QOpenGLFunctions_2_1* gl, GLfloat& depth, ccGLDrawStats* stats)
{
	Q_UNUSED(stats);
	// no pickReadsNotReady count: the PBO is read only below the availability test, so a read before it cannot happen
	if (!gl || state() != State::Pending)
	{
		return false;
	}
	// the request of another context: only that context can test it
	const Objects* objects = m_objects.current();
	if (!objects)
	{
		return false;
	}

	GLuint available = GL_FALSE;
	gl->glGetQueryObjectuiv(objects->query, GL_QUERY_RESULT_AVAILABLE, &available);
	if (available == GL_FALSE)
	{
		return false;
	}
	m_requested = false;

	// the query proved that the GPU wrote the PBO. The read can still wait for draws queued after the marker,
	// so the caller polls before it queues the next frame (measured: TestGLAsyncDepthRead)
	gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, objects->pbo);
	gl->glGetBufferSubData(GL_PIXEL_PACK_BUFFER, 0, sizeof(GLfloat), &depth);
	gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
	return true;
}

void ccGLAsyncDepthRead::cancel()
{
	m_requested = false;
}

void ccGLAsyncDepthRead::releaseGL(QOpenGLFunctions_2_1* gl)
{
	m_requested = false;
	if (!gl)
	{
		return;
	}
	// the objects of another context stay: their names are not names of the current one
	if (const std::optional<Objects> objects = m_objects.takeCurrent())
	{
		gl->glDeleteBuffers(1, &objects->pbo);
		gl->glDeleteQueries(1, &objects->query);
	}
}

ccGLAsyncDepthRead::State ccGLAsyncDepthRead::state() const
{
	// the end of the context of the objects ends the request with them
	return (m_requested && m_objects.bound()) ? State::Pending : State::Idle;
}
