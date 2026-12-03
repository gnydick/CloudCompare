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

#include "../include/ccGLDrawSplit.h"

// System
#include <algorithm>
#include <cassert>

namespace
{
	//! The living ccGLDrawLimit::TestOverride (GL thread only)
	ccGLDrawLimit::TestOverride* s_override = nullptr;
} // namespace

std::size_t ccGLDrawLimit::Current()
{
	return s_override ? s_override->limit() : GLMax;
}

bool ccGLDrawLimit::Recording()
{
	return s_override != nullptr;
}

void ccGLDrawLimit::NoteCall()
{
	if (s_override)
	{
		++s_override->m_calls;
	}
}

void ccGLDrawLimit::NotePiece(std::size_t first, std::size_t count)
{
	if (s_override)
	{
		s_override->m_pieces.push_back({first, count});
	}
}

ccGLDrawLimit::TestOverride::TestOverride(std::size_t limit)
    : m_limit(std::clamp<std::size_t>(limit, 1, GLMax))
    , m_previous(s_override)
{
	assert(!m_previous);
	s_override = this;
}

ccGLDrawLimit::TestOverride::~TestOverride()
{
	s_override = m_previous;
}

bool ccGLDrawSplit::ArrayRanges::add(std::size_t first, std::size_t count)
{
	const std::size_t limit = ccGLDrawLimit::Current();
	if (count > limit || first > limit - count)
	{
		return false;
	}
	if (count == 0)
	{
		return true;
	}
	// both or none: the two arrays keep the same size
	m_firsts.reserve(m_firsts.size() + 1);
	m_counts.reserve(m_counts.size() + 1);
	// at most 'limit', which is at most ccGLDrawLimit::GLMax
	m_firsts.push_back(static_cast<GLint>(first));
	m_counts.push_back(static_cast<GLsizei>(count));
	m_entries += count;
	return true;
}

void ccGLDrawSplit::ArrayRanges::clear()
{
	m_firsts.clear();
	m_counts.clear();
	m_entries = 0;
}

void ccGLDrawSplit::ElementRanges::add(std::size_t first, std::size_t count)
{
	if (count == 0)
	{
		return;
	}
	const std::size_t limit = ccGLDrawLimit::Current();
	m_entries += count;
	if (!m_counts.empty() && m_end == first)
	{
		// the run goes on: the last piece takes entries up to the limit
		const std::size_t more = (std::min)(limit - (std::min)(limit, static_cast<std::size_t>(m_counts.back())), count);
		m_counts.back() += static_cast<GLsizei>(more);
		first += more;
		count -= more;
	}
	while (count != 0)
	{
		// at most 'limit', which is at most ccGLDrawLimit::GLMax
		const std::size_t piece = (std::min)(limit, count);
		m_counts.push_back(static_cast<GLsizei>(piece));
		m_offsets.push_back(reinterpret_cast<const void*>(first * m_indexBytes));
		first += piece;
		count -= piece;
	}
	m_end = first;
}

void ccGLDrawSplit::ElementRanges::clear()
{
	m_counts.clear();
	m_offsets.clear();
	m_end     = 0;
	m_entries = 0;
}
