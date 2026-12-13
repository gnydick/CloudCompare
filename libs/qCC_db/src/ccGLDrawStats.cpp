// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

#include "ccGLDrawStats.h"

// System
#include <atomic>

static std::atomic<bool> s_enabled{false};

// the clock of the live ccGLScopedNsTimer::TestClock (null: the real clock); only TestClock writes it
static std::atomic<ccGLScopedNsTimer::Clock> s_testClock{nullptr};

ccGLScopedNsTimer::TestClock::TestClock(Clock clock)
    : m_previous(s_testClock.exchange(clock))
{
}

ccGLScopedNsTimer::TestClock::~TestClock()
{
	s_testClock.store(m_previous);
}

ccGLScopedNsTimer::Clock ccGLScopedNsTimer::TestClock::Current()
{
	return s_testClock.load();
}

void ccGLDrawStats::SetEnabled(bool enabled)
{
	s_enabled.store(enabled);
}

bool ccGLDrawStats::IsEnabled()
{
	return s_enabled.load();
}

QString ccGLDrawStats::toLogLine() const
{
	// every field of the list, in its order; the printed name is the field name (stringized)
	QString line = QStringLiteral("[DrawStats]");
#define CC_STAT(type, field) line += QStringLiteral(" " #field "=%1").arg(field);
	CC_GL_DRAW_STATS_FIELDS(CC_STAT)
#undef CC_STAT
	return line;
}
