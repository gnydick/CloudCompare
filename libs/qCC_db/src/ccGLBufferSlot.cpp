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

#include "../include/ccGLBufferSlot.h"

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>

// System
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstring>
#include <limits>
#include <new>
#include <optional>
#include <vector>

bool     ccGLBufferTestHooks::failNextBoxTable   = false;
bool     ccGLBufferTestHooks::failNextAllocation = false;
bool     ccGLBufferTestHooks::failNextUnmap      = false;
bool        ccGLBufferTestHooks::forceNextRebuildPieces = false;
std::size_t ccGLBufferTestHooks::rebuildPieceBytes      = 0;
unsigned    ccGLBufferTestHooks::rebuildPieceCount      = 0;
bool     ccGLBufferTestHooks::failNextUploadMap   = false;
bool     ccGLBufferTestHooks::failNextUploadUnmap = false;
bool     ccGLBufferTestHooks::failNextUploadSlices = false;
bool     ccGLBufferTestHooks::failNextMeshStreamBufferCreation = false;
unsigned ccGLBufferTestHooks::uploadSliceCount   = 0;
std::function<void()> ccGLBufferTestHooks::onAllocate;
int      ccGLBufferTestHooks::cloudChunkVBOBuildsBeforeFailure = -1;
bool     ccGLBufferTestHooks::failNextCloudVBOTableResize      = false;
std::atomic<int> ccGLBufferTestHooks::cloudChunkVBOsAlive{0};

ccGLBindingReset::~ccGLBindingReset()
{
	if (m_gl)
	{
		m_gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
		m_gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}
}

namespace
{
	//! Share group of the current context (nullptr with no current context)
	const QOpenGLContextGroup* CurrentShareGroup()
	{
		const QOpenGLContext* context = QOpenGLContext::currentContext();
		return context ? context->shareGroup() : nullptr;
	}

	//! Drops the GL errors that older calls left, so the next glGetError speaks for the next call
	void DropPendingErrors(QOpenGLFunctions_2_1* gl)
	{
		// bounded: a lost context returns an error on every call
		for (int i = 0; i < 16 && gl->glGetError() != GL_NO_ERROR; ++i)
		{
		}
	}
} // namespace

namespace
{
	//! GL buffer objects that slots hold (ccGLBufferSlot::LiveBufferCount): written by CountedBuffer only
	std::atomic<std::uint64_t> s_liveBuffers{0};
	//! GL buffer objects that slots created (ccGLBufferSlot::CreatedBufferCount): written by CountedBuffer::create only
	std::atomic<std::uint64_t> s_createdBuffers{0};
	//! upload() calls per route (ccGLBufferSlot::MappedUploadCount, SlicedUploadCount): written by upload() only
	std::atomic<std::uint64_t> s_mappedUploads{0};
	std::atomic<std::uint64_t> s_slicedUploads{0};

	//! A byte count that the mapped route may write: below ccGLBufferSlot::SlicedOnlyWriteBytes (#305)
	/** Of() is the only way to a value, so WriteMapped cannot get a byte count of the sliced-only route. **/
	class MappableByteCount
	{
	  public:
		//! The count, when RouteOfWrite gives the mapped route for it
		static std::optional<MappableByteCount> Of(std::size_t byteCount)
		{
			if (ccGLBufferSlot::RouteOfWrite(byteCount) != ccGLBufferSlot::WriteRoute::Mapped)
			{
				return std::nullopt;
			}
			return MappableByteCount(byteCount);
		}

		std::size_t value() const
		{
			return m_value;
		}

	  private:
		explicit MappableByteCount(std::size_t value)
		    : m_value(value)
		{
		}

		std::size_t m_value;
	};

