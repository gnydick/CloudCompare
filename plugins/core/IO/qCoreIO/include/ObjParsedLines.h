#pragma once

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
// ##########################################################################

// Local
#include "ObjLine.h"

// qCC_db
#include <ccOrderedWorkers.h>
#include <ccUtf8File.h>

// System
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

class QIODevice;
class ObjParsedBlock;

//! One parsed line of an OBJ text, as ObjParsedLineStream gives it: the values of ObjLine, and where the line is (#188)
/** A view: valid until the stream gives the next line.
 **/
class ObjParsedLine
{
  public:
	//! The corners of a face or polyline
	struct Corners
	{
		const ObjCorner* first = nullptr;
		const ObjCorner* last  = nullptr;

		const ObjCorner* begin() const
		{
			return first;
		}
		const ObjCorner* end() const
		{
			return last;
		}
	};

	//! No line (kind Skip)
	ObjParsedLine() = default;

	//! ObjLine::kind (Skip: nothing to read; the stream gives one at the end of each block of the text)
	inline ObjLine::Kind kind() const;
	//! ObjLine::tokenCount
	inline int tokenCount() const;
	//! ObjLine::value (Vertex, Normal; 0 for another kind)
	inline double value(int i) const;
	//! ObjLine::uv (TexCoord; 0 for another kind)
	inline float uv(int i) const;
	//! ObjLine::corners (Face, Polyline; none for another kind)
	inline Corners corners() const;
	//! ObjLine::malformedCorner (Face, Polyline; false for another kind)
	inline bool malformedCorner() const;
	//! The text of the line (Group, UseMtl, MtlLib: the lines whose names are read from the text; empty for another kind)
	inline std::string_view text() const;

	//! Number of the line in the text (the first line is 1); for a line continued with '\', of its last line
	unsigned lineNumber() const
	{
		return m_lineNumber;
	}
	//! Number of lines joined to the first one (a line continued with '\'); 0 otherwise
	/** ObjParsedLineStream::cut stops the join at one of them.
	 **/
	inline unsigned continuationLines() const;

  private:
	friend class ObjParsedBlock;
	friend class ObjParsedLineStream;

	ObjParsedLine(const ObjParsedBlock* block, std::size_t index, unsigned lineNumber)
	    : m_block(block)
	    , m_index(index)
	    , m_lineNumber(lineNumber)
	{
	}

	const ObjParsedBlock* m_block      = nullptr; //!< nullptr: no line (Skip)
	std::size_t           m_index      = 0;
	unsigned              m_lineNumber = 0;
};

//! The parsed lines of one block of an OBJ text (#188)
/** A block is parsed on any thread: the parse reads nothing but the bytes of the block and the line continued into
    it. The only parser of a line is ObjLine, the only joiner of continued lines is ObjLineJoiner.
    A block with lines comes from ObjSpeculativeBlock::resolve (a block of the text) or from OfCutLine (the lines
    of one continued line): the function that parses a text is private.
    Comments and empty lines are not kept (ObjLine::Kind::Skip): reading them changes nothing. One that is continued
    with '\' is kept: its lines are counted one by one by the caller (a cancel seen on one of them).
**/
class ObjParsedBlock
{
  public:
	//! No line
	ObjParsedBlock() = default;

	//! The lines that a reader gets from a continued line when it stops the join after 'joined' continuation lines
	/** 'pieces': the lines of the text that the continued line joins (ObjLineJoiner::pieces).
	    Line 0 is what is joined so far (kept whatever its kind). The lines after it are the other pieces, read as
	    new lines of the text: the reader left them unread. The number of a line counts from the first piece (0).
	    The last new line always ends with the last piece: the text it joins is the end of the text the whole line
	    joins, so it ends with a '\' no more than the whole line does (TestObjGolden::cutLineEndsWithItsLastPiece).
	**/
	static ObjParsedBlock OfCutLine(const std::vector<std::string>& pieces, unsigned joined)
	{
		ObjParsedBlock block;
		ObjLine        line;
		std::size_t    next = 0;
		{
			ObjLineJoiner joiner;
			for (; next < pieces.size() && next <= joined; ++next)
			{
				joiner.add(pieces[next]);
			}
			line.parse(joiner.line());
			block.append(line, joiner.line(), static_cast<std::uint32_t>(next == 0 ? 0 : next - 1), nullptr, true);
		}
		ObjLineJoiner joiner;
		for (; next < pieces.size(); ++next)
		{
			if (joiner.add(pieces[next]))
			{
				line.parse(joiner.line());
				block.append(line, joiner.line(), static_cast<std::uint32_t>(next), &joiner, false);
			}
		}
		return block;
	}

