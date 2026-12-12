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

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLCacheList.h>

// System
#include <algorithm>
#include <cstddef>

//! Store classes of the tests (#273): a GL buffer is built only by a store of the list of the GPU stores
/** A test that needs a buffer slot alone takes a SlotOfTests. A test of the list takes a StoreOfTests. **/
namespace StoresOfTests
{
	//! What a store of the tests saw of the list at its construction and at its end
	struct ListSeenByStore
	{
		std::size_t countInConstructor = 0;
		std::size_t countInDestructor  = 0;
	};

	//! A store class of the tests: it holds 'bytes' until a release, which leaves 'keptBytes'; it counts its releases
	/** 'SeatType' is ccGLCacheList::Seat, or the seat of a look-alike of ccGLCacheList::Listed. **/
	template <class SeatType>
	class StoreOfTests
	{
	  public:
		StoreOfTests(SeatType, ccGLCacheList::Owner owner, std::size_t heldBytes, std::size_t keptBytes = 0, ListSeenByStore* seen = nullptr)
		    : bytes(heldBytes)
		    , m_owner(owner)
		    , m_keptBytes(keptBytes)
		    , m_seen(seen)
		{
			if (m_seen)
			{
				m_seen->countInConstructor = ccGLCacheList::Count();
			}
		}
		virtual ~StoreOfTests()
		{
			if (m_seen)
			{
				m_seen->countInDestructor = ccGLCacheList::Count();
			}
		}

		int         releases = 0;
		std::size_t bytes;

		// public here, so a look-alike of Listed can call them (a store class of the product keeps them protected)
		void releaseListed()
		{
			++releases;
			bytes = (std::min)(bytes, m_keptBytes);
		}
		std::size_t listedBytes() const
		{
			return bytes;
		}
		ccGLCacheList::Owner listedOwner() const
		{
			return m_owner;
		}

	  private:
		const ccGLCacheList::Owner m_owner;
		const std::size_t          m_keptBytes;
		ListSeenByStore* const     m_seen;
	};

	//! A store class with one buffer slot of the class 'Slot' (ccGLBufferSlot, ccGLSplitDrawBufferSlot)
	template <class Slot>
	class OneSlotStore
	{
	  public:
		explicit OneSlotStore(ccGLCacheList::Seat seat)
		    : slot(seat)
		{
		}
		virtual ~OneSlotStore() = default;

		Slot slot;

	  protected:
		void releaseListed()
		{
			slot.release();
		}
		std::size_t listedBytes() const
		{
			return slot.byteCount();
		}
		ccGLCacheList::Owner listedOwner() const
		{
			return ccGLCacheList::Owner();
		}
	};

	//! One buffer slot for a test, in the list as every slot is: 'holder.slot' is the slot
	template <class Slot = ccGLBufferSlot>
	using SlotOfTests = ccGLCacheList::Listed<OneSlotStore<Slot>>;
} // namespace StoresOfTests
