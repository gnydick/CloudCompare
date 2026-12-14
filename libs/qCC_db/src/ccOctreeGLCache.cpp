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
// ##########################################################################

#include "../include/ccOctreeGLCache.h"

// Local
#include "../include/ccBox.h"
#include "../include/ccCameraSensor.h"
#include "../include/ccGLDrawStats.h"
#include "../include/ccGLInstancing.h"
#include "../include/ccGLObjectPriority.h"
#include "../include/ccIncludeGL.h"
#include "../include/ccLog.h"
#include "../include/ccNormalVectors.h"
#include "../include/ccOctree.h"
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"

// CCCoreLib
#include <Neighbourhood.h>

// Qt
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QOpenGLShaderProgram>

// System
#include <cassert>
#include <new>
#include <vector>

// every switch over ccOctreeBufferKind below names each kind (a new kind is a compile error until each switch handles it)
#include "../include/ccSwitchCoversEnum.h"

static_assert(sizeof(PointCoordinateType) == sizeof(GLfloat), "the position and normal buffers hold GL_FLOAT values");
static_assert(sizeof(ColorCompType) == sizeof(GLubyte), "the color buffer holds GL_UNSIGNED_BYTE values");
static_assert(static_cast<unsigned>(ccOctreeBufferKind::Count) <= 32, "every kind has a bit in an unsigned");

namespace
{
	using Kind   = ccOctreeBufferKind;
	using Stamps = ccGLBufferSlot::Stamps;
	using Values = ccGLCacheFailureState::Values;

	constexpr std::size_t KindCount = static_cast<std::size_t>(Kind::Count);

	constexpr unsigned Bit(Kind kind)
	{
		return 1u << static_cast<unsigned>(kind);
	}

	// the buffers that each display mode holds (a draw releases the others)
	constexpr unsigned WireKinds   = Bit(Kind::WireLines) | Bit(Kind::WireColors);
	constexpr unsigned PointsKinds = Bit(Kind::GravityCenters) | Bit(Kind::CellColors) | Bit(Kind::CellNormals);
	constexpr unsigned CubesKinds  = Bit(Kind::CubeCorners) | Bit(Kind::CubeCenters) | Bit(Kind::CellColors) | Bit(Kind::CubeNormals);

	//! Vertices of the wire box of a cell (12 edges as GL_LINES)
	constexpr std::size_t WireVerticesPerCell = 24;
	//! Vertices of the cube of a cell (12 triangles)
	constexpr std::size_t CubeCornerCount = 36;

	// generic attributes of the cube program. 0 is the vertex; 2 and 3 are the normal and the color on the drivers
	// that give the fixed arrays and the generic attributes the same slots
	constexpr GLuint CenterAttribute = 1;
	constexpr GLuint ColorAttribute  = 6;
	constexpr GLuint NormalAttribute = 7;

	//! Lights of the fixed pipeline that the cube program reads (the least count that OpenGL 2.1 allows)
	constexpr int LightCount = 8;

	// codes of the warnings (the memory of the warnings keeps one entry per code)
	constexpr int BuildCode   = 1;
	constexpr int ProgramCode = 2;
	constexpr int BudgetCode  = 3;

	//! Bytes of one entry of the buffer of a kind
	constexpr std::size_t BytesPerEntry(Kind kind)
	{
		switch (kind)
		{
		case Kind::WireLines:
		case Kind::GravityCenters:
		case Kind::CellNormals:
		case Kind::CubeCorners:
		case Kind::CubeCenters:
		case Kind::CubeNormals:
			return 3 * sizeof(GLfloat);
		case Kind::WireColors:
		case Kind::CellColors:
			return 4 * sizeof(GLubyte);
		case Kind::Count:
			break;
		}
		return 0;
	}

