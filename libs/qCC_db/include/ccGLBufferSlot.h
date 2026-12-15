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
#include "ccGLCacheList.h"
#include "ccGLRangeFill.h"
#include "qCC_db.h"

// Qt
#include <QOpenGLBuffer>

// System
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>

class QOpenGLContextGroup;
class QOpenGLFunctions_2_1;

//! One cached GL buffer. Generic: it knows nothing about meshes.
/** The slot keeps, with the buffer: the change stamp values of the sources it was built from,
    its entry count, its byte count, and the GL share group of the context that built it.
    A caller asks isFresh() before a draw, and builds the buffer again when the answer is false.

    Each build (upload or rebuild) writes a new GL buffer object; the old one is destroyed before the new one
    is created (#227). So the data store of a GL buffer object is written by one build only, and at the swap
    the slot holds one object at most. The one route is allocate(): the slot has no call that writes a held buffer.
    Not checked here: a caller that binds the buffer (bind) can still write it with its own GL calls.

    The GL buffer is freed only through its QOpenGLBuffer. The destructor and release()
    need no current context, and never make one current.
    upload(), rebuild() and bind() need a current context, on the calling thread.

    A slot is built only with a seat of the list of the GPU stores (ccGLCacheList::Seat, #273): only a store of
    that list has one, so the "Refresh GPU cache" command reaches every class that holds a slot.
**/
class QCC_DB_LIB_API ccGLBufferSlot
{
  public:
	//! Change stamp values of the sources of the buffer (unused entries are 0)
	using Stamps = std::array<std::uint64_t, 4>;

	//! Largest entry count of a buffer of this class: one draw call takes a signed 32-bit count
	/** A ccGLSplitDrawBufferSlot has no such limit. **/
	static constexpr std::size_t MaxEntryCount = 2147483647;

	//! Largest byte count of one glBufferSubData call of the sliced route of upload() (64 MiB)
	static constexpr std::size_t UploadSliceBytes = std::size_t(64) << 20;

	//! How upload() and rebuild() write the bytes of a buffer
	enum class WriteRoute
	{
		Mapped, //!< one write-only mapping (glMapBuffer); for upload(), the sliced route when the mapping fails
		Sliced  //!< glBufferSubData, in order: upload() in slices of UploadSliceBytes, rebuild() in pieces of RebuildPieceBytes
	};

	//! Smallest byte count that upload() and rebuild() write on the sliced route only: 2^32 (#305)
	/** A buffer of 2^32 bytes or more written through one mapping got only its first (size mod 2^32) bytes onto the GPU
	    (RTX 4090, driver 610.88): exactly 2^32 bytes drew nothing. glGetBufferSubData still read the right bytes.
	    The same buffers written by slices drew every byte (TestLargeBufferDraw, CC_TEST_LARGE_GL=1).
	**/
	static constexpr std::uint64_t SlicedOnlyWriteBytes = std::uint64_t(1) << 32;

	//! The route of upload() and rebuild() for a buffer of 'byteCount' bytes: the one place of the rule (no GL call)
	static constexpr WriteRoute RouteOfWrite(std::uint64_t byteCount)
	{
		return byteCount >= SlicedOnlyWriteBytes ? WriteRoute::Sliced : WriteRoute::Mapped;
	}

	//! Size of the one RAM piece of the sliced route of rebuild(): each range of units is filled there, then sent (64 MiB)
	/** A piece holds a whole number of units, one at least. **/
	static constexpr std::size_t RebuildPieceBytes = UploadSliceBytes;

	//! Usage hint of the buffers of every whole-object cache (mesh vertex, mesh index, cloud)
	/** Each build writes the whole buffer, then many frames draw it: the driver may keep it in VRAM.
	    With GL_DYNAMIC_DRAW a 5.5 GB mesh cache stayed in system memory: a lit frame took 24x longer (#130).
	**/
	static constexpr GLenum CacheUsage = GL_STATIC_DRAW;

	//! A slot of a store of the list of the GPU stores
	/** \param seat the seat of the store (ccGLCacheList::Listed gives it to the constructor of the store) **/
	explicit ccGLBufferSlot(ccGLCacheList::Seat seat);
	~ccGLBufferSlot();

