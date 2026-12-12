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

// Qt
#include <QOpenGLFunctions_2_1>

// System
#include <optional>
#include <utility>

//! The name of one GL display list, and its one release. Generic.
/** The name is private: no caller can delete the list and keep its name, or drop the name and keep the list in GL,
    but through free(). The class has no destructor of its own: it makes no GL call at the end of its owner (the
    owner frees the list while its context is current).
    Unchecked caller rule: the GL functions of each call are those of the context that made the list, or of one of
    its share group.
**/
class ccGLDisplayListName
{
  public:
	ccGLDisplayListName() = default;

	// no copy: one owner per GL list
	ccGLDisplayListName(const ccGLDisplayListName&)            = delete;
	ccGLDisplayListName& operator=(const ccGLDisplayListName&) = delete;

	//! Whether a list is held
	bool exists() const
	{
		return m_name != 0;
	}

	//! Deletes the list in the current context, and holds no list after the call
	/** \param gl the functions of the current context; nullptr with no current context: GL keeps the list, and
	        its name is dropped (nothing can delete a list with no context)
	**/
	void free(QOpenGLFunctions_2_1* gl)
	{
		if (gl && gl->glIsList(m_name))
		{
			gl->glDeleteLists(m_name, 1);
		}
		m_name = 0;
	}

  private:
	template <class Key>
	friend class ccGLDisplayList;

	GLuint m_name = 0;
};

//! A GL display list with the key of the picture that it holds. Generic.
/** The one way to the picture of the list is call(): it compiles the list first when the list is not the picture
    of the asked key. So no caller replays a list that was freed, or the list of another key.
    \tparam Key what the list is the picture of (compared with ==)
**/
template <class Key>
class ccGLDisplayList : public ccGLDisplayListName
{
  public:
	//! Replays the list; compiles it first when no list is held or when its key is not 'key'
	/** \param key the key of the picture of now (no value: the list is compiled at each call)
	    \param compile sends the picture with GL calls (into the list that is compiled): a callable with no
	        argument that returns a number of its choice (its draw calls)
	    \return the number that 'compile' returned for the list that is replayed
	**/
	template <class Compile>
	unsigned call(QOpenGLFunctions_2_1* gl, const std::optional<Key>& key, Compile&& compile)
	{
		if (!exists() || !key || !m_key || !(*m_key == *key))
		{
			if (m_name == 0)
			{
				m_name = gl->glGenLists(1);
			}
			gl->glNewList(m_name, GL_COMPILE);
			m_compiled = std::forward<Compile>(compile)();
			gl->glEndList();
			m_key = key;
			++m_buildCount;
		}

		gl->glCallList(m_name);
		return m_compiled;
	}

	//! Number of compilations, since the creation of this object
	unsigned buildCount() const
	{
		return m_buildCount;
	}

  private:
	//! The key of the last compilation (read only while a list is held)
	std::optional<Key> m_key;
	//! What 'compile' returned at the last compilation
	unsigned m_compiled   = 0;
	unsigned m_buildCount = 0;
};

//! What a draw that takes the place of a display list does with the list. Generic.
/** A draw path that can show the picture of a display list with no list (GPU buffers) takes one of these as an
    argument, and calls drawn() when its draw calls are made. So the takeover and the release of the list are one
    step: the caller of such a draw cannot leave the list out, it names the list or says that none goes.
**/
class ccGLDisplayListTakeover
{
  public:
	//! The draw shows the picture that 'list' holds: the list is freed when the draw is made
	static ccGLDisplayListTakeover Of(ccGLDisplayListName& list)
	{
		return ccGLDisplayListTakeover(&list);
	}
	//! The draw is not the picture of a display list (an entity picking draw): no list is freed
	static ccGLDisplayListTakeover OfNoList()
	{
		return ccGLDisplayListTakeover(nullptr);
	}

	//! The draw calls of the new path were made, in the current context of 'gl'
	void drawn(QOpenGLFunctions_2_1* gl) const
	{
		if (m_list)
		{
			m_list->free(gl);
		}
	}

  private:
	explicit ccGLDisplayListTakeover(ccGLDisplayListName* list)
	    : m_list(list)
	{
	}

	ccGLDisplayListName* m_list;
};