	//! Number of lines kept
	std::size_t size() const
	{
		return m_entries.size();
	}

	//! Line 'index' (less than size()); 'linesBefore': number of lines of the text before this block
	ObjParsedLine line(std::size_t index, unsigned linesBefore) const
	{
		return ObjParsedLine(this, index, linesBefore + m_entries[index].line);
	}

	//! Number of lines of the text in the block (all of them: kept or not, continuation lines, and the empty lines
	//! that the end of the text adds to a line still continued)
	unsigned lineCount() const
	{
		return m_lineCount;
	}

	//! The line continued over the end of the block (open), or a new joiner if the block ends with a whole line
	const ObjLineJoiner& endState() const
	{
		return m_end;
	}

	//! Bytes read from the device when the block was cut (for a progress value)
	qint64 deviceBytesRead() const
	{
		return m_text.deviceBytesRead();
	}

	//! The thread that parsed the block
	std::thread::id parsedBy() const
	{
		return m_parsedBy;
	}

  private:
	friend class ObjParsedLine;
	friend class ObjParsedLineStream;
	friend class ObjSpeculativeBlock;

	struct Entry
	{
		std::uint32_t line       = 0; //!< number of its (last) line in the block, from 1
		std::uint32_t data       = 0; //!< index of its first value, uv, corner or text
		std::uint32_t count      = 0; //!< number of corners
		std::uint32_t continued  = 0; //!< index + 1 of its pieces in m_continued; 0: not a continued line
		std::int32_t  tokenCount = 0;
		ObjLine::Kind kind       = ObjLine::Kind::Skip;
		bool          malformed  = false;
	};

	//! Parses the lines of 'text'; 'start': the line continued into the block (open), or a new joiner
	/** 'recycled': a block no longer read; only the memory of its buffers is used (a new buffer of some megabytes
	    for each block costs more than the parse of the block).
	**/
	static ObjParsedBlock Parse(ccUtf8OwnedBlock&& text, ObjLineJoiner&& start, ObjParsedBlock&& recycled)
	{
		ObjParsedBlock block = std::move(recycled);
		block.m_entries.clear();
		block.m_values.clear();
		block.m_uvs.clear();
		block.m_corners.clear();
		block.m_texts.clear();
		block.m_continued.clear();
		block.m_end  = ObjLineJoiner();
		block.m_text = std::move(text);
		// (most lines of a large file are 20 to 40 bytes long)
		block.m_entries.reserve(block.m_text.size() / 24 + 4);

		ObjLineJoiner    joiner = std::move(start);
		ObjLine          line; // (its buffers are kept from one line to the next)
		ccUtf8BlockLines lines = block.m_text.lines();
		std::string_view physicalLine;
		std::uint32_t    lineCount = 0;
		while (lines.next(physicalLine))
		{
			++lineCount;
			if (joiner.add(physicalLine))
			{
				line.parse(joiner.line());
				block.append(line, joiner.line(), lineCount, &joiner, false);
			}
		}
		if (block.m_text.isLast())
		{
			// the end of the text: a line still continued goes on with empty lines (a reader finds no next line)
			while (joiner.open())
			{
				++lineCount;
				if (joiner.add(std::string_view()))
				{
					line.parse(joiner.line());
					block.append(line, joiner.line(), lineCount, &joiner, false);
				}
			}
		}
		block.m_lineCount = lineCount;
		if (joiner.open())
		{
			block.m_end = std::move(joiner);
		}
		block.m_parsedBy = std::this_thread::get_id();
		return block;
	}