	//! The cube program: the vertex colors of the fixed pipeline, for a cube moved to the center of its cell
	/** No fragment shader: the fixed pipeline takes the front and back colors, as after its own lighting.
	    The light equation is the one of OpenGL 2.1 (section 2.14.1), with the lights, light model and materials of the GL state.
	    GL_COLOR_MATERIAL is not read: with a cell color, that color is the diffuse material (uPerCellColor).
	**/
	const char* const CubeVertexShader = R"(#version 120
attribute vec3 aCenter;
attribute vec4 aCellColor;
attribute vec3 aCellNormal;
uniform bool uLit;
uniform bool uPerCellColor;
uniform bool uTwoSide;
uniform bool uLocalViewer;
uniform bool uLightOn[8];

vec4 lit(vec3 n, vec3 eye, vec4 sceneColor, vec4 ambient, vec4 diffuse, vec4 specular, float shininess)
{
	vec3 color = sceneColor.rgb;
	for (int i = 0; i < 8; ++i)
	{
		if (uLightOn[i])
		{
			vec3  L;
			float attenuation = 1.0;
			vec4  P           = gl_LightSource[i].position;
			if (P.w == 0.0)
			{
				L = normalize(P.xyz);
			}
			else
			{
				vec3  d    = P.xyz / P.w - eye;
				float dist = length(d);
				L          = d / dist;
				attenuation = 1.0 / (gl_LightSource[i].constantAttenuation + gl_LightSource[i].linearAttenuation * dist + gl_LightSource[i].quadraticAttenuation * dist * dist);
				if (gl_LightSource[i].spotCutoff != 180.0)
				{
					float c = dot(-L, normalize(gl_LightSource[i].spotDirection));
					attenuation *= (c < gl_LightSource[i].spotCosCutoff) ? 0.0 : pow(c, gl_LightSource[i].spotExponent);
				}
			}
			float nL   = max(dot(n, L), 0.0);
			vec3  term = ambient.rgb * gl_LightSource[i].ambient.rgb + nL * diffuse.rgb * gl_LightSource[i].diffuse.rgb;
			if (nL > 0.0)
			{
				vec3  H  = normalize(L + (uLocalViewer ? normalize(-eye) : vec3(0.0, 0.0, 1.0)));
				float nH = max(dot(n, H), 0.0);
				term += ((shininess == 0.0) ? 1.0 : pow(nH, shininess)) * specular.rgb * gl_LightSource[i].specular.rgb;
			}
			color += attenuation * term;
		}
	}
	return vec4(color, diffuse.a);
}

void main()
{
	vec4 position = vec4(gl_Vertex.xyz + aCenter, 1.0);
	vec4 eye4     = gl_ModelViewMatrix * position;
	gl_Position   = gl_ModelViewProjectionMatrix * position;
	gl_ClipVertex = eye4;
	if (uLit)
	{
		vec3 n        = gl_NormalScale * (gl_NormalMatrix * aCellNormal);
		vec3 eye      = eye4.xyz / eye4.w;
		gl_FrontColor = lit(n, eye, gl_FrontLightModelProduct.sceneColor, gl_FrontMaterial.ambient, uPerCellColor ? aCellColor : gl_FrontMaterial.diffuse, gl_FrontMaterial.specular, gl_FrontMaterial.shininess);
		gl_BackColor  = uTwoSide ? lit(-n, eye, gl_BackLightModelProduct.sceneColor, gl_BackMaterial.ambient, uPerCellColor ? aCellColor : gl_BackMaterial.diffuse, gl_BackMaterial.specular, gl_BackMaterial.shininess) : gl_FrontColor;
	}
	else
	{
		gl_FrontColor = uPerCellColor ? aCellColor : gl_Color;
		gl_BackColor  = gl_FrontColor;
	}
}
)";
} // namespace

//! The stamps of the display (WIRE with an intersector: 'colorSource' is the stamp of the intersector), and what a build reads besides
struct ccOctreeGLCache::Sources : ccOctreeDisplayStamps
{
	const ccOctreeFrustumIntersector* intersector = nullptr; //!< WIRE: gives the color and the line width of each cell (or nullptr)
	std::size_t                       cellCount   = 0;

	//! Values of the failed mark
	Values markValues(unsigned kindBits) const
	{
		// the level and the asked kinds share one entry (each fits in 32 bits)
		return Values{structure, (static_cast<std::uint64_t>(static_cast<std::uint32_t>(level)) << 32) | kindBits, points, colorSource, colorValues, normals};
	}

	//! Change stamp values that the buffer of a kind is built from
	Stamps stamps(Kind kind) const
	{
		const std::uint64_t l = static_cast<std::uint64_t>(level);
		switch (kind)
		{
		case Kind::WireLines:
		case Kind::CubeCorners:
		case Kind::CubeCenters:
			return Stamps{structure, l, 0, 0};
		case Kind::WireColors:
			return Stamps{structure, l, colorSource, 0};
		case Kind::GravityCenters:
			return Stamps{structure, l, points, 0};
		case Kind::CellColors:
			return Stamps{structure, l, colorSource, colorValues};
		case Kind::CellNormals:
		case Kind::CubeNormals:
			return Stamps{structure, l, normals, 0};
		case Kind::Count:
			break;
		}
		assert(false);
		return Stamps{};
	}

	//! Number of entries of the buffer of a kind
	std::size_t entryCount(Kind kind) const
	{
		switch (kind)
		{
		case Kind::WireLines:
		case Kind::WireColors:
			return cellCount * WireVerticesPerCell;
		case Kind::CubeCorners:
			return CubeCornerCount;
		case Kind::GravityCenters:
		case Kind::CellColors:
		case Kind::CellNormals:
		case Kind::CubeCenters:
		case Kind::CubeNormals:
			return cellCount;
		case Kind::Count:
			break;
		}
		assert(false);
		return 0;
	}
};

//! The CPU side of one build: the content of each stale per-cell buffer, filled cell by cell
struct ccOctreeGLCache::Fill
{
	unsigned             kinds = 0; //!< the per-cell kinds to fill
	ccOctreeCellColor    color = ccOctreeCellColor::None;
	ccGenericPointCloud* cloud = nullptr;
	bool                 colorGaps = false; //!< a cell had no SF color
	bool                 failed    = false; //!< a cell could not be read

	const ccOctreeFrustumIntersector* intersector = nullptr;
	std::vector<WireRun>              wireRuns;

	std::vector<GLfloat> wire;
	std::vector<GLubyte> wireColors;
	std::vector<GLfloat> gravity;
	std::vector<GLubyte> colors;
	std::vector<GLfloat> normals;
	std::vector<GLfloat> cubeCenters;
	std::vector<GLfloat> cubeNormals;

	//! The content of a per-cell kind (nullptr for another kind)
	const void* data(Kind kind) const
	{
		switch (kind)
		{
		case Kind::WireLines:
			return wire.data();
		case Kind::WireColors:
			return wireColors.data();
		case Kind::GravityCenters:
			return gravity.data();
		case Kind::CellColors:
			return colors.data();
		case Kind::CellNormals:
			return normals.data();
		case Kind::CubeCenters:
			return cubeCenters.data();
		case Kind::CubeNormals:
			return cubeNormals.data();
		case Kind::CubeCorners:
		case Kind::Count:
			break;
		}
		return nullptr;
	}

