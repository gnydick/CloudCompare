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
#include "../include/ccMesh.h"
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"
#include "../include/ccSubMesh.h"

// Qt
#include <QOpenGLFunctions_2_1>

// System
#include <cassert>
#include <limits>

// direct uploads: the source array already has the layout of the buffer
static_assert(sizeof(PointCoordinateType) == sizeof(float), "the position buffer holds GL_FLOAT values");
static_assert(sizeof(CCVector3) == 3 * sizeof(PointCoordinateType), "the point array is uploaded as it is: 3 coordinates per point");
static_assert(sizeof(ccColor::Rgba) == 4 * sizeof(ColorCompType) && sizeof(ColorCompType) == 1, "the color array is uploaded as it is: 4 bytes per color");
static_assert(sizeof(CCCoreLib::VerticesIndexes) == 3 * sizeof(unsigned) && sizeof(unsigned) == sizeof(GLuint), "the triangle array is uploaded as it is: 3 GL_UNSIGNED_INT per triangle");

namespace
{
	using Kind   = ccMeshBufferKind;
	using Stamps = ccGLBufferSlot::Stamps;
	using Values = ccMeshCacheFailureState::Values;
	using ccMeshBufferFill::Layout;
	using ccMeshBufferFill::SourceCheck;

	constexpr unsigned Bit(Kind kind)
	{
		return 1u << static_cast<unsigned>(kind);
	}

	constexpr unsigned IndexedVertexKinds  = Bit(Kind::IdxPosition) | Bit(Kind::IdxRGBA) | Bit(Kind::IdxSFColor) | Bit(Kind::IdxVertexNormal);
	constexpr unsigned ExpandedVertexKinds = Bit(Kind::ExpPosition) | Bit(Kind::ExpRGBA) | Bit(Kind::ExpSFColor) | Bit(Kind::ExpVertexNormal) | Bit(Kind::ExpTriNormal) | Bit(Kind::ExpTexCoord);
	constexpr unsigned VertexKinds         = IndexedVertexKinds | ExpandedVertexKinds;
	constexpr unsigned IndexKinds          = Bit(Kind::TrianglesIndexed) | Bit(Kind::TrianglesExpanded) | Bit(Kind::WireIndexed) | Bit(Kind::WireExpanded);

	constexpr unsigned KindCount = static_cast<unsigned>(Kind::Count);

	// codes of the warnings that are not a SourceCheck value
	constexpr int NoCloudCode = -1;
	constexpr int NoMeshCode  = -2;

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

	//! Resets both buffer bindings when 'prepare' returns, on every path
	struct BindingReset
	{
		explicit BindingReset(QOpenGLFunctions_2_1* gl)
		    : m_gl(gl)
		{
		}
		~BindingReset()
		{
			if (m_gl)
			{
				m_gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
				m_gl->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
			}
		}
		BindingReset(const BindingReset&)            = delete;
		BindingReset& operator=(const BindingReset&) = delete;

		QOpenGLFunctions_2_1* m_gl;
	};

	//! What one buffer is built from
	struct Plan
	{
		Stamps      stamps{};
		std::size_t entryCount    = 0;
		std::size_t bytesPerEntry = 0;
	};
} // namespace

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

ccMeshVertexCache::ccMeshVertexCache(ccMesh& owner)
    : m_owner(owner)
    , m_unmapWarned(false)
{
}

// the slots free their buffers through QOpenGLBuffer: no GL call is made here
ccMeshVertexCache::~ccMeshVertexCache() = default;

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

		// the cloud keeps the scalar field alive during this call
		s.sf = s.cloud->getCurrentDisplayedScalarField().get();
		if (s.sf)
		{
			s.sfStamp = s.sf->changeStamp().current();
			// the scale that the fill reads
			const ccColorScale::Shared& scale = s.sf->getColorScale();
			s.scale                           = scale ? scale->changeStamp().current() : 0;
		}

		s.cloudSize = s.cloud->size();
	}
	s.triangleCount = m_owner.size();

	return s;
}

bool ccMeshVertexCache::failed()
{
	return m_failure.isMarked(readSources().markValues());
}

ccGLBufferSlot& ccMeshVertexCache::slot(ccMeshBufferKind kind)
{
	assert(static_cast<unsigned>(kind) < KindCount);
	return m_slots[static_cast<std::size_t>(kind)];
}

void ccMeshVertexCache::releaseSlots()
{
	for (ccGLBufferSlot& slot : m_slots)
	{
		slot.release();
	}
}

void ccMeshVertexCache::releaseAll()
{
	releaseSlots();
	m_failure.clear();
	m_unmapWarned = false;
}

