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
#include "ccGLContextBound.h"

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QOpenGLVersionFunctionsFactory>

// System
#include <optional>
#include <utility>

//! A GL display list that belongs to one OpenGL context. Generic.
/** The name of the list is private, in a ccGLContextBound: the class reads it only while the context that made the
    list is the current context of the calling thread, and the end of that context drops it (#276). The class takes
    the GL functions from the current context itself. So no caller can replay or delete the list in a context that
    does not own it: there, its number means nothing, or it is the name of a list of another owner.
    The one way to the picture of the list is call(). The owner of the list draws in one context (a 3D view draws in
    its own): the lists of a share group are shared, but a second context of the group gets the picture with no list.
    The destructor deletes the list when its context is the current one. Else the list stays in GL until its context
    ends, or until its share group ends when the context shares its lists.
    Unchecked caller rule (as ccGLContextBound): every call is on the thread of the context, and the context ends
    on that thread.
**/
class ccGLContextDisplayList
{
  public:
	//! What a call did
	enum class Draw
	{
		NoContext, //!< nothing: the calling thread has no current context with the OpenGL 2.1 functions
		Replayed,  //!< the list was replayed
		Compiled,  //!< the list was compiled in the current context, then replayed
		Direct     //!< the picture was sent with no list: the list is of another live context, or GL gave no list name
	};

	ccGLContextDisplayList() = default;

	~ccGLContextDisplayList()
	{
		free();
	}

	// no copy and no move: one owner per GL list (and the holder of the name cannot move)
	ccGLContextDisplayList(const ccGLContextDisplayList&)            = delete;
	ccGLContextDisplayList& operator=(const ccGLContextDisplayList&) = delete;

	//! Sends the picture of the list in the current context of the calling thread
	/** It replays the list of that context, and compiles it first when no list is held. A list of another live
	    context is never replayed here, and never replaced: 'compile' then sends the picture with no list.
	    \param compile sends the picture with GL calls of the current context: a callable with no argument
	**/
	template <class Compile>
	Draw call(Compile&& compile)
	{
		QOpenGLFunctions_2_1* gl = CurrentFunctions();
		if (!gl)
		{
			return Draw::NoContext;
		}

		if (m_freed)
		{
			// a list that free() could not delete: it is deleted now if its context is the current one
			if (std::optional<Name> old = m_list.takeCurrent())
			{
				gl->glDeleteLists(old->id, 1);
			}
			m_freed = m_list.bound();
		}

		bool  compiled = false;
		Name* list     = nullptr;
		if (!m_freed)
		{
			list = m_list.currentOrMake([&]() -> std::optional<Name>
			                            {
				                            const GLuint id = gl->glGenLists(1);
				                            if (id == 0)
				                            {
					                            return std::nullopt;
				                            }
				                            gl->glNewList(id, GL_COMPILE);
				                            compile();
				                            gl->glEndList();
				                            compiled = true;
				                            return Name{id}; });
		}
		if (!list)
		{
			compile();
			return Draw::Direct;
		}

		gl->glCallList(list->id);
		return compiled ? Draw::Compiled : Draw::Replayed;
	}

	//! Releases the list: no later call replays it
	/** The list is deleted now when its context is the current context of the calling thread. Else GL keeps it for
	    now (nothing can delete a list from another context), and the next call in its context deletes it and
	    compiles a new one.
	**/
	void free()
	{
		if (std::optional<Name> list = m_list.takeCurrent())
		{
			if (QOpenGLFunctions_2_1* gl = CurrentFunctions())
			{
				gl->glDeleteLists(list->id, 1);
			}
		}
		m_freed = m_list.bound();
	}

  private:
	//! The name of a GL display list
	struct Name
	{
		GLuint id = 0;
	};

	//! The OpenGL 2.1 functions of the current context of the calling thread (nullptr with no such context)
	static QOpenGLFunctions_2_1* CurrentFunctions()
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		return context ? QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_1>(context) : nullptr;
	}

	//! The list, with the context that made it
	ccGLContextBound<Name> m_list;
	//! free() was called while the held list was of a context that was not the current one: the list is not replayed any more
	bool m_freed = false;
};