	//! Copies byteCount bytes (at least 1) into the bound buffer through one write-only mapping
	/** \return false when the content of the buffer is not defined: no mapping, or glUnmapBuffer returned GL_FALSE
	 **/
	bool WriteMapped(QOpenGLFunctions_2_1* gl, GLenum target, const void* src, MappableByteCount mappable)
	{
		const std::size_t byteCount = mappable.value();
		if (ccGLBufferTestHooks::failNextUploadMap)
		{
			ccGLBufferTestHooks::failNextUploadMap = false;
			return false;
		}

		void* mapped = gl->glMapBuffer(target, GL_WRITE_ONLY);
		if (!mapped)
		{
			// the implementation found no memory for the mapping: its error must not speak for a later call
			DropPendingErrors(gl);
			return false;
		}
		std::memcpy(mapped, src, byteCount);
		bool unmapped = (gl->glUnmapBuffer(target) != GL_FALSE);
		if (ccGLBufferTestHooks::failNextUploadUnmap)
		{
			ccGLBufferTestHooks::failNextUploadUnmap = false;
			unmapped                                 = false;
		}
		return unmapped;
	}

	//! Copies byteCount bytes into the bound buffer with glBufferSubData, in slices of UploadSliceBytes, in order, then reads the GL error
	/** In slices: one very large glBufferSubData call can stall or fail in a driver.
	    A driver can report GL_OUT_OF_MEMORY at a slice, not at glBufferData (#87): the one read of the error after the loop
	    is the only way to the slice count, so no caller takes the content as written without it.
	    \return the number of glBufferSubData calls; none when GL reported an error (the content of the buffer is not defined)
	**/
	[[nodiscard]] std::optional<unsigned> WriteSliced(QOpenGLFunctions_2_1* gl, GLenum target, const void* src, std::size_t byteCount)
	{
		// the read after the loop speaks for the slices only
		DropPendingErrors(gl);

		const char* bytes  = static_cast<const char*>(src);
		unsigned    slices = 0;
		for (std::size_t offset = 0; offset < byteCount; offset += ccGLBufferSlot::UploadSliceBytes)
		{
			const std::size_t size = (std::min)(ccGLBufferSlot::UploadSliceBytes, byteCount - offset);
			gl->glBufferSubData(target, static_cast<GLintptr>(offset), static_cast<GLsizeiptr>(size), bytes + offset);
			++slices;
		}
		if (ccGLBufferTestHooks::failNextUploadSlices)
		{
			// a real GL error after the slices: offset + size is past the end of the data store (GL_INVALID_VALUE)
			ccGLBufferTestHooks::failNextUploadSlices = false;
			gl->glBufferSubData(target, static_cast<GLintptr>(byteCount), 1, bytes);
		}

		if (gl->glGetError() != GL_NO_ERROR)
		{
			// GL_OUT_OF_MEMORY (undefined content), or a slice that GL refused (not written): its errors must not speak for a later call
			DropPendingErrors(gl);
			return std::nullopt;
		}
		return slices;
	}

	//! Maps the bound buffer write-only, writes every unit of 'fill' into the mapping in one range, unmaps
	/** \return none when GL gives no mapping; else whether glUnmapBuffer kept the content (false: it is undefined) **/
	std::optional<bool> FillMapped(QOpenGLFunctions_2_1* gl, GLenum target, const ccGLRangeFill& fill, MappableByteCount mappable)
	{
		void* mapped = gl->glMapBuffer(target, GL_WRITE_ONLY);
		if (!mapped)
		{
			DropPendingErrors(gl);
			return std::nullopt;
		}
		fill(mapped, 0, mappable.value() / fill.unitBytes());
		return gl->glUnmapBuffer(target) != GL_FALSE;
	}