	//! Keeps a parsed line; 'joiner': the joiner that gave the line (its pieces are kept if the line is continued)
	void append(const ObjLine& line, std::string_view text, std::uint32_t lineInBlock, const ObjLineJoiner* joiner, bool keepSkip)
	{
		Entry entry;
		entry.kind = line.kind();
		switch (entry.kind)
		{
		case ObjLine::Kind::Skip:
			if (!keepSkip && !(joiner && joiner->continuationLines() != 0))
			{
				return;
			}
			break;
		case ObjLine::Kind::Other:
			break;
		case ObjLine::Kind::Vertex:
		case ObjLine::Kind::Normal:
			entry.data = static_cast<std::uint32_t>(m_values.size());
			m_values.push_back(line.value(0));
			m_values.push_back(line.value(1));
			m_values.push_back(line.value(2));
			break;
		case ObjLine::Kind::TexCoord:
			entry.data = static_cast<std::uint32_t>(m_uvs.size());
			m_uvs.push_back(line.uv(0));
			m_uvs.push_back(line.uv(1));
			break;
		case ObjLine::Kind::Face:
		case ObjLine::Kind::Polyline:
			entry.data  = static_cast<std::uint32_t>(m_corners.size());
			entry.count = static_cast<std::uint32_t>(line.corners().size());
			m_corners.insert(m_corners.end(), line.corners().begin(), line.corners().end());
			entry.malformed = line.malformedCorner();
			break;
		case ObjLine::Kind::Group:
		case ObjLine::Kind::UseMtl:
		case ObjLine::Kind::MtlLib:
			entry.data = static_cast<std::uint32_t>(m_texts.size());
			m_texts.emplace_back(text);
			break;
		}
		entry.line       = lineInBlock;
		entry.tokenCount = line.tokenCount();
		if (joiner && joiner->continuationLines() != 0)
		{
			m_continued.push_back(joiner->pieces());
			entry.continued = static_cast<std::uint32_t>(m_continued.size());
		}
		m_entries.push_back(entry);
	}

	ccUtf8OwnedBlock                      m_text; //!< the bytes of the block (parsed again if a line is continued into it)
	std::vector<Entry>                    m_entries;
	std::vector<double>                   m_values;    //!< 3 per Vertex or Normal
	std::vector<float>                    m_uvs;       //!< 2 per TexCoord
	std::vector<ObjCorner>                m_corners;   //!< of the faces and polylines
	std::vector<std::string>              m_texts;     //!< of the Group, UseMtl and MtlLib lines
	std::vector<std::vector<std::string>> m_continued; //!< the lines of each line continued with '\'
	unsigned                              m_lineCount = 0;
	ObjLineJoiner                         m_end;
	std::thread::id                       m_parsedBy;
};

//! A block of an OBJ text parsed as if no line were continued into it (#188)
/** A worker thread parses a block before the block before it is parsed: it cannot know whether a line continued
    with '\' runs into its block. The parsed lines cannot be read from this object: resolve() gives them, and parses
    the block again, from the continued line, when there is one. So the lines of a block never depend on the place
    where the text was cut.
**/
class ObjSpeculativeBlock
{
  public:
	//! Parses the block (on the calling thread); 'recycled': a block no longer read (its memory is used again)
	ObjSpeculativeBlock(ccUtf8OwnedBlock&& text, ObjParsedBlock&& recycled)
	    : m_parsed(ObjParsedBlock::Parse(std::move(text), ObjLineJoiner(), std::move(recycled)))
	{
	}

	//! Gives the parsed block; 'before': ObjParsedBlock::endState of the block before this one (a new joiner: none)
	/** 'parsedAgain' is set to whether a line was continued into the block (the block was parsed again from it).
	 **/
	ObjParsedBlock resolve(ObjLineJoiner&& before, bool& parsedAgain) &&
	{
		parsedAgain = before.open();
		if (!parsedAgain)
		{
			return std::move(m_parsed);
		}
		ccUtf8OwnedBlock text = std::move(m_parsed.m_text);
		return ObjParsedBlock::Parse(std::move(text), std::move(before), std::move(m_parsed));
	}

  private:
	ObjParsedBlock m_parsed;
};

//! The parsed lines of an OBJ text, in the order of the text, parsed in blocks on worker threads (#188)
/** The calling thread reads the device and cuts the text into blocks of whole lines (ccUtf8OwnedBlockReader); the
    worker threads parse the blocks (ccOrderedWorkers); next() gives the lines of the blocks in the order of the text.
    With no worker thread, the calling thread parses each block when it is needed: the same blocks, the same route.
    What depends on the lines before a line (counts for relative indices, the material, the group, the global
    shift, the first error) is not known here: the caller applies the lines in order.
    Memory: the blocks pushed and not read yet, 2 x (number of threads) + 2 at most.
**/
class ObjParsedLineStream
{
  public:
	//! Number of worker threads for 'parseThreads' (negative: one per processor core, less the calling thread)
	/** Never more than MaxAutomaticThreads when the number is not given (see its measurement).
	 **/
	static unsigned ThreadCount(int parseThreads)
	{
		if (parseThreads >= 0)
		{
			return static_cast<unsigned>(parseThreads);
		}
		const unsigned cores = std::thread::hardware_concurrency(); // 0: not known
		return std::min(cores > 1 ? cores - 1 : 0u, MaxAutomaticThreads);
	}

