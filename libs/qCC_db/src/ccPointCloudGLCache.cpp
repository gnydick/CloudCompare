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

#include "../include/ccPointCloudGLCache.h"

// Local
#include "../include/ccAdvancedTypes.h"
#include "../include/ccChunk.h"
#include "../include/ccGLDrawStats.h"
#include "../include/ccGLMemoryResidency.h"
#include "../include/ccLog.h"
#include "../include/ccMeshBufferFill.h"
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"

// CCCoreLib
#include <CCConst.h>

// Qt
#include <QOpenGLFunctions_2_1>

// System
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

// every switch over ccCloudBufferKind below names each kind (a new kind is a compile error until each switch handles it)
#include "../include/ccSwitchCoversEnum.h"

// direct uploads: the source array already has the layout of the buffer
static_assert(sizeof(PointCoordinateType) == sizeof(GLfloat), "the position buffer holds GL_FLOAT values");
static_assert(sizeof(CCVector3) == 3 * sizeof(PointCoordinateType), "the point array is uploaded as it is: 3 coordinates per point");
static_assert(sizeof(ccColor::Rgba) == 4 * sizeof(ColorCompType) && sizeof(ColorCompType) == sizeof(GLubyte), "the color array is uploaded as it is: 4 GL_UNSIGNED_BYTE per color");
static_assert(std::is_same<decltype(std::declval<const CCCoreLib::ScalarField&>().getLocalValues()), const float*>::value && sizeof(float) == sizeof(GLfloat),
              "the SF values are uploaded as they are: 1 GL_FLOAT per point");
// the index lists of the visible kinds are uploaded as they are: 1 GL_UNSIGNED_INT per entry
static_assert(sizeof(unsigned) == sizeof(GLuint), "the visible index lists are uploaded as they are: 1 GL_UNSIGNED_INT per point");
// a mask of ccCloudBufferBit values is an unsigned
static_assert(static_cast<unsigned>(ccCloudBufferKind::Count) <= 32, "every kind has a bit in an unsigned");

namespace
{
	using Kind    = ccCloudBufferKind;
	using Prepare = ccCloudCachePrepare;
	using Stamps  = ccGLBufferSlot::Stamps;
	using Values  = ccGLCacheFailureState::Values;

	constexpr std::size_t KindCount = static_cast<std::size_t>(Kind::Count);
	constexpr unsigned    AllKinds  = (1u << KindCount) - 1u;

	// codes of the warnings (the memory of the warnings keeps one entry per code)
	constexpr int ShortColorsCode  = 1;
	constexpr int ShortNormalsCode = 2;
	constexpr int ShortSFCode      = 3;
	constexpr int UnknownKindCode  = 4;
	constexpr int UnmapCode        = 5;
	constexpr int BindCode         = 6;
	constexpr int BoxTableCode     = 7;
	constexpr int ShortVisibilityCode = 8;
	constexpr int VisibleStepCode     = 9;

	//! Whether a kind is a visible kind (an element buffer of point numbers, #202)
	constexpr bool IsVisibleKind(Kind kind)
	{
		return kind == Kind::VisibleIndex || kind == Kind::VisibleStepIndex;
	}
	constexpr unsigned VisibleKinds = ccCloudBufferBit(Kind::VisibleIndex) | ccCloudBufferBit(Kind::VisibleStepIndex);