	//! Writes the byteCount bytes (at least 1, a whole number of units) of 'fill' into the bound buffer, range by range:
	//! each range is filled into one RAM piece, sent with glBufferSubData, then the piece takes the next range (#305)
	/** The piece holds RebuildPieceBytes (or ccGLBufferTestHooks::rebuildPieceBytes), as whole units, one unit at least.
	    \return the number of pieces; none when the piece cannot be allocated or GL reported an error (content not defined)
	**/
	[[nodiscard]] std::optional<unsigned> FillPieces(QOpenGLFunctions_2_1* gl, GLenum target, const ccGLRangeFill& fill, std::size_t byteCount)
	{
		const std::size_t unitBytes  = fill.unitBytes();
		const std::size_t units      = byteCount / unitBytes;
		const std::size_t pieceBytes = ccGLBufferTestHooks::rebuildPieceBytes != 0 ? ccGLBufferTestHooks::rebuildPieceBytes : ccGLBufferSlot::RebuildPieceBytes;
		const std::size_t pieceUnits = (std::min)(units, (std::max)(std::size_t(1), pieceBytes / unitBytes));

		std::vector<unsigned char> piece;
		try
		{
			piece.resize(pieceUnits * unitBytes);
		}
		catch (const std::bad_alloc&)
		{
			return std::nullopt;
		}

		// the read after the loop speaks for the pieces only
		DropPendingErrors(gl);
		unsigned pieces = 0;
		for (std::size_t first = 0; first < units; first += pieceUnits)
		{
			const std::size_t count = (std::min)(pieceUnits, units - first);
			fill(piece.data(), first, count);
			gl->glBufferSubData(target, static_cast<GLintptr>(first * unitBytes), static_cast<GLsizeiptr>(count * unitBytes), piece.data());
			++pieces;
		}
		if (gl->glGetError() != GL_NO_ERROR)
		{
			DropPendingErrors(gl);
			return std::nullopt;
		}
		return pieces;
	}

	//! Writes byteCount bytes (at least 1) of src into the bound buffer, on the route of RouteOfWrite(byteCount):
	//! the mapped route, then the sliced route when the mapping fails; or the sliced route alone (2^32 bytes or more, #305)
	/** The one write of upload(): it counts the route (MappedUploadCount, SlicedUploadCount).
	    \return the number of glBufferSubData calls (0 on the mapped route); none when the content of the buffer is not defined
	**/
	[[nodiscard]] std::optional<unsigned> WriteContent(QOpenGLFunctions_2_1* gl, GLenum target, const void* src, std::size_t byteCount)
	{
		// the mapped route first: after glBufferSubData the next draw of a large buffer waits for the copy (#204).
		// glBufferData with the bytes (one step, no mapping) was slower: a 400 MB build took 160 to 171 ms, not 115 to 122 ms (#227)
		const std::optional<MappableByteCount> mappable = MappableByteCount::Of(byteCount);
		if (mappable && WriteMapped(gl, target, src, *mappable))
		{
			s_mappedUploads.fetch_add(1, std::memory_order_relaxed);
			return 0u;
		}
		// 2^32 bytes or more, or a failed mapping (the data store is still there): the slices write every byte of it
		s_slicedUploads.fetch_add(1, std::memory_order_relaxed);
		return WriteSliced(gl, target, src, byteCount);
	}
} // namespace

std::uint64_t ccGLBufferSlot::LiveBufferCount()
{
	return s_liveBuffers.load(std::memory_order_relaxed);
}

std::uint64_t ccGLBufferSlot::CreatedBufferCount()
{
	return s_createdBuffers.load(std::memory_order_relaxed);
}

std::uint64_t ccGLBufferSlot::MappedUploadCount()
{
	return s_mappedUploads.load(std::memory_order_relaxed);
}

std::uint64_t ccGLBufferSlot::SlicedUploadCount()
{
	return s_slicedUploads.load(std::memory_order_relaxed);
}

ccGLBufferSlot::CountedBuffer::~CountedBuffer()
{
	// the QOpenGLBuffer member frees the GL buffer (see ~ccGLBufferSlot)
	if (m_counted)
	{
		s_liveBuffers.fetch_sub(1, std::memory_order_relaxed);
	}
}

bool ccGLBufferSlot::CountedBuffer::create(QOpenGLBuffer::Type type)
{
	destroy();
	m_buffer = QOpenGLBuffer(type);
	if (!m_buffer.create())
	{
		return false;
	}
	m_counted = true;
	s_liveBuffers.fetch_add(1, std::memory_order_relaxed);
	s_createdBuffers.fetch_add(1, std::memory_order_relaxed);
	return true;
}

void ccGLBufferSlot::CountedBuffer::destroy()
{
	m_buffer.destroy();
	if (m_counted)
	{
		m_counted = false;
		s_liveBuffers.fetch_sub(1, std::memory_order_relaxed);
	}
}

