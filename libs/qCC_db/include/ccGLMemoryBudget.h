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
#include <cstdint>

class QOpenGLFunctions_2_1;

//! Byte budget for GPU buffers that a cache holds. Generic: it knows nothing about clouds or meshes.
/** A cache calls reserve() before it builds buffers, and release() when it frees them.
    A refused reserve changes nothing.

    All byte counts are 64-bit. reserve() and release() never wrap the counter.
    release() of more than inUse() sets inUse() to 0 (same result in every build profile).

    GUI thread only, like all GL work. The class has no lock.

    A lower limit can leave inUse() above limit(). Every reserve() of more than 0 bytes
    is then refused until the holders release. generation() tells them to look: it grows
    each time the limit falls.
**/
class QCC_DB_LIB_API ccGLMemoryBudget
{
  public:
	//! Limit of a new budget, and the automatic limit when the driver reports no memory size (2 GiB)
	static constexpr std::uint64_t FallbackLimit = 2ull << 30;

	//! Sets the limit. A lower value than the current one increments generation().
	void setLimit(std::uint64_t bytes);

	std::uint64_t limit() const
	{
		return m_limit;
	}

	//! Takes 'bytes' when inUse() + bytes <= limit(). Otherwise it takes nothing.
	/** \return true when the bytes were taken
	**/
	[[nodiscard]] bool reserve(std::uint64_t bytes);

	//! Gives back 'bytes' (at most inUse(); more sets inUse() to 0)
	void release(std::uint64_t bytes);

	std::uint64_t inUse() const
	{
		return m_inUse;
	}

	//! Bytes that reserve() takes now: limit() - inUse(), or 0 when inUse() is at or above limit()
	std::uint64_t room() const
	{
		return (m_inUse < m_limit) ? (m_limit - m_inUse) : 0;
	}

	//! Number of times the limit fell
	std::uint64_t generation() const
	{
		return m_generation;
	}

  private:
	std::uint64_t m_limit      = FallbackLimit;
	std::uint64_t m_inUse      = 0;
	std::uint64_t m_generation = 0;
};

//! The bytes that one holder took from a ccGLMemoryBudget. Generic: it knows nothing about clouds or meshes.
/** The holder changes its bytes only through resize() and renew(); the destructor gives them all back.
    So the bytes taken from the budget by this object are always bytes(), and they go back exactly once.
    It also keeps the budget generation() of its last successful change: generationChanged() tells
    the holder that the limit fell since then.
    The budget must outlive the reservation. GUI thread only, like the budget.
**/
class QCC_DB_LIB_API ccGLMemoryReservation
{
  public:
	//! A reservation of 0 bytes
	explicit ccGLMemoryReservation(ccGLMemoryBudget& budget);
	//! Gives back bytes()
	~ccGLMemoryReservation();

	ccGLMemoryReservation(const ccGLMemoryReservation&)            = delete;
	ccGLMemoryReservation& operator=(const ccGLMemoryReservation&) = delete;

	//! Holds 'bytes': takes the difference from the budget, or gives it back
	/** A growth that the budget refuses changes nothing and returns false. A shrink always succeeds.
	    Each success stores the budget generation.
	**/
	[[nodiscard]] bool resize(std::uint64_t bytes);

	//! Gives back every byte, then takes the same count again (after a fall of the limit)
	/** Each other holder of the budget keeps its bytes meanwhile. The generation is stored in both cases.
	    \return false when the budget refuses the bytes: the reservation then holds 0 bytes
	**/
	[[nodiscard]] bool renew();

	//! Gives back every byte (the generation is stored)
	void clear();

	//! Bytes held
	std::uint64_t bytes() const
	{
		return m_bytes;
	}

	//! Whether the budget limit fell since the last successful change
	bool generationChanged() const
	{
		return m_budget.generation() != m_generation;
	}

	//! The budget of the reservation
	const ccGLMemoryBudget& budget() const
	{
		return m_budget;
	}

  private:
	ccGLMemoryBudget& m_budget;
	std::uint64_t     m_bytes = 0;
	std::uint64_t     m_generation;
};

//! The one budget of the process for cloud cache buffers
QCC_DB_LIB_API ccGLMemoryBudget& ccCloudGLMemoryBudget();

//! The automatic limit: half of the dedicated video memory of the current context
/** Order: half of GL_GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX (0x9047, KiB);
    else half of the first value of GL_VBO_FREE_MEMORY_ATI (0x87FB, KiB; this one is FREE memory,
    the ATI extension has no total); else ccGLMemoryBudget::FallbackLimit.
    Each query runs only when the extension string of the current context lists its extension.
    GL errors are cleared after each query.
    Needs a current context on the calling thread.
    \param gl the GL functions of the current context (nullptr gives the fallback)
    \return a value above 0
**/
QCC_DB_LIB_API std::uint64_t ccGLAutomaticBudget(QOpenGLFunctions_2_1* gl);
