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
#include <array>
#include <cstdint>
#include <new>
#include <vector>

//! Failed mark of one cache object, and the memory of its warnings
/** Generic (meshes, point clouds): it holds values only. The cache gives it the stamp values to keep.
 **/
class ccGLCacheFailureState
{
  public:
	//! Stamp values (unused entries are 0)
	using Values = std::array<std::uint64_t, 6>;

	//! Sets the mark, with the stamp values seen at the failure
	inline void setMark(const Values& values)
	{
		m_marked     = true;
		m_markValues = values;
	}

	//! Whether the mark is set. A mark whose stored values differ from 'current' is cleared first.
	inline bool isMarked(const Values& current)
	{
		if (m_marked && m_markValues != current)
		{
			m_marked = false;
		}
		return m_marked;
	}

	//! Clears the mark only (the memory of the warnings stays)
	inline void clearMark()
	{
		m_marked = false;
	}

	//! Whether a warning is due for this failure: true once per value of 'values', for each code
	/** One entry is kept per code: two causes that fail in turn do not hide each other.
	 **/
	inline bool warningIsDue(int code, const Values& values)
	{
		for (Warned& warned : m_warned)
		{
			if (warned.code == code)
			{
				if (warned.values == values)
				{
					return false;
				}
				warned.values = values;
				return true;
			}
		}
		try
		{
			m_warned.push_back(Warned{code, values});
		}
		catch (const std::bad_alloc&)
		{
			// not remembered: the warning comes again
		}
		return true;
	}

	//! Clears the mark and the memory of the warnings
	inline void clear()
	{
		m_marked = false;
		m_warned.clear();
	}

  private:
	struct Warned
	{
		int    code;
		Values values;
	};

	bool   m_marked = false;
	Values m_markValues{};
	//! Empty until the first failure
	std::vector<Warned> m_warned;
};