	static void Push(std::vector<GLfloat>& v, PointCoordinateType x, PointCoordinateType y, PointCoordinateType z)
	{
		v.push_back(x);
		v.push_back(y);
		v.push_back(z);
	}

	//! The cell function of DgmOctree::executeFunctionForAllCellsAtLevel (the vectors are reserved: no allocation here)
	static bool Cell(const CCCoreLib::DgmOctree::octreeCell& cell, void** parameters, CCCoreLib::NormalizedProgress*)
	{
		Fill& fill = *static_cast<Fill*>(parameters[0]);

		if (fill.kinds & Bit(Kind::WireLines))
		{
			CCVector3 a;
			CCVector3 b;
			cell.parentOctree->computeCellLimits(cell.truncatedCode, cell.level, a, b, true);
			std::vector<GLfloat>& w = fill.wire;
			// the segments of the old path, in its order and direction: the loop at the min Z, the loop at the max Z, the 4 edges along Z
			for (PointCoordinateType z : {a.z, b.z})
			{
				Push(w, a.x, a.y, z);
				Push(w, b.x, a.y, z);
				Push(w, b.x, a.y, z);
				Push(w, b.x, b.y, z);
				Push(w, b.x, b.y, z);
				Push(w, a.x, b.y, z);
				Push(w, a.x, b.y, z);
				Push(w, a.x, a.y, z);
			}
			Push(w, a.x, a.y, a.z);
			Push(w, a.x, a.y, b.z);
			Push(w, b.x, a.y, a.z);
			Push(w, b.x, a.y, b.z);
			Push(w, b.x, b.y, a.z);
			Push(w, b.x, b.y, b.z);
			Push(w, a.x, b.y, a.z);
			Push(w, a.x, b.y, b.z);
		}

		if (fill.kinds & Bit(Kind::WireColors))
		{
			// the colors and the line widths of the old path (ccOctree::DrawCellAsABox)
			const ccOctreeFrustumIntersector::OctreeCellVisibility place = fill.intersector->positionFromFrustum(cell.truncatedCode, cell.level);
			const bool                                             thick = (place != ccOctreeFrustumIntersector::CELL_OUTSIDE_FRUSTUM);
			const ccColor::Rgb& rgb = !thick ? ccColor::green : (place == ccOctreeFrustumIntersector::CELL_INSIDE_FRUSTUM) ? ccColor::magenta
			                                                                                                                : ccColor::blue;
			const GLint first = static_cast<GLint>(fill.wireColors.size() / 4);
			for (std::size_t v = 0; v < WireVerticesPerCell; ++v)
			{
				fill.wireColors.push_back(rgb.r);
				fill.wireColors.push_back(rgb.g);
				fill.wireColors.push_back(rgb.b);
				fill.wireColors.push_back(ccColor::MAX);
			}
			if (fill.wireRuns.empty() || fill.wireRuns.back().thick != thick)
			{
				try
				{
					fill.wireRuns.push_back(WireRun{first, 0, thick});
				}
				catch (const std::bad_alloc&)
				{
					fill.failed = true;
					return false;
				}
			}
			fill.wireRuns.back().count += static_cast<GLsizei>(WireVerticesPerCell);
		}

		if (fill.kinds & Bit(Kind::GravityCenters))
		{
			const CCVector3* center = CCCoreLib::Neighbourhood(cell.points).getGravityCenter();
			if (!center)
			{
				fill.failed = true;
				return false;
			}
			Push(fill.gravity, center->x, center->y, center->z);
		}

		if (fill.kinds & Bit(Kind::CellColors))
		{
			ccColor::Rgb rgb = ccColor::lightGreyRGB; // a cell with no SF color, as the points of the old path
			if (fill.color == ccOctreeCellColor::SF)
			{
				if (const ccColor::Rgb* sfColor = ccOctree::ComputeMeanSFColor(cell.points, fill.cloud))
				{
					rgb = *sfColor;
				}
				else
				{
					fill.colorGaps = true;
				}
			}
			else
			{
				rgb = ccOctree::ComputeAverageColor(cell.points, fill.cloud);
			}
			fill.colors.push_back(rgb.r);
			fill.colors.push_back(rgb.g);
			fill.colors.push_back(rgb.b);
			fill.colors.push_back(ccColor::MAX);
		}

		if (fill.kinds & (Bit(Kind::CellNormals) | Bit(Kind::CubeNormals)))
		{
			const CCVector3 N = ccOctree::ComputeAverageNorm(cell.points, fill.cloud);
			if (fill.kinds & Bit(Kind::CellNormals))
			{
				Push(fill.normals, N.x, N.y, N.z);
			}
			if (fill.kinds & Bit(Kind::CubeNormals))
			{
				// a ccBox draws the normal of its compressed code
				const CCVector3& Q = ccNormalVectors::GetNormal(ccNormalVectors::GetNormIndex(N.u));
				Push(fill.cubeNormals, Q.x, Q.y, Q.z);
			}
		}

		if (fill.kinds & Bit(Kind::CubeCenters))
		{
			CCVector3 center;
			cell.parentOctree->computeCellCenter(cell.truncatedCode, cell.level, center, true);
			Push(fill.cubeCenters, center.x, center.y, center.z);
		}

		return true;
	}
};

