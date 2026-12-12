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

// The display lists of the current OpenGL context, as GL itself reports them: the tests of the owners of display
// lists read the lists from GL, not from the owner (#272, #276). Qt only: a test of any library can include this file.

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QOpenGLVersionFunctionsFactory>

// System
#include <set>

namespace DisplayListNames
{
	//! Largest name of a display list that the functions of this file read or make
	constexpr GLuint ScanLimit = 4096;

	//! The OpenGL 2.1 functions of the current context (nullptr with no current context)
	inline QOpenGLFunctions_2_1* CurrentGL()
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		return context ? QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_1>(context) : nullptr;
	}

	//! The names of the display lists of the current context (glIsList)
	/** Unchecked here: a list with a name above ScanLimit is not read. **/
	inline std::set<GLuint> Live()
	{
		std::set<GLuint>      names;
		QOpenGLFunctions_2_1* gl = CurrentGL();
		if (gl)
		{
			for (GLuint name = 1; name <= ScanLimit; ++name)
			{
				if (gl->glIsList(name) == GL_TRUE)
				{
					names.insert(name);
				}
			}
		}
		return names;
	}

	//! The names of 'after' that are not in 'before'
	inline std::set<GLuint> Added(const std::set<GLuint>& before, const std::set<GLuint>& after)
	{
		std::set<GLuint> added;
		for (GLuint name : after)
		{
			if (before.count(name) == 0)
			{
				added.insert(name);
			}
		}
		return added;
	}

	//! Makes display lists in the current context until 'name' is the name of a list, each with the commands of 'body'
	/** The route of a test to a list with a given name: GL gives the names (glGenLists), the lowest free ones first.
	    \param body sends the GL commands of each list: a callable that takes the GL functions
	    \return the names of the lists that the call made ('name' is not one of them when it was a list already,
	            or when GL gave no name up to ScanLimit)
	**/
	template <class Body>
	std::set<GLuint> MakeUpTo(GLuint name, Body&& body)
	{
		std::set<GLuint>      made;
		QOpenGLFunctions_2_1* gl = CurrentGL();
		while (gl && gl->glIsList(name) == GL_FALSE)
		{
			const GLuint next = gl->glGenLists(1);
			if (next == 0 || next > ScanLimit)
			{
				break;
			}
			gl->glNewList(next, GL_COMPILE);
			body(gl);
			gl->glEndList();
			made.insert(next);
		}
		return made;
	}

	//! Deletes the lists of 'names' that are lists of the current context
	inline void Delete(const std::set<GLuint>& names)
	{
		QOpenGLFunctions_2_1* gl = CurrentGL();
		for (GLuint name : names)
		{
			if (gl && gl->glIsList(name) == GL_TRUE)
			{
				gl->glDeleteLists(name, 1);
			}
		}
	}
} // namespace DisplayListNames