	//! Most worker threads when the number is not given
	static constexpr unsigned MaxAutomaticThreads = 16;

	//! Reads 'device' from its current position; 'device' is open for reading and lives longer than this object
	ObjParsedLineStream(QIODevice& device, std::size_t blockSize, int parseThreads)
	    : m_blocks(device, blockSize)
	    , m_caller(std::this_thread::get_id())
	    , m_workers(ThreadCount(parseThreads))
	    , m_window(2 * static_cast<std::size_t>(m_workers.threadCount()) + 2)
	{
	}

	//! Gives the next line; false at the end of the text
	/** Comments and empty lines are not given (but a continued one). At the end of each block, a line of kind Skip
	    tells the number of lines read so far (lineNumber()); not when a line is continued over the end of the block:
	    its lines are told with that line.
	**/
	bool next(ObjParsedLine& line)
	{
		while (true)
		{
			// the lines that a cut left to read come first
			while (!m_cutLines.empty())
			{
				CutLines& cut = *m_cutLines.back();
				if (cut.next < cut.block.size())
				{
					line = cut.block.line(cut.next++, cut.linesBefore);
					return true;
				}
				m_cutLines.pop_back();
			}
			if (m_next < m_block.size())
			{
				line = m_block.line(m_next++, m_linesBefore);
				return true;
			}
			if (m_blockEndPending)
			{
				m_blockEndPending = false;
				line              = ObjParsedLine(nullptr, 0, m_linesBefore + m_block.lineCount());
				return true;
			}
			if (!nextBlock())
			{
				return false;
			}
		}
	}

	//! Stops the join of the continued line 'line' (the line given last) after 'joined' of its continuation lines
	/** For a reader that stops reading in the middle of a continued line (a cancel seen on one of its lines).
	    Gives what is joined so far, as a line. next() then gives the lines not joined, read as new lines of the
	    text, before it goes on with the text. A line that is not continued is given back as it is.
	**/
	ObjParsedLine cut(const ObjParsedLine& line, unsigned joined)
	{
		if (line.continuationLines() == 0)
		{
			return line;
		}
		const ObjParsedBlock::Entry& entry     = line.m_block->m_entries[line.m_index];
		const unsigned               firstLine = line.lineNumber() - line.continuationLines();
		// ('line' may be a line of a cut itself: its block stays where it is, the new lines come before its other lines)
		m_cutLines.push_back(std::make_unique<CutLines>(CutLines{ObjParsedBlock::OfCutLine(line.m_block->m_continued[entry.continued - 1], joined), 1, firstLine}));
		return m_cutLines.back()->block.line(0, firstLine);
	}

	//! Bytes read from the device when the block of the line given last was cut (for a progress value)
	qint64 deviceBytesRead() const
	{
		return m_block.deviceBytesRead();
	}

	//! Number of worker threads started
	unsigned threadCount() const
	{
		return m_workers.threadCount();
	}
	//! Number of blocks given so far
	unsigned blockCount() const
	{
		return m_blockCount;
	}
	//! Number of those blocks that a worker thread parsed
	unsigned blocksParsedByWorkers() const
	{
		return m_blocksParsedByWorkers;
	}
	//! Number of those blocks parsed again, from a line continued into them
	unsigned blocksParsedAgain() const
	{
		return m_blocksParsedAgain;
	}