ccOctreeGLCache::ccOctreeGLCache(ccGLCacheList::Seat seat, ccOctree& octree, ccPointCloud& cloud)
    : m_octree(octree)
    , m_cloud(cloud)
    , m_slots(ccGLMakeSlots<ccGLBufferSlot, static_cast<std::size_t>(ccOctreeBufferKind::Count)>(seat))
    , m_reservation(ccGLProcessMemoryResidency(), cloud.glResidencyKey())
{
	// the cloud is evicted: the buffers of its octree go with it (no GL call: the slots release through QOpenGLBuffer)
	m_reservation.setOnEvict([this]() { evictIfRequested(); });
}

bool ccOctreeGLCache::markHolds(const Values& values)
{
	if (!m_failure.isMarked(values))
	{
		// no mark, or a mark that a change of a value cleared
		m_refusedBytes = 0;
		return false;
	}
	// a mark of the budget: the next build tries again when the reservation can fit the bytes
	if (m_refusedBytes != 0 && m_reservation.canFit(m_refusedBytes))
	{
		m_failure.clearMark();
		m_refusedBytes = 0;
		return false;
	}
	return true;
}

void ccOctreeGLCache::evictIfRequested()
{
	if (m_reservation.evictRequested())
	{
		// no mark: the next draw asks the residency again (it refuses, or names targets, while the room is not there)
		releaseBuffers(); // drops the request
	}
}

void ccOctreeGLCache::settleReservation()
{
	// a shrink: the reserve of 'prepare' covered the peak of its builds
	if (!m_reservation.resize(byteCount()))
	{
		// unreachable while every build stays within the bytes reserved for it; all or none if it ever happens
		assert(false);
		releaseBuffers();
	}
}

// the slots free their buffers through QOpenGLBuffer, and the program through its Qt guard: no GL call is made here
ccOctreeGLCache::~ccOctreeGLCache() = default;

void ccOctreeGLCache::releaseAllBut(unsigned keptBits)
{
	for (std::size_t i = 0; i < KindCount; ++i)
	{
		if (!(keptBits & Bit(static_cast<Kind>(i))))
		{
			m_slots[i].release();
		}
	}
	if (!(keptBits & Bit(Kind::CellColors)))
	{
		m_colorsHaveGaps = false;
	}
	if (!(keptBits & Bit(Kind::WireColors)))
	{
		m_wireRuns.clear();
	}

	const std::size_t held = byteCount();
	if (held == 0)
	{
		// no buffer, no byte of the budget (and no eviction request)
		m_reservation.clear();
	}
	else if (held != m_reservation.bytes())
	{
		// the bytes of the kept buffers stay in the budget
		settleReservation();
	}
}

void ccOctreeGLCache::releaseBuffers()
{
	releaseAllBut(0);
}

bool ccOctreeGLCache::conclude(DrawEnd end, QOpenGLFunctions_2_1* gl, const ccGLDisplayListTakeover& takeover)
{
	switch (end)
	{
	case DrawEnd::Drawn:
		// the cached path took over: the display list of the old path goes in the same step (#272)
		takeover.drawn(gl);
		return true;
	case DrawEnd::Settled:
		return false;
	case DrawEnd::NoCachedForm:
		// the old path draws: no buffer of a draw that has no cached form stays in the budget
		releaseBuffers();
		return false;
	}
	assert(false);
	return false;
}

void ccOctreeGLCache::releaseListed()
{
	release();
}

std::size_t ccOctreeGLCache::listedBytes() const
{
	return byteCount();
}

ccGLCacheList::Owner ccOctreeGLCache::listedOwner() const
{
	// the octree is a display of its cloud: the close of the view of the cloud releases it (#284)
	return ccGLCacheList::Owner::OfObject(&m_octree, m_cloud);
}

void ccOctreeGLCache::release()
{
	releaseBuffers();
	m_program.reset();
	m_programGroup  = nullptr;
	m_programFailed = false;
	m_failure.clear();
	m_refusedBytes = 0;
}

std::size_t ccOctreeGLCache::byteCount() const
{
	std::size_t bytes = 0;
	for (const ccGLBufferSlot& slot : m_slots)
	{
		bytes += slot.byteCount();
	}
	return bytes;
}

unsigned ccOctreeGLCache::rebuildCount(ccOctreeBufferKind kind) const
{
	const std::size_t i = static_cast<std::size_t>(kind);
	return i < KindCount ? m_slots[i].rebuildCount() : 0;
}

unsigned ccOctreeGLCache::totalRebuildCount() const
{
	unsigned total = 0;
	for (const ccGLBufferSlot& slot : m_slots)
	{
		total += slot.rebuildCount();
	}
	return total;
}

ccOctreeDisplayStamps ccOctreeDisplayStamps::Read(const ccOctree& octree, const ccPointCloud& cloud, int level, ccOctreeCellColor color)
{
	ccOctreeDisplayStamps s;

	s.structure = octree.structureStamp().current();
	s.points    = cloud.pointsStamp().current();
	s.normals   = cloud.normalsStamp().current();
	s.level     = level;
	s.color     = color;
	switch (color)
	{
	case ccOctreeCellColor::None:
		break;
	case ccOctreeCellColor::Rgb:
		s.colorSource     = cloud.colorsStamp().current();
		s.colorsAvailable = cloud.hasColors();
		break;
	case ccOctreeCellColor::SF:
	{
		// the mean of a cell reads the output SF of the cloud; the displayed SF gives its color
		const ccScalarField::Shared displayed = cloud.getCurrentDisplayedScalarField();
		const ccScalarField*        values    = static_cast<const ccScalarField*>(cloud.getCurrentOutScalarField().get());
		s.colorsAvailable                     = displayed && displayed->getColorScale() && values;
		if (s.colorsAvailable)
		{
			s.colorSource = displayed->changeStamp().current();
			s.colorValues = values->changeStamp().current();
		}
		break;
	}
	}

	return s;
}

