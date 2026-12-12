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

#include "../include/ccMeshGLCache.h"

// Local
#include "../include/ccAdvancedTypes.h"
#include "../include/ccColorScale.h"
#include "../include/ccGLMemoryResidency.h"
#include "../include/ccMesh.h"
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"
#include "../include/ccSubMesh.h"

// Qt
#include <QOpenGLFunctions_2_1>

// System
#include <algorithm>
#include <cassert>
#include <limits>

// a switch over ccMeshSequence or ccMeshBufferKind below has a case for each value (no default arm): a new value does not compile
#include "../include/ccSwitchCoversEnum.h"

// direct uploads: the source array already has the layout of the buffer
static_assert(sizeof(PointCoordinateType) == sizeof(float), "the position buffer holds GL_FLOAT values");
static_assert(sizeof(CCVector3) == 3 * sizeof(PointCoordinateType), "the point array is uploaded as it is: 3 coordinates per point");
static_assert(sizeof(ccColor::Rgba) == 4 * sizeof(ColorCompType) && sizeof(ColorCompType) == 1, "the color array is uploaded as it is: 4 bytes per color");
static_assert(sizeof(CCCoreLib::VerticesIndexes) == 3 * sizeof(unsigned) && sizeof(unsigned) == sizeof(GLuint), "the triangle array is uploaded as it is: 3 GL_UNSIGNED_INT per triangle");

// the kinds of each cache are next to each other (ccMeshCacheCore maps a kind to a slot by its offset)
static_assert(static_cast<unsigned>(ccMeshBufferKind::IdxPosition) == 0 && ccMeshVertexKindCount == 10, "the vertex kinds are the first 10 kinds");
static_assert(static_cast<unsigned>(ccMeshBufferKind::WireExpandedMoving) + 1 == static_cast<unsigned>(ccMeshBufferKind::Count) && ccMeshIndexKindCount == 12, "the index kinds are the last 12 kinds");
// a mask of ccMeshBufferBit values is an unsigned
static_assert(static_cast<unsigned>(ccMeshBufferKind::Count) <= 32, "every kind has a bit in an unsigned");

namespace
{
	using Kind   = ccMeshBufferKind;
	using Plan   = ccMeshBufferPlan;
	using Stamps = ccGLBufferSlot::Stamps;
	using Values = ccGLCacheFailureState::Values;
	using ccMeshBufferFill::Layout;
	using ccMeshBufferFill::SourceCheck;

	constexpr unsigned ExpandedVertexKinds = ccMeshBufferBit(Kind::ExpPosition) | ccMeshBufferBit(Kind::ExpRGBA) | ccMeshBufferBit(Kind::ExpSFColor)
	                                         | ccMeshBufferBit(Kind::ExpVertexNormal) | ccMeshBufferBit(Kind::ExpTriNormal) | ccMeshBufferBit(Kind::ExpTexCoord);

	//! What an index kind draws: its sequence, triangles or wire, and its layout (the inverse of ccMeshIndexKind)
	struct IndexKindParts
	{
		bool           index    = false; //!< false: a kind of the vertex cache (the other members are not read)
		ccMeshSequence sequence = ccMeshSequence::Full;
		bool           wire     = false;
		Layout         layout   = Layout::Indexed;
	};

	constexpr IndexKindParts PartsOf(Kind kind)
	{
		switch (kind)
		{
		case Kind::IdxPosition:
		case Kind::IdxRGBA:
		case Kind::IdxSFColor:
		case Kind::IdxVertexNormal:
		case Kind::ExpPosition:
		case Kind::ExpRGBA:
		case Kind::ExpSFColor:
		case Kind::ExpVertexNormal:
		case Kind::ExpTriNormal:
		case Kind::ExpTexCoord:
		case Kind::Count:
			return IndexKindParts{};
		case Kind::TrianglesIndexed:
			return IndexKindParts{true, ccMeshSequence::Full, false, Layout::Indexed};
		case Kind::TrianglesExpanded:
			return IndexKindParts{true, ccMeshSequence::Full, false, Layout::Expanded};
		case Kind::WireIndexed:
			return IndexKindParts{true, ccMeshSequence::Full, true, Layout::Indexed};
		case Kind::WireExpanded:
			return IndexKindParts{true, ccMeshSequence::Full, true, Layout::Expanded};
		case Kind::TrianglesIndexedKept:
			return IndexKindParts{true, ccMeshSequence::Kept, false, Layout::Indexed};
		case Kind::TrianglesExpandedKept:
			return IndexKindParts{true, ccMeshSequence::Kept, false, Layout::Expanded};
		case Kind::WireIndexedKept:
			return IndexKindParts{true, ccMeshSequence::Kept, true, Layout::Indexed};
		case Kind::WireExpandedKept:
			return IndexKindParts{true, ccMeshSequence::Kept, true, Layout::Expanded};
		case Kind::TrianglesIndexedMoving:
			return IndexKindParts{true, ccMeshSequence::Moving, false, Layout::Indexed};
		case Kind::TrianglesExpandedMoving:
			return IndexKindParts{true, ccMeshSequence::Moving, false, Layout::Expanded};
		case Kind::WireIndexedMoving:
			return IndexKindParts{true, ccMeshSequence::Moving, true, Layout::Indexed};
		case Kind::WireExpandedMoving:
			return IndexKindParts{true, ccMeshSequence::Moving, true, Layout::Expanded};
		}
		return IndexKindParts{};
	}

	//! Whether PartsOf and ccMeshIndexKind are inverse maps: every index kind, and only those, goes there and back
	constexpr bool IndexKindsRoundTrip()
	{
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
		{
			const Kind           kind  = static_cast<Kind>(k);
			const IndexKindParts parts = PartsOf(kind);
			if (parts.index != (k >= ccMeshVertexKindCount))
			{
				return false;
			}
			if (parts.index && ccMeshIndexKind(parts.sequence, parts.wire, parts.layout) != kind)
			{
				return false;
			}
		}
		return true;
	}
	static_assert(IndexKindsRoundTrip(), "ccMeshIndexKind maps the sequences one-to-one onto the index kinds");

	//! N of the Moving sequence of a source of 'count' triangles (the one call of ccGLMovingLimit::step of this file)
	unsigned MovingStepOf(ccGLMovingLimit limit, std::size_t count)
	{
		// a sequence holds at most the triangles of its owner: an unsigned count
		return limit.step(static_cast<unsigned>(std::min<std::size_t>(count, std::numeric_limits<unsigned>::max())));
	}

	//! The index kinds of a sequence (a mask of ccMeshBufferBit values)
	constexpr unsigned IndexKindsOf(ccMeshSequence sequence)
	{
		unsigned bits = 0;
		for (unsigned k = 0; k < static_cast<unsigned>(Kind::Count); ++k)
		{
			const IndexKindParts parts = PartsOf(static_cast<Kind>(k));
			if (parts.index && parts.sequence == sequence)
			{
				bits |= ccMeshBufferBit(static_cast<Kind>(k));
			}
		}
		return bits;
	}
	//! The index kinds of the kept triangles (they read the kept list: the filters of the hidden SF values and of the hidden vertices)
	constexpr unsigned KeptIndexKinds = IndexKindsOf(ccMeshSequence::Kept);
	//! The index kinds of the Moving sequence (they read the Moving list, #118)
	constexpr unsigned MovingIndexKinds = IndexKindsOf(ccMeshSequence::Moving);
	static_assert(KeptIndexKinds == (ccMeshBufferBit(Kind::TrianglesIndexedKept) | ccMeshBufferBit(Kind::TrianglesExpandedKept)
	                                 | ccMeshBufferBit(Kind::WireIndexedKept) | ccMeshBufferBit(Kind::WireExpandedKept)),
	              "four kept kinds");
	static_assert(MovingIndexKinds == (ccMeshBufferBit(Kind::TrianglesIndexedMoving) | ccMeshBufferBit(Kind::TrianglesExpandedMoving)
	                                   | ccMeshBufferBit(Kind::WireIndexedMoving) | ccMeshBufferBit(Kind::WireExpandedMoving)),
	              "four Moving kinds");
	static_assert(MovingIndexKinds == ccMeshOptionalKindBits, "the optional kinds are the Moving kinds (B5)");

	//! Reads the displayed SF of a cloud, and the stamps of the SF and of the color scale that a fill reads
	/** The one reader of the displayed SF for both caches. The cloud keeps the SF alive during a 'prepare' call.
	 **/
	void ReadDisplayedSF(const ccPointCloud& cloud, ccScalarField*& sf, std::uint64_t& sfStamp, std::uint64_t& scaleStamp)
	{
		sf         = cloud.getCurrentDisplayedScalarField().get();
		sfStamp    = sf ? sf->changeStamp().current() : 0;
		scaleStamp = 0;
		if (sf)
		{
			const ccColorScale::Shared& scale = sf->getColorScale();
			scaleStamp                        = scale ? scale->changeStamp().current() : 0;
		}
	}

