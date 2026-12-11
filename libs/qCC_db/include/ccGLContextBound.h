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
#include <QMetaObject>
#include <QObject>
#include <QOpenGLContext>
#include <QPointer>

// System
#include <optional>
#include <utility>

//! A value that belongs to one OpenGL context: the names of GL objects made in it. Generic.
/** A GL object name means nothing in another context, and nothing after the end of its context (#81).
    The value is private. The three functions that give it test the current context of the calling thread first:
    they give the value only while the context that made it is that current context.
    The end of that context (QOpenGLContext::aboutToBeDestroyed) drops the value, with no GL call:
    GL deletes the objects with their context. Objects that a share group holds (buffers, textures) stay in GL
    until the group ends; the owner of the value deletes them before the context ends to prevent that (takeCurrent).
    A value of a live context is never replaced from another context: its GL objects would stay with no owner.
    Unchecked caller rules:
    - every call is on the thread of the context, and the context ends on that thread;
    - the GL functions that the caller uses with the value are those of the current context.
**/
template <class Value>
class ccGLContextBound
{
  public:
	ccGLContextBound() = default;

	~ccGLContextBound()
	{
		unbind();
	}

	// no copy and no move: the connection to the end of the context holds the address of the object
	ccGLContextBound(const ccGLContextBound&)            = delete;
	ccGLContextBound& operator=(const ccGLContextBound&) = delete;

	//! Whether a value is held: its context is alive (it is the current one or not)
	bool bound() const
	{
		return m_value.has_value() && !m_context.isNull();
	}

	//! The value, when its context is the current context of the calling thread; else nullptr
	Value* current()
	{
		return (bound() && QOpenGLContext::currentContext() == m_context.data()) ? &*m_value : nullptr;
	}

	//! The value of the current context: the held one (current), or a new one when no value is held
	/** \param make makes the value in the current context: a callable with no argument that returns
	        std::optional<Value> (no value: the GL objects could not be made). Called only when no value is held
	        and the calling thread has a current context.
	    \return nullptr with no current context, when 'make' gives no value, or when the held value is of
	            another live context (that value stays)
	**/
	template <class Make>
	Value* currentOrMake(Make&& make)
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		if (!context)
		{
			return nullptr;
		}
		if (bound())
		{
			return current();
		}

		unbind();
		std::optional<Value> value = std::forward<Make>(make)();
		if (!value)
		{
			return nullptr;
		}
		m_value   = std::move(value);
		m_context = context;
		// direct call, on the thread that ends the context
		m_contextEnd = QObject::connect(context, &QOpenGLContext::aboutToBeDestroyed, [this]()
		                                { unbind(); });
		return &*m_value;
	}

	//! Takes the value out, when its context is the current context of the calling thread (the caller deletes its GL objects)
	/** \return no value when none is held, or when the held one is of another context (it stays)
	 **/
	std::optional<Value> takeCurrent()
	{
		if (!current())
		{
			return std::nullopt;
		}
		std::optional<Value> value = std::move(m_value);
		unbind();
		return value;
	}

  private:
	//! Drops the value and the link to its context; no GL call
	void unbind()
	{
		QObject::disconnect(m_contextEnd);
		m_contextEnd = QMetaObject::Connection();
		m_value.reset();
		m_context.clear();
	}

	std::optional<Value>     m_value;
	QPointer<QOpenGLContext> m_context;
	QMetaObject::Connection  m_contextEnd;
};