ccGLBufferSlot::Result ccMeshVertexCache::build(QOpenGLFunctions_2_1* gl, ccMeshBufferKind kind, const Sources& s, const ccGLBufferSlot::Stamps& stamps, std::size_t entryCount)
{
	using ccParallel::Mode;

	ccGLBufferSlot&           target    = slot(kind);
	const std::size_t         byteCount = entryCount * s.plan(kind).bytesPerEntry;
	const QOpenGLBuffer::Type type      = QOpenGLBuffer::VertexBuffer;
	const GLenum              usage     = GL_DYNAMIC_DRAW;
	const ccMesh*             mesh      = &m_owner;
	const ccPointCloud*       cloud     = s.cloud;
	const ccScalarField*      sf        = s.sf;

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

ccMeshCachePrepare ccMeshVertexCache::prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshBufferFill::ParentMaxVertex& parentMax, QString& warning)
{
	warning.clear();
	assert(gl);
	const BindingReset bindingReset(gl);

	// kinds of the index cache are not served here
	assert((kindBits & ~VertexKinds) == 0);
	kindBits &= VertexKinds;

	const Sources s = readSources();

	if (m_failure.isMarked(s.markValues()))
	{
		return ccMeshCachePrepare::Marked;
	}

	if (!s.cloud)
	{
		if (m_failure.warningIsDue(NoCloudCode, Values{}))
		{
			warning = Warning(m_owner, "its vertices are not a point cloud");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	// source sizes and index ranges, before any fill or upload
	unsigned needs = 0;
	if (kindBits & (Bit(Kind::IdxRGBA) | Bit(Kind::ExpRGBA)))
	{
		needs |= ccMeshBufferFill::NeedRGBA;
	}
	if (kindBits & (Bit(Kind::IdxVertexNormal) | Bit(Kind::ExpVertexNormal)))
	{
		needs |= ccMeshBufferFill::NeedVertexNormals;
	}
	if (kindBits & (Bit(Kind::IdxSFColor) | Bit(Kind::ExpSFColor)))
	{
		needs |= ccMeshBufferFill::NeedSF;
	}
	if (kindBits & Bit(Kind::ExpTriNormal))
	{
		needs |= ccMeshBufferFill::NeedTriNormals;
	}
	if (kindBits & Bit(Kind::ExpTexCoord))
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
		if (m_failure.warningIsDue(static_cast<int>(check), s.warningValues(check)))
		{
			warning = Warning(m_owner, CheckReason(check));
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	for (unsigned k = 0; k < KindCount; ++k)
	{
		const Kind kind = static_cast<Kind>(k);
		if (!(kindBits & Bit(kind)))
		{
			continue;
		}

		const Plan plan = s.plan(kind);
		if (slot(kind).isFresh(plan.stamps, plan.entryCount))
		{
			continue;
		}

		const ccGLBufferSlot::Result result = build(gl, kind, s, plan.stamps, plan.entryCount);
		if (result == ccGLBufferSlot::Result::AllocationFailed)
		{
			// no draw holds a buffer between two draws: the release cannot break another mesh
			releaseSlots();
			m_failure.setMark(s.markValues());
			warning = Warning(m_owner, BuildFailureReason(result, kind, plan.entryCount));
			return ccMeshCachePrepare::RebuildFailed;
		}
		if (result == ccGLBufferSlot::Result::UnmapFailed)
		{
			if (!m_unmapWarned)
			{
				m_unmapWarned = true;
				warning       = Warning(m_owner, BuildFailureReason(result, kind, plan.entryCount));
			}
			return ccMeshCachePrepare::RebuildFailed;
		}
	}

	return ccMeshCachePrepare::Ready;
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

	std::uint64_t triangles = 0;
	std::uint64_t subMesh   = 0;

	std::size_t cloudSize     = 0;
	std::size_t triangleCount = 0; //!< of the owner

	//! Values of the failed mark: the triangles stamp and, for a sub-mesh, the sub-mesh stamp
	Values markValues() const
	{
		return Values{triangles, subMesh, 0, 0, 0, 0};
	}

	Plan plan(Kind kind) const
	{
		const bool        wire     = (kind == Kind::WireIndexed || kind == Kind::WireExpanded);
		const bool        expanded = (kind == Kind::TrianglesExpanded || kind == Kind::WireExpanded);
		const std::size_t count    = (wire ? 6 : 3) * triangleCount;
		// the expanded index buffers of a sub-mesh hold triangle numbers only: they do not read the parent's triangles
		if (sub && expanded)
		{
			return Plan{Stamps{subMesh, 0, 0, 0}, count, sizeof(GLuint)};
		}
		return Plan{Stamps{triangles, subMesh, 0, 0}, count, sizeof(GLuint)};
	}
};

ccMeshIndexCache::ccMeshIndexCache(ccGenericMesh& owner)
    : m_owner(owner)
    , m_unmapWarned(false)
{
}

ccMeshIndexCache::~ccMeshIndexCache() = default;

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
	s.triangles = s.parent ? s.parent->trianglesStamp().current() : 0;

	s.cloud         = dynamic_cast<ccPointCloud*>(m_owner.getAssociatedCloud());
	s.cloudSize     = s.cloud ? s.cloud->size() : 0;
	s.triangleCount = m_owner.size();

	return s;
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
	return m_failure.isMarked(readSources().markValues());
}

ccGLBufferSlot& ccMeshIndexCache::slot(ccMeshBufferKind kind)
{
	assert(static_cast<unsigned>(kind) < KindCount);
	return m_slots[static_cast<std::size_t>(kind)];
}

void ccMeshIndexCache::releaseSlots()
{
	for (ccGLBufferSlot& slot : m_slots)
	{
		slot.release();
	}
}

void ccMeshIndexCache::releaseAll()
{
	releaseSlots();
	m_failure.clear();
	m_unmapWarned = false;
}

ccGLBufferSlot::Result ccMeshIndexCache::build(QOpenGLFunctions_2_1* gl, ccMeshBufferKind kind, const Sources& s, const ccGLBufferSlot::Stamps& stamps, std::size_t entryCount)
{
	using ccParallel::Mode;

	ccGLBufferSlot&           target    = slot(kind);
	const std::size_t         byteCount = entryCount * sizeof(GLuint);
	const QOpenGLBuffer::Type type      = QOpenGLBuffer::IndexBuffer;
	const GLenum              usage     = GL_STATIC_DRAW;
	const ccGenericMesh*      owner     = &m_owner;
	const ccSubMesh*          sub       = s.sub;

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
	default:
		break;
	}

	assert(false);
	return ccGLBufferSlot::Result::AllocationFailed;
}

ccMeshCachePrepare ccMeshIndexCache::prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, QString& warning)
{
	warning.clear();
	assert(gl);
	const BindingReset bindingReset(gl);

	// kinds of the vertex cache are not served here
	assert((kindBits & ~IndexKinds) == 0);
	kindBits &= IndexKinds;

	const Sources s = readSources();

	if (m_failure.isMarked(s.markValues()))
	{
		return ccMeshCachePrepare::Marked;
	}

	if (!s.mesh && !s.sub)
	{
		if (m_failure.warningIsDue(NoMeshCode, Values{}))
		{
			warning = Warning(m_owner, "this kind of mesh has no GPU cache");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}
	if (s.mesh)
	{
		// a ccMesh draws its expanded set with glDrawArrays: it has no such buffer
		assert(!(kindBits & Bit(Kind::TrianglesExpanded)));
		kindBits &= ~Bit(Kind::TrianglesExpanded);
	}

	if (!s.cloud)
	{
		if (m_failure.warningIsDue(NoCloudCode, Values{}))
		{
			warning = Warning(m_owner, "its vertices are not a point cloud");
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	// index ranges, before any fill or upload (O(1) while no stamp changes)
	updateMaxIndexes(s);
	const SourceCheck check = ccMeshBufferFill::CheckSources(m_owner,
	                                                        *s.cloud,
	                                                        nullptr,
	                                                        0,
	                                                        m_max.hasVertex ? m_max.vertex : 0,
	                                                        ccMeshBufferFill::ParentMaxVertex(),
	                                                        m_max.hasTriangle ? m_max.triangle : 0);
	if (check != SourceCheck::Ok)
	{
		if (m_failure.warningIsDue(static_cast<int>(check), Values{s.triangles, s.subMesh, s.cloudSize, 0, 0, 0}))
		{
			warning = Warning(m_owner, CheckReason(check));
		}
		return ccMeshCachePrepare::SourceCheckFailed;
	}

	for (unsigned k = 0; k < KindCount; ++k)
	{
		const Kind kind = static_cast<Kind>(k);
		if (!(kindBits & Bit(kind)))
		{
			continue;
		}

		const Plan plan = s.plan(kind);
		if (slot(kind).isFresh(plan.stamps, plan.entryCount))
		{
			continue;
		}

		const ccGLBufferSlot::Result result = build(gl, kind, s, plan.stamps, plan.entryCount);
		if (result == ccGLBufferSlot::Result::AllocationFailed)
		{
			releaseSlots();
			m_failure.setMark(s.markValues());
			warning = Warning(m_owner, BuildFailureReason(result, kind, plan.entryCount));
			return ccMeshCachePrepare::RebuildFailed;
		}
		if (result == ccGLBufferSlot::Result::UnmapFailed)
		{
			if (!m_unmapWarned)
			{
				m_unmapWarned = true;
				warning       = Warning(m_owner, BuildFailureReason(result, kind, plan.entryCount));
			}
			return ccMeshCachePrepare::RebuildFailed;
		}
	}

	return ccMeshCachePrepare::Ready;
}