	// codes of the warnings that are not a SourceCheck value (the memory of the warnings keeps one entry per code)
	constexpr int NoCloudCode     = -1;
	constexpr int NoMeshCode      = -2;
	constexpr int KindNotHeldCode = -3;
	constexpr int UnmapCode       = -4;

	const char* KindName(Kind kind)
	{
		switch (kind)
		{
		case Kind::IdxPosition:
			return "positions";
		case Kind::IdxRGBA:
			return "RGBA colors";
		case Kind::IdxSFColor:
			return "scalar field colors";
		case Kind::IdxVertexNormal:
			return "vertex normals";
		case Kind::ExpPosition:
			return "positions per triangle";
		case Kind::ExpRGBA:
			return "RGBA colors per triangle";
		case Kind::ExpSFColor:
			return "scalar field colors per triangle";
		case Kind::ExpVertexNormal:
			return "vertex normals per triangle";
		case Kind::ExpTriNormal:
			return "triangle normals";
		case Kind::ExpTexCoord:
			return "texture coordinates";
		case Kind::TrianglesIndexed:
		case Kind::TrianglesExpanded:
			return "triangle indexes";
		case Kind::WireIndexed:
		case Kind::WireExpanded:
			return "wireframe indexes";
		case Kind::TrianglesIndexedKept:
		case Kind::TrianglesExpandedKept:
			return "triangle indexes of the shown triangles";
		case Kind::WireIndexedKept:
		case Kind::WireExpandedKept:
			return "wireframe indexes of the shown triangles";
		case Kind::TrianglesIndexedMoving:
		case Kind::TrianglesExpandedMoving:
			return "triangle indexes drawn while moving";
		case Kind::WireIndexedMoving:
		case Kind::WireExpandedMoving:
			return "wireframe indexes drawn while moving";
		case Kind::Count:
			break;
		}
		return "unknown";
	}

	const char* CheckReason(SourceCheck check)
	{
		switch (check)
		{
		case SourceCheck::Ok:
			break;
		case SourceCheck::ShortColors:
			return "the color table has less entries than the cloud has points";
		case SourceCheck::ShortNormals:
			return "the normals table has less entries than the cloud has points";
		case SourceCheck::ShortSF:
			return "the displayed scalar field has less values than the cloud has points";
		case SourceCheck::ShortVisibility:
			return "the visibility table has less entries than the cloud has points";
		case SourceCheck::ShortTriNormalIndexes:
			return "the table of triangle normal indexes has less entries than the mesh has triangles";
		case SourceCheck::ShortTexCoordIndexes:
			return "the table of texture coordinate indexes has less entries than the mesh has triangles";
		case SourceCheck::SubMeshTriangleOutOfRange:
			return "a triangle number of the sub-mesh is not in the parent mesh";
		case SourceCheck::VertexOutOfRange:
			return "a vertex number of a triangle is not in the cloud";
		}
		return "unknown";
	}

	//! Text of a warning. Each one says that the mesh still draws, on the slower path.
	QString Warning(const ccGenericMesh& mesh, const QString& reason)
	{
		return QString("[Mesh GPU cache] Mesh '%1' is drawn without GPU cache: %2").arg(mesh.getName(), reason);
	}

	QString BuildFailureReason(ccGLBufferSlot::Result result, Kind kind, std::size_t entryCount)
	{
		if (result == ccGLBufferSlot::Result::UnmapFailed)
		{
			return QString("the driver lost the content of a buffer (%1); the next draw tries again").arg(KindName(kind));
		}
		if (entryCount > ccGLBufferSlot::MaxEntryCount)
		{
			return QString("a buffer (%1) needs %2 entries, more than one draw call takes").arg(KindName(kind)).arg(entryCount);
		}
		return QString("not enough GPU memory for a buffer (%1)").arg(KindName(kind));
	}
} // namespace

// ---------------------------------------------------------------------------
// Shared part of the two caches
// ---------------------------------------------------------------------------

template <ccMeshBufferKind First, std::size_t SlotCount>
ccMeshCacheCore<First, SlotCount>::ccMeshCacheCore(ccGLCacheList::Seat seat, const ccGLResidencyKey& key)
    : m_slots(ccGLMakeSlots<ccGLBufferSlot, SlotCount>(seat))
    , m_spare(seat)
    , m_use(ccGLProcessMemoryResidency())
    , m_reservation(ccGLProcessMemoryResidency(), key)
{
	// B-3: the kinds that no draw uses give their room first (no GL call: the slots release through QOpenGLBuffer)
	m_reservation.setUnused([this](bool ownAsk) { return unusedBytes(ownAsk); }, [this](bool ownAsk) { trimUnused(ownAsk); });
}

template <ccMeshBufferKind First, std::size_t SlotCount>
std::uint64_t ccMeshCacheCore<First, SlotCount>::unusedBytes(bool ownAsk) const
{
	const unsigned used  = m_use.usedKinds(ownAsk);
	std::uint64_t  bytes = 0;
	for (std::size_t i = 0; i < SlotCount; ++i)
	{
		const Kind kind = static_cast<Kind>(static_cast<unsigned>(First) + static_cast<unsigned>(i));
		if (!(used & ccMeshBufferBit(kind)))
		{
			bytes += m_slots[i].byteCount();
		}
	}
	return bytes;
}

template <ccMeshBufferKind First, std::size_t SlotCount>
void ccMeshCacheCore<First, SlotCount>::trimUnused(bool ownAsk)
{
	const unsigned used = m_use.usedKinds(ownAsk);
	for (std::size_t i = 0; i < SlotCount; ++i)
	{
		const Kind kind = static_cast<Kind>(static_cast<unsigned>(First) + static_cast<unsigned>(i));
		if (!(used & ccMeshBufferBit(kind)))
		{
			// the kinds that a draw asks for stay: all or none holds for them
			m_slots[i].release();
		}
	}
	settleReservation();
}

template <ccMeshBufferKind First, std::size_t SlotCount>
unsigned ccMeshCacheCore<First, SlotCount>::heldKinds() const
{
	return ((1u << SlotCount) - 1u) << static_cast<unsigned>(First);
}

template <ccMeshBufferKind First, std::size_t SlotCount>
ccGLBufferSlot& ccMeshCacheCore<First, SlotCount>::slot(ccMeshBufferKind kind)
{
	const unsigned first = static_cast<unsigned>(First);
	const unsigned k     = static_cast<unsigned>(kind);
	if (k < first || k - first >= SlotCount)
	{
		return m_spare;
	}
	return m_slots[k - first];
}

template <ccMeshBufferKind First, std::size_t SlotCount>
bool ccMeshCacheCore<First, SlotCount>::isMarked(const Values& current)
{
	return m_failure.isMarked(current);
}

template <ccMeshBufferKind First, std::size_t SlotCount>
bool ccMeshCacheCore<First, SlotCount>::warningIsDue(int code, const Values& values)
{
	return m_failure.warningIsDue(code, values);
}

template <ccMeshBufferKind First, std::size_t SlotCount>
void ccMeshCacheCore<First, SlotCount>::releaseSlots()
{
	for (ccGLBufferSlot& slot : m_slots)
	{
		slot.release();
	}
	m_spare.release();
	// no buffer, no byte of the budget (also drops an eviction request)
	m_reservation.clear();
}

template <ccMeshBufferKind First, std::size_t SlotCount>
void ccMeshCacheCore<First, SlotCount>::releaseAll()
{
	releaseSlots();
	m_failure.clear();
	m_refusalLogged = false;
}

template <ccMeshBufferKind First, std::size_t SlotCount>
std::uint64_t ccMeshCacheCore<First, SlotCount>::slotBytes() const
{
	std::uint64_t bytes = 0;
	for (const ccGLBufferSlot& slot : m_slots)
	{
		bytes += slot.byteCount();
	}
	return bytes;
}

template <ccMeshBufferKind First, std::size_t SlotCount>
void ccMeshCacheCore<First, SlotCount>::settleReservation()
{
	const std::uint64_t bytes = slotBytes();
	// a shrink: the reserve of buildStale covered the peak of its builds
	if (!m_reservation.resize(bytes))
	{
		// unreachable while every build stays within the bytes reserved for it; all or none if it ever happens
		assert(false);
		releaseSlots();
	}
}

