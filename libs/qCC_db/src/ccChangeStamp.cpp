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

#include "../include/ccChangeStamp.h"

// Qt
#include <QCoreApplication>
#include <QThread>

//! The one sequence of the process (starts at 1: 0 is never a stamp value)
static std::atomic<std::uint64_t> s_nextChangeStampValue(1);

std::uint64_t ccNextChangeStampValue() noexcept
{
	return s_nextChangeStampValue.fetch_add(1, std::memory_order_relaxed);
}

std::uint64_t ccChangeStamp::current()
{
	Q_ASSERT(QCoreApplication::instance() == nullptr || QThread::currentThread() == QCoreApplication::instance()->thread());

	if (m_dirty.exchange(false, std::memory_order_acq_rel))
	{
		m_value.store(ccNextChangeStampValue(), std::memory_order_release);
	}

	return m_value.load(std::memory_order_acquire);
}
