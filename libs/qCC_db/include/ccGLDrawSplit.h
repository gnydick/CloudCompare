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

// Local
#include "ccGLBufferSlot.h"
#include "qCC_db.h"

// System
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

//! The largest count of one GL draw call, and the largest 'first' of one. Generic: it knows nothing about clouds.
class QCC_DB_LIB_API ccGLDrawLimit
{
  public:
	//! The limit of GL: a draw call takes its counts as GLsizei and its firsts as GLint (signed 32-bit)
	static constexpr std::size_t GLMax = ccGLBufferSlot::MaxEntryCount;

	//! The limit in force: GLMax, or the limit of the living TestOverride. Never 0, never above GLMax.
	static std::size_t Current();

	//! One range that a draw call of ccGLDrawSplit gave to GL
	struct Piece
	{
		std::size_t first; //!< the 'first' of the range (0 for a range of an element buffer: its start is a byte offset)
		std::size_t count; //!< the count of the range
	};

	//! Test seam, not a user setting: while it lives, Current() is its limit, and it records the draw calls of ccGLDrawSplit
	/** A small limit makes a small cloud draw as a cloud above GLMax does. GL thread only, one at a time
	    (a second one while the first lives asserts, and takes its place until its own end).
	    The limit is clamped to [1, GLMax].
	**/
	class QCC_DB_LIB_API TestOverride
	{
	  public:
		explicit TestOverride(std::size_t limit);
		~TestOverride();

		TestOverride(const TestOverride&)            = delete;
		TestOverride& operator=(const TestOverride&) = delete;

		//! The limit that Current() returns
		std::size_t limit() const
		{
			return m_limit;
		}
		//! Every range given to GL since the construction, in order
		const std::vector<Piece>& pieces() const
		{
			return m_pieces;
		}
		//! Number of GL draw calls since the construction (one multi-draw call is one call, whatever its ranges)
		std::uint64_t calls() const
		{
			return m_calls;
		}

	  private:
		friend class ccGLDrawLimit;

		std::size_t        m_limit;
		TestOverride*      m_previous;
		std::vector<Piece> m_pieces;
		std::uint64_t      m_calls = 0;
	};

  private:
	friend class ccGLDrawSplit;

	//! Whether a TestOverride lives (its record is written)
	static bool Recording();
	//! Records one GL draw call in the living TestOverride (none: nothing)
	static void NoteCall();
	//! Records one range of a GL draw call in the living TestOverride (none: nothing)
	static void NotePiece(std::size_t first, std::size_t count);
};

// the casts of ccGLDrawSplit to GLsizei and GLint rest on this
static_assert(ccGLDrawLimit::GLMax <= static_cast<std::size_t>((std::numeric_limits<GLsizei>::max)())
                  && ccGLDrawLimit::GLMax <= static_cast<std::size_t>((std::numeric_limits<GLint>::max)()),
              "a count or a first of ccGLDrawLimit::GLMax fits the GL types of a draw call");

//! The draw calls of a buffer that can hold more entries than one GL draw call takes. Generic: it knows nothing about clouds.
/** Every count, first and range count that these functions give to GL is at most ccGLDrawLimit::Current():
    a longer run goes out in several calls. A caller gives entry numbers and entry counts as std::size_t, never a GL count.
    With the limit of GL and a run that fits, each function makes the one call that a direct call would make.
    'GL' is a QOpenGLFunctions class (or a stand-in with the same draw functions, in the tests).
    'sent' is called once per GL draw call, after it, with the number of entries of that call: void(std::uint64_t).
**/
class QCC_DB_LIB_API ccGLDrawSplit
{
  public:
	//! Draws a run of 'total' consecutive entries of the bound arrays: one glDrawArrays per piece of at most the limit
	/** Before each call, 'rebase(offset)' points the arrays at the entry 'offset' of the run (offset = entries of the run
	    before the piece); the call then draws from entry 0, so its 'first' is always 0. bool(std::size_t).
	    No entry: no call.
	    \return false when a 'rebase' returned false (that piece and the later ones are not drawn)
	**/
	template <class GL, class Rebase, class Sent>
	static bool DrawArrays(GL* gl, GLenum mode, std::size_t total, Rebase&& rebase, Sent&& sent)
	{
		const std::size_t limit = ccGLDrawLimit::Current();
		for (std::size_t offset = 0; offset < total;)
		{
			const std::size_t count = (std::min)(limit, total - offset);
			if (!rebase(offset))
			{
				return false;
			}
			// at most 'limit', which is at most ccGLDrawLimit::GLMax
			gl->glDrawArrays(mode, 0, static_cast<GLsizei>(count));
			ccGLDrawLimit::NoteCall();
			ccGLDrawLimit::NotePiece(0, count);
			sent(static_cast<std::uint64_t>(count));
			offset += count;
		}
		return true;
	}

