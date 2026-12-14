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
#include "qCC_db.h"

// System
#include <cstddef>
#include <cstdint>
#include <functional>

//! The key of one object of the GPU memory residency (#267): what the holders of one object share, and nothing else
/** The residency (ccGLMemoryResidency) keeps its holders by object: the holders of one key stay in VRAM together, are
    shown together and give way together. The key is a type of the residency, not a number of the caller:
      - only the residency makes a key (ccGLMemoryResidency::NewKey), and each key is new. So no key is 0, and no two
        keys are equal;
      - a key has no copy and no move. Its owner (a ccHObject, or a holder with no object) is the only place where it is;
      - a holder joins an object only with the key itself (ccGLMemoryReservation). No number, no unique ID
        (ccObject::getUniqueID) and no name of a key (Id) gives a holder.
    So two objects are one object of the residency only when the code of one takes the key of the other, on purpose
    (a sub-mesh and its mesh; the octree of a cloud and the cloud). The unique ID of an object has no part: several
    objects can have one unique ID (the helpers of the clip box have 0; ccObject::setUniqueID takes any value).
**/
class QCC_DB_LIB_API ccGLResidencyKey
{
  public:
	//! The name of a key: a value to compare, to sort, to hash and to show. It names the object of the key
	/** A name reads and acts on an object that exists (ccGLMemoryResidency::bytesOf, evictOwnerNow...). It makes no key
	    and no holder. Only a key gives its name: no number converts to one.
	**/
	class Id
	{
	  public:
		//! The number of the name, to show or to store in a widget (no function takes it back)
		std::uint64_t value() const
		{
			return m_value;
		}

		friend bool operator==(Id a, Id b)
		{
			return a.m_value == b.m_value;
		}
		friend bool operator!=(Id a, Id b)
		{
			return a.m_value != b.m_value;
		}
		//! The order of the making of the keys: the name of an earlier key is smaller
		friend bool operator<(Id a, Id b)
		{
			return a.m_value < b.m_value;
		}

	  private:
		friend class ccGLResidencyKey;

		explicit Id(std::uint64_t value)
		    : m_value(value)
		{
		}

		std::uint64_t m_value;
	};

	ccGLResidencyKey(const ccGLResidencyKey&)            = delete;
	ccGLResidencyKey& operator=(const ccGLResidencyKey&) = delete;

	//! The name of the key
	Id id() const
	{
		return m_id;
	}

	//! A key is read as its name where a name is asked
	operator Id() const
	{
		return m_id;
	}

  private:
	friend class ccGLMemoryResidency;

	//! Only ccGLMemoryResidency::NewKey calls it, with the next number of its counter (never 0)
	explicit ccGLResidencyKey(std::uint64_t number)
	    : m_id(number)
	{
	}

	const Id m_id;
};

namespace std
{
	template <>
	struct hash<ccGLResidencyKey::Id>
	{
		size_t operator()(ccGLResidencyKey::Id id) const noexcept
		{
			return hash<uint64_t>()(id.value());
		}
	};
} // namespace std
