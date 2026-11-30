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

// System
#include <new>

//! A table made from sources, and the key (the values) it was made for
/** The one place that compares the key, makes the table again and drops it on std::bad_alloc.
    T: the table (default-constructible, move-assignable). Key: compared with ==.
    A default-constructed object holds no table.
**/
template <class T, class Key>
class ccKeyedTable
{
  public:
	using KeyType = Key;

	//! The table for 'k': the stored one when it was made for 'k', else make(table) first
	/** make: void(T&). The old table is dropped before the make: when make throws std::bad_alloc,
	    no table is stored and the result is null. The result is valid until the next call of get or the next assignment.
	**/
	template <class Make>
	const T* get(const Key& k, const Make& make)
	{
		if (m_valid && m_key == k)
		{
			return &m_value;
		}
		m_valid = false;
		try
		{
			make(m_value);
		}
		catch (const std::bad_alloc&)
		{
			m_value = T();
			return nullptr;
		}
		m_key   = k;
		m_valid = true;
		return &m_value;
	}

  private:
	bool m_valid = false;
	Key  m_key{};
	T    m_value;
};