	//! The points that a draw of step 'step' sends and the visibility table shows, in ascending order (#202)
	/** The one rule of the visible kinds. The points of the draw are those of the old path's stride draw: per block of
	    ccChunk::SIZE points, the first floor(blockSize / step) points of step 'step' (every point for a step of 1).
	    A point is kept when its entry is CCCoreLib::POINT_VISIBLE (the test of the old path's program and glBegin loop).
	    'blockStarts' gets blockCount + 1 entries: entry b is the number of kept points before block b.
	    \throws std::bad_alloc (the outputs are then unspecified)
	**/
	void MakeVisibleSequence(const ccGenericPointCloud::VisibilityTableType& visibility,
	                         std::size_t                                     pointCount,
	                         unsigned                                        step,
	                         std::vector<unsigned>&                          indexes,
	                         std::vector<std::size_t>&                       blockStarts)
	{
		assert(step >= 1 && visibility.size() >= pointCount);
		const std::size_t blockCount = (pointCount + ccChunk::SIZE - 1) / ccChunk::SIZE;
		indexes.clear();
		blockStarts.assign(blockCount + 1, 0);
		for (std::size_t b = 0; b < blockCount; ++b)
		{
			blockStarts[b]          = indexes.size();
			const std::size_t start = b * ccChunk::SIZE;
			const std::size_t sent  = std::min<std::size_t>(ccChunk::SIZE, pointCount - start) / step; // equivalent to floor
			for (std::size_t k = 0; k < sent; ++k)
			{
				const std::size_t i = start + k * step;
				if (visibility[i] == CCCoreLib::POINT_VISIBLE)
				{
					indexes.push_back(static_cast<unsigned>(i));
				}
			}
		}
		blockStarts[blockCount] = indexes.size();
	}

	const char* KindName(Kind kind)
	{
		switch (kind)
		{
		case Kind::Position:
			return "positions";
		case Kind::Color:
			return "RGBA colors";
		case Kind::SF:
			return "scalar field values";
		case Kind::NormalIndex:
			return "normals";
		case Kind::NormalVector:
			return "normal vectors";
		case Kind::VisibleIndex:
			return "visible points";
		case Kind::VisibleStepIndex:
			return "visible points of a decimated draw";
		case Kind::Count:
			break;
		}
		return "unknown";
	}

	//! Bytes per entry of a kind
	std::size_t BytesPerEntry(Kind kind)
	{
		switch (kind)
		{
		case Kind::Position:
			return sizeof(CCVector3);
		case Kind::Color:
			return sizeof(ccColor::Rgba);
		case Kind::SF:
			return sizeof(float);
		case Kind::NormalIndex:
			return sizeof(float);
		case Kind::NormalVector:
			return sizeof(CCVector3);
		case Kind::VisibleIndex:
		case Kind::VisibleStepIndex:
			return sizeof(GLuint);
		case Kind::Count:
			break;
		}
		assert(false);
		return 0;
	}

	//! Text of a warning. Each one says that the cloud still draws, on the old path.
	QString Warning(const ccPointCloud& cloud, const QString& reason)
	{
		return QString("[Cloud GPU cache] Cloud '%1' is drawn without GPU cache: %2").arg(cloud.getName(), reason);
	}

	QString AllocationFailureReason(Kind kind)
	{
		return QString("not enough GPU memory for a buffer (%1)").arg(KindName(kind));
	}

	//! Counts one build of a kind in the statistics record
	void CountBuild(ccGLDrawStats& stats, Kind kind, std::size_t bytes)
	{
		stats.bytesBufferBuilds += bytes;
		switch (kind)
		{
		case Kind::Position:
			++stats.buildsPosition;
			return;
		case Kind::Color:
			++stats.buildsColor;
			return;
		case Kind::SF:
			++stats.buildsSF;
			return;
		case Kind::NormalIndex:
			++stats.buildsNormal;
			return;
		case Kind::NormalVector:
			// no build counter of its own in the record (its uint32 counters come in pairs): the bytes above count it;
			// rebuildCount(NormalVector) counts its builds
			return;
		case Kind::VisibleIndex:
		case Kind::VisibleStepIndex:
			// no build counter of their own either: the bytes above count them; rebuildCount counts their builds
			return;
		case Kind::Count:
			break;
		}
		assert(false);
	}
} // namespace

struct ccPointCloudGLCache::Sources
{
	std::uint64_t points  = 0;
	std::uint64_t colors  = 0;
	std::uint64_t normals = 0;
	//! Values stamp of the displayed SF (0 when none is displayed). Not its change stamp: no buffer of this cache reads
	//! a display parameter of the SF (the display program reads them at the draw, #227)
	std::uint64_t sfValuesStamp = 0;
	std::uint64_t visibilityStamp = 0;