	ccGLBufferSlot(const ccGLBufferSlot&)            = delete;
	ccGLBufferSlot& operator=(const ccGLBufferSlot&) = delete;

	//! True when the buffer exists in the current share group, isCreated() is true,
	//! and the stored stamps and entry count equal the arguments.
	/** For an empty slot (see makeEmpty): true when entryCount is 0 and the stamps are equal.
	    False with no current context.
	**/
	bool isFresh(const Stamps& stamps, std::size_t entryCount) const;

	//! Makes the slot empty: no GL buffer, 0 entries, and fresh for 'stamps' (nothing to draw)
	/** Releases the buffer; no GL call, no current context needed.
	    It counts as a build: rebuildCount() grows by one. bind() returns false.
	    release(), upload() and rebuild() end the empty state.
	**/
	void makeEmpty(const Stamps& stamps);

	//! Result of upload() and rebuild()
	enum class Result
	{
		Ok,
		AllocationFailed, //!< no GL memory, a GL error at the allocation or after the slices of upload() (#87), or more entries than the slot takes (MaxEntryCount; none for a ccGLSplitDrawBufferSlot)
		UnmapFailed       //!< glUnmapBuffer returned GL_FALSE: the content is lost, try again later
	};

	//! Replaces the buffer by a new one, sized with glBufferData, then copies src into it. Leaves the binding at 0.
	/** RouteOfWrite(byteCount) picks the route; no caller picks it.
	    Below SlicedOnlyWriteBytes the copy goes through one write-only mapping (glMapBuffer): the mapped route.
	    With glBufferSubData the next draw of a large buffer waited for the copy (#204).
	    When the mapping fails (no pointer, or glUnmapBuffer returns GL_FALSE), the same call writes every byte again
	    with glBufferSubData, in slices of UploadSliceBytes, in order: the sliced route.
	    From SlicedOnlyWriteBytes on, the sliced route alone writes the bytes, with no mapping (#305). The result is Ok,
	    unless GL reports an error after the slices (a driver can report GL_OUT_OF_MEMORY there, #87): then AllocationFailed.
	    MappedUploadCount() and SlicedUploadCount() tell which route ran.
	    On a failure the buffer is released.
	    \param gl the GL functions of the current context
	    \param type vertex buffer or index buffer
	    \param usage GL usage hint (GL_STATIC_DRAW, GL_DYNAMIC_DRAW...)
	    \param src byteCount bytes (not read if byteCount is 0)
	    \param byteCount size of the buffer
	    \param entryCount number of entries (kept for isFresh and entryCount)
	    \param stamps values kept for isFresh
	**/
	Result upload(QOpenGLFunctions_2_1* gl,
	              QOpenGLBuffer::Type   type,
	              GLenum                usage,
	              const void*           src,
	              std::size_t           byteCount,
	              std::size_t           entryCount,
	              const Stamps&         stamps);

	//! Replaces the buffer by a new one of entryCount entries, sizes it, and fills it with 'fill'. Leaves the binding at 0.
	/** The byte count is entryCount * fill.bytesPerEntry(): no caller states it, so it cannot disagree with the unit of
	    the fill. entryCount must be a whole number of units of 'fill' (else AllocationFailed, with no GL buffer).
	    RouteOfWrite(byteCount) picks the route; no caller picks it.
	    Below SlicedOnlyWriteBytes: the buffer is mapped write-only, fill writes every unit into the mapping in one range,
	    then the buffer is unmapped (the mapped route).
	    From SlicedOnlyWriteBytes on (#305): fill writes one range of units into one RAM piece of RebuildPieceBytes, the piece
	    goes to the buffer with glBufferSubData, and the same piece takes the next range (the sliced route; no RAM copy of
	    the whole buffer). GL is asked for its error after the last piece: an error gives AllocationFailed.
	    On a failure the buffer is released.
	    'fill' runs on the calling thread and must write every byte of each range. It is not called if byteCount is 0.
	    It can hand the memory to worker threads, if it waits for them. It must not call GL.
	**/
	Result rebuild(QOpenGLFunctions_2_1* gl,
	               QOpenGLBuffer::Type   type,
	               GLenum                usage,
	               std::size_t           entryCount,
	               const Stamps&         stamps,
	               const ccGLRangeFill&  fill);