ccOctreeGLCache::Sources ccOctreeGLCache::readSources(int level, ccOctreeCellColor color) const
{
	Sources s;

	// the stamps first: a change that lands during the reads below gives one more rebuild
	static_cast<ccOctreeDisplayStamps&>(s) = ccOctreeDisplayStamps::Read(m_octree, m_cloud, level, color);

	const bool levelExists = level >= 0 && level <= CCCoreLib::DgmOctree::MAX_OCTREE_LEVEL;
	s.cellCount            = levelExists ? m_octree.getCellNumber(static_cast<unsigned char>(level)) : 0;

	return s;
}

void ccOctreeGLCache::fail(const Sources& s, unsigned kindBits)
{
	// no draw holds a part of the buffers of a mode: all go
	releaseBuffers();
	m_failure.setMark(s.markValues(kindBits));
	m_refusedBytes = 0; // not a mark of the budget: room in the budget does not clear it
}

bool ccOctreeGLCache::prepare(QOpenGLFunctions_2_1* gl, const Sources& s, unsigned kindBits, unsigned modeBits, ccGLDrawStats* stats)
{
	assert(gl && (kindBits & ~modeBits) == 0);
	const ccGLBindingReset bindingReset(gl);

	// the draw of the cloud's object, first: the rank of the cloud (its buffers are part of the cloud: the reservation
	// is a holder of the key of the cloud)
	m_reservation.markDrawn(ccGLRankOf(m_cloud, ccGLProcessMemoryResidency()), m_cloud.isSelected());
	evictIfRequested();

	if (s.cellCount == 0)
	{
		// no cell: no buffer
		releaseBuffers();
		return false;
	}
	if (markHolds(s.markValues(kindBits)))
	{
		// a mark of the budget: the fresh buffers of the refused draw stay; else 'fail' left none
		return false;
	}

	// the buffers of the other display modes
	unsigned stale = 0;
	for (std::size_t i = 0; i < KindCount; ++i)
	{
		const Kind kind = static_cast<Kind>(i);
		if (!(modeBits & Bit(kind)))
		{
			m_slots[i].release();
		}
		else if ((kindBits & Bit(kind)) && !m_slots[i].isFresh(s.stamps(kind), s.entryCount(kind)))
		{
			stale |= Bit(kind);
		}
	}
	if (stale == 0)
	{
		// the buffers of another mode may have gone
		settleReservation();
		return true;
	}

	const auto warn = [this, &s, kindBits](const char* reason)
	{
		if (m_failure.warningIsDue(BuildCode, s.markValues(kindBits)))
		{
			ccLog::Warning(QString("[Octree GPU cache] Octree of cloud '%1': %2 (it is drawn on the slow path)").arg(m_cloud.getName(), reason));
		}
	};

	// the budget, before any build: the buffers held now (the old copy of a stale buffer lives until its new one is
	// built), plus the new buffers. 'askedBytes' is what a build from no buffer needs.
	std::uint64_t askedBytes = 0;
	std::uint64_t peakBytes  = byteCount();
	for (std::size_t i = 0; i < KindCount; ++i)
	{
		const Kind kind = static_cast<Kind>(i);
		if (kindBits & Bit(kind))
		{
			const std::uint64_t bytes = static_cast<std::uint64_t>(s.entryCount(kind)) * BytesPerEntry(kind);
			askedBytes += bytes;
			if (stale & Bit(kind))
			{
				peakBytes += bytes;
			}
		}
	}
	if (peakBytes > m_reservation.bytes())
	{
		switch (m_reservation.reserveFor(peakBytes))
		{
		case ccGLReserveResult::Taken:
			break;
		case ccGLReserveResult::Evicting:
			// the targets give back their bytes in this frame: no build now, no buffer (all or none), no mark
			releaseBuffers();
			return false;
		case ccGLReserveResult::Refused:
			// nothing is built. The asked buffers that are fresh stay, with their bytes in the reservation: a draw that
			// asks for them alone (an entity picking draw) builds nothing (#244). The stale ones and the others go: the
			// bytes that the mark waits for are those of a build with the kept buffers
			releaseAllBut(kindBits & ~stale);
			m_failure.setMark(s.markValues(kindBits));
			m_refusedBytes = askedBytes;
			if (m_failure.warningIsDue(BudgetCode, s.markValues(kindBits)))
			{
				const ccGLMemoryBudget& budget = m_reservation.budget();
				ccLog::Warning(QString("[Octree GPU cache] Octree of cloud '%1' is not resident on the GPU: it asks for %2 bytes, the budget is %3 bytes, %4 bytes in use (it is drawn on the slow path)")
				                   .arg(m_cloud.getName())
				                   .arg(peakBytes)
				                   .arg(budget.limit())
				                   .arg(budget.inUse()));
			}
			return false;
		}
	}

	// every exit below leaves the reservation at the bytes held
	struct Settle
	{
		ccOctreeGLCache& cache;
		~Settle()
		{
			cache.settleReservation();
		}
	} const settle{*this};

	// the content of the stale buffers, in one walk of the cells
	Fill                 fill;
	std::vector<GLfloat> corners;
	try
	{
		fill.kinds = stale & ~Bit(Kind::CubeCorners);
		fill.color = s.color;
		fill.cloud = &m_cloud;
		fill.intersector = s.intersector;
		if (stale & Bit(Kind::WireLines))
			fill.wire.reserve(s.cellCount * WireVerticesPerCell * 3);
		if (stale & Bit(Kind::WireColors))
			fill.wireColors.reserve(s.cellCount * WireVerticesPerCell * 4);
		if (stale & Bit(Kind::GravityCenters))
			fill.gravity.reserve(s.cellCount * 3);
		if (stale & Bit(Kind::CellColors))
			fill.colors.reserve(s.cellCount * 4);
		if (stale & Bit(Kind::CellNormals))
			fill.normals.reserve(s.cellCount * 3);
		if (stale & Bit(Kind::CubeCenters))
			fill.cubeCenters.reserve(s.cellCount * 3);
		if (stale & Bit(Kind::CubeNormals))
			fill.cubeNormals.reserve(s.cellCount * 3);

		if (stale & Bit(Kind::CubeCorners))
		{
			// the triangles of the box that the old path draws for each cell: the same corners, in the same order
			const PointCoordinateType  size = m_octree.getCellSize(static_cast<unsigned char>(s.level));
			ccBox                      box(CCVector3(size, size, size));
			const ccGenericPointCloud* vertices = box.getAssociatedCloud();
			if (!vertices || box.size() * 3 != CubeCornerCount)
			{
				fail(s, kindBits);
				warn("the box of a cell cannot be made");
				return false;
			}
			corners.reserve(CubeCornerCount * 3);
			for (unsigned t = 0; t < box.size(); ++t)
			{
				const CCCoreLib::VerticesIndexes* triangle = box.getTriangleVertIndexes(t);
				for (unsigned index : {triangle->i1, triangle->i2, triangle->i3})
				{
					const CCVector3* P = vertices->getPoint(index);
					Fill::Push(corners, P->x, P->y, P->z);
				}
			}
		}
	}
	catch (const std::bad_alloc&)
	{
		fail(s, kindBits);
		warn("not enough memory to build its display buffers");
		return false;
	}

	if (fill.kinds != 0)
	{
		void*          parameters[]{&fill};
		const unsigned cells = m_octree.executeFunctionForAllCellsAtLevel(static_cast<unsigned char>(s.level), &Fill::Cell, parameters);
		if (fill.failed || cells != s.cellCount)
		{
			fail(s, kindBits);
			warn("its cells cannot be read");
			return false;
		}
	}

	for (std::size_t i = 0; i < KindCount; ++i)
	{
		const Kind kind = static_cast<Kind>(i);
		if (!(stale & Bit(kind)))
		{
			continue;
		}
		const std::size_t entries = s.entryCount(kind);
		const std::size_t bytes   = entries * BytesPerEntry(kind);
		const void*       data    = (kind == Kind::CubeCorners) ? corners.data() : fill.data(kind);
		if (m_slots[i].upload(gl, QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, data, bytes, entries, s.stamps(kind)) != ccGLBufferSlot::Result::Ok)
		{
			fail(s, kindBits);
			m_reservation.markAllocationFailed();
			warn("a GPU buffer cannot be built");
			return false;
		}
		if (kind == Kind::WireColors)
		{
			m_wireRuns.swap(fill.wireRuns);
		}
		if (kind == Kind::CellColors)
		{
			m_colorsHaveGaps = fill.colorGaps;
		}
		if (stats)
		{
			stats->bytesBufferBuilds += bytes;
		}
	}

	return true;
}