  private:
	//! Makes the next block of the text the current one; false at the end of the text
	bool nextBlock()
	{
		// more text for the workers
		while (m_moreText && m_workers.pending() < m_window)
		{
			// the memory of a block already read is used again: for the bytes of the text, and for the parsed lines
			ObjParsedBlock recycled;
			if (!m_readBlocks.empty())
			{
				recycled = std::move(m_readBlocks.back());
				m_readBlocks.pop_back();
			}
			ccUtf8OwnedBlock text = std::move(recycled.m_text);
			if (!m_blocks.next(text))
			{
				m_moreText = false;
				break;
			}
			m_workers.push([text = std::move(text), recycled = std::move(recycled)]() mutable
			               { return ObjSpeculativeBlock(std::move(text), std::move(recycled)); });
		}

		std::optional<ObjSpeculativeBlock> speculative = m_workers.take();
		if (!speculative)
		{
			return false;
		}
		m_linesBefore += m_block.lineCount();
		// the only place that makes a block current: with the line continued over the end of the block before it
		bool          parsedAgain = false;
		ObjLineJoiner before      = m_block.endState();
		if (m_blockCount != 0)
		{
			m_readBlocks.push_back(std::move(m_block));
		}
		m_block = std::move(*speculative).resolve(std::move(before), parsedAgain);
		m_next            = 0;
		m_blockEndPending = !m_block.endState().open();
		++m_blockCount;
		if (parsedAgain)
		{
			++m_blocksParsedAgain;
		}
		else if (m_block.parsedBy() != m_caller)
		{
			++m_blocksParsedByWorkers;
		}
		return true;
	}

	//! The lines of a continued line whose join was stopped (cut())
	struct CutLines
	{
		ObjParsedBlock block;
		std::size_t    next        = 0; //!< the next line of 'block' to give
		unsigned       linesBefore = 0; //!< lines of the text before the continued line
	};

	ccUtf8OwnedBlockReader                m_blocks;
	std::thread::id                       m_caller;
	ccOrderedWorkers<ObjSpeculativeBlock> m_workers;
	std::size_t                           m_window;          //!< most blocks pushed and not taken
	bool                                  m_moreText = true; //!< the reader has not told the end of the text
	ObjParsedBlock                        m_block;           //!< the current block
	std::vector<ObjParsedBlock>           m_readBlocks;      //!< blocks already read (their memory is used again)
	std::size_t                           m_next            = 0; //!< the next line of the current block
	bool                                  m_blockEndPending = false;
	unsigned                              m_linesBefore     = 0; //!< lines of the text before the current block
	unsigned                              m_blockCount      = 0;
	unsigned                              m_blocksParsedByWorkers = 0;
	unsigned                              m_blocksParsedAgain     = 0;
	std::vector<std::unique_ptr<CutLines>> m_cutLines; //!< the last one is read first (a line of a cut can be cut)
};

inline ObjLine::Kind ObjParsedLine::kind() const
{
	return m_block ? m_block->m_entries[m_index].kind : ObjLine::Kind::Skip;
}

inline int ObjParsedLine::tokenCount() const
{
	return m_block ? m_block->m_entries[m_index].tokenCount : 0;
}

inline double ObjParsedLine::value(int i) const
{
	const ObjLine::Kind k = kind();
	if ((k != ObjLine::Kind::Vertex && k != ObjLine::Kind::Normal) || i < 0 || i > 2)
	{
		return 0.0;
	}
	return m_block->m_values[m_block->m_entries[m_index].data + static_cast<std::size_t>(i)];
}

inline float ObjParsedLine::uv(int i) const
{
	if (kind() != ObjLine::Kind::TexCoord || i < 0 || i > 1)
	{
		return 0.0f;
	}
	return m_block->m_uvs[m_block->m_entries[m_index].data + static_cast<std::size_t>(i)];
}

inline ObjParsedLine::Corners ObjParsedLine::corners() const
{
	const ObjLine::Kind k = kind();
	if (k != ObjLine::Kind::Face && k != ObjLine::Kind::Polyline)
	{
		return Corners();
	}
	const ObjParsedBlock::Entry& entry = m_block->m_entries[m_index];
	const ObjCorner*             first = m_block->m_corners.data() + entry.data;
	return Corners{first, first + entry.count};
}

inline bool ObjParsedLine::malformedCorner() const
{
	return m_block && m_block->m_entries[m_index].malformed;
}

inline std::string_view ObjParsedLine::text() const
{
	const ObjLine::Kind k = kind();
	if (k != ObjLine::Kind::Group && k != ObjLine::Kind::UseMtl && k != ObjLine::Kind::MtlLib)
	{
		return std::string_view();
	}
	return m_block->m_texts[m_block->m_entries[m_index].data];
}

inline unsigned ObjParsedLine::continuationLines() const
{
	if (!m_block)
	{
		return 0;
	}
	const std::uint32_t continued = m_block->m_entries[m_index].continued;
	return continued == 0 ? 0 : static_cast<unsigned>(m_block->m_continued[continued - 1].size() - 1);
}