ccGLBufferSlot::ccGLBufferSlot(ccGLCacheList::Seat seat)
    : ccGLBufferSlot(seat, EntryLimit::OneDrawCall)
{
}

// the seat is a proof only: it has no value to keep
ccGLBufferSlot::ccGLBufferSlot(ccGLCacheList::Seat, EntryLimit limit)
    : m_maxEntryCount(limit == EntryLimit::OneDrawCall ? MaxEntryCount : (std::numeric_limits<std::size_t>::max)())
    , m_shareGroup(nullptr)
    , m_stamps{}
    , m_empty(false)
    , m_entryCount(0)
    , m_byteCount(0)
    , m_rebuildCount(0)
{
}

// The QOpenGLBuffer member frees the GL buffer: at once in its own context, queued in its
// share group otherwise, and not at all when the group is already gone.
ccGLBufferSlot::~ccGLBufferSlot() = default;

bool ccGLBufferSlot::isFresh(const Stamps& stamps, std::size_t entryCount) const
{
	if (m_empty)
	{
		// no GL buffer: any share group can use it
		return entryCount == 0 && m_stamps == stamps && CurrentShareGroup() != nullptr;
	}

	// The pointer test alone is not enough: a new group can get the address of a dead one.
	// Qt clears the buffer id when its group dies, so isCreated() is then false.
	return m_buffer.isCreated()
	       && m_shareGroup != nullptr
	       && m_shareGroup == CurrentShareGroup()
	       && m_entryCount == entryCount
	       && m_stamps == stamps;
}

bool ccGLBufferSlot::bind()
{
	return m_buffer.isCreated() && m_buffer.bind();
}

void ccGLBufferSlot::release()
{
	m_buffer.destroy();
	m_shareGroup = nullptr;
	m_stamps     = Stamps{};
	m_empty      = false;
	m_entryCount = 0;
	m_byteCount  = 0;
}

void ccGLBufferSlot::makeEmpty(const Stamps& stamps)
{
	release();
	m_empty = true;
	finish(0, 0, stamps);
}

void ccGLBufferSlot::finish(std::size_t byteCount, std::size_t entryCount, const Stamps& stamps)
{
	m_stamps     = stamps;
	m_entryCount = entryCount;
	m_byteCount  = byteCount;
	++m_rebuildCount;
}

ccGLBufferSlot::Result ccGLBufferSlot::allocate(QOpenGLFunctions_2_1* gl, QOpenGLBuffer::Type type, GLenum usage, std::size_t byteCount, std::size_t entryCount)
{
	const QOpenGLContextGroup* group = CurrentShareGroup();
	assert(gl && group);

	if (ccGLBufferTestHooks::onAllocate)
	{
		ccGLBufferTestHooks::onAllocate();
	}

	// a byte count above the range of GLsizeiptr is refused for every slot
	bool refused = (!gl || !group || entryCount > m_maxEntryCount || byteCount > static_cast<std::size_t>((std::numeric_limits<GLsizeiptr>::max)()));
	if (ccGLBufferTestHooks::failNextAllocation)
	{
		ccGLBufferTestHooks::failNextAllocation = false;
		refused                                 = true;
	}
	if (refused)
	{
		release();
		return Result::AllocationFailed;
	}

	// Every build writes a new GL buffer object; the old one is destroyed first (#227).
	// The data store of an object is written by one build only: a second write-only mapping of a
	// GL_STATIC_DRAW buffer made a driver keep it in system memory, and every later draw of it was slow.
	// release() also clears the description: the content is not valid until the build ends.
	release();
	if (!m_buffer.create(type))
	{
		release();
		return Result::AllocationFailed;
	}
	m_shareGroup = group;

	const GLenum target = static_cast<GLenum>(type);
	if (!m_buffer.bind())
	{
		release();
		return Result::AllocationFailed;
	}

	// QOpenGLBuffer::allocate takes an int: the size goes through glBufferData (GLsizeiptr)
	DropPendingErrors(gl);
	gl->glBufferData(target, static_cast<GLsizeiptr>(byteCount), nullptr, usage);
	if (gl->glGetError() != GL_NO_ERROR)
	{
		// GL_OUT_OF_MEMORY, or a size that the implementation refuses
		gl->glBindBuffer(target, 0);
		release();
		return Result::AllocationFailed;
	}

	return Result::Ok;
}