bool ccOctreeGLCache::drawWire(QOpenGLFunctions_2_1* gl, int level, const ccOctreeFrustumIntersector* intersector, std::uint64_t intersectorStamp, ccGLDrawStats* stats, const ccGLDisplayListTakeover& takeover)
{
	return conclude(wire(gl, level, intersector, intersectorStamp, stats), gl, takeover);
}

bool ccOctreeGLCache::drawPoints(QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool withNormals, ccGLDrawStats* stats, const ccGLDisplayListTakeover& takeover)
{
	return conclude(points(gl, level, color, withNormals, stats), gl, takeover);
}

bool ccOctreeGLCache::drawCubes(QOpenGLContext* context, QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool lit, ccGLDrawStats* stats, const ccGLDisplayListTakeover& takeover)
{
	return conclude(cubes(context, gl, level, color, lit, stats), gl, takeover);
}

ccOctreeGLCache::DrawEnd ccOctreeGLCache::wire(QOpenGLFunctions_2_1* gl, int level, const ccOctreeFrustumIntersector* intersector, std::uint64_t intersectorStamp, ccGLDrawStats* stats)
{
	Sources s = readSources(level, ccOctreeCellColor::None);
	if (intersector)
	{
		s.intersector = intersector;
		s.colorSource = intersectorStamp;
	}
	if (!prepare(gl, s, Bit(Kind::WireLines) | (intersector ? Bit(Kind::WireColors) : 0u), WireKinds, stats))
	{
		return DrawEnd::Settled;
	}

	const ccGLBindingReset bindingReset(gl);
	ccGLBufferSlot&        lines = m_slots[static_cast<std::size_t>(Kind::WireLines)];
	bool                   bound = lines.bind();
	gl->glEnableClientState(GL_VERTEX_ARRAY);
	gl->glVertexPointer(3, GL_FLOAT, 0, nullptr);
	if (intersector)
	{
		bound = m_slots[static_cast<std::size_t>(Kind::WireColors)].bind() && bound;
		gl->glEnableClientState(GL_COLOR_ARRAY);
		gl->glColorPointer(4, GL_UNSIGNED_BYTE, 0, nullptr);
	}

	// a buffer that 'prepare' made fresh always binds; without it nothing is drawn (never from a null pointer)
	assert(bound);
	std::uint64_t calls = 0;
	if (bound && !intersector)
	{
		gl->glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(lines.entryCount()));
		calls = 1;
	}
	else if (bound)
	{
		// the cells in their order: a line width cannot change inside a draw call
		for (const WireRun& run : m_wireRuns)
		{
			if (run.thick)
			{
				gl->glPushAttrib(GL_LINE_BIT);
				gl->glLineWidth(2.0f);
			}
			gl->glDrawArrays(GL_LINES, run.first, run.count);
			if (run.thick)
			{
				gl->glPopAttrib(); // GL_LINE_BIT
			}
		}
		calls = m_wireRuns.size();
	}

	gl->glDisableClientState(GL_VERTEX_ARRAY);
	if (intersector)
	{
		gl->glDisableClientState(GL_COLOR_ARRAY);
	}

	if (bound && stats)
	{
		stats->octreeDrawCalls += calls;
		stats->octreeCellsSent += s.cellCount;
	}
	return bound ? DrawEnd::Drawn : DrawEnd::NoCachedForm;
}