	//! Binds the buffer (the caller resets the binding)
	/** \return false if the buffer does not exist
	 **/
	bool bind();

	//! Destroys the QOpenGLBuffer; safe with no current context
	/** The rebuild count stays.
	 **/
	void release();

	//! Number of entries of the buffer (0 if it does not exist)
	inline std::size_t entryCount() const
	{
		return m_entryCount;
	}

	//! Size of the buffer in bytes (own count; never QOpenGLBuffer::size())
	inline std::size_t byteCount() const
	{
		return m_byteCount;
	}

	//! Number of upload() and rebuild() calls that returned Ok
	inline unsigned rebuildCount() const
	{
		return m_rebuildCount;
	}

	//! Number of GL buffer objects that slots hold: created by a slot, not yet destroyed by it (#59)
	/** Every slot of the process counts (mesh, cloud and spare slots). A buffer counts from its creation until
	    release(), the next build of its slot, or the end of its slot. A buffer that Qt freed with its share group
	    counts until then too. GL thread only, like the slots; the counter itself is atomic.
	**/
	static std::uint64_t LiveBufferCount();

	//! Number of GL buffer objects that the slots of the process created, from its start (never goes down; #227)
	/** Every slot of the process counts. With LiveBufferCount it shows a build that replaced the buffer object of its slot:
	    this count grows by one and LiveBufferCount stays. GL thread only, like the slots; the counter itself is atomic.
	**/
	static std::uint64_t CreatedBufferCount();

	//! Number of upload() calls of the process that wrote their bytes through the mapping (the mapped route)
	/** Every slot of the process counts. An upload of 0 bytes writes nothing and counts in neither route.
	    GL thread only, like the slots; the counter itself is atomic. A reader takes the difference of two readings.
	**/
	static std::uint64_t MappedUploadCount();
	//! Number of upload() calls of the process that wrote their bytes with glBufferSubData (the sliced route: the mapping failed,
	//! or the buffer has SlicedOnlyWriteBytes or more), also when GL then reported an error (AllocationFailed)
	/** See MappedUploadCount. **/
	static std::uint64_t SlicedUploadCount();

  protected:
	//! How many entries a buffer of the slot can hold
	enum class EntryLimit
	{
		OneDrawCall, //!< at most MaxEntryCount: one draw call can take every entry
		None         //!< any count (the byte count is a GLsizeiptr): see ccGLSplitDrawBufferSlot
	};
	ccGLBufferSlot(ccGLCacheList::Seat seat, EntryLimit limit);

  private:
	//! Destroys the buffer, then creates, binds and sizes a new one (#227). On Ok the new buffer is bound.
	/** The only route to a write of the buffer of the slot: upload() and rebuild() write what this call created. **/
	Result allocate(QOpenGLFunctions_2_1* gl, QOpenGLBuffer::Type type, GLenum usage, std::size_t byteCount, std::size_t entryCount);
	//! Stores the description of a finished build
	void finish(std::size_t byteCount, std::size_t entryCount, const Stamps& stamps);

	//! The GL buffer of a slot: the one place that creates and destroys it, so LiveBufferCount follows each creation and end
	class QCC_DB_LIB_API CountedBuffer
	{
	  public:
		CountedBuffer() = default;
		~CountedBuffer();

		CountedBuffer(const CountedBuffer&)            = delete;
		CountedBuffer& operator=(const CountedBuffer&) = delete;

		//! Destroys the held buffer, then creates a buffer of 'type' (needs a current context). False: no buffer.
		bool create(QOpenGLBuffer::Type type);
		//! Destroys the held buffer (QOpenGLBuffer::destroy)
		void destroy();

		bool isCreated() const
		{
			return m_buffer.isCreated();
		}
		QOpenGLBuffer::Type type() const
		{
			return m_buffer.type();
		}
		bool bind()
		{
			return m_buffer.bind();
		}