template <ccMeshBufferKind First, std::size_t SlotCount>
template <class PlanFn>
std::uint64_t ccMeshCacheCore<First, SlotCount>::planAll(unsigned kindBits, const PlanFn& plan, std::array<ccMeshBufferPlan, SlotCount>& plans) const
{
	// the bytes held after the builds, plus the old copy of each stale slot built again (its storage lives until the new one is built)
	std::uint64_t peakBytes = 0;
	for (std::size_t i = 0; i < SlotCount; ++i)
	{
		const Kind kind = static_cast<Kind>(static_cast<unsigned>(First) + static_cast<unsigned>(i));
		if (!(kindBits & ccMeshBufferBit(kind)))
		{
			// a slot that this call does not ask for stays
			peakBytes += m_slots[i].byteCount();
			continue;
		}
		plans[i] = plan(kind);
		peakBytes += static_cast<std::uint64_t>(plans[i].entryCount) * plans[i].bytesPerEntry;
		if (!m_slots[i].isFresh(plans[i].stamps, plans[i].entryCount))
		{
			peakBytes += m_slots[i].byteCount();
		}
	}
	return peakBytes;
}

template <ccMeshBufferKind First, std::size_t SlotCount>
template <class PlanFn>
std::uint64_t ccMeshCacheCore<First, SlotCount>::peakBytes(unsigned kindBits, const PlanFn& plan, unsigned notThisPaint)
{
	assert((kindBits & ~heldKinds()) == 0);
	// B-3: asked now, before any reserve of these bytes (a trim never takes a kind of the ask)
	m_use.noteAsk(kindBits, notThisPaint);
	std::array<Plan, SlotCount> plans{};
	return planAll(kindBits, plan, plans);
}

// Defined here only: the two 'prepare' functions below are its callers.
template <ccMeshBufferKind First, std::size_t SlotCount>
template <class PlanFn, class BuildFn>
ccMeshCachePrepare ccMeshCacheCore<First, SlotCount>::buildStale(const ccGenericMesh& owner, unsigned kindBits, const Values& markValues, const PlanFn& plan, const BuildFn& build, QString& warning)
{
	assert((kindBits & ~heldKinds()) == 0);

	// the plans of the asked kinds, and the budget before any build
	// (a draw reserves the peak of the whole object first: then nothing is asked here)
	m_use.noteAsk(kindBits); // B-3: asked now, before the reserve
	std::array<Plan, SlotCount> plans{};
	const std::uint64_t         peakBytes = planAll(kindBits, plan, plans);
	if (peakBytes > m_reservation.bytes() && (kindBits & ccMeshOptionalKindBits) != 0)
	{
		// B5 (#168): an ask with an optional kind takes the room only. It names no eviction target and makes no claim.
		// A draw holds the peak before (ccMeshIndexCache::reserveOptional): this ask is for a hold whose bytes went back
		if (!m_reservation.reserveOptional(peakBytes))
		{
			// no build now, and no buffer either (all or none). No mark and no log line
			releaseSlots();
			return ccMeshCachePrepare::BudgetRefused;
		}
		m_refusalLogged = false;
	}
	else if (peakBytes > m_reservation.bytes())
	{
		switch (m_reservation.reserveFor(peakBytes))
		{
		case ccGLReserveResult::Taken:
			// the refusal episode, if any, is over
			m_refusalLogged = false;
			break;
		case ccGLReserveResult::Evicting:
			// the targets give back their bytes in this frame: no build now, and no buffer either (all or none).
			// No mark and no log line: the next draw asks again
			releaseSlots();
			return ccMeshCachePrepare::BudgetRefused;
		case ccGLReserveResult::Refused:
		{
			releaseSlots();
			if (!m_refusalLogged)
			{
				const ccGLMemoryBudget& budget = m_reservation.budget();
				warning                        = QString("[Mesh GPU cache] %1: %2 bytes refused (budget %3, %4 in use)").arg(owner.getName()).arg(peakBytes).arg(budget.limit()).arg(budget.inUse());
				m_refusalLogged                = true;
			}
			return ccMeshCachePrepare::BudgetRefused;
		}
		}
	}

	// every exit below leaves the reservation at the bytes of the built slots
	struct Settle
	{
		ccMeshCacheCore& core;
		~Settle()
		{
			core.settleReservation();
		}
	} const settle{*this};

	for (std::size_t i = 0; i < SlotCount; ++i)
	{
		const Kind kind = static_cast<Kind>(static_cast<unsigned>(First) + static_cast<unsigned>(i));
		if (!(kindBits & ccMeshBufferBit(kind)))
		{
			continue;
		}

		const Plan&     kindPlan = plans[i];
		ccGLBufferSlot& target   = m_slots[i];
		if (target.isFresh(kindPlan.stamps, kindPlan.entryCount))
		{
			continue;
		}

		const ccGLBufferSlot::Result result = build(target, kind, kindPlan);
		if (result == ccGLBufferSlot::Result::AllocationFailed)
		{
			return allocationFailed(owner, markValues, BuildFailureReason(result, kind, kindPlan.entryCount), warning);
		}
		if (result == ccGLBufferSlot::Result::UnmapFailed)
		{
			// one warning for this cache object, until releaseAll()
			if (m_failure.warningIsDue(UnmapCode, Values{}))
			{
				warning = Warning(owner, BuildFailureReason(result, kind, kindPlan.entryCount));
			}
			return ccMeshCachePrepare::RebuildFailed;
		}
	}

	return ccMeshCachePrepare::Ready;
}

template <ccMeshBufferKind First, std::size_t SlotCount>
ccMeshCachePrepare ccMeshCacheCore<First, SlotCount>::allocationFailed(const ccGenericMesh& owner, const Values& markValues, const QString& reason, QString& warning)
{
	// no draw holds a buffer between two draws: the release cannot break another mesh
	releaseSlots();
	m_failure.setMark(markValues);
	m_reservation.markAllocationFailed();
	warning = Warning(owner, reason);
	return ccMeshCachePrepare::RebuildFailed;
}

// the cores of the two caches (buildStale is a member template: its two uses below instantiate it)
template class ccMeshCacheCore<ccMeshBufferKind::IdxPosition, ccMeshVertexKindCount>;
template class ccMeshCacheCore<ccMeshBufferKind::TrianglesIndexed, ccMeshIndexKindCount>;

// ---------------------------------------------------------------------------
// Vertex cache
// ---------------------------------------------------------------------------

struct ccMeshVertexCache::Sources
{
	ccPointCloud*  cloud = nullptr;
	ccScalarField* sf    = nullptr; //!< the displayed scalar field of the cloud

	std::uint64_t points     = 0;
	std::uint64_t colors     = 0;
	std::uint64_t normals    = 0;
	std::uint64_t sfStamp    = 0;
	std::uint64_t scale      = 0;
	std::uint64_t triangles  = 0;
	std::uint64_t triNormals = 0;
	std::uint64_t texCoords  = 0;

	std::size_t cloudSize     = 0;
	std::size_t triangleCount = 0;

	//! Values of the failed mark: the three stamps of the cloud and the three stamps of the mesh
	Values markValues() const
	{
		return Values{points, colors, normals, triangles, triNormals, texCoords};
	}

	Plan plan(Kind kind) const
	{
		const std::size_t expandedCount = 3 * triangleCount;
		switch (kind)
		{
		case Kind::IdxPosition:
			return Plan{Stamps{points, 0, 0, 0}, cloudSize, 3 * sizeof(PointCoordinateType)};
		case Kind::IdxRGBA:
			return Plan{Stamps{colors, 0, 0, 0}, cloudSize, 4 * sizeof(ColorCompType)};
		case Kind::IdxSFColor:
			return Plan{Stamps{sfStamp, scale, 0, 0}, cloudSize, 3 * sizeof(ColorCompType)};
		case Kind::IdxVertexNormal:
			return Plan{Stamps{normals, 0, 0, 0}, cloudSize, sizeof(float)};
		// every buffer of the expanded set also depends on the triangles
		case Kind::ExpPosition:
			return Plan{Stamps{points, triangles, 0, 0}, expandedCount, 3 * sizeof(PointCoordinateType)};
		case Kind::ExpRGBA:
			return Plan{Stamps{colors, triangles, 0, 0}, expandedCount, 4 * sizeof(ColorCompType)};
		case Kind::ExpSFColor:
			return Plan{Stamps{sfStamp, scale, triangles, 0}, expandedCount, 3 * sizeof(ColorCompType)};
		case Kind::ExpVertexNormal:
			return Plan{Stamps{normals, triangles, 0, 0}, expandedCount, sizeof(float)};
		case Kind::ExpTriNormal:
			return Plan{Stamps{triNormals, triangles, 0, 0}, expandedCount, sizeof(float)};
		case Kind::ExpTexCoord:
			return Plan{Stamps{texCoords, triangles, 0, 0}, expandedCount, 2 * sizeof(float)};
		default:
			break;
		}
		assert(false);
		return Plan{};
	}

