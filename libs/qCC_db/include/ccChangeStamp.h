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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// Local
#include "qCC_db.h"

// System
#include <atomic>
#include <cstdint>

//! Next value of the one process-wide sequence. Never 0. Defined in ccChangeStamp.cpp only.
/** The counter is not in this header: inline code is compiled into each library
    that includes it, and each library would then count on its own.
**/
QCC_DB_LIB_API std::uint64_t ccNextChangeStampValue() noexcept;

//! Change stamp of one data source
/** The value comes from one sequence for the whole process, so two stamps
    never hold equal values. A reader stores the value it saw; the source has
    changed when the current value differs from the stored one.

    A writer calls touch() after its last data write. The reader calls current()
    before it reads the data.

    The members are private and every constructor takes a value from the
    sequence: no code can give a stamp a chosen value, or the value of another stamp.
**/
class ccChangeStamp
{
  public:
	//! Default constructor (takes a new value)
	ccChangeStamp() noexcept
	    : m_dirty(false)
	    , m_value(ccNextChangeStampValue())
	{
	}

	//! Copy constructor (takes a new value: the copy is another source)
	ccChangeStamp(const ccChangeStamp&) noexcept
	    : ccChangeStamp()
	{
	}

	//! Move constructor (takes a new value)
	ccChangeStamp(ccChangeStamp&&) noexcept
	    : ccChangeStamp()
	{
	}

	//! Copy assignment (the target takes a new value: its content has changed)
	ccChangeStamp& operator=(const ccChangeStamp&) noexcept
	{
		renew();
		return *this;
	}

	//! Move assignment (the target takes a new value: its content has changed)
	ccChangeStamp& operator=(ccChangeStamp&&) noexcept
	{
		renew();
		return *this;
	}

	//! Notifies that the source has changed (any thread)
	/** Always stores. A 'test, then set' form can drop a notice.
	 **/
	inline void touch() noexcept
	{
		m_dirty.store(true, std::memory_order_release);
	}

	//! Returns the current value (GUI thread only)
	/** Converts a pending touch into the next sequence value.
	    The single reader is checked by an assertion in debug builds only,
	    and only when a QCoreApplication exists. A release build does not check it.
	**/
	QCC_DB_LIB_API std::uint64_t current();

  private:
	//! Takes a new value now (assignment only)
	/** The touch covers a reader that is inside current() on another thread:
	    its own store can land after this one.
	**/
	void renew() noexcept
	{
		m_value.store(ccNextChangeStampValue(), std::memory_order_release);
		touch();
	}

	//! Set by touch(), cleared by current()
	std::atomic<bool> m_dirty;
	//! Last value taken from the sequence
	std::atomic<std::uint64_t> m_value;
};
