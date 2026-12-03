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
#include "ccIncludeGL.h"
#include "qCC_db.h"

// System
#include <optional>

class QOpenGLContext;

//! The two GL functions of an instanced draw, of one context. Generic: it knows nothing about octrees.
/** An OpenGL 2.1 context has them only through extensions (GL_ARB_draw_instanced and GL_ARB_instanced_arrays), or as
    core functions from version 3.3. The functions are not in QOpenGLFunctions_2_1.
    The only way to get an object is For(): an object always holds both functions, so a caller cannot call a missing one.
    Use an object only while the context it was made for is current, and do not keep it across frames.
**/
class QCC_DB_LIB_API ccGLInstancing
{
  public:
	//! The instancing functions of 'context' (it must be current), or nothing when the context has none
	/** Nothing also for a null context, and while TestHooks::forceUnsupported is set. **/
	static std::optional<ccGLInstancing> For(QOpenGLContext* context);

	//! glDrawArraysInstanced
	void drawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instanceCount) const
	{
		m_drawArraysInstanced(mode, first, count, instanceCount);
	}

	//! glVertexAttribDivisor
	void vertexAttribDivisor(GLuint index, GLuint divisor) const
	{
		m_vertexAttribDivisor(index, divisor);
	}

	//! Failure injection for the tests (GL thread only)
	struct QCC_DB_LIB_API TestHooks
	{
		//! While set, For() gives nothing (as a context with no instancing)
		static bool forceUnsupported;
	};

  private:
#ifdef Q_OS_WIN
#define CC_GL_INSTANCING_CALL __stdcall
#else
#define CC_GL_INSTANCING_CALL
#endif
	using DrawArraysInstancedFn = void(CC_GL_INSTANCING_CALL*)(GLenum, GLint, GLsizei, GLsizei);
	using VertexAttribDivisorFn = void(CC_GL_INSTANCING_CALL*)(GLuint, GLuint);
#undef CC_GL_INSTANCING_CALL

	ccGLInstancing(DrawArraysInstancedFn draw, VertexAttribDivisorFn divisor)
	    : m_drawArraysInstanced(draw)
	    , m_vertexAttribDivisor(divisor)
	{
	}

	DrawArraysInstancedFn m_drawArraysInstanced;
	VertexAttribDivisorFn m_vertexAttribDivisor;
};