	//! Values that a new warning for a failed check waits for: the stamps of the short source
	Values warningValues(SourceCheck check) const
	{
		switch (check)
		{
		case SourceCheck::ShortColors:
			return Values{colors, cloudSize, 0, 0, 0, 0};
		case SourceCheck::ShortNormals:
			return Values{normals, cloudSize, 0, 0, 0, 0};
		case SourceCheck::ShortSF:
			return Values{sfStamp, cloudSize, 0, 0, 0, 0};
		case SourceCheck::ShortTriNormalIndexes:
			return Values{triNormals, triangles, 0, 0, 0, 0};
		case SourceCheck::ShortTexCoordIndexes:
			return Values{texCoords, triangles, 0, 0, 0, 0};
		default:
			return Values{triangles, cloudSize, 0, 0, 0, 0};
		}
	}
};

ccMeshVertexCache::ccMeshVertexCache(ccGLCacheList::Seat seat, ccMesh& owner)
    : m_owner(owner)
    , m_core(seat, owner.glResidencyKey())
{
	// a target drawn earlier in the frame gives back at the end of the paint (no GL call: the slots release through QOpenGLBuffer)
	m_core.reservation().setOnEvict([this]() { evictIfRequested(); });
}

// the slots free their buffers through QOpenGLBuffer: no GL call is made here
ccMeshVertexCache::~ccMeshVertexCache() = default;

void ccMeshVertexCache::releaseListed()
{
	releaseAll();
}

std::size_t ccMeshVertexCache::listedBytes() const
{
	return static_cast<std::size_t>(m_core.slotBytes());
}

ccGLCacheList::Owner ccMeshVertexCache::listedOwner() const
{
	return ccGLCacheList::Owner(&m_owner);
}

ccMeshVertexCache::Sources ccMeshVertexCache::readSources() const
{
	Sources s;

	// the stamps first: a change that lands during the reads below gives one more rebuild
	s.triangles  = m_owner.trianglesStamp().current();
	s.triNormals = m_owner.triNormalsStamp().current();
	s.texCoords  = m_owner.texCoordsStamp().current();

	s.cloud = dynamic_cast<ccPointCloud*>(m_owner.getAssociatedCloud());
	if (s.cloud)
	{
		s.points  = s.cloud->pointsStamp().current();
		s.colors  = s.cloud->colorsStamp().current();
		s.normals = s.cloud->normalsStamp().current();
		ReadDisplayedSF(*s.cloud, s.sf, s.sfStamp, s.scale);

		s.cloudSize = s.cloud->size();
	}
	s.triangleCount = m_owner.size();

	return s;
}

bool ccMeshVertexCache::failed()
{
	return m_core.isMarked(readSources().markValues());
}

ccGLBufferSlot& ccMeshVertexCache::slot(ccMeshBufferKind kind)
{
	return m_core.slot(kind);
}

void ccMeshVertexCache::releaseAll()
{
	m_core.releaseAll();
}

void ccMeshVertexCache::markDrawn(std::int64_t rank, bool selected)
{
	m_core.reservation().markDrawn(rank, selected);
}

bool ccMeshVertexCache::evictIfRequested()
{
	if (!m_core.reservation().evictRequested())
	{
		return false;
	}
	// what the family held, before this release
	const std::uint64_t familyBytes = ccGLProcessMemoryResidency().bytesOf(m_owner.glResidencyKey());
	// all or none: every buffer goes (the release drops the request)
	releaseAll();
	noteFamilyReleased(familyBytes);
	return true;
}

void ccMeshVertexCache::noteFamilyReleased(std::uint64_t familyBytes)
{
	m_budgetMark = std::max(m_budgetMark, familyBytes);
}

std::uint64_t ccMeshVertexCache::reservedBytes() const
{
	return m_core.reservation().bytes();
}

ccGLBufferSlot::Result ccMeshVertexCache::build(QOpenGLFunctions_2_1* gl, ccGLBufferSlot& target, ccMeshBufferKind kind, const Sources& s, const ccMeshBufferPlan& plan)
{
	using ccParallel::Mode;

	const Stamps&             stamps     = plan.stamps;
	const std::size_t         entryCount = plan.entryCount;
	const std::size_t         byteCount  = entryCount * plan.bytesPerEntry;
	const QOpenGLBuffer::Type type       = QOpenGLBuffer::VertexBuffer;
	const GLenum              usage      = ccGLBufferSlot::CacheUsage;
	const ccMesh*             mesh       = &m_owner;
	const ccPointCloud*       cloud      = s.cloud;
	const ccScalarField*      sf         = s.sf;

	switch (kind)
	{
	case Kind::IdxPosition:
		// the points of a cloud are one array of CCVector3
		return target.upload(gl, type, usage, entryCount != 0 ? cloud->getPoint(0)->u : nullptr, byteCount, entryCount, stamps);
	case Kind::IdxRGBA:
		return target.upload(gl, type, usage, cloud->rgbaColors()->data(), byteCount, entryCount, stamps);
	case Kind::IdxSFColor:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillSFColors(nullptr, *cloud, *sf, static_cast<ColorCompType*>(dst), Mode::Parallel); });
	case Kind::IdxVertexNormal:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillVertexNormalIndexes(nullptr, *cloud, static_cast<float*>(dst), Mode::Parallel); });
	case Kind::ExpPosition:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillExpandedPositions(*mesh, *cloud, static_cast<PointCoordinateType*>(dst), Mode::Parallel); });
	case Kind::ExpRGBA:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillExpandedRGBA(*mesh, *cloud, static_cast<ColorCompType*>(dst), Mode::Parallel); });
	case Kind::ExpSFColor:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillSFColors(mesh, *cloud, *sf, static_cast<ColorCompType*>(dst), Mode::Parallel); });
	case Kind::ExpVertexNormal:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillVertexNormalIndexes(mesh, *cloud, static_cast<float*>(dst), Mode::Parallel); });
	case Kind::ExpTriNormal:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillTriNormalIndexes(*mesh, static_cast<float*>(dst), Mode::Parallel); });
	case Kind::ExpTexCoord:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillTexCoords(*mesh, static_cast<float*>(dst), Mode::Parallel); });
	default:
		break;
	}

	assert(false);
	return ccGLBufferSlot::Result::AllocationFailed;
}

