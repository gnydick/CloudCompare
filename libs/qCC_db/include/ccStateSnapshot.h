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

// System
#include <cstddef>
#include <type_traits>
#include <vector>

//! A copy of the values of a state, to see later whether the state changed
/** A reader adds each value that it depends on, in a fixed order, and keeps the object.
    Later it builds a new object in the same way: the state changed when the two objects differ.
    Use it where the state keeps no change stamp (ccChangeStamp) of its own.

    The copy is the bytes of each value:
    - two 'not a number' values with the same bytes are the same;
    - a pointer is the identity of its object, not the content of the object;
    - the unused bytes between the members of a structure are in the copy. Two objects can differ for a structure
      that was written again with the same member values. The error is on one side only: a change is never missed.
**/
class ccStateSnapshot
{
  public:
	//! Adds the bytes of a value
	template <class T>
	void add(const T& value)
	{
		static_assert(std::is_trivially_copyable<T>::value, "the bytes of this type are not its value");
		const unsigned char* const bytes = reinterpret_cast<const unsigned char*>(&value);
		m_bytes.insert(m_bytes.end(), bytes, bytes + sizeof(T));
	}

	bool operator==(const ccStateSnapshot& other) const
	{
		return m_bytes == other.m_bytes;
	}

	bool operator!=(const ccStateSnapshot& other) const
	{
		return !(*this == other);
	}

  private:
	std::vector<unsigned char> m_bytes;
};
