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

// Compile probes of the rule of #273: a GL buffer of the fork is built only by a store of the list of the GPU stores
// (ccGLCacheList). A buffer slot (ccGLBufferSlot, ccGLSplitDrawBufferSlot) and a ccGLListedBuffer take a seat
// (ccGLCacheList::Seat), and only ccGLCacheList::Listed makes a seat, for the store that it puts in the list.
// CC_PROBE_CASE chooses one piece of code. No build makes the targets of this file: each test builds its own
// (CheckCompileRefused.cmake). Case 0 must compile, so a refusal of another case comes from its fault only.

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLCacheList.h>

// Local
#include "SlotSeatLookAlike.h"

// Qt
#include <QOpenGLBuffer>

// System
#include <array>
#include <cstddef>

#if CC_PROBE_CASE == 0 || CC_PROBE_CASE == 6 || CC_PROBE_CASE == 7

//! A store class with each kind of GL buffer of the fork
class Store
{
  public:
	explicit Store(ccGLCacheList::Seat seat)
	    : m_slot(seat)
	    , m_splitSlot(seat)
	    , m_slots(ccGLMakeSlots<ccGLBufferSlot, 3>(seat))
	    , m_buffer(seat, QOpenGLBuffer::VertexBuffer)
	{
	}
#if CC_PROBE_CASE != 6
	virtual ~Store() = default;
#endif
	// case 6: no virtual destructor. An owner that holds the store by a pointer to 'Store' would end it with its entry
	// still in the list

  protected:
#if CC_PROBE_CASE != 7
	void releaseListed()
	{
		m_slot.release();
		m_splitSlot.release();
		for (ccGLBufferSlot& slot : m_slots)
		{
			slot.release();
		}
		m_buffer.destroy();
	}
#endif
	// case 7: no release. The "Refresh GPU cache" command would have nothing to call
	std::size_t listedBytes() const
	{
		return m_slot.byteCount();
	}
	ccGLCacheList::Owner listedOwner() const
	{
		return ccGLCacheList::Owner();
	}

  private:
	ccGLBufferSlot                m_slot;
	ccGLSplitDrawBufferSlot       m_splitSlot;
	std::array<ccGLBufferSlot, 3> m_slots;
	ccGLListedBuffer              m_buffer;
};

void Probe()
{
	// in the list for its whole life
	ccGLCacheList::Listed<Store> store;
}

#elif CC_PROBE_CASE == 1

//! The fault of before #273: a class that holds a buffer slot, with no place in the list
class CacheOutsideTheList
{
  public:
	CacheOutsideTheList()
	{
	}

  private:
	ccGLBufferSlot m_slot;
};

void Probe()
{
	CacheOutsideTheList cache;
}

#elif CC_PROBE_CASE == 2

//! As case 1, with the slot class of the cloud cache
class CacheOutsideTheList
{
  public:
	CacheOutsideTheList()
	{
	}

  private:
	ccGLSplitDrawBufferSlot m_slot;
};

void Probe()
{
	CacheOutsideTheList cache;
}

#elif CC_PROBE_CASE == 3

//! As case 1, with the buffer class of the chunk VBOs of a cloud
class VBOOutsideTheList
{
  public:
	VBOOutsideTheList()
	    : m_buffer(QOpenGLBuffer::VertexBuffer)
	{
	}

  private:
	ccGLListedBuffer m_buffer;
};

void Probe()
{
	VBOOutsideTheList vbo;
}

#elif CC_PROBE_CASE == 4

void Probe()
{
	// a seat made by hand: only ccGLCacheList::Listed makes one
	ccGLCacheList::Groups groups;
	ccGLCacheList::Seat   seat(groups);
	ccGLBufferSlot        slot(seat);
}

#elif CC_PROBE_CASE == 5

void Probe()
{
	// a seat made by hand, with braces
	ccGLCacheList::Groups groups;
	ccGLBufferSlot        slot(ccGLCacheList::Seat{groups});
}

#elif CC_PROBE_CASE == 8

//! The control: the class of case 1 with the slot of before #273. The compiler accepts it
class CacheOutsideTheList
{
  public:
	CacheOutsideTheList()
	{
	}

  private:
	SlotOfBefore273 m_slot;
};

void Probe()
{
	CacheOutsideTheList cache;
}

#else
#error "CC_PROBE_CASE is 0 to 8"
#endif