	const RGBAColorsTableType*   colorTable  = nullptr;
	const NormsIndexesTableType* normalTable = nullptr;
	const ccScalarField*         sf          = nullptr; //!< the displayed SF
	//! The visibility table, read through a const reference: a read never touches its stamp
	const ccGenericPointCloud::VisibilityTableType* visibility = nullptr;
	std::size_t                  pointCount  = 0;
	//! The step of VisibleStepIndex (the argument of 'prepare' or canTry; read with that kind only)
	unsigned visibleStep = 1;

	//! Values of the failed mark
	Values markValues() const
	{
		return Values{points, colors, normals, sfValuesStamp, pointCount, visibilityStamp};
	}

	//! Change stamp values that the buffer of a kind is built from
	Stamps stamps(Kind kind) const
	{
		switch (kind)
		{
		case Kind::Position:
			return Stamps{points, 0, 0, 0};
		case Kind::Color:
			return Stamps{colors, 0, 0, 0};
		case Kind::SF:
			return Stamps{sfValuesStamp, 0, 0, 0};
		case Kind::NormalIndex:
		case Kind::NormalVector:
			return Stamps{normals, 0, 0, 0};
		case Kind::VisibleIndex:
			return Stamps{visibilityStamp, pointCount, 1, 0};
		case Kind::VisibleStepIndex:
			return Stamps{visibilityStamp, pointCount, visibleStep, 0};
		case Kind::Count:
			break;
		}
		assert(false);
		return Stamps{};
	}
};

ccPointCloudGLCache::ccPointCloudGLCache(ccGLCacheList::Seat seat, ccPointCloud& cloud)
    : m_cloud(cloud)
    , m_slots(ccGLMakeSlots<ccGLSplitDrawBufferSlot, static_cast<std::size_t>(ccCloudBufferKind::Count)>(seat))
    , m_use(ccGLProcessMemoryResidency())
    , m_reservation(ccGLProcessMemoryResidency(), cloud.glResidencyKey())
{
	// a target drawn earlier in the frame gives back at the end of the paint (no GL call: the slots release through QOpenGLBuffer)
	m_reservation.setOnEvict([this]() { evictIfRequested(); });
	// B-3: the kinds that no draw uses give their room first
	m_reservation.setUnused([this](bool ownAsk) { return unusedBytes(ownAsk); }, [this](bool ownAsk) { trimUnused(ownAsk); });
}

std::uint64_t ccPointCloudGLCache::unusedBytes(bool ownAsk) const
{
	const unsigned used  = m_use.usedKinds(ownAsk);
	std::uint64_t  bytes = 0;
	for (std::size_t i = 0; i < KindCount; ++i)
	{
		if (!(used & ccCloudBufferBit(static_cast<Kind>(i))))
		{
			bytes += m_slots[i].byteCount();
		}
	}
	return bytes;
}

void ccPointCloudGLCache::trimUnused(bool ownAsk)
{
	const unsigned used = m_use.usedKinds(ownAsk);
	for (std::size_t i = 0; i < KindCount; ++i)
	{
		const Kind kind = static_cast<Kind>(i);
		if (!(used & ccCloudBufferBit(kind)))
		{
			// the kinds that a draw asks for stay: all or none holds for them
			m_slots[i].release();
			if (kind == Kind::Position)
			{
				// the table belongs to the Position buffer: it goes with it
				m_boxes.clear();
			}
			if (VisibleSequence* sequence = visibleSequence(kind))
			{
				// the block starts belong to the buffer: they go with it
				*sequence = VisibleSequence();
			}
		}
	}
	settleReservation();
}

// the slots free their buffers through QOpenGLBuffer: no GL call is made here.
// The reservation gives its bytes back in its own destructor.
ccPointCloudGLCache::~ccPointCloudGLCache() = default;