ccOctreeGLCache::DrawEnd ccOctreeGLCache::points(QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool withNormals, ccGLDrawStats* stats)
{
	const Sources s = readSources(level, color);
	if (!s.colorsAvailable || (withNormals && !m_cloud.hasNormals()))
	{
		return DrawEnd::NoCachedForm;
	}
	const bool     withColors = (color != ccOctreeCellColor::None);
	const unsigned kinds      = Bit(Kind::GravityCenters) | (withColors ? Bit(Kind::CellColors) : 0u) | (withNormals ? Bit(Kind::CellNormals) : 0u);
	if (!prepare(gl, s, kinds, PointsKinds, stats))
	{
		return DrawEnd::Settled;
	}

	const ccGLBindingReset bindingReset(gl);
	ccGLBufferSlot&        centers = m_slots[static_cast<std::size_t>(Kind::GravityCenters)];

	bool bound = centers.bind();
	gl->glEnableClientState(GL_VERTEX_ARRAY);
	gl->glVertexPointer(3, GL_FLOAT, 0, nullptr);
	if (withColors)
	{
		bound = m_slots[static_cast<std::size_t>(Kind::CellColors)].bind() && bound;
		gl->glEnableClientState(GL_COLOR_ARRAY);
		gl->glColorPointer(4, GL_UNSIGNED_BYTE, 0, nullptr);
	}
	if (withNormals)
	{
		bound = m_slots[static_cast<std::size_t>(Kind::CellNormals)].bind() && bound;
		gl->glEnableClientState(GL_NORMAL_ARRAY);
		gl->glNormalPointer(GL_FLOAT, 0, nullptr);
	}

	// a buffer that 'prepare' made fresh always binds; without it nothing is drawn (never from a null pointer)
	assert(bound);
	if (bound)
	{
		gl->glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(centers.entryCount()));
	}

	gl->glDisableClientState(GL_VERTEX_ARRAY);
	if (withColors)
	{
		gl->glDisableClientState(GL_COLOR_ARRAY);
	}
	if (withNormals)
	{
		gl->glDisableClientState(GL_NORMAL_ARRAY);
	}

	if (bound && stats)
	{
		stats->octreeDrawCalls += 1;
		stats->octreeCellsSent += s.cellCount;
	}
	return bound ? DrawEnd::Drawn : DrawEnd::NoCachedForm;
}

QOpenGLShaderProgram* ccOctreeGLCache::cubeProgram(QOpenGLContext* context)
{
	const QOpenGLContextGroup* group = context->shareGroup();
	if (group != m_programGroup)
	{
		// a program lives in the share group that made it
		m_program.reset();
		m_programGroup  = group;
		m_programFailed = false;
	}
	if (m_program)
	{
		return m_program.get();
	}
	if (m_programFailed)
	{
		return nullptr;
	}

	auto program = std::make_unique<QOpenGLShaderProgram>();
	program->bindAttributeLocation("aCenter", CenterAttribute);
	program->bindAttributeLocation("aCellColor", ColorAttribute);
	program->bindAttributeLocation("aCellNormal", NormalAttribute);
	if (!program->addShaderFromSourceCode(QOpenGLShader::Vertex, CubeVertexShader) || !program->link())
	{
		m_programFailed = true;
		if (m_failure.warningIsDue(ProgramCode, Values{}))
		{
			ccLog::Warning(QString("[Octree GPU cache] The cube program cannot be made (the cubes are drawn on the slow path): %1").arg(program->log()));
		}
		return nullptr;
	}
	m_program = std::move(program);
	return m_program.get();
}