ccGLBufferSlot::Result ccGLBufferSlot::upload(QOpenGLFunctions_2_1* gl,
                                              QOpenGLBuffer::Type   type,
                                              GLenum                usage,
                                              const void*           src,
                                              std::size_t           byteCount,
                                              std::size_t           entryCount,
                                              const Stamps&         stamps)
{
	const Result result = allocate(gl, type, usage, byteCount, entryCount);
	if (result != Result::Ok)
	{
		return result;
	}

	const GLenum            target = static_cast<GLenum>(type);
	std::optional<unsigned> slices = 0u;
	if (byteCount != 0 && src)
	{
		slices = WriteContent(gl, target, src, byteCount);
	}
	gl->glBindBuffer(target, 0);

	if (!slices)
	{
		// the content of the buffer is not defined: as a failed allocation (#87), the caches take their failure path
		release();
		return Result::AllocationFailed;
	}

	ccGLBufferTestHooks::uploadSliceCount = *slices;
	finish(byteCount, entryCount, stamps);
	return Result::Ok;
}

ccGLBufferSlot::Result ccGLBufferSlot::rebuild(QOpenGLFunctions_2_1* gl,
                                               QOpenGLBuffer::Type   type,
                                               GLenum                usage,
                                               std::size_t           entryCount,
                                               const Stamps&         stamps,
                                               const ccGLRangeFill&  fill)
{
	// the byte count is the entries times the bytes of one entry of the fill: no caller states it.
	// The entries are whole units (the ranges cover the buffer exactly), and the product fits, or the build is refused
	const std::size_t bytesPerEntry = fill.bytesPerEntry();
	if (entryCount % fill.entriesPerUnit() != 0 || entryCount > (std::numeric_limits<std::size_t>::max)() / bytesPerEntry)
	{
		release();
		return Result::AllocationFailed;
	}
	const std::size_t byteCount = entryCount * bytesPerEntry;

	const Result result = allocate(gl, type, usage, byteCount, entryCount);
	if (result != Result::Ok)
	{
		return result;
	}

	const GLenum target = static_cast<GLenum>(type);
	std::optional<MappableByteCount> mappable = MappableByteCount::Of(byteCount);
	if (byteCount != 0 && ccGLBufferTestHooks::forceNextRebuildPieces)
	{
		// the hook only takes the mapping away: it never gives one
		ccGLBufferTestHooks::forceNextRebuildPieces = false;
		mappable.reset();
	}

	if (byteCount != 0 && !mappable)
	{
		// 2^32 bytes or more (#305): range by range through one RAM piece
		const std::optional<unsigned> pieces = FillPieces(gl, target, fill, byteCount);
		gl->glBindBuffer(target, 0);
		if (!pieces)
		{
			release();
			return Result::AllocationFailed;
		}
		ccGLBufferTestHooks::rebuildPieceCount = *pieces;
		finish(byteCount, entryCount, stamps);
		return Result::Ok;
	}

	bool unmapped = true;
	if (byteCount != 0)
	{
		const std::optional<bool> filled = FillMapped(gl, target, fill, *mappable);
		if (!filled)
		{
			// the implementation found no memory for the mapping
			gl->glBindBuffer(target, 0);
			release();
			return Result::AllocationFailed;
		}
		unmapped = *filled;
	}
	if (ccGLBufferTestHooks::failNextUnmap)
	{
		ccGLBufferTestHooks::failNextUnmap = false;
		unmapped                           = false;
	}
	gl->glBindBuffer(target, 0);

	if (!unmapped)
	{
		// the content of the buffer is undefined
		release();
		return Result::UnmapFailed;
	}

	ccGLBufferTestHooks::rebuildPieceCount = 0;
	finish(byteCount, entryCount, stamps);
	return Result::Ok;
}