ccPointCloudGLCache::Sources ccPointCloudGLCache::readSources() const
{
	Sources s;

	// the stamps first: a change that lands during the reads below gives one more rebuild
	s.points                       = m_cloud.pointsStamp().current();
	s.colors                       = m_cloud.colorsStamp().current();
	s.normals                      = m_cloud.normalsStamp().current();
	const ccScalarField::Shared sf = m_cloud.getCurrentDisplayedScalarField();
	s.sfValuesStamp                = sf ? sf->valuesStamp().current() : 0;
	// through const access: a non-const access counts as a write
	const ccPointCloud& cloud = m_cloud;
	s.visibilityStamp         = cloud.visibilityStamp().current();

	// the cloud keeps its tables and its displayed SF alive during a 'prepare' call
	s.colorTable  = m_cloud.rgbaColors().get();
	s.normalTable = m_cloud.normals().get();
	s.sf          = sf.get();
	s.visibility  = &cloud.getTheVisibilityArray();
	s.pointCount  = m_cloud.size();

	return s;
}

ccPointCloudGLCache::VisibleSequence* ccPointCloudGLCache::visibleSequence(ccCloudBufferKind kind)
{
	return const_cast<VisibleSequence*>(std::as_const(*this).visibleSequence(kind));
}

const ccPointCloudGLCache::VisibleSequence* ccPointCloudGLCache::visibleSequence(ccCloudBufferKind kind) const
{
	switch (kind)
	{
	case Kind::VisibleIndex:
		return &m_visible[0];
	case Kind::VisibleStepIndex:
		return &m_visible[1];
	case Kind::Position:
	case Kind::Color:
	case Kind::SF:
	case Kind::NormalIndex:
	case Kind::NormalVector:
	case Kind::Count:
		break;
	}
	return nullptr;
}

const std::vector<std::size_t>& ccPointCloudGLCache::visibleBlockStarts(ccCloudBufferKind kind) const
{
	static const std::vector<std::size_t> None;
	const VisibleSequence*                sequence = visibleSequence(kind);
	return sequence ? sequence->blockStarts : None;
}

std::size_t ccPointCloudGLCache::entryCountFor(ccCloudBufferKind kind, const Sources& s) const
{
	if (const VisibleSequence* sequence = visibleSequence(kind))
	{
		// the sequence made for these sources by updateVisibleSequences (none: no entry)
		return sequence->key == s.stamps(kind) && !sequence->blockStarts.empty() ? sequence->blockStarts.back() : 0;
	}
	return s.pointCount;
}

bool ccPointCloudGLCache::updateVisibleSequences(const Sources& s, unsigned kindBits)
{
	for (Kind kind : {Kind::VisibleIndex, Kind::VisibleStepIndex})
	{
		if (!(kindBits & ccCloudBufferBit(kind)))
		{
			continue;
		}
		VisibleSequence&  sequence = *visibleSequence(kind);
		const Stamps      key      = s.stamps(kind);
		const std::size_t slot     = static_cast<std::size_t>(kind);
		if (sequence.key == key && !sequence.blockStarts.empty() && m_slots[slot].isFresh(key, sequence.blockStarts.back()))
		{
			continue;
		}
		// the checks of 'prepare' passed: the table holds one entry per point, and the step of VisibleStepIndex is 2 or more
		sequence = VisibleSequence();
		try
		{
			MakeVisibleSequence(*s.visibility, s.pointCount, kind == Kind::VisibleIndex ? 1u : s.visibleStep, sequence.indexes, sequence.blockStarts);
		}
		catch (const std::bad_alloc&)
		{
			sequence = VisibleSequence();
			return false;
		}
		sequence.key = key;
	}
	return true;
}

const ccGLBufferSlot* ccPointCloudGLCache::slotOf(ccCloudBufferKind kind) const
{
	const std::size_t k = static_cast<std::size_t>(kind);
	return k < KindCount ? &m_slots[k] : nullptr;
}