	  private:
		QOpenGLBuffer m_buffer;
		//! Whether m_buffer is in LiveBufferCount (set by a successful create, cleared by destroy)
		bool m_counted = false;
	};

	CountedBuffer m_buffer;
	//! Largest entry count of a build (MaxEntryCount, or no limit)
	const std::size_t m_maxEntryCount;
	//! Share group of the context that created the buffer (compared, never dereferenced)
	const QOpenGLContextGroup* m_shareGroup;
	Stamps                     m_stamps;
	//! Set by makeEmpty only (then there is no GL buffer); release() clears it
	bool                       m_empty;
	std::size_t                m_entryCount;
	std::size_t                m_byteCount;
	unsigned                   m_rebuildCount;
};

//! A slot whose buffer can hold more entries than one GL draw call takes
/** GL sizes a buffer in bytes (GLsizeiptr: 64-bit on a 64-bit build), so one buffer holds them; only a draw call is limited.
    Unchecked here: the owner draws such a buffer through ccGLDrawSplit, which keeps each draw call within the limit.
    The slots of the cloud cache are of this class (#212). The mesh caches use ccGLBufferSlot: their draws make one call.
**/
class QCC_DB_LIB_API ccGLSplitDrawBufferSlot : public ccGLBufferSlot
{
  public:
	//! See ccGLBufferSlot::ccGLBufferSlot
	explicit ccGLSplitDrawBufferSlot(ccGLCacheList::Seat seat)
	    : ccGLBufferSlot(seat, EntryLimit::None)
	{
	}
};

//! The slots of an array member of a store: 'Count' slots of the class 'Slot', each built with the seat of the store
/** A slot has no default constructor, so an array of slots is built from this call (no slot is copied or moved). **/
template <class Slot, std::size_t Count>
std::array<Slot, Count> ccGLMakeSlots(ccGLCacheList::Seat seat);

//! A QOpenGLBuffer that only a store of the list of the GPU stores can build (#273)
/** For the code of upstream that works on a QOpenGLBuffer itself: the chunk VBOs of a cloud (ccPointCloud::VBO).
    Other code holds its buffers in ccGLBufferSlot. The base class is private: no code can copy the handle of the
    buffer into a QOpenGLBuffer that is outside a store. The functions of QOpenGLBuffer that the VBOs call are here.
    destroy() needs no current context (QOpenGLBuffer queues the buffer in its share group).
**/
class ccGLListedBuffer : private QOpenGLBuffer
{
  public:
	//! \param seat the seat of the store that holds the buffer
	ccGLListedBuffer(ccGLCacheList::Seat seat, QOpenGLBuffer::Type type)
	    : QOpenGLBuffer(type)
	{
		static_cast<void>(seat);
	}

	ccGLListedBuffer(const ccGLListedBuffer&)            = delete;
	ccGLListedBuffer& operator=(const ccGLListedBuffer&) = delete;

	using QOpenGLBuffer::allocate;
	using QOpenGLBuffer::bind;
	using QOpenGLBuffer::create;
	using QOpenGLBuffer::destroy;
	using QOpenGLBuffer::isCreated;
	using QOpenGLBuffer::release;
	using QOpenGLBuffer::setUsagePattern;
	using QOpenGLBuffer::size;
	using QOpenGLBuffer::write;
};