ccMeshCachePrepare ccMeshVertexCache::checks(const Sources& s, unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, QString& warning)
{
	if (m_core.isMarked(s.markValues()))
	{
		return ccMeshCachePrepare::Marked;
	}

	// a request that this cache cannot build is never 'Ready'
	if (kindBits & ~m_core.heldKinds())
	{
		if (m_core.warningIsDue(KindNotHeldCode, Values{kindBits, 0, 0, 0, 0, 0}))
		{
			warning = Warning(m_owner, "a buffer was asked that the vertex cache does not hold");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	if (!s.cloud)
	{
		if (m_core.warningIsDue(NoCloudCode, Values{}))
		{
			warning = Warning(m_owner, "its vertices are not a point cloud");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	// source sizes and index ranges, before any fill or upload
	unsigned needs = 0;
	if (kindBits & (ccMeshBufferBit(Kind::IdxRGBA) | ccMeshBufferBit(Kind::ExpRGBA)))
	{
		needs |= ccMeshBufferFill::NeedRGBA;
	}
	if (kindBits & (ccMeshBufferBit(Kind::IdxVertexNormal) | ccMeshBufferBit(Kind::ExpVertexNormal)))
	{
		needs |= ccMeshBufferFill::NeedVertexNormals;
	}
	if (kindBits & (ccMeshBufferBit(Kind::IdxSFColor) | ccMeshBufferBit(Kind::ExpSFColor)))
	{
		needs |= ccMeshBufferFill::NeedSF;
	}
	if (kindBits & ccMeshBufferBit(Kind::ExpTriNormal))
	{
		needs |= ccMeshBufferFill::NeedTriNormals;
	}
	if (kindBits & ccMeshBufferBit(Kind::ExpTexCoord))
	{
		needs |= ccMeshBufferFill::NeedTexCoords;
	}
	if (kindBits & ExpandedVertexKinds)
	{
		needs |= ccMeshBufferFill::NeedExpanded;
	}
	// the owner is the parent: its largest vertex number is parentMax. No value: no vertex number is in range.
	const unsigned    ownerMax = parentMax.any ? parentMax.value : std::numeric_limits<unsigned>::max();
	const SourceCheck check    = ccMeshBufferFill::CheckSources(m_owner, *s.cloud, s.sf, needs, ownerMax, parentMax, 0);
	if (check != SourceCheck::Ok)
	{
		if (m_core.warningIsDue(static_cast<int>(check), s.warningValues(check)))
		{
			warning = Warning(m_owner, CheckReason(check));
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	return ccMeshCachePrepare::Ready;
}

ccMeshCachePrepare ccMeshVertexCache::peakBytes(unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, std::uint64_t& peak, QString& warning)
{
	warning.clear();
	const Sources            s       = readSources();
	const ccMeshCachePrepare checked = checks(s, kindBits, parentMax, warning);
	if (checked != ccMeshCachePrepare::Ready)
	{
		return checked;
	}
	peak = m_core.peakBytes(kindBits, [&s](Kind kind) { return s.plan(kind); });
	return ccMeshCachePrepare::Ready;
}

bool ccMeshVertexCache::budgetMarkHolds()
{
	if (m_budgetMark == 0)
	{
		return false;
	}
	// the family tries again when its refused bytes can fit (another holder released, the limit rose, or lower targets exist)
	if (m_core.reservation().canFit(m_budgetMark))
	{
		m_budgetMark = 0;
		return false;
	}
	return true;
}

ccMeshCachePrepare ccMeshVertexCache::reserveForDraw(ccMeshIndexCache& indexes, std::uint64_t vertexPeak, std::uint64_t indexPeak, QString& warning)
{
	warning.clear();
	ccGLMemoryReservation& vertexHolder = m_core.reservation();
	ccGLMemoryReservation& indexHolder  = indexes.m_core.reservation();

	// read before the reserve: what the family holds, and the growth of this draw
	const ccGLResidencyKey& familyKey  = m_owner.glResidencyKey();
	const std::uint64_t     familyHeld = ccGLProcessMemoryResidency().bytesOf(familyKey);
	const std::uint64_t growth     = (vertexPeak > vertexHolder.bytes() ? vertexPeak - vertexHolder.bytes() : 0)
	                             + (indexPeak > indexHolder.bytes() ? indexPeak - indexHolder.bytes() : 0);

	const ccGLReserveResult result = ccGLMemoryReservation::reserveTogether({{&vertexHolder, vertexPeak}, {&indexHolder, indexPeak}});
	if (result == ccGLReserveResult::Taken)
	{
		// the refusal episode, if any, is over
		m_budgetRefusalLogged = false;
		return ccMeshCachePrepare::Ready;
	}

	// all or none: every cache of the family gives back its bytes now; nothing is built in this frame
	ccGLProcessMemoryResidency().evictOwnerNow(familyKey);
	if (result == ccGLReserveResult::Refused)
	{
		m_budgetMark = std::max(m_budgetMark, familyHeld + growth);
		if (!m_budgetRefusalLogged)
		{
			const ccGLMemoryBudget& budget = vertexHolder.budget();
			warning                        = QString("[Mesh GPU cache] %1: %2 bytes refused (budget %3, %4 in use)").arg(m_owner.getName()).arg(m_budgetMark).arg(budget.limit()).arg(budget.inUse());
			m_budgetRefusalLogged          = true;
		}
	}
	// Evicting: no mark and no log line; the targets give back their bytes, the next draw asks again
	return ccMeshCachePrepare::BudgetRefused;
}

void ccMeshVertexCache::releaseFamilyAfterBuildFailure(ccMeshIndexCache& indexes)
{
	releaseFamily(indexes);
}

void ccMeshVertexCache::noteCachedDraw(unsigned memberId, std::uint64_t frame)
{
	m_lastCachedMember = memberId;
	m_lastCachedFrame  = frame;
}

void ccMeshVertexCache::releaseFamilyForSlowPath(ccMeshIndexCache& indexes, unsigned memberId, std::uint64_t frame)
{
	const bool usedByOther = m_lastCachedMember != 0
	                         && m_lastCachedMember != memberId
	                         && frame - m_lastCachedFrame < ccGLMemoryResidency::ClaimExpiryFrames;
	if (usedByOther)
	{
		// only the buffers of this member go (its index cache); the members on the cached path keep theirs
		if (indexes.reservedBytes() != 0)
		{
			indexes.m_core.releaseSlots();
		}
		indexes.m_core.reservation().markNoFastPath();
		return;
	}
	// no member uses the family's buffers. All or none: when the caches of the draw hold nothing, the family holds
	// nothing (no scan of the residency)
	if (reservedBytes() != 0 || indexes.reservedBytes() != 0)
	{
		releaseFamily(indexes);
	}
	m_lastCachedMember = 0;
	m_core.reservation().markNoFastPath();
	indexes.m_core.reservation().markNoFastPath();
}

void ccMeshVertexCache::releaseFamily(ccMeshIndexCache& indexes)
{
	// first the caches of the draw, with their failed marks kept: the residency then skips them (they hold 0 bytes)
	m_core.releaseSlots();
	indexes.m_core.releaseSlots();
	// the other holders of the family; their release callbacks raise the budget mark, which a failed build must not do
	const std::uint64_t budgetMark = m_budgetMark;
	ccGLProcessMemoryResidency().evictOwnerNow(m_owner.glResidencyKey());
	m_budgetMark = budgetMark;
}

ccMeshCachePrepare ccMeshVertexCache::prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, QString& warning)
{
	warning.clear();
	assert(gl);
	const ccGLBindingReset bindingReset(gl);

	const Sources            s       = readSources();
	const ccMeshCachePrepare checked = checks(s, kindBits, parentMax, warning);
	if (checked != ccMeshCachePrepare::Ready)
	{
		return checked;
	}

	return m_core.buildStale(
	    m_owner,
	    kindBits,
	    s.markValues(),
	    [&s](Kind kind)
	    { return s.plan(kind); },
	    [this, gl, &s](ccGLBufferSlot& target, Kind kind, const Plan& plan)
	    { return build(gl, target, kind, s, plan); },
	    warning);
}

// ---------------------------------------------------------------------------
// Index cache
// ---------------------------------------------------------------------------

struct ccMeshIndexCache::Sources
{
	const ccMesh*    mesh   = nullptr; //!< the owner, if it is a ccMesh
	const ccSubMesh* sub    = nullptr; //!< the owner, if it is a ccSubMesh
	const ccMesh*    parent = nullptr; //!< the mesh that holds the triangle array
	ccPointCloud*    cloud  = nullptr;
	ccScalarField*   sf     = nullptr; //!< the displayed scalar field of the cloud (read by the kept kinds with the SF filter only)
	//! The visibility table of the cloud, read through a const reference: a read never touches its stamp
	const ccGenericPointCloud::VisibilityTableType* visibility = nullptr;

	std::uint64_t triangles  = 0;
	std::uint64_t subMesh    = 0;
	std::uint64_t materialIndexes = 0; //!< the materialIndexStamp of 'parent' (read by the run tables only)
	std::uint64_t sfStamp    = 0;
	std::uint64_t scale      = 0;
	std::uint64_t visibilityStamp = 0;
	std::uint64_t points     = 0; //!< the pointsStamp of the cloud (read by the box tables only)

	std::size_t cloudSize     = 0;
	std::size_t triangleCount = 0; //!< of the owner

	//! Values of the failed mark: the triangles stamp and, for a sub-mesh, the sub-mesh stamp
	Values markValues() const
	{
		return Values{triangles, subMesh, 0, 0, 0, 0};
	}

	//! The plan of a kind. The kept kinds read the kept list (made for these sources by updateKeptList), the Moving kinds
	//! the Moving list (updateMovingList).
	Plan plan(Kind kind, const KeptList& kept, const MovingList& moving) const
	{
		const IndexKindParts parts = PartsOf(kind);
		if (!parts.index)
		{
			// 'checks' refuses a kind of the vertex cache
			assert(false);
			return Plan{};
		}
		const std::size_t perTriangle = parts.wire ? 6 : 3;
		switch (parts.sequence)
		{
		case ccMeshSequence::Full:
		{
			const std::size_t count = perTriangle * triangleCount;
			// the expanded index buffers of a sub-mesh hold triangle numbers only: they do not read the parent's triangles
			if (sub && parts.layout == Layout::Expanded)
			{
				return Plan{Stamps{subMesh, 0, 0, 0}, count, sizeof(GLuint)};
			}
			return Plan{Stamps{triangles, subMesh, 0, 0}, count, sizeof(GLuint)};
		}
		case ccMeshSequence::Kept:
			// the identity of the kept list (new for each list): the list and its buffers cannot disagree
			assert(kept.valid);
			return Plan{Stamps{kept.identity, 0, 0, 0}, perTriangle * kept.triangles.size(), sizeof(GLuint)};
		case ccMeshSequence::Moving:
			// the identity of the Moving list (new for each list: it stands for its source, the key of the source and N)
			assert(moving.valid);
			return Plan{Stamps{moving.identity, 0, 0, 0}, perTriangle * moving.triangles.size(), sizeof(GLuint)};
		}
		assert(false);
		return Plan{};
	}

	//! Values that a new warning for a failed check waits for
	Values warningValues(SourceCheck check) const
	{
		if (check == SourceCheck::ShortSF)
		{
			// the SF (or its absence) and the cloud's size
			return Values{sfStamp, cloudSize, 0, 0, 0, 0};
		}
		if (check == SourceCheck::ShortVisibility)
		{
			// the visibility table and the cloud's size
			return Values{visibilityStamp, cloudSize, 0, 0, 0, 0};
		}
		return Values{triangles, subMesh, cloudSize, 0, 0, 0};
	}
};

ccMeshIndexCache::ccMeshIndexCache(ccGLCacheList::Seat seat, ccGenericMesh& owner)
    : m_owner(owner)
    , m_core(seat, owner.glResidencyKey())
{
	// a target drawn earlier in the frame gives back at the end of the paint (no GL call)
	m_core.reservation().setOnEvict([this]() { evictIfRequested(); });
}

ccMeshIndexCache::~ccMeshIndexCache() = default;

void ccMeshIndexCache::releaseListed()
{
	releaseAll();
}

std::size_t ccMeshIndexCache::listedBytes() const
{
	return static_cast<std::size_t>(m_core.slotBytes());
}

ccGLCacheList::Owner ccMeshIndexCache::listedOwner() const
{
	return ccGLCacheList::Owner(&m_owner);
}

ccMeshIndexCache::Sources ccMeshIndexCache::readSources() const
{
	Sources s;

	// the kind of the owner is read here, not in the constructor:
	// the cache object can be made while the owner is under construction
	s.sub = dynamic_cast<const ccSubMesh*>(&m_owner);
	if (s.sub)
	{
		s.parent  = s.sub->getAssociatedMesh();
		s.subMesh = s.sub->subMeshStamp().current();
	}
	else
	{
		s.mesh   = dynamic_cast<const ccMesh*>(&m_owner);
		s.parent = s.mesh;
	}
	// the stamps before the sizes
	s.triangles       = s.parent ? s.parent->trianglesStamp().current() : 0;
	s.materialIndexes = s.parent ? s.parent->materialIndexStamp().current() : 0;

	s.cloud = dynamic_cast<ccPointCloud*>(m_owner.getAssociatedCloud());
	if (s.cloud)
	{
		ReadDisplayedSF(*s.cloud, s.sf, s.sfStamp, s.scale);
		// the stamp before the table; both through const access (a non-const access counts as a write)
		const ccPointCloud& cloud = *s.cloud;
		s.visibilityStamp         = cloud.visibilityStamp().current();
		s.visibility              = &cloud.getTheVisibilityArray();
		s.points                  = cloud.pointsStamp().current();
	}
	s.cloudSize     = s.cloud ? s.cloud->size() : 0;
	s.triangleCount = m_owner.size();

	return s;
}

bool ccMeshIndexCache::updateKeptList(const Sources& s, const ccMeshKeepFilters& filters)
{
	// the stamps of a filter that is off are not read: a change of a source that no filter reads keeps the list
	const std::uint64_t sfStamp         = filters.hiddenSF ? s.sfStamp : 0;
	const std::uint64_t scaleStamp      = filters.hiddenSF ? s.scale : 0;
	const std::uint64_t visibilityStamp = filters.hiddenVertices ? s.visibilityStamp : 0;
	if (m_kept.valid
	    && m_kept.filters.hiddenSF == filters.hiddenSF
	    && m_kept.filters.hiddenVertices == filters.hiddenVertices
	    && m_kept.trianglesStamp == s.triangles
	    && m_kept.subMeshStamp == s.subMesh
	    && m_kept.sfStamp == sfStamp
	    && m_kept.scaleStamp == scaleStamp
	    && m_kept.visibilityStamp == visibilityStamp)
	{
		return true;
	}

	// the checks of 'prepare' passed: each filter that is on has its source
	assert(!filters.hiddenSF || s.sf);
	assert(!filters.hiddenVertices || s.visibility);
	const ccScalarField*                            sf         = filters.hiddenSF ? s.sf : nullptr;
	const ccGenericPointCloud::VisibilityTableType* visibility = filters.hiddenVertices ? s.visibility : nullptr;

	// the old list is dropped first: a failure leaves no list (the new list has a new identity)
	m_kept = KeptList();
	try
	{
		ccMeshBufferFill::KeptTriangles(m_owner, sf, visibility, m_kept.triangles, ccParallel::Mode::Parallel);
	}
	catch (const std::bad_alloc&)
	{
		m_kept = KeptList();
		return false;
	}
	m_kept.filters         = filters;
	m_kept.trianglesStamp  = s.triangles;
	m_kept.subMeshStamp    = s.subMesh;
	m_kept.sfStamp         = sfStamp;
	m_kept.scaleStamp      = scaleStamp;
	m_kept.visibilityStamp = visibilityStamp;
	m_kept.valid           = true;
	return true;
}

std::size_t ccMeshIndexCache::keptTriangleCount() const
{
	return m_kept.triangles.size();
}

bool ccMeshIndexCache::updateMovingList(const Sources& s, const ccMeshSequenceInputs& inputs)
{
	if (!inputs.moving.any())
	{
		return false;
	}
	// the source: the sequence of a still frame (Kept made again first, as 'prepare' does)
	const ccMeshSequence source = inputs.stillSequence();
	const SequenceRef    from   = resolveSequence(s, source, inputs);
	if (!from.valid)
	{
		m_moving = MovingList();
		return false;
	}
	const unsigned step = MovingStepOf(inputs.moving, from.count);
	if (m_moving.valid
	    && m_moving.source == source
	    && m_moving.sourceKey[0] == from.key[0]
	    && m_moving.sourceKey[1] == from.key[1]
	    && m_moving.step == step)
	{
		return true;
	}

	// the old list is dropped first: a failure leaves no list (the new list has a new identity)
	m_moving = MovingList();
	try
	{
		ccMeshBufferFill::StrideTriangles(from.count, from.triangles, step, m_moving.triangles);
	}
	catch (const std::bad_alloc&)
	{
		m_moving = MovingList();
		return false;
	}
	m_moving.source       = source;
	m_moving.sourceKey[0] = from.key[0];
	m_moving.sourceKey[1] = from.key[1];
	m_moving.step         = step;
	m_moving.valid        = true;
	return true;
}

ccMeshIndexCache::SequenceRef ccMeshIndexCache::resolveSequence(const Sources& s, ccMeshSequence sequence, const ccMeshSequenceInputs& inputs)
{
	SequenceRef              ref;
	const ccMeshKeepFilters& filters = inputs.filters;
	switch (sequence)
	{
	case ccMeshSequence::Full:
		ref.count  = s.triangleCount;
		ref.key[0] = s.triangles;
		ref.key[1] = s.subMesh;
		ref.valid  = true;
		break;
	case ccMeshSequence::Kept:
		// a filter that is on needs its source (updateKeptList reads it)
		if ((filters.hiddenSF && !s.sf) || (filters.hiddenVertices && !s.visibility))
		{
			break;
		}
		// the kept list of 'prepare': the tables of the sequence and the kept buffers read one list
		if (!updateKeptList(s, filters))
		{
			break;
		}
		ref.triangles = &m_kept.triangles;
		ref.count     = m_kept.triangles.size();
		// the identity of the list is new for each list: it stands for every stamp of the list
		ref.key[0] = m_kept.identity;
		ref.valid  = true;
		break;
	case ccMeshSequence::Moving:
		// the Moving list of 'prepare' (its source resolved first): the tables of the sequence and the Moving buffers read one list
		if (!updateMovingList(s, inputs))
		{
			break;
		}
		ref.triangles = &m_moving.triangles;
		ref.count     = m_moving.triangles.size();
		// the identity of the list stands for its source, the key of the source and N
		ref.key[0] = m_moving.identity;
		ref.valid  = true;
		break;
	}
	return ref;
}

ccMeshIndexCache::SequenceTables& ccMeshIndexCache::tablesOf(ccMeshSequence sequence)
{
	switch (sequence)
	{
	case ccMeshSequence::Full:
		return m_fullTables;
	case ccMeshSequence::Kept:
		return m_keptTables;
	case ccMeshSequence::Moving:
		return m_movingTables;
	}
	// a value outside the enum: no table of a sequence is ever given for it
	assert(false);
	return m_fullTables;
}

unsigned ccMeshIndexCache::movingStep(const ccMeshSequenceInputs& inputs)
{
	if (!inputs.moving.any())
	{
		return 1;
	}
	const SequenceRef from = resolveSequence(readSources(), inputs.stillSequence(), inputs);
	if (!from.valid)
	{
		return 1;
	}
	return MovingStepOf(inputs.moving, from.count);
}

const std::vector<ccMeshBufferFill::Run>* ccMeshIndexCache::runs(ccMeshSequence sequence, const ccMeshSequenceInputs& inputs)
{
	const Sources     s   = readSources();
	const SequenceRef seq = resolveSequence(s, sequence, inputs);
	if (!seq.valid)
	{
		return nullptr;
	}

	return tablesOf(sequence).runs.get(TableKey{seq.key[0], seq.key[1], s.materialIndexes},
	                                   [this, &seq](std::vector<ccMeshBufferFill::Run>& runs)
	                                   { ccMeshBufferFill::MaterialRuns(m_owner, seq.triangles, runs, ccParallel::Mode::Parallel); });
}

const std::vector<ccBlockBoxes::Box>* ccMeshIndexCache::blockBoxes(ccMeshSequence sequence, const ccMeshSequenceInputs& inputs)
{
	const Sources s = readSources();
	if (!s.cloud || (!s.mesh && !s.sub))
	{
		return nullptr;
	}

	// the index check of 'prepare' (no source is needed but the vertices): the boxes read a point per vertex number
	updateMaxIndexes(s);
	if (ccMeshBufferFill::CheckSources(m_owner,
	                                   *s.cloud,
	                                   nullptr,
	                                   0,
	                                   m_max.hasVertex ? m_max.vertex : 0,
	                                   ccMeshBufferFill::ParentMaxVertex(),
	                                   m_max.hasTriangle ? m_max.triangle : 0)
	    != SourceCheck::Ok)
	{
		return nullptr;
	}

	const SequenceRef seq = resolveSequence(s, sequence, inputs);
	// the draw ranges of the boxes name index entries: 3 per triangle
	// (a wire draw has 6, but a wire buffer above the GL range is never built: ccGLBufferSlot refuses it)
	if (!seq.valid || seq.count > std::numeric_limits<std::size_t>::max() / 3 || !ccBlockBoxes::RangesFit(3 * seq.count))
	{
		return nullptr;
	}

	return tablesOf(sequence).boxes.get(TableKey{seq.key[0], seq.key[1], s.points},
	                 [this, &s, &seq](std::vector<ccBlockBoxes::Box>& boxes)
	                 {
		                 if (ccGLBufferTestHooks::failNextBoxTable)
		                 {
			                 // the tests of an allocation failure: no table, as with std::bad_alloc
			                 ccGLBufferTestHooks::failNextBoxTable = false;
			                 throw std::bad_alloc();
		                 }
		                 const CCVector3* points = (s.cloudSize != 0) ? s.cloud->getPoint(0) : nullptr;
		                 if (s.mesh && !seq.triangles)
		                 {
			                 // the triangles of a ccMesh are one array of 3 vertex numbers (as the TrianglesIndexed upload)
			                 const unsigned* vertices = reinterpret_cast<const unsigned*>(s.mesh->triVertIndexesData());
			                 ccBlockBoxes::ComputeTriangles(points, vertices, seq.count, ccMeshBlockTriangles, boxes, ccParallel::Mode::Parallel);
			                 return;
		                 }
		                 // the vertex numbers of the TrianglesIndexed (or TrianglesIndexedKept, TrianglesIndexedMoving) fill: one source
		                 // for the buffer and the boxes
		                 std::vector<unsigned> vertices(3 * seq.count); // may throw std::bad_alloc: no table
		                 if (seq.triangles)
		                 {
			                 ccMeshBufferFill::FillKeptTriangles(m_owner, *seq.triangles, Layout::Indexed, vertices.data(), ccParallel::Mode::Parallel);
		                 }
		                 else
		                 {
			                 ccMeshBufferFill::FillSubMeshTriangles(*s.sub, Layout::Indexed, vertices.data(), ccParallel::Mode::Parallel);
		                 }
		                 ccBlockBoxes::ComputeTriangles(points, vertices.data(), seq.count, ccMeshBlockTriangles, boxes, ccParallel::Mode::Parallel);
	                 });
}

void ccMeshIndexCache::updateMaxIndexes(const Sources& s)
{
	if (m_max.valid && m_max.trianglesStamp == s.triangles && m_max.subMeshStamp == s.subMesh)
	{
		return;
	}

	m_max                = MaxIndexes();
	m_max.trianglesStamp = s.triangles;
	m_max.subMeshStamp   = s.subMesh;
	m_max.hasVertex      = ccMeshBufferFill::MaxVertexIndex(m_owner, m_max.vertex, ccParallel::Mode::Parallel);
	m_max.hasTriangle    = s.sub && ccMeshBufferFill::MaxGlobalTriangleIndex(*s.sub, m_max.triangle, ccParallel::Mode::Parallel);
	m_max.valid          = true;
}

bool ccMeshIndexCache::maxVertexIndex(unsigned& maxIndex)
{
	updateMaxIndexes(readSources());
	if (m_max.hasVertex)
	{
		maxIndex = m_max.vertex;
	}
	return m_max.hasVertex;
}

bool ccMeshIndexCache::maxGlobalTriangle(unsigned& maxIndex)
{
	updateMaxIndexes(readSources());
	if (m_max.hasTriangle)
	{
		maxIndex = m_max.triangle;
	}
	return m_max.hasTriangle;
}

ccMeshBufferFill::ParentMaxVertex ccMeshIndexCache::parentMaxVertex()
{
	ccMeshBufferFill::ParentMaxVertex result;

	const Sources s = readSources();
	if (s.mesh)
	{
		updateMaxIndexes(s);
		result.any   = m_max.hasVertex;
		result.value = m_max.hasVertex ? m_max.vertex : 0;
	}
	return result;
}

bool ccMeshIndexCache::failed()
{
	return m_core.isMarked(readSources().markValues());
}

ccGLBufferSlot& ccMeshIndexCache::slot(ccMeshBufferKind kind)
{
	return m_core.slot(kind);
}

void ccMeshIndexCache::releaseAll()
{
	m_core.releaseAll();
	m_kept         = KeptList();
	m_moving       = MovingList();
	m_fullTables   = SequenceTables();
	m_keptTables   = SequenceTables();
	m_movingTables = SequenceTables();
}

void ccMeshIndexCache::joinFamily(const ccGLResidencyKey& familyKey)
{
	m_core.reservation().setKey(familyKey);
}

void ccMeshIndexCache::markDrawn(std::int64_t rank, bool selected)
{
	m_core.reservation().markDrawn(rank, selected);
}

bool ccMeshIndexCache::evictIfRequested()
{
	if (!m_core.reservation().evictRequested())
	{
		return false;
	}
	// what the family held, before this release; the family's mark lives in the vertex cache of its ccMesh
	const ccSubMesh*    sub         = dynamic_cast<const ccSubMesh*>(&m_owner);
	const ccMesh*       familyMesh  = sub ? sub->getAssociatedMesh() : dynamic_cast<const ccMesh*>(&m_owner);
	ccMeshVertexCache*  vertexCache = familyMesh ? familyMesh->existingVertexCache() : nullptr;
	const std::uint64_t familyBytes = familyMesh ? ccGLProcessMemoryResidency().bytesOf(familyMesh->glResidencyKey()) : 0;
	// all or none: every buffer and the kept list go (the release drops the request)
	releaseAll();
	if (vertexCache)
	{
		vertexCache->noteFamilyReleased(familyBytes);
	}
	return true;
}

std::uint64_t ccMeshIndexCache::reservedBytes() const
{
	return m_core.reservation().bytes();
}

ccGLBufferSlot::Result ccMeshIndexCache::build(QOpenGLFunctions_2_1* gl, ccGLBufferSlot& target, ccMeshBufferKind kind, const Sources& s, const ccMeshBufferPlan& plan)
{
	using ccParallel::Mode;

	const Stamps&             stamps     = plan.stamps;
	const std::size_t         entryCount = plan.entryCount;
	const std::size_t         byteCount  = entryCount * plan.bytesPerEntry;
	const QOpenGLBuffer::Type type       = QOpenGLBuffer::IndexBuffer;
	const GLenum              usage      = ccGLBufferSlot::CacheUsage;
	const ccGenericMesh*      owner      = &m_owner;
	const ccSubMesh*          sub        = s.sub;

	switch (kind)
	{
	case Kind::TrianglesIndexed:
		if (s.mesh)
		{
			// the triangles of a ccMesh are one array of 3 vertex numbers
			return target.upload(gl, type, usage, s.mesh->triVertIndexesData(), byteCount, entryCount, stamps);
		}
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillSubMeshTriangles(*sub, Layout::Indexed, static_cast<unsigned*>(dst), Mode::Parallel); });
	case Kind::TrianglesExpanded:
		if (!sub)
		{
			// 'prepare' refuses this request
			break;
		}
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillSubMeshTriangles(*sub, Layout::Expanded, static_cast<unsigned*>(dst), Mode::Parallel); });
	case Kind::WireIndexed:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillWire(*owner, Layout::Indexed, static_cast<unsigned*>(dst), Mode::Parallel); });
	case Kind::WireExpanded:
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillWire(*owner, Layout::Expanded, static_cast<unsigned*>(dst), Mode::Parallel); });
	case Kind::TrianglesIndexedKept:
	case Kind::TrianglesExpandedKept:
	case Kind::WireIndexedKept:
	case Kind::WireExpandedKept:
	case Kind::TrianglesIndexedMoving:
	case Kind::TrianglesExpandedMoving:
	case Kind::WireIndexedMoving:
	case Kind::WireExpandedMoving:
	{
		// no triangle in the list: nothing to draw, and no GL buffer
		if (entryCount == 0)
		{
			target.makeEmpty(stamps);
			return ccGLBufferSlot::Result::Ok;
		}
		// the list of the kind's sequence (the plan read the same list)
		const IndexKindParts         parts  = PartsOf(kind);
		const std::vector<unsigned>* list   = (parts.sequence == ccMeshSequence::Moving) ? &m_moving.triangles : &m_kept.triangles;
		const Layout                 layout = parts.layout;
		if (parts.wire)
		{
			return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
			                      { ccMeshBufferFill::FillKeptWire(*owner, *list, layout, static_cast<unsigned*>(dst), Mode::Parallel); });
		}
		return target.rebuild(gl, type, usage, byteCount, entryCount, stamps, [=](void* dst)
		                      { ccMeshBufferFill::FillKeptTriangles(*owner, *list, layout, static_cast<unsigned*>(dst), Mode::Parallel); });
	}
	// the vertex cache builds these: 'checks' refuses them here
	case Kind::IdxPosition:
	case Kind::IdxRGBA:
	case Kind::IdxSFColor:
	case Kind::IdxVertexNormal:
	case Kind::ExpPosition:
	case Kind::ExpRGBA:
	case Kind::ExpSFColor:
	case Kind::ExpVertexNormal:
	case Kind::ExpTriNormal:
	case Kind::ExpTexCoord:
	case Kind::Count:
		break;
	}

	assert(false);
	return ccGLBufferSlot::Result::AllocationFailed;
}