bool ccPointCloudGLCache::bind(ccCloudBufferKind kind)
{
	const std::size_t k = static_cast<std::size_t>(kind);
	return k < KindCount && m_slots[k].bind();
}

bool ccPointCloudGLCache::bindForDraw(ccCloudBufferKind kind)
{
	if (bind(kind))
	{
		return true;
	}
	assert(false);
	if (m_failure.warningIsDue(BindCode, Values{}))
	{
		ccLog::Warning(QString("[Cloud GPU cache] Cloud '%1' draws nothing: the buffer (%2) cannot be bound").arg(m_cloud.getName(), KindName(kind)));
	}
	return false;
}

void ccPointCloudGLCache::releaseListed()
{
	release();
}

std::size_t ccPointCloudGLCache::listedBytes() const
{
	return byteCount();
}

ccGLCacheList::Owner ccPointCloudGLCache::listedOwner() const
{
	return ccGLCacheList::Owner(&m_cloud);
}

void ccPointCloudGLCache::release()
{
	releaseBuffers();
	m_failure.clear();
	m_refusedBytes = 0;
}

void ccPointCloudGLCache::releaseBuffers()
{
	for (ccGLBufferSlot& slot : m_slots)
	{
		slot.release();
	}
	// the table belongs to the Position buffer: it goes with it
	m_boxes.clear();
	// the sequences belong to the visible buffers: they go with them
	m_visible.fill(VisibleSequence());
	// no buffer, no byte of the budget
	m_reservation.clear();
}

bool ccPointCloudGLCache::markHolds(const Sources& s)
{
	if (!m_failure.isMarked(s.markValues()))
	{
		// no mark, or a mark that a change of a value cleared
		m_refusedBytes = 0;
		return false;
	}
	// a mark of the budget: the next build tries again when the reservation can fit the cloud
	// (another holder released its bytes, the limit rose, or a lower-ranked holder can be evicted)
	if (m_refusedBytes != 0 && m_reservation.canFit(m_refusedBytes))
	{
		m_failure.clearMark();
		m_refusedBytes = 0;
		return false;
	}
	return true;
}

bool ccPointCloudGLCache::hasFailedMark()
{
	return markHolds(readSources());
}

void ccPointCloudGLCache::refuseByBudget(const Sources& s, std::uint64_t retryBytes, std::uint64_t askedBytes)
{
	// resident with all its points or with none
	releaseBuffers();
	m_failure.setMark(s.markValues());
	m_refusedBytes                = retryBytes;
	const ccGLMemoryBudget& budget = m_reservation.budget();
	ccLog::Warning(QString("[Cloud GPU cache] Cloud '%1' is not resident on the GPU: it asks for %2 bytes, the budget is %3 bytes, %4 bytes in use (it draws fewer points)")
	                   .arg(m_cloud.getName())
	                   .arg(askedBytes)
	                   .arg(budget.limit())
	                   .arg(budget.inUse()));
}

bool ccPointCloudGLCache::evictIfRequested()
{
	if (!m_reservation.evictRequested())
	{
		return false;
	}
	// all or none: every buffer goes; the cloud tries again when its bytes can fit
	const std::uint64_t held = m_reservation.bytes();
	releaseBuffers(); // drops the request
	m_failure.setMark(readSources().markValues());
	m_refusedBytes = held;
	return true;
}

void ccPointCloudGLCache::settleReservation()
{
	// a shrink: the reservation of 'prepare' covered the peak of its builds, so byteCount() is at most that
	if (!m_reservation.resize(byteCount()))
	{
		// unreachable while every build stays within the bytes reserved for it; all or none if it ever happens
		assert(false);
		releaseBuffers();
	}
}