	//! The ranges of glMultiDrawArrays calls: entries of the bound arrays, named from entry 0
	class QCC_DB_LIB_API ArrayRanges
	{
	  public:
		//! Adds 'count' entries from the entry 'first'. May throw std::bad_alloc (then the ranges are as before the call).
		/** \return false, and nothing is added, when one call cannot name the range from entry 0:
		    first + count is above ccGLDrawLimit::Current(). The caller then draws another way (DrawArrays).
		**/
		bool add(std::size_t first, std::size_t count);

		bool empty() const
		{
			return m_counts.empty();
		}
		//! Sum of the counts of the ranges
		std::uint64_t entries() const
		{
			return m_entries;
		}
		void clear();

		//! The ranges, in their order: one glMultiDrawArrays (more when the number of ranges is above the limit)
		template <class GL, class Sent>
		void draw(GL* gl, GLenum mode, Sent&& sent) const
		{
			ccGLDrawSplit::ForEachCall(m_counts, [&](std::size_t start, GLsizei rangeCount)
			                           { gl->glMultiDrawArrays(mode, m_firsts.data() + start, m_counts.data() + start, rangeCount); },
			                           [&](std::size_t i) { return static_cast<std::size_t>(m_firsts[i]); },
			                           sent);
		}

	  private:
		std::vector<GLint>   m_firsts;
		std::vector<GLsizei> m_counts;
		std::uint64_t        m_entries = 0;
	};

	//! The ranges of glMultiDrawElements calls: entries of the bound element buffer
	/** The start of a range is a byte offset in the buffer (a pointer: 64-bit), so a range can start at any entry.
	    The values of the entries are not read here: an element buffer of GL_UNSIGNED_INT names any of 2^32 vertices.
	**/
	class QCC_DB_LIB_API ElementRanges
	{
	  public:
		//! \param indexType the type of an entry (GL_UNSIGNED_INT...) \param indexBytes its size
		ElementRanges(GLenum indexType, std::size_t indexBytes)
		    : m_indexType(indexType)
		    , m_indexBytes(indexBytes)
		{
		}

		//! Adds 'count' entries from the entry 'first' of the element buffer, in pieces of at most the limit
		/** A range that starts where the last one ends continues it (as one run cut into pieces). No entry: nothing.
		    May throw std::bad_alloc: the ranges are then unspecified, call clear().
		**/
		void add(std::size_t first, std::size_t count);

		bool empty() const
		{
			return m_counts.empty();
		}
		//! Sum of the counts of the ranges
		std::uint64_t entries() const
		{
			return m_entries;
		}
		void clear();

		//! The ranges, in their order: one glMultiDrawElements (more when the number of ranges is above the limit)
		template <class GL, class Sent>
		void draw(GL* gl, GLenum mode, Sent&& sent) const
		{
			ccGLDrawSplit::ForEachCall(m_counts, [&](std::size_t start, GLsizei rangeCount)
			                           { gl->glMultiDrawElements(mode, m_counts.data() + start, m_indexType, m_offsets.data() + start, rangeCount); },
			                           [](std::size_t) { return std::size_t(0); },
			                           sent);
		}

	  private:
		GLenum                   m_indexType;
		std::size_t              m_indexBytes;
		std::vector<GLsizei>     m_counts;
		std::vector<const void*> m_offsets;
		std::size_t              m_end     = 0; //!< the entry after the last range (read only when there is a range)
		std::uint64_t            m_entries = 0;
	};

  private:
	//! The multi-draw calls of 'counts': 'call(start, rangeCount)' for each group of at most the limit ranges, in order
	/** 'firstOf(i)' is the 'first' of the range i (for the record of a ccGLDrawLimit::TestOverride). **/
	template <class Call, class FirstOf, class Sent>
	static void ForEachCall(const std::vector<GLsizei>& counts, Call&& call, FirstOf&& firstOf, Sent&& sent)
	{
		const std::size_t limit = ccGLDrawLimit::Current();
		for (std::size_t start = 0; start < counts.size();)
		{
			const std::size_t rangeCount = (std::min)(limit, counts.size() - start);
			// at most 'limit', which is at most ccGLDrawLimit::GLMax
			call(start, static_cast<GLsizei>(rangeCount));
			ccGLDrawLimit::NoteCall();
			const bool    recording = ccGLDrawLimit::Recording();
			std::uint64_t entries   = 0;
			for (std::size_t i = start; i < start + rangeCount; ++i)
			{
				if (recording)
				{
					ccGLDrawLimit::NotePiece(firstOf(i), static_cast<std::size_t>(counts[i]));
				}
				entries += static_cast<std::uint64_t>(counts[i]);
			}
			sent(entries);
			start += rangeCount;
		}
	}
};