//! Failure injection for the tests of ccGLBufferSlot and of the caches that hold slots (GL thread only)
struct QCC_DB_LIB_API ccGLBufferTestHooks
{
	//! The next build of a box table (of a cloud cache, or ccMeshIndexCache::blockBoxes) fails as with std::bad_alloc, then the flag resets
	static bool failNextBoxTable;
	//! The next upload() or rebuild() returns AllocationFailed, then the flag resets
	static bool failNextAllocation;
	//! The next rebuild() on the mapped route returns UnmapFailed, then the flag resets
	static bool failNextUnmap;
	//! The next rebuild() of at least 1 byte takes the sliced route (its pieces), whatever its size, then the flag resets
	/** Only toward the sliced route: no hook gives a mapping to a buffer of SlicedOnlyWriteBytes or more. **/
	static bool forceNextRebuildPieces;
	//! Bytes of the RAM piece of the sliced route of rebuild(); 0: ccGLBufferSlot::RebuildPieceBytes (stays until reset)
	static std::size_t rebuildPieceBytes;
	//! Number of pieces of the last rebuild() that returned Ok: 0 on the mapped route (written by rebuild(), never read by it)
	static unsigned rebuildPieceCount;
	//! The next upload() of at least 1 byte gets no mapping (as when glMapBuffer returns null: it is not called), then the flag resets
	/** That upload writes through the sliced route. **/
	static bool failNextUploadMap;
	//! The next upload() of at least 1 byte maps and copies, then takes its unmap as failed (as when glUnmapBuffer returns GL_FALSE), then the flag resets
	/** That upload writes every byte again through the sliced route. **/
	static bool failNextUploadUnmap;
	//! The next sliced route of upload() ends with one more glBufferSubData call, out of the range of the buffer, then the flag resets
	/** So GL reports an error after the slices, as a driver that reports GL_OUT_OF_MEMORY at a slice, not at glBufferData (#87).
	    Only the sliced route reads it: set failNextUploadMap or failNextUploadUnmap too.
	**/
	static bool failNextUploadSlices;
	//! The next creation of a per-frame VBO of the mesh shader path (ccGenericMesh::drawMeOnly) fails, then the flag resets
	/** The mark of that failure stays for the process (as a real failure): a test that sets it needs a process of its own. **/
	static bool failNextMeshStreamBufferCreation;
	//! Number of glBufferSubData calls of the last upload() that returned Ok: 0 on the mapped route (written by upload(), never read by it)
	static unsigned uploadSliceCount;
	//! Called at the start of each buffer allocation of upload() and rebuild(), when set (the tests observe the state then)
	static std::function<void()> onAllocate;
	//! Chunk VBOs of a cloud (ccPointCloud::updateVBOs) that still build before one fails; -1: no failure (#114)
	/** N >= 0: the next N builds of a chunk VBO run, then one fails as a GL allocation failure, then the value is -1. **/
	static int cloudChunkVBOBuildsBeforeFailure;
	//! The next growth of the table of the chunk VBOs of a cloud (ccPointCloud::updateVBOs) fails as with no memory, then the flag resets (#273)
	/** The cloud then has the failed state of its VBOs, with no VBO built. **/
	static bool failNextCloudVBOTableResize;
	//! Chunk VBO objects of all clouds that exist now: +1 per construction, -1 per destruction (#114)
	/** A value below 0 shows an object destroyed twice. Atomic: a cloud can go on any thread. **/
	static std::atomic<int> cloudChunkVBOsAlive;
};

//! Sets the GL_ARRAY_BUFFER and GL_ELEMENT_ARRAY_BUFFER bindings to 0 when it goes out of scope
/** A cache's 'prepare' holds one for its whole body, so every return path leaves both bindings at 0.
    With gl == nullptr it makes no GL call.
**/
class QCC_DB_LIB_API ccGLBindingReset
{
  public:
	explicit ccGLBindingReset(QOpenGLFunctions_2_1* gl)
	    : m_gl(gl)
	{
	}
	~ccGLBindingReset();

	ccGLBindingReset(const ccGLBindingReset&)            = delete;
	ccGLBindingReset& operator=(const ccGLBindingReset&) = delete;

  private:
	QOpenGLFunctions_2_1* m_gl;
};

namespace ccGLBufferSlotDetail
{
	//! One slot of ccGLMakeSlots (the index only repeats the call)
	template <class Slot>
	Slot MakeSlot(ccGLCacheList::Seat seat, std::size_t)
	{
		return Slot(seat);
	}

	template <class Slot, std::size_t... Index>
	std::array<Slot, sizeof...(Index)> MakeSlots(ccGLCacheList::Seat seat, std::index_sequence<Index...>)
	{
		return {{MakeSlot<Slot>(seat, Index)...}};
	}
} // namespace ccGLBufferSlotDetail

template <class Slot, std::size_t Count>
std::array<Slot, Count> ccGLMakeSlots(ccGLCacheList::Seat seat)
{
	return ccGLBufferSlotDetail::MakeSlots<Slot>(seat, std::make_index_sequence<Count>());
}