void ccPointCloudGLCache::buildBoxes(const Sources& s)
{
	m_boxes.clear();
	// a draw range cannot name every point of a cloud above the GL range: no table, so no culling
	if (s.pointCount == 0 || !ccBlockBoxes::RangesFit(s.pointCount))
	{
		return;
	}
	try
	{
		if (ccGLBufferTestHooks::failNextBoxTable)
		{
			ccGLBufferTestHooks::failNextBoxTable = false;
			throw std::bad_alloc();
		}
		ccBlockBoxes::Compute(m_cloud.getPoint(0), s.pointCount, ccChunk::SIZE, m_boxes, ccParallel::Mode::Parallel);
		++m_boxRebuilds;
	}
	catch (const std::bad_alloc&)
	{
		// 'Compute' leaves its output untouched on a failure; the table stays empty and the cloud draws all its blocks
		m_boxes.clear();
		if (m_failure.warningIsDue(BoxTableCode, Values{s.points, s.pointCount, 0, 0, 0, 0}))
		{
			ccLog::Warning(QString("[Cloud GPU cache] Cloud '%1' draws all its points with no view test: not enough memory for its block boxes (until its points change)")
			                   .arg(m_cloud.getName()));
		}
	}
}

std::size_t ccPointCloudGLCache::entryCount(ccCloudBufferKind kind) const
{
	const ccGLBufferSlot* slot = slotOf(kind);
	return slot ? slot->entryCount() : 0;
}

std::size_t ccPointCloudGLCache::byteCount() const
{
	std::size_t bytes = 0;
	for (const ccGLBufferSlot& slot : m_slots)
	{
		bytes += slot.byteCount();
	}
	return bytes;
}

unsigned ccPointCloudGLCache::rebuildCount(ccCloudBufferKind kind) const
{
	const ccGLBufferSlot* slot = slotOf(kind);
	return slot ? slot->rebuildCount() : 0;
}

ccGLBufferSlot::Result ccPointCloudGLCache::build(QOpenGLFunctions_2_1* gl, ccCloudBufferKind kind, const Sources& s)
{
	const Stamps              stamps     = s.stamps(kind);
	const std::size_t         entryCount = entryCountFor(kind, s);
	const std::size_t         byteCount  = entryCount * BytesPerEntry(kind);
	const QOpenGLBuffer::Type type       = IsVisibleKind(kind) ? QOpenGLBuffer::IndexBuffer : QOpenGLBuffer::VertexBuffer;
	// written once per change of the source, drawn on many frames (see CacheUsage)
	const GLenum        usage  = ccGLBufferSlot::CacheUsage;
	ccGLBufferSlot&     target = m_slots[static_cast<std::size_t>(kind)];
	const ccPointCloud* cloud  = &m_cloud;

	// the source checks of 'prepare' passed: each source exists and holds at least entryCount entries
	switch (kind)
	{
	case Kind::Position:
		// the points of a cloud are one array of CCVector3
		return target.upload(gl, type, usage, entryCount != 0 ? cloud->getPoint(0)->u : nullptr, byteCount, entryCount, stamps);
	case Kind::Color:
		return target.upload(gl, type, usage, s.colorTable->data(), byteCount, entryCount, stamps);
	case Kind::SF:
		// the local values, as the old path sends them (the shader adds the offset)
		return target.upload(gl, type, usage, s.sf->getLocalValues(), byteCount, entryCount, stamps);
	case Kind::NormalIndex:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [cloud](void* dst)
		                      { ccMeshBufferFill::FillVertexNormalIndexes(nullptr, *cloud, static_cast<float*>(dst), ccParallel::Mode::Parallel); });
	case Kind::NormalVector:
		// the fill of the RAM copy of the lines (ccPointCloud::decompressNormals): the same values
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [cloud](void* dst)
		                      { ccMeshBufferFill::FillVertexNormalVectors(*cloud, static_cast<PointCoordinateType*>(dst), ccParallel::Mode::Parallel); });
	case Kind::VisibleIndex:
	case Kind::VisibleStepIndex:
	{
		// the list made by updateVisibleSequences in this 'prepare'; it is freed once uploaded (the block starts stay)
		VisibleSequence& sequence = *visibleSequence(kind);
		assert(sequence.key == stamps && sequence.indexes.size() == entryCount);
		ccGLBufferSlot::Result result = ccGLBufferSlot::Result::Ok;
		if (entryCount == 0)
		{
			// nothing to draw: no GL buffer (a buffer of 0 bytes is not portable)
			target.makeEmpty(stamps);
		}
		else
		{
			result = target.upload(gl, type, usage, sequence.indexes.data(), byteCount, entryCount, stamps);
		}
		std::vector<unsigned>().swap(sequence.indexes);
		return result;
	}
	case Kind::Count:
		break;
	}

	assert(false);
	return ccGLBufferSlot::Result::AllocationFailed;
}

