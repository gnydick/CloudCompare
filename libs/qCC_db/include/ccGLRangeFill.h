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
#include <functional>
#include <type_traits>
#include <utility>

//! One unit of a fill by ranges (#305): E entries of a GL buffer, each V values of T
/** An entry is what the buffer counts (a vertex, a color, one index); a unit is what one call of a fill writes at a time,
    e.g. a triangle of an expanded set: 3 entries. The values are one array: the unit has no padding.
**/
template <class T, std::size_t V, std::size_t E = 1>
struct ccGLUnit
{
	static_assert(std::is_arithmetic_v<T>, "a GL buffer holds numbers");
	static_assert(V > 0 && E > 0, "a unit holds one value at least");

	//! Values of one entry
	static constexpr std::size_t ValuesPerEntry = V;
	//! Entries of the GL buffer in one unit
	static constexpr std::size_t Entries = E;

	//! The entries, one after the other
	T values[V * E];
};

//! A fill of a GL buffer by ranges of units: fill(dst, first, count) writes the units [first, first + count) at dst
/** Of<Unit>(fn) is the one way to a fill. fn takes a Unit*: the unit size of the fill is sizeof(Unit), the size of what
    fn writes. A writer of another type (a value of the unit, void*, bytes) does not compile: the unit size cannot
    disagree with the writes. Unit is a ccGLUnit, which also gives the entries per unit.
    ccGLBufferSlot::rebuild fills a buffer below 2^32 bytes in one range (the mapping), and a larger buffer range by range
    through one small piece of RAM. The function runs on the calling thread and must not call GL.
**/
class ccGLRangeFill
{
	template <class Unit>
	struct IsUnit : std::false_type
	{
	};
	template <class T, std::size_t V, std::size_t E>
	struct IsUnit<ccGLUnit<T, V, E>> : std::true_type
	{
	};

  public:
	//! The fill whose units are Unit: fn(Unit* dst, std::size_t first, std::size_t count) writes count units at dst
	/** Only for a ccGLUnit, and only for an fn that takes a Unit* and no other pointer type (so not void*).
	    The condition is in the return type: no explicit template argument can skip it.
	**/
	template <class Unit, class Fn>
	static std::enable_if_t<IsUnit<Unit>::value && std::is_invocable_v<Fn&, Unit*, std::size_t, std::size_t>
	                            && !std::is_invocable_v<Fn&, void*, std::size_t, std::size_t>,
	                        ccGLRangeFill>
	Of(Fn fn)
	{
		static_assert(sizeof(Unit) == sizeof(Unit::values), "the unit is its values, with no padding");
		static_assert(sizeof(Unit) % Unit::Entries == 0, "an entry is a whole number of bytes");
		return ccGLRangeFill(sizeof(Unit),
		                     Unit::Entries,
		                     [fn = std::move(fn)](void* dst, std::size_t first, std::size_t count) { fn(static_cast<Unit*>(dst), first, count); });
	}

	//! Bytes of one unit: sizeof(Unit)
	std::size_t unitBytes() const
	{
		return m_unitBytes;
	}

	//! Entries of the GL buffer in one unit
	std::size_t entriesPerUnit() const
	{
		return m_entriesPerUnit;
	}

	//! Bytes of one entry of the GL buffer
	std::size_t bytesPerEntry() const
	{
		return m_unitBytes / m_entriesPerUnit;
	}

	//! Writes the units [first, first + count) at dst, which holds count * unitBytes() bytes
	void operator()(void* dst, std::size_t first, std::size_t count) const
	{
		m_fn(dst, first, count);
	}

  private:
	using Erased = std::function<void(void* dst, std::size_t first, std::size_t count)>;

	ccGLRangeFill(std::size_t unitBytes, std::size_t entriesPerUnit, Erased fn)
	    : m_unitBytes(unitBytes)
	    , m_entriesPerUnit(entriesPerUnit)
	    , m_fn(std::move(fn))
	{
	}

	std::size_t m_unitBytes;
	std::size_t m_entriesPerUnit;
	Erased      m_fn;
};
