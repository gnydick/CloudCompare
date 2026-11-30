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

	//! The stored table when it was made for 'k', else null (never makes one)
	const T* find(const Key& k) const
	{
		return (m_valid && m_key == k) ? &m_value : nullptr;
	}

  private:
	bool m_valid = false;
	Key  m_key{};
	T    m_value;
};

//! A ccKeyedTable that is made again only for a settled key: the key of the request before, or the key of the first request
/** For a table whose sources can change at each request (each frame), when a request may go without it: while the key
    changes at each request, no table is made, and each request gets null. The request after the first one with an
    unchanged key makes it (one make per settled key). A table made for 'k' is given for 'k' at every request.
    A default-constructed object holds no table and has had no request.
**/
template <class T, class Key>
class ccSettledKeyedTable
{
  public:
	using KeyType = Key;

	//! The table for 'k': the stored one when it was made for 'k'; else made first when 'k' is settled; else null
	/** make: void(T&), as ccKeyedTable::get (std::bad_alloc: null, no table). Each call is a request.
	    The result is valid until the next call of get or the next assignment.
	**/
	template <class Make>
	const T* get(const Key& k, const Make& make)
	{
		const bool settled = !m_asked || m_lastAsked == k;
		m_asked            = true;
		m_lastAsked        = k;
		if (const T* stored = m_table.find(k))
		{
			return stored;
		}
		return settled ? m_table.get(k, make) : nullptr;
	}

  private:
	ccKeyedTable<T, Key> m_table;
	bool                 m_asked = false; //!< whether a request came
	Key                  m_lastAsked{};   //!< the key of the last request
};