bool ccPointCloudGLCache::canTry(unsigned kindBits, unsigned visibleStep)
{
	// B-3: asked now (a draw that cannot try still uses these kinds: a trim does not take them before its next 'prepare')
	m_use.noteAsk(kindBits & AllKinds);
	Sources s     = readSources();
	s.visibleStep = visibleStep;
	return checks(s, kindBits) == Prepare::Ready;
}

ccCloudCachePrepare ccPointCloudGLCache::checks(const Sources& s, unsigned kindBits)
{
	if (markHolds(s))
	{
		return Prepare::Marked;
	}

	// a request that this cache cannot build is never 'Ready'
	if (kindBits & ~AllKinds)
	{
		if (m_failure.warningIsDue(UnknownKindCode, Values{kindBits, 0, 0, 0, 0, 0}))
		{
			ccLog::Warning(Warning(m_cloud, "a buffer was asked that the cloud cache does not hold"));
		}
		return Prepare::SourceCheckFailed;
	}

	// source sizes, before any upload or fill: each asked source holds one entry per point
	struct Check
	{
		unsigned      kinds; //!< the kinds that read the source (a mask of ccCloudBufferBit values)
		bool          ok;
		int           code;
		std::uint64_t stamp;
		const char*   reason;
	};
	const Check checks[] = {
	    {ccCloudBufferBit(Kind::Color), s.colorTable && s.colorTable->size() >= s.pointCount, ShortColorsCode, s.colors, "the color table has less entries than the cloud has points"},
	    {ccCloudBufferBit(Kind::NormalIndex) | ccCloudBufferBit(Kind::NormalVector),
	     s.normalTable && s.normalTable->size() >= s.pointCount,
	     ShortNormalsCode,
	     s.normals,
	     "the normals table has less entries than the cloud has points"},
	    {ccCloudBufferBit(Kind::SF), s.sf && s.sf->size() >= s.pointCount, ShortSFCode, s.sfValuesStamp, "the displayed scalar field has less values than the cloud has points"},
	    {VisibleKinds, s.visibility && s.visibility->size() >= s.pointCount, ShortVisibilityCode, s.visibilityStamp, "the visibility table has less entries than the cloud has points"},
	    {ccCloudBufferBit(Kind::VisibleStepIndex), s.visibleStep >= 2, VisibleStepCode, s.visibleStep, "the visible points of a decimated draw were asked with no step"},
	};
	for (const Check& check : checks)
	{
		if ((kindBits & check.kinds) && !check.ok)
		{
			if (m_failure.warningIsDue(check.code, Values{check.stamp, s.pointCount, 0, 0, 0, 0}))
			{
				ccLog::Warning(Warning(m_cloud, check.reason));
			}
			return Prepare::SourceCheckFailed;
		}
	}

	return Prepare::Ready;
}