ccMeshCachePrepare ccMeshIndexCache::checks(const Sources& s, unsigned kindBits, const ccMeshSequenceInputs& inputs, QString& warning)
{
	const ccMeshKeepFilters& filters = inputs.filters;
	if (m_core.isMarked(s.markValues()))
	{
		return ccMeshCachePrepare::Marked;
	}

	if (!s.mesh && !s.sub)
	{
		if (m_core.warningIsDue(NoMeshCode, Values{}))
		{
			warning = Warning(m_owner, "this kind of mesh has no GPU cache");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	// a request that this cache cannot build is never 'Ready'.
	// A ccMesh draws its expanded set with glDrawArrays: it has no TrianglesExpanded buffer.
	if ((kindBits & ~m_core.heldKinds()) || (s.mesh && (kindBits & ccMeshBufferBit(Kind::TrianglesExpanded))))
	{
		if (m_core.warningIsDue(KindNotHeldCode, Values{kindBits, 0, 0, 0, 0, 0}))
		{
			warning = Warning(m_owner, "a buffer was asked that its index cache does not hold");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	if (!s.cloud)
	{
		if (m_core.warningIsDue(NoCloudCode, Values{}))
		{
			warning = Warning(m_owner, "its vertices are not a point cloud");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	// a Moving kind comes from a hold (#168): its inputs have the limit that gives N (reserveOptional gives no hold without)
	const bool withMoving = (kindBits & MovingIndexKinds) != 0;

	// index ranges and, for the kinds that read the kept list, the sources of the filters, before any fill or upload
	// (O(1) while no stamp changes). The Moving kinds read it when their source is Kept
	updateMaxIndexes(s);
	const bool     withKept = (kindBits & KeptIndexKinds) != 0 || (withMoving && inputs.stillSequence() == ccMeshSequence::Kept);
	const unsigned needs    = (withKept && filters.hiddenSF ? ccMeshBufferFill::NeedSF : 0u)
	                       | (withKept && filters.hiddenVertices ? ccMeshBufferFill::NeedVisibility : 0u);
	const SourceCheck check = ccMeshBufferFill::CheckSources(m_owner,
	                                                         *s.cloud,
	                                                         s.sf,
	                                                         needs,
	                                                         m_max.hasVertex ? m_max.vertex : 0,
	                                                         ccMeshBufferFill::ParentMaxVertex(),
	                                                         m_max.hasTriangle ? m_max.triangle : 0);
	if (check != SourceCheck::Ok)
	{
		if (m_core.warningIsDue(static_cast<int>(check), s.warningValues(check)))
		{
			warning = Warning(m_owner, CheckReason(check));
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	// the kept list of the kept kinds (made again when its filters or one of its stamps differ)
	if (withKept && !updateKeptList(s, filters))
	{
		return m_core.allocationFailed(m_owner, s.markValues(), "not enough memory for the list of the shown triangles", warning);
	}
	// the Moving list of the Moving kinds (made again when its source, the key of the source or N differ). A draw made it
	// first in reserveOptional, where a failure only leaves the Moving kinds out: here it is fresh
	if (withMoving && !updateMovingList(s, inputs))
	{
		return m_core.allocationFailed(m_owner, s.markValues(), "not enough memory for the list of the triangles drawn while moving", warning);
	}

	return ccMeshCachePrepare::Ready;
}

ccMeshCachePrepare ccMeshIndexCache::peakBytes(ccMeshRequiredKinds kinds, const ccMeshSequenceInputs& inputs, std::uint64_t& peak, QString& warning)
{
	warning.clear();
	const unsigned           kindBits = kinds.bits();
	const Sources            s       = readSources();
	const ccMeshCachePrepare checked = checks(s, kindBits, inputs, warning);
	if (checked != ccMeshCachePrepare::Ready)
	{
		return checked;
	}
	// a still draw (no Moving limit) draws no Moving kind in this paint (R3): for its own ask they are unused (I-1)
	const unsigned notThisPaint = inputs.moving.any() ? 0u : MovingIndexKinds;
	peak = m_core.peakBytes(kindBits, [this, &s](Kind kind) { return s.plan(kind, m_kept, m_moving); }, notThisPaint);
	return ccMeshCachePrepare::Ready;
}

std::optional<ccMeshOptionalHold> ccMeshIndexCache::reserveOptional(ccMeshRequiredKinds required, ccMeshOptionalKinds optional, const ccMeshSequenceInputs& inputs)
{
	const unsigned kindBits = required.bits() | optional.bits();
	const Sources  s        = readSources();
	// the Moving list first, out of 'checks': a list that cannot be made leaves the optional kinds out, with no failed mark
	// (an optional kind never sends the mesh to the per-frame path). No Moving limit: no list
	if ((kindBits & MovingIndexKinds) && !resolveSequence(s, ccMeshSequence::Moving, inputs).valid)
	{
		return std::nullopt;
	}
	// the checks of the draw's own kinds passed before (peakBytes): a failed check here says nothing new
	QString                  warning;
	const ccMeshCachePrepare checked = checks(s, kindBits, inputs, warning);
	if (checked != ccMeshCachePrepare::Ready)
	{
		return std::nullopt;
	}
	const std::uint64_t peak = m_core.peakBytes(kindBits, [this, &s](Kind kind) { return s.plan(kind, m_kept, m_moving); });
	// the room only: no eviction target, no claim (B5)
	if (!m_core.reservation().reserveOptional(std::max(peak, m_core.reservation().bytes())))
	{
		return std::nullopt;
	}
	// the one place that makes a hold (#168)
	return ccMeshOptionalHold(kindBits, inputs);
}

ccMeshCachePrepare ccMeshIndexCache::prepare(QOpenGLFunctions_2_1* gl, ccMeshRequiredKinds kinds, const ccMeshSequenceInputs& inputs, QString& warning)
{
	return prepareKinds(gl, kinds.bits(), inputs, warning);
}

ccMeshCachePrepare ccMeshIndexCache::prepare(QOpenGLFunctions_2_1* gl, ccMeshOptionalHold&& hold, QString& warning)
{
	// the kinds and the inputs of the reserve. The core chooses the ask from the kinds: the room only
	return prepareKinds(gl, hold.m_kindBits, hold.m_inputs, warning);
}

ccMeshCachePrepare ccMeshIndexCache::prepareKinds(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshSequenceInputs& inputs, QString& warning)
{
	warning.clear();
	assert(gl);
	const ccGLBindingReset bindingReset(gl);

	const Sources            s       = readSources();
	const ccMeshCachePrepare checked = checks(s, kindBits, inputs, warning);
	if (checked != ccMeshCachePrepare::Ready)
	{
		return checked;
	}

	return m_core.buildStale(
	    m_owner,
	    kindBits,
	    s.markValues(),
	    [this, &s](Kind kind)
	    { return s.plan(kind, m_kept, m_moving); },
	    [this, gl, &s](ccGLBufferSlot& target, Kind kind, const Plan& plan)
	    { return build(gl, target, kind, s, plan); },
	    warning);
}