ccOctreeGLCache::DrawEnd ccOctreeGLCache::cubes(QOpenGLContext* context, QOpenGLFunctions_2_1* gl, int level, ccOctreeCellColor color, bool lit, ccGLDrawStats* stats)
{
	if (!context)
	{
		return DrawEnd::NoCachedForm;
	}
	const std::optional<ccGLInstancing> instancing = ccGLInstancing::For(context);
	if (!instancing)
	{
		return DrawEnd::NoCachedForm;
	}
	const Sources s = readSources(level, color);
	if (!s.colorsAvailable || (lit && !m_cloud.hasNormals()))
	{
		return DrawEnd::NoCachedForm;
	}
	const bool     withColors = (color != ccOctreeCellColor::None);
	const unsigned kinds      = Bit(Kind::CubeCorners) | Bit(Kind::CubeCenters) | (withColors ? Bit(Kind::CellColors) : 0u) | (lit ? Bit(Kind::CubeNormals) : 0u);
	if (!prepare(gl, s, kinds, CubesKinds, stats))
	{
		return DrawEnd::Settled;
	}
	if (withColors && m_colorsHaveGaps)
	{
		// the old path gives a cell with no SF color the color of the cell before it: no cached form of that.
		// The buffers stay fresh, with their bytes in the reservation: the later tries read the gaps of the fresh
		// CellColors buffer and build nothing, and an entity picking draw (the corners and the centers alone) builds
		// nothing either (#252). No failed mark: a draw that asks for other buffers clears it
		return DrawEnd::Settled;
	}
	QOpenGLShaderProgram* program = cubeProgram(context);
	if (!program || !program->bind())
	{
		return DrawEnd::NoCachedForm;
	}

	const ccGLBindingReset bindingReset(gl);
	ccGLBufferSlot&        corners = m_slots[static_cast<std::size_t>(Kind::CubeCorners)];
	ccGLBufferSlot&        centers = m_slots[static_cast<std::size_t>(Kind::CubeCenters)];
	ccGLBufferSlot&        colors  = m_slots[static_cast<std::size_t>(Kind::CellColors)];
	ccGLBufferSlot&        normals = m_slots[static_cast<std::size_t>(Kind::CubeNormals)];

	// the state of the fixed pipeline that the program cannot read
	GLint     lightOn[LightCount];
	GLboolean twoSide     = GL_FALSE;
	GLboolean localViewer = GL_FALSE;
	for (int i = 0; i < LightCount; ++i)
	{
		lightOn[i] = (lit && gl->glIsEnabled(GL_LIGHT0 + i)) ? 1 : 0;
	}
	gl->glGetBooleanv(GL_LIGHT_MODEL_TWO_SIDE, &twoSide);
	gl->glGetBooleanv(GL_LIGHT_MODEL_LOCAL_VIEWER, &localViewer);
	program->setUniformValue("uLit", lit);
	program->setUniformValue("uPerCellColor", withColors);
	program->setUniformValue("uTwoSide", twoSide == GL_TRUE);
	program->setUniformValue("uLocalViewer", localViewer == GL_TRUE);
	program->setUniformValueArray("uLightOn", lightOn, LightCount);

	gl->glPushAttrib(GL_ENABLE_BIT);
	if (lit && twoSide == GL_TRUE)
	{
		// the fixed pipeline then takes gl_BackColor for the back faces
		gl->glEnable(GL_VERTEX_PROGRAM_TWO_SIDE);
	}

	bool bound = corners.bind();
	gl->glEnableClientState(GL_VERTEX_ARRAY);
	gl->glVertexPointer(3, GL_FLOAT, 0, nullptr);

	bound = centers.bind() && bound;
	gl->glEnableVertexAttribArray(CenterAttribute);
	gl->glVertexAttribPointer(CenterAttribute, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
	instancing->vertexAttribDivisor(CenterAttribute, 1);
	if (withColors)
	{
		bound = colors.bind() && bound;
		gl->glEnableVertexAttribArray(ColorAttribute);
		gl->glVertexAttribPointer(ColorAttribute, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, nullptr);
		instancing->vertexAttribDivisor(ColorAttribute, 1);
	}
	if (lit)
	{
		bound = normals.bind() && bound;
		gl->glEnableVertexAttribArray(NormalAttribute);
		gl->glVertexAttribPointer(NormalAttribute, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
		instancing->vertexAttribDivisor(NormalAttribute, 1);
	}

	assert(bound);
	if (bound)
	{
		instancing->drawArraysInstanced(GL_TRIANGLES, 0, static_cast<GLsizei>(CubeCornerCount), static_cast<GLsizei>(s.cellCount));
	}

	gl->glDisableClientState(GL_VERTEX_ARRAY);
	instancing->vertexAttribDivisor(CenterAttribute, 0);
	gl->glDisableVertexAttribArray(CenterAttribute);
	if (withColors)
	{
		instancing->vertexAttribDivisor(ColorAttribute, 0);
		gl->glDisableVertexAttribArray(ColorAttribute);
	}
	if (lit)
	{
		instancing->vertexAttribDivisor(NormalAttribute, 0);
		gl->glDisableVertexAttribArray(NormalAttribute);
	}
	gl->glPopAttrib(); // GL_ENABLE_BIT
	program->release();

	if (bound && stats)
	{
		stats->octreeDrawCalls += 1;
		stats->octreeInstancedCalls += 1;
		stats->octreeCellsSent += s.cellCount;
	}
	return bound ? DrawEnd::Drawn : DrawEnd::NoCachedForm;
}