ccCloudCachePrepare ccPointCloudGLCache::prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, ccGLDrawStats* stats, unsigned visibleStep)
{
	assert(gl);
	const ccGLBindingReset bindingReset(gl);

	Sources s     = readSources();
	s.visibleStep = visibleStep;
	const Prepare checked = checks(s, kindBits);
	if (checked != Prepare::Ready)
	{
		return checked;
	}

	// the sequences of the visible kinds first: their sizes are the sizes of their buffers
	if (!updateVisibleSequences(s, kindBits))
	{
		// no memory for an index list: as an allocation failure (all or none, the failed mark, one warning)
		releaseBuffers();
		m_failure.setMark(s.markValues());
		m_refusedBytes = 0;
		ccLog::Warning(Warning(m_cloud, "not enough memory for the list of the visible points"));
		return Prepare::RebuildFailed;
	}

	// B-3: asked now, before the reserve (a trim never takes a kind of the ask)
	m_use.noteAsk(kindBits);
	// the budget, before any build: the bytes held after this call, plus the old copy of each stale buffer built again
	// (its storage lives until the new one is built). 'askedBytes' alone is what a build from no buffer needs.
	std::uint64_t askedBytes = 0;
	std::uint64_t peakBytes  = 0;
	for (std::size_t i = 0; i < KindCount; ++i)
	{
		const Kind kind = static_cast<Kind>(i);
		if (kindBits & ccCloudBufferBit(kind))
		{
			const std::uint64_t bytes = static_cast<std::uint64_t>(entryCountFor(kind, s)) * BytesPerEntry(kind);
			askedBytes += bytes;
			peakBytes += bytes;
			if (!m_slots[i].isFresh(s.stamps(kind), entryCountFor(kind, s)))
			{
				peakBytes += m_slots[i].byteCount();
			}
		}
		else
		{
			// a buffer that this draw does not ask for stays
			peakBytes += m_slots[i].byteCount();
		}
	}
	if (peakBytes > m_reservation.bytes())
	{
		switch (m_reservation.reserveFor(peakBytes))
		{
		case ccGLReserveResult::Taken:
			break;
		case ccGLReserveResult::Evicting:
			// the targets give back their bytes in this frame: no build now (no rebuild in the frame of an eviction),
			// no buffer either (all or none), no mark: the next draw tries again
			releaseBuffers();
			return Prepare::Evicting;
		case ccGLReserveResult::Refused:
			refuseByBudget(s, askedBytes, peakBytes);
			return Prepare::BudgetRefused;
		}
	}

	// every exit below leaves the reservation at the bytes held
	struct Settle
	{
		ccPointCloudGLCache& cache;
		~Settle()
		{
			cache.settleReservation();
		}
	} const settle{*this};

	for (std::size_t i = 0; i < KindCount; ++i)
	{
		const Kind kind = static_cast<Kind>(i);
		if (!(kindBits & ccCloudBufferBit(kind)) || m_slots[i].isFresh(s.stamps(kind), entryCountFor(kind, s)))
		{
			continue;
		}

		const ccGLBufferSlot::Result result = build(gl, kind, s);
		if (result == ccGLBufferSlot::Result::AllocationFailed)
		{
			// no draw holds a buffer between two draws: every buffer of the cloud goes
			releaseBuffers();
			m_failure.setMark(s.markValues());
			m_refusedBytes = 0; // a mark of the GL, not of the budget: room in the budget does not clear it
			m_reservation.markAllocationFailed();
			ccLog::Warning(Warning(m_cloud, AllocationFailureReason(kind)));
			return Prepare::RebuildFailed;
		}
		if (result == ccGLBufferSlot::Result::UnmapFailed)
		{
			// the slot released its buffer; one warning for this cache object, until release()
			if (kind == Kind::Position)
			{
				m_boxes.clear();
			}
			if (m_failure.warningIsDue(UnmapCode, Values{}))
			{
				ccLog::Warning(Warning(m_cloud, QString("the driver lost the content of a buffer (%1); the next draw tries again").arg(KindName(kind))));
			}
			return Prepare::RebuildFailed;
		}

		if (kind == Kind::Position)
		{
			// the same frame as the build of the buffer, from the same points
			buildBoxes(s);
		}

		if (stats)
		{
			CountBuild(*stats, kind, m_slots[i].byteCount());
		}
	}

	return Prepare::Ready;
}
