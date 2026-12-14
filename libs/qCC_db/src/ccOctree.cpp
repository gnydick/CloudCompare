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

#include "../include/ccOctree.h"

// Local
#include "../include/ccBox.h"
#include "../include/ccCameraSensor.h"
#include "../include/ccGLDrawStats.h"
#include "../include/ccIncludeGL.h"
#include "../include/ccNormalVectors.h"
#include "../include/ccOctreeGLCache.h"
#include "../include/ccPointCloud.h"
#include "../include/ccProgressDialog.h"
#include "../include/ccScalarField.h"

// CCCoreLib
#include <Neighbourhood.h>
#include <RayAndBox.h>
#include <ScalarFieldTools.h>

// System
#include <random>

#ifdef QT_DEBUG
// #define DEBUG_PICKING_MECHANISM
#endif

ccOctree::ccOctree(ccGenericPointCloud* aCloud)
    : CCCoreLib::DgmOctree(aCloud)
    , m_theAssociatedCloudAsGPC(aCloud)
    , m_displayedLevel(1)
    , m_displayMode(WIRE)
    , m_lastDrawPath(DrawPath::None)
    , m_frustumIntersector(nullptr)
{
}

// here: the cache type is complete (the header only declares it)
ccOctree::~ccOctree()
{
	if (m_frustumIntersector)
	{
		delete m_frustumIntersector;
		m_frustumIntersector = nullptr;
	}
}

void ccOctree::setDisplayedLevel(int level)
{
	if (level != m_displayedLevel)
	{
		// the display list: its key holds the level
		m_displayedLevel = level;
	}
}

void ccOctree::setDisplayMode(DisplayMode mode)
{
	if (m_displayMode != mode)
	{
		// the display list: its key holds the mode
		m_displayMode = mode;
	}
}

void ccOctree::clear()
{
	// warn the others that the octree organization is going to change
	Q_EMIT updated();

	QOpenGLFunctions_2_1* glFunc  = nullptr;
	QOpenGLContext*       context = QOpenGLContext::currentContext();
	if (context)
	{
		// get the set of OpenGL functions (version 2.1)
		glFunc = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_1>(context);
		assert(glFunc != nullptr);
	}
	// with no current context: GL keeps the list, and the octree forgets it
	m_glList.free(glFunc);

	if (m_glCache)
	{
		// no GL call: the buffers are freed through ccGLBufferSlot
		m_glCache->release();
	}

	DgmOctree::clear();
	m_structureStamp.touch();
}

ccBBox ccOctree::getSquareBB() const
{
	return {m_dimMin, m_dimMax, true};
}

void ccOctree::multiplyBoundingBox(PointCoordinateType multFactor)
{
	m_dimMin *= multFactor;
	m_dimMax *= multFactor;
	m_pointsBoundingBox *= multFactor;

	for (int i = 0; i <= MAX_OCTREE_LEVEL; ++i)
	{
		m_cellSize[i] *= multFactor;
	}
	m_structureStamp.touch();
}

void ccOctree::translateBoundingBox(const CCVector3& T)
{
	m_dimMin += T;
	m_dimMax += T;
	m_pointsBoundingBox += T;
	m_structureStamp.touch();
}

int ccOctree::build(CCCoreLib::GenericProgressCallback* progressCb /*=nullptr*/)
{
	// determine the projected points bounding-box
	if (m_theAssociatedCloud)
	{
		CCVector3 pointsMin, pointsMax;
		m_theAssociatedCloud->getBoundingBox(pointsMin, pointsMax);
		m_pointsBoundingBox = ccBBox(pointsMin, pointsMax, true);
	}
	else
	{
		assert(false);
	}

	const int result = CCCoreLib::DgmOctree::build(progressCb);
	m_structureStamp.touch();
	return result;
}

int ccOctree::build(const CCVector3&                    octreeMin,
                    const CCVector3&                    octreeMax,
                    const CCVector3*                    pointsMinFilter /*=nullptr*/,
                    const CCVector3*                    pointsMaxFilter /*=nullptr*/,
                    CCCoreLib::GenericProgressCallback* progressCb /*=nullptr*/)
{
	// determine the projected points bounding-box
	if (m_theAssociatedCloud)
	{
		CCVector3 pointsMin, pointsMax;
		m_theAssociatedCloud->getBoundingBox(pointsMin, pointsMax);
		m_pointsBoundingBox = ccBBox(pointsMin, pointsMax, true);

		if (pointsMinFilter && pointsMaxFilter)
		{
			m_pointsBoundingBox.minCorner().x = std::clamp(m_pointsBoundingBox.minCorner().x, pointsMinFilter->x, pointsMaxFilter->x);
			m_pointsBoundingBox.minCorner().y = std::clamp(m_pointsBoundingBox.minCorner().y, pointsMinFilter->y, pointsMaxFilter->y);
			m_pointsBoundingBox.minCorner().z = std::clamp(m_pointsBoundingBox.minCorner().z, pointsMinFilter->z, pointsMaxFilter->z);
			m_pointsBoundingBox.maxCorner().x = std::clamp(m_pointsBoundingBox.maxCorner().x, pointsMinFilter->x, pointsMaxFilter->x);
			m_pointsBoundingBox.maxCorner().y = std::clamp(m_pointsBoundingBox.maxCorner().y, pointsMinFilter->y, pointsMaxFilter->y);
			m_pointsBoundingBox.maxCorner().z = std::clamp(m_pointsBoundingBox.maxCorner().z, pointsMinFilter->z, pointsMaxFilter->z);
		}
	}
	else
	{
		assert(false);
	}

	const int result = CCCoreLib::DgmOctree::build(octreeMin, octreeMax, pointsMinFilter, pointsMaxFilter, progressCb);
	m_structureStamp.touch();
	return result;
}

/*** RENDERING METHODS ***/

//! The material of a lit cloud, on both faces (the octree is lit as its cloud)
static void ApplyCloudMaterial(QOpenGLFunctions_2_1* glFunc)
{
	glFunc->glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, CC_DEFAULT_CLOUD_AMBIENT_COLOR.rgba);
	glFunc->glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, CC_DEFAULT_CLOUD_SPECULAR_COLOR.rgba);
	glFunc->glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, CC_DEFAULT_CLOUD_DIFFUSE_COLOR.rgba);
	glFunc->glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, CC_DEFAULT_CLOUD_EMISSION_COLOR.rgba);
	glFunc->glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, CC_DEFAULT_CLOUD_SHININESS);
}

//! How a draw paints the cells in MEAN_POINTS and MEAN_CUBES
/** Made by Shown and Picking only: the paint of an entity picking draw has no cell color and no light, whatever the
    cloud shows (#230). Each draw path reads the paint, never the display state of the cloud.
**/
class ccOctreeCellPaint
{
  public:
	//! The paint of a shown draw: the colors and the normals that the cloud shows
	static ccOctreeCellPaint Shown(const glDrawParams& cloudParams)
	{
		const ccOctreeCellColor color = cloudParams.showSF ? ccOctreeCellColor::SF : cloudParams.showColors ? ccOctreeCellColor::Rgb
		                                                                                                   : ccOctreeCellColor::None;
		return ccOctreeCellPaint(color, cloudParams.showNorms, nullptr);
	}
	//! The paint of an entity picking draw: one color, no light
	static ccOctreeCellPaint Picking(const ccColor::Rgb& pickingColor)
	{
		return ccOctreeCellPaint(ccOctreeCellColor::None, false, &pickingColor);
	}

	ccOctreeCellColor color() const
	{
		return m_color;
	}
	//! One normal per cell, and the light
	bool lit() const
	{
		return m_lit;
	}
	//! The picking color (nullptr: a shown draw)
	const ccColor::Rgb* pickingColor() const
	{
		return m_pickingColor;
	}
	//! The paint as the cell functions of the old path read it (DrawCellAsAPoint, DrawCellAsAPrimitive)
	glDrawParams cellParams() const
	{
		glDrawParams params;
		params.showSF     = (m_color == ccOctreeCellColor::SF);
		params.showColors = (m_color == ccOctreeCellColor::Rgb);
		params.showNorms  = m_lit;
		return params;
	}

  private:
	ccOctreeCellPaint(ccOctreeCellColor color, bool lit, const ccColor::Rgb* pickingColor)
	    : m_color(color)
	    , m_lit(lit)
	    , m_pickingColor(pickingColor)
	{
	}

	ccOctreeCellColor   m_color;
	bool                m_lit;
	const ccColor::Rgb* m_pickingColor;
};

ccOctreeGLCache* ccOctree::glCacheForDraw(const CC_DRAW_CONTEXT& context)
{
	// the switches of the GPU copies of the clouds: the octree is a display of its cloud
	if (!ccPointCloud::IsGLCacheEnabled() || !context.useVBOs)
	{
		return nullptr;
	}
	if (!m_glCache)
	{
		// the cache reads the change stamps of a ccPointCloud
		ccPointCloud* cloud = dynamic_cast<ccPointCloud*>(m_theAssociatedCloudAsGPC);
		if (!cloud)
		{
			return nullptr;
		}
		// in the list of the GPU stores for its whole life (the "Refresh GPU cache" command, #273)
		m_glCache.reset(new ccGLCacheList::Listed<ccOctreeGLCache>(*this, *cloud));
	}
	return m_glCache.get();
}

std::optional<ccOctree::DisplayListKey> ccOctree::readDisplayListKey(const ccOctreeCellPaint& paint) const
{
	// the change stamps of a ccPointCloud (as the GPU buffer cache)
	const ccPointCloud* cloud = dynamic_cast<const ccPointCloud*>(m_theAssociatedCloudAsGPC);
	if (!cloud)
	{
		return std::nullopt;
	}
	DisplayListKey key{ccOctreeDisplayStamps::Read(*this, *cloud, m_displayedLevel, paint.color()), m_displayMode, paint.lit()};
	if (!key.lit)
	{
		// the list holds no normal
		key.stamps.normals = 0;
	}
	return key;
}

bool ccOctree::drawCubesFromCache(CC_DRAW_CONTEXT& context, QOpenGLFunctions_2_1* glFunc, ccOctreeGLCache& cache, const ccOctreeCellPaint& paint, const ccGLDisplayListTakeover& takeover)
{
	// the box of the old path shows the colors of the cells (RGB or SF) as its colors, and is lit when the normals are shown
	const bool colored = (paint.color() != ccOctreeCellColor::None);
	const bool lit     = paint.lit();

	// the GL state of that box draw (the glBegin path of ccGenericMesh::drawMeOnly, with no material of its own):
	// the cube program reads the materials and the current color from the GL state
	glFunc->glPushAttrib(GL_LIGHTING_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
	glFunc->glDisable(GL_COLOR_MATERIAL);
	if (paint.pickingColor())
	{
		// as the box with the picking color as its temporary color: no material, no blending
		ccGL::Color(glFunc, *paint.pickingColor());
	}
	else
	{
		ccGL::Color(glFunc, ccColor::whiteRGB);
		if (context.defaultMat && (colored ? lit : true))
		{
			context.defaultMat->applyGL(context.qGLContext, lit, colored);
		}
		glFunc->glEnable(GL_BLEND);
	}

	const bool drawn = cache.drawCubes(context.qGLContext, glFunc, m_displayedLevel, paint.color(), lit, context.drawStats, takeover);

	glFunc->glPopAttrib(); // GL_LIGHTING_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT
	return drawn;
}

unsigned ccOctree::drawCellsOnOldPath(CC_DRAW_CONTEXT& context, QOpenGLFunctions_2_1* glFunc, const ccOctreeCellPaint& paint)
{
	glDrawParams cellParams = paint.cellParams();

	if (m_displayMode == MEAN_POINTS)
	{
		void* additionalParameters[]{reinterpret_cast<void*>(&cellParams),
		                             reinterpret_cast<void*>(m_theAssociatedCloudAsGPC),
		                             reinterpret_cast<void*>(glFunc)};

		if (paint.lit())
		{
			glFunc->glEnable(GL_RESCALE_NORMAL);
			ApplyCloudMaterial(glFunc);
			glFunc->glPushAttrib(GL_LIGHTING_BIT);
			glFunc->glEnable(GL_LIGHTING);
		}

		glFunc->glBegin(GL_POINTS);
		executeFunctionForAllCellsAtLevel(m_displayedLevel,
		                                  &DrawCellAsAPoint,
		                                  additionalParameters);
		glFunc->glEnd();

		if (paint.lit())
		{
			glFunc->glPopAttrib(); // GL_LIGHTING_BIT
		}
		return 1;
	}
	else if (m_displayMode == MEAN_CUBES)
	{
		// by default we use a box as primitive
		PointCoordinateType cs = getCellSize(m_displayedLevel);
		CCVector3           dims(cs, cs, cs);
		ccBox               box(dims);
		box.showColors(paint.color() != ccOctreeCellColor::None);
		box.showNormals(paint.lit());

		// trick: replace all normal indexes so that they point on the first one
		if (box.arePerTriangleNormalsEnabled())
		{
			for (unsigned i = 0; i < box.size(); ++i)
			{
				box.setTriangleNormalIndexes(i, 0, 0, 0);
			}
		}

		// fake context (with no entity picking flag: the box must not take a picking color of its own)
		CC_DRAW_CONTEXT fakeContext = context;
		fakeContext.drawingFlags    = CC_DRAW_3D | CC_DRAW_FOREGROUND | CC_LIGHT_ENABLED | CC_NO_SHADER;
		fakeContext.display         = nullptr;
		if (paint.pickingColor())
		{
			// the box draws the picking color as its temporary color, with no light
			box.setTempColor(*paint.pickingColor());
			fakeContext.drawingFlags &= ~CC_LIGHT_ENABLED;
		}

		void* additionalParameters[]{reinterpret_cast<void*>(&cellParams),
		                             reinterpret_cast<void*>(m_theAssociatedCloudAsGPC),
		                             reinterpret_cast<void*>(&box),
		                             reinterpret_cast<void*>(&fakeContext)};

		// one glBegin/glEnd pair per box
		return executeFunctionForAllCellsAtLevel(m_displayedLevel,
		                                         &DrawCellAsAPrimitive,
		                                         additionalParameters);
	}

	assert(false);
	return 0;
}

void ccOctree::draw(CC_DRAW_CONTEXT& context, ccColor::Rgb* pickingColor /*=nullptr*/)
{
	m_lastDrawPath = DrawPath::None;

	if (!m_theAssociatedCloudAsGPC
	    || m_thePointsAndTheirCellCodes.empty())
	{
		return;
	}

	// get the set of OpenGL functions (version 2.1)
	QOpenGLFunctions_2_1* glFunc = context.glFunctions<QOpenGLFunctions_2_1>();
	assert(glFunc != nullptr);

	if (glFunc == nullptr)
	{
		return;
	}

	glFunc->glPushAttrib(GL_LIGHTING_BIT);

	// the GPU buffers of the display (#176); nullptr: the old path (glBegin and display list) draws
	ccOctreeGLCache* cache  = glCacheForDraw(context);
	bool             cached = false;
	// a shown draw that the cache makes takes the place of the display list of the old path: the cache frees the list
	// in the same step (#272). An entity picking draw is not the picture of the list (the shown draw can be on the old
	// path while the picking draw is cached, #244): the list stays
	const ccGLDisplayListTakeover takeover = pickingColor ? ccGLDisplayListTakeover::OfNoList() : ccGLDisplayListTakeover::Of(m_glList);

	if (m_displayMode == WIRE)
	{
		glFunc->glDisable(GL_LIGHTING);
		ccGL::Color(glFunc, pickingColor ? *pickingColor : ccColor::green);

		// an entity picking draw reads no intersector: with none, both paths draw every cell in the current color (#230)
		const ccOctreeFrustumIntersector* intersector = pickingColor ? nullptr : m_frustumIntersector;

		cached = cache && cache->drawWire(glFunc, m_displayedLevel, intersector, m_frustumStamp.current(), context.drawStats, takeover);
		if (!cached)
		{
			// this display mode is too heavy to be stored as a GL list
			//(therefore we always render it dynamically)
			void* additionalParameters[]{const_cast<void*>(static_cast<const void*>(intersector)),
			                             reinterpret_cast<void*>(glFunc)};
			const unsigned cells = executeFunctionForAllCellsAtLevel(m_displayedLevel,
			                                                         &DrawCellAsABox,
			                                                         additionalParameters);
			if (context.drawStats)
			{
				// DrawCellAsABox: 3 glBegin/glEnd pairs per cell
				context.drawStats->octreeDrawCalls += static_cast<std::uint64_t>(cells) * 3;
				context.drawStats->octreeCellsSent += cells;
			}
		}
	}
	else
	{
		glDrawParams cloudParams;
		m_theAssociatedCloudAsGPC->getDrawingParameters(cloudParams);

		// every path below reads the paint, never the display state of the cloud
		const ccOctreeCellPaint paint = pickingColor ? ccOctreeCellPaint::Picking(*pickingColor) : ccOctreeCellPaint::Shown(cloudParams);

		if (paint.pickingColor())
		{
			glFunc->glDisable(GL_LIGHTING);
			ccGL::Color(glFunc, *paint.pickingColor());
		}
		else if (!cloudParams.showColors)
		{
			ccGL::Color(glFunc, ccColor::white);
		}

		if (paint.lit())
		{
			glFunc->glDisable(GL_RESCALE_NORMAL);
			ApplyCloudMaterial(glFunc);
			glFunc->glEnable(GL_LIGHTING);

			glFunc->glEnable(GL_COLOR_MATERIAL);
			glFunc->glColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE);
		}

		if (cache)
		{
			if (m_displayMode == MEAN_POINTS)
			{
				if (paint.lit())
				{
					// as in the display list of the old path
					glFunc->glEnable(GL_RESCALE_NORMAL);
					ApplyCloudMaterial(glFunc);
				}
				cached = cache->drawPoints(glFunc, m_displayedLevel, paint.color(), paint.lit(), context.drawStats, takeover);
			}
			else if (m_displayMode == MEAN_CUBES)
			{
				cached = drawCubesFromCache(context, glFunc, *cache, paint, takeover);
			}
		}

		if (!cached)
		{
			unsigned drawCalls = 0;
			if (paint.pickingColor())
			{
				// never the display list: it holds the colors and the normals of a shown draw (#230)
				drawCalls = drawCellsOnOldPath(context, glFunc, paint);
			}
			else
			{
				// the GL list is compiled again when its key differs (a cloud with no change stamp: at each draw);
				// the pairs that the list replays
				drawCalls = m_glList.call(glFunc, readDisplayListKey(paint), [&]()
				                          { return drawCellsOnOldPath(context, glFunc, paint); });
			}
			if (context.drawStats)
			{
				context.drawStats->octreeDrawCalls += drawCalls;
				context.drawStats->octreeCellsSent += getCellNumber(static_cast<unsigned char>(m_displayedLevel));
			}
		}

		if (paint.lit())
		{
			glFunc->glDisable(GL_COLOR_MATERIAL);
			// DGM FIXME: is it still true with Qt5.4+?
			glFunc->glDisable(GL_RESCALE_NORMAL);
			glFunc->glDisable(GL_LIGHTING);
		}
	}

	glFunc->glPopAttrib();

	m_lastDrawPath = cached ? DrawPath::Cached : DrawPath::OldPath;
	if (!pickingColor && !cache && m_glCache)
	{
		// the GPU copies are off, and the old path draws the shown octree: no GPU buffer stays (the failed mark stays).
		// With the copies on, each draw of the cache settles its buffers itself: a draw that the budget refuses keeps the
		// buffers of the entity picking draw (#244)
		m_glCache->releaseBuffers();
	}
}

unsigned ccOctree::glBufferBuildCount() const
{
	return m_glCache ? m_glCache->totalRebuildCount() : 0;
}

const ccColor::Rgb* ccOctree::ComputeMeanSFColor(CCCoreLib::ReferenceCloud* subset, ccGenericPointCloud* sourceCloud)
{
	const ScalarType mean = CCCoreLib::ScalarFieldTools::computeMeanScalarValue(subset);
	return sourceCloud->geScalarValueColor(mean);
}

bool ccOctree::DrawCellAsABox(const CCCoreLib::DgmOctree::octreeCell& cell,
                              void**                                  additionalParameters,
                              CCCoreLib::NormalizedProgress*          nProgress /*=nullptr*/)
{
	const ccOctreeFrustumIntersector* ofi    = static_cast<const ccOctreeFrustumIntersector*>(additionalParameters[0]);
	QOpenGLFunctions_2_1*       glFunc = static_cast<QOpenGLFunctions_2_1*>(additionalParameters[1]);
	assert(glFunc != nullptr);

	CCVector3 bbMin;
	CCVector3 bbMax;
	cell.parentOctree->computeCellLimits(cell.truncatedCode, cell.level, bbMin, bbMax, true);

	ccOctreeFrustumIntersector::OctreeCellVisibility vis = ccOctreeFrustumIntersector::CELL_OUTSIDE_FRUSTUM;
	if (ofi)
		vis = ofi->positionFromFrustum(cell.truncatedCode, cell.level);

	// with no intersector: no color call, so the current color of the caller (green, or the picking color)
	// outside
	if (vis == ccOctreeFrustumIntersector::CELL_OUTSIDE_FRUSTUM)
	{
		if (ofi)
		{
			ccGL::Color(glFunc, ccColor::green);
		}
	}
	else
	{
		glFunc->glPushAttrib(GL_LINE_BIT);
		glFunc->glLineWidth(2.0f);
		// inside
		if (vis == ccOctreeFrustumIntersector::CELL_INSIDE_FRUSTUM)
			ccGL::Color(glFunc, ccColor::magenta);
		// intersecting
		else
			ccGL::Color(glFunc, ccColor::blue);
	}

	glFunc->glBegin(GL_LINE_LOOP);
	ccGL::Vertex3v(glFunc, bbMin.u);
	ccGL::Vertex3(glFunc, bbMax.x, bbMin.y, bbMin.z);
	ccGL::Vertex3(glFunc, bbMax.x, bbMax.y, bbMin.z);
	ccGL::Vertex3(glFunc, bbMin.x, bbMax.y, bbMin.z);
	glFunc->glEnd();

	glFunc->glBegin(GL_LINE_LOOP);
	ccGL::Vertex3(glFunc, bbMin.x, bbMin.y, bbMax.z);
	ccGL::Vertex3(glFunc, bbMax.x, bbMin.y, bbMax.z);
	ccGL::Vertex3v(glFunc, bbMax.u);
	ccGL::Vertex3(glFunc, bbMin.x, bbMax.y, bbMax.z);
	glFunc->glEnd();

	glFunc->glBegin(GL_LINES);
	ccGL::Vertex3v(glFunc, bbMin.u);
	ccGL::Vertex3(glFunc, bbMin.x, bbMin.y, bbMax.z);
	ccGL::Vertex3(glFunc, bbMax.x, bbMin.y, bbMin.z);
	ccGL::Vertex3(glFunc, bbMax.x, bbMin.y, bbMax.z);
	ccGL::Vertex3(glFunc, bbMax.x, bbMax.y, bbMin.z);
	ccGL::Vertex3v(glFunc, bbMax.u);
	ccGL::Vertex3(glFunc, bbMin.x, bbMax.y, bbMin.z);
	ccGL::Vertex3(glFunc, bbMin.x, bbMax.y, bbMax.z);
	glFunc->glEnd();

	// not outside
	if (vis != ccOctreeFrustumIntersector::CELL_OUTSIDE_FRUSTUM)
	{
		glFunc->glPopAttrib();
	}

	return true;
}

bool ccOctree::DrawCellAsAPoint(const CCCoreLib::DgmOctree::octreeCell& cell,
                                void**                                  additionalParameters,
                                CCCoreLib::NormalizedProgress*          nProgress /*=nullptr*/)
{
	// variables additionnelles
	glDrawParams*         glParams = reinterpret_cast<glDrawParams*>(additionalParameters[0]);
	ccGenericPointCloud*  cloud    = reinterpret_cast<ccGenericPointCloud*>(additionalParameters[1]);
	QOpenGLFunctions_2_1* glFunc   = static_cast<QOpenGLFunctions_2_1*>(additionalParameters[2]);
	assert(glFunc != nullptr);

	if (glParams->showSF)
	{
		const ccColor::Rgb* col = ComputeMeanSFColor(cell.points, cloud);
		ccGL::Color(glFunc, col ? *col : ccColor::lightGreyRGB);
	}
	else if (glParams->showColors)
	{
		ccColor::Rgb col = ComputeAverageColor(cell.points, cloud);
		ccGL::Color(glFunc, col);
	}

	if (glParams->showNorms)
	{
		CCVector3 N = ComputeAverageNorm(cell.points, cloud);
		ccGL::Normal3v(glFunc, N.u);
	}

	const CCVector3* gravityCenter = CCCoreLib::Neighbourhood(cell.points).getGravityCenter();
	ccGL::Vertex3v(glFunc, gravityCenter->u);

	return true;
}

bool ccOctree::DrawCellAsAPrimitive(const CCCoreLib::DgmOctree::octreeCell& cell,
                                    void**                                  additionalParameters,
                                    CCCoreLib::NormalizedProgress*          nProgress /*=nullptr*/)
{
	// variables additionnelles
	glDrawParams*        glParams  = reinterpret_cast<glDrawParams*>(additionalParameters[0]);
	ccGenericPointCloud* cloud     = reinterpret_cast<ccGenericPointCloud*>(additionalParameters[1]);
	ccGenericPrimitive*  primitive = reinterpret_cast<ccGenericPrimitive*>(additionalParameters[2]);
	CC_DRAW_CONTEXT*     context   = reinterpret_cast<CC_DRAW_CONTEXT*>(additionalParameters[3]);

	// get the set of OpenGL functions (version 2.1)
	QOpenGLFunctions_2_1* glFunc = context->glFunctions<QOpenGLFunctions_2_1>();
	assert(glFunc != nullptr);

	if (glFunc == nullptr)
		return false;

	CCVector3 cellCenter;
	cell.parentOctree->computeCellCenter(cell.truncatedCode, cell.level, cellCenter, true);

	if (glParams->showSF)
	{
		const ccColor::Rgb* rgb = ComputeMeanSFColor(cell.points, cloud);
		if (rgb)
			primitive->setColor(*rgb);
	}
	else if (glParams->showColors)
	{
		ccColor::Rgb col = ComputeAverageColor(cell.points, cloud);
		primitive->setColor(col);
	}

	if (glParams->showNorms)
	{
		CCVector3 N = ComputeAverageNorm(cell.points, cloud);
		if (primitive->getTriNormsTable())
		{
			// only one normal!
			primitive->getTriNormsTable()->setValue(0, ccNormalVectors::GetNormIndex(N.u));
		}
	}

	glFunc->glPushMatrix();
	ccGL::Translate(glFunc, cellCenter.x, cellCenter.y, cellCenter.z);
	primitive->draw(*context);
	glFunc->glPopMatrix();

	return true;
}

ccColor::Rgb ccOctree::ComputeAverageColor(CCCoreLib::ReferenceCloud* subset, ccGenericPointCloud* sourceCloud)
{
	if (!subset || subset->size() == 0 || !sourceCloud)
		return {};

	assert(sourceCloud->hasColors());
	assert(subset->getAssociatedCloud() == static_cast<CCCoreLib::GenericIndexedCloud*>(sourceCloud));

	Tuple3Tpl<double> sum(0, 0, 0);

	unsigned n = subset->size();
	for (unsigned i = 0; i < n; ++i)
	{
		const ccColor::Rgb& _theColor = sourceCloud->getPointColor(subset->getPointGlobalIndex(i));
		sum.x += _theColor.r;
		sum.y += _theColor.g;
		sum.z += _theColor.b;
	}

	return ccColor::Rgb(static_cast<ColorCompType>(sum.x / n),
	                    static_cast<ColorCompType>(sum.y / n),
	                    static_cast<ColorCompType>(sum.z / n));
}

CCVector3 ccOctree::ComputeAverageNorm(CCCoreLib::ReferenceCloud* subset, ccGenericPointCloud* sourceCloud)
{
	CCVector3 N(0, 0, 0);

	if (!subset || subset->size() == 0 || !sourceCloud)
		return N;

	assert(sourceCloud->hasNormals());
	assert(subset->getAssociatedCloud() == static_cast<CCCoreLib::GenericIndexedCloud*>(sourceCloud));

	unsigned n = subset->size();
	for (unsigned i = 0; i < n; ++i)
	{
		const CCVector3& Ni = sourceCloud->getPointNormal(subset->getPointGlobalIndex(i));
		N += Ni;
	}

	N.normalize();
	return N;
}

bool ccOctree::intersectWithFrustum(ccCameraSensor* sensor, std::vector<unsigned>& inCameraFrustum)
{
	if (!sensor)
		return false;

	// initialization
	float     globalPlaneCoefficients[6][4];
	CCVector3 globalCorners[8];
	CCVector3 globalEdges[6];
	CCVector3 globalCenter;
	sensor->computeGlobalPlaneCoefficients(globalPlaneCoefficients, globalCorners, globalEdges, globalCenter);

	if (!m_frustumIntersector)
	{
		m_frustumIntersector = new ccOctreeFrustumIntersector();
		if (!m_frustumIntersector->build(this))
		{
			ccLog::Warning("[ccOctree::intersectWithFrustum] Not enough memory!");
			return false;
		}
	}

	// get points of cells in frustum
	std::vector<std::pair<unsigned, CCVector3>> pointsToTest;
	m_frustumIntersector->computeFrustumIntersectionWithOctree(pointsToTest, inCameraFrustum, globalPlaneCoefficients, globalCorners, globalEdges, globalCenter);
	// the colors and the line widths of the WIRE display changed
	m_frustumStamp.touch();

	// project points
	for (const auto& idVecPair : pointsToTest)
	{
		if (sensor->isGlobalCoordInFrustum(idVecPair.second /*, false*/))
			inCameraFrustum.push_back(idVecPair.first);
	}

	return true;
}

bool ccOctree::pointPicking(const CCVector2d&           clickPos,
                            const ccGLCameraParameters& camera,
                            PointDescriptor&            output,
                            double                      pickWidth_pix /*=3.0*/) const
{
	output.point       = nullptr;
	output.squareDistd = -1.0;

	if (!m_theAssociatedCloudAsGPC)
	{
		assert(false);
		return false;
	}

	if (m_thePointsAndTheirCellCodes.empty())
	{
		// nothing to do
		return false;
	}

	CCVector3d clickPosd(clickPos.x, clickPos.y, 0.0);
	CCVector3d X(0, 0, 0);
	if (!camera.unproject(clickPosd, X))
	{
		return false;
	}

	ccGLMatrix trans;
	bool       hasGLTrans = m_theAssociatedCloudAsGPC->getAbsoluteGLTransformation(trans);

	// compute 3D picking 'ray'
	CCVector3 rayAxis;
	CCVector3 rayOrigin;
	{
		CCVector3d clickPosd2(clickPos.x, clickPos.y, 1.0);
		CCVector3d Y(0, 0, 0);
		if (!camera.unproject(clickPosd2, Y))
		{
			return false;
		}

		rayAxis   = (Y - X).toPC();
		rayOrigin = X.toPC();

		if (hasGLTrans)
		{
			ccGLMatrix iTrans = trans.inverse();
			iTrans.applyRotation(rayAxis);
			iTrans.apply(rayOrigin);
		}

		rayAxis.normalize(); // normalize afterwards as the local transformation may have a scale != 1
	}

	CCVector3 margin(0, 0, 0);
	double    maxFOV_rad = 0;
	if (camera.perspective)
	{
		maxFOV_rad = 0.002 * pickWidth_pix; // empirical conversion from pixels to FOV angle (in radians)
	}
	else
	{
		double maxRadius = pickWidth_pix * camera.fov_deg / 2;
		margin           = CCVector3(1, 1, 1) * static_cast<PointCoordinateType>(maxRadius);
	}

	// first test with the total bounding box
	CCCoreLib::Ray<PointCoordinateType> ray(rayAxis, rayOrigin);
	if (!CCCoreLib::AABB<PointCoordinateType>(m_dimMin - margin, m_dimMax + margin).intersects(ray))
	{
		// no intersection
		return true; // DGM: false would mean that an error occurred! (output.point == 0 means that nothing has been found)
	}

	// no need to go too deep
	const unsigned char maxLevel = findBestLevelForAGivenPopulationPerCell(10);

	// starting level of subdivision
	unsigned char level = 1;
	// binary shift for cell code truncation at current level
	unsigned char currentBitDec = GET_BIT_SHIFT(level);
	// current cell code
	CellCode currentCellCode          = INVALID_CELL_CODE;
	CellCode currentCellTruncatedCode = INVALID_CELL_CODE;
	// whether the current cell should be skipped or not
	bool skipThisCell = false;

#ifdef DEBUG_PICKING_MECHANISM
	m_theAssociatedCloud->enableScalarField();
#endif

	// ray with origin expressed in the local coordinate system!
	CCCoreLib::Ray<PointCoordinateType> rayLocal(rayAxis, rayOrigin - m_dimMin);

	// visibility table (if any)
	const ccGenericPointCloud::VisibilityTableType* visTable = m_theAssociatedCloudAsGPC->isVisibilityTableInstantiated() ? &std::as_const(*m_theAssociatedCloudAsGPC).getTheVisibilityArray() : nullptr; // const: a read must not touch the stamp

	// scalar field with hidden values (if any)
	ccScalarField::Shared activeSF;
	if (m_theAssociatedCloudAsGPC->sfShown()
	    && m_theAssociatedCloudAsGPC->isA(CC_TYPES::POINT_CLOUD)
	    && !visTable // if the visibility table is instantiated, we always display ALL points
	)
	{
		ccPointCloud* pc = static_cast<ccPointCloud*>(m_theAssociatedCloudAsGPC);
		auto          sf = pc->getCurrentDisplayedScalarField();
		if (sf && sf->mayHaveHiddenValues() && sf->getColorScale())
		{
			// we must take this SF display parameters into account as some points may be hidden!
			activeSF = sf;
		}
	}

	// let's sweep through the octree
	for (const auto& cellIndexAndCode : m_thePointsAndTheirCellCodes)
	{
		CellCode truncatedCode = (cellIndexAndCode.theCode >> currentBitDec);

		// new cell?
		if (truncatedCode != currentCellTruncatedCode)
		{
			// look for the biggest 'parent' cell that englobes this cell and the previous one (if any)
			while (level > 1)
			{
				unsigned char bitDec = GET_BIT_SHIFT(level - 1);
				if ((cellIndexAndCode.theCode >> bitDec) == (currentCellCode >> bitDec))
				{
					// same parent cell, we can stop here
					break;
				}
				--level;
			}

			currentCellCode = cellIndexAndCode.theCode;

			// now try to go deeper with the new cell
			while (level < maxLevel)
			{
				Tuple3i cellPos;
				getCellPos(cellIndexAndCode.theCode, level, cellPos, false);

				// first test with the total bounding box
				PointCoordinateType halfCellSize = getCellSize(level) / 2;
				CCVector3           cellCenter((2 * cellPos.x + 1) * halfCellSize,
                                     (2 * cellPos.y + 1) * halfCellSize,
                                     (2 * cellPos.z + 1) * halfCellSize);

				CCVector3 halfCell = CCVector3(halfCellSize, halfCellSize, halfCellSize);

				if (camera.perspective)
				{
					double radialSqDist   = 0.0;
					double sqDistToOrigin = 0.0;
					rayLocal.squareDistances(cellCenter, radialSqDist, sqDistToOrigin);

					double dx      = sqrt(sqDistToOrigin);
					double dy      = std::max<double>(0, sqrt(radialSqDist) - CCCoreLib::SQRT_3 * halfCellSize);
					double fov_rad = atan2(dy, dx);

					skipThisCell = (fov_rad > maxFOV_rad);
				}
				else
				{
					skipThisCell = !CCCoreLib::AABB<PointCoordinateType>(cellCenter - halfCell - margin,
					                                                     cellCenter + halfCell + margin)
					                    .intersects(rayLocal);
				}

				if (skipThisCell)
					break;
				++level;
			}

			currentBitDec            = GET_BIT_SHIFT(level);
			currentCellTruncatedCode = (currentCellCode >> currentBitDec);
		}

#ifdef DEBUG_PICKING_MECHANISM
		m_theAssociatedCloud->setPointScalarValue(it->theIndex, level);
#endif

		if (!skipThisCell)
		{
			// we shouldn't test points that are actually hidden!
			if ((!visTable || visTable->at(cellIndexAndCode.theIndex) == CCCoreLib::POINT_VISIBLE)
			    && (!activeSF || activeSF->getColor(activeSF->getValue(cellIndexAndCode.theIndex))))
			{
				// test the point
				const CCVector3* P = m_theAssociatedCloud->getPoint(cellIndexAndCode.theIndex);
				CCVector3        Q = *P;
				if (hasGLTrans)
				{
					trans.apply(Q);
				}

				CCVector3d Q2D;
				bool       insideFrustum = false;
				camera.project(Q, Q2D, &insideFrustum);
				if (insideFrustum)
				{
					if (std::abs(Q2D.x - clickPos.x) <= pickWidth_pix
					    && std::abs(Q2D.y - clickPos.y) <= pickWidth_pix)
					{
						double squareDist = CCVector3d(X.x - Q.x, X.y - Q.y, X.z - Q.z).norm2d();
						if (!output.point || squareDist < output.squareDistd)
						{
							output.point       = P;
							output.pointIndex  = cellIndexAndCode.theIndex;
							output.squareDistd = squareDist;
						}
					}
				}
			}
		}
	}

	return true;
}

PointCoordinateType ccOctree::GuessNaiveRadius(ccGenericPointCloud* cloud)
{
	if (!cloud)
	{
		assert(false);
		return 0;
	}

	PointCoordinateType largestDim = cloud->getOwnBB().getMaxBoxDim();

	return largestDim / std::min<unsigned>(100, std::max<unsigned>(1, cloud->size() / 100));
}

PointCoordinateType ccOctree::GuessBestRadiusAutoComputeOctree(ccGenericPointCloud*    cloud,
                                                               const BestRadiusParams& params,
                                                               QWidget*                parentWidget /*=nullptr*/)
{
	if (!cloud)
	{
		assert(false);
		return 0;
	}

	if (!cloud->getOctree())
	{
		ccProgressDialog pDlg(true, parentWidget);
		if (!cloud->computeOctree(&pDlg))
		{
			ccLog::Error(tr("Could not compute octree for cloud '%1'").arg(cloud->getName()));
			return 0;
		}
	}

	return ccOctree::GuessBestRadius(cloud, params, cloud->getOctree().data());
}

PointCoordinateType ccOctree::GuessBestRadius(ccGenericPointCloud*                cloud,
                                              const BestRadiusParams&             params,
                                              CCCoreLib::DgmOctree*               cloudOctree /*=nullptr*/,
                                              CCCoreLib::GenericProgressCallback* progressCb /*=nullptr*/)
{
	if (!cloud)
	{
		assert(false);
		return 0;
	}

	CCCoreLib::DgmOctree* octree = cloudOctree;
	if (!octree)
	{
		octree = new CCCoreLib::DgmOctree(cloud);
		if (octree->build(progressCb) <= 0)
		{
			delete octree;
			ccLog::Warning("[GuessBestRadius] Failed to compute the cloud octree");
			return 0;
		}
	}

	PointCoordinateType bestRadius = GuessNaiveRadius(cloud);
	if (bestRadius == 0)
	{
		ccLog::Warning("[GuessBestRadius] The cloud has invalid dimensions");
		return 0;
	}

	if (cloud->size() < 100)
	{
		// no need to do anything else for very small clouds!
		return bestRadius;
	}

	// we are now going to sample the cloud so as to compute statistics on the density
	{
		const unsigned sampleCount = std::min<unsigned>(200, cloud->size() / 10);

		double              aimedPop    = params.aimedPopulationPerCell;
		PointCoordinateType radius      = bestRadius;
		PointCoordinateType lastRadius  = radius;
		double              lastMeanPop = 0;

		std::random_device                      rd;        // non-deterministic generator
		std::mt19937                            gen(rd()); // to seed mersenne twister.
		std::uniform_int_distribution<unsigned> dist(0, cloud->size() - 1);

		// we may have to do this several times
		for (size_t attempt = 0; attempt < 10; ++attempt)
		{
			int totalCount       = 0;
			int totalSquareCount = 0;
			int minPop           = 0;
			int maxPop           = 0;
			int aboveMinPopCount = 0;

			unsigned char octreeLevel = octree->findBestLevelForAGivenNeighbourhoodSizeExtraction(radius);

			for (size_t i = 0; i < sampleCount; ++i)
			{
				unsigned randomIndex = dist(gen);
				assert(randomIndex < cloud->size());

				const CCVector3*                    P = cloud->getPoint(randomIndex);
				CCCoreLib::DgmOctree::NeighboursSet Yk;
				int                                 n = octree->getPointsInSphericalNeighbourhood(*P, radius, Yk, octreeLevel);
				assert(n >= 1);

				totalCount += n;
				totalSquareCount += n * n;
				if (i == 0)
				{
					minPop = maxPop = n;
				}
				else
				{
					if (n < minPop)
						minPop = n;
					else if (n > maxPop)
						maxPop = n;
				}

				if (n >= params.minCellPopulation)
				{
					++aboveMinPopCount;
				}
			}

			double meanPop          = static_cast<double>(totalCount) / sampleCount;
			double stdDevPop        = sqrt(std::abs(static_cast<double>(totalSquareCount) / sampleCount - meanPop * meanPop));
			double aboveMinPopRatio = static_cast<double>(aboveMinPopCount) / sampleCount;

			ccLog::Print(QString("[GuessBestRadius] Radius = %1 -> samples population in [%2 ; %3] (mean %4 / std. dev. %5 / %6% above minimum)")
			                 .arg(radius)
			                 .arg(minPop)
			                 .arg(maxPop)
			                 .arg(meanPop)
			                 .arg(stdDevPop)
			                 .arg(aboveMinPopRatio * 100));

			if (std::abs(meanPop - aimedPop) < params.aimedPopulationRange)
			{
				// we have found a correct radius
				bestRadius = radius;

				if (aboveMinPopRatio < params.minAboveMinRatio)
				{
					// ccLog::Warning("[GuessBestRadius] The cloud density is very inhomogeneous! You may have to increase the radius to get valid normals everywhere... but the result will be smoother");
					aimedPop = params.aimedPopulationPerCell + (2.0 * stdDevPop) /* * (1.0-aboveMinPopRatio)*/;
					assert(aimedPop >= params.aimedPopulationPerCell);
				}
				else
				{
					break;
				}
			}

			// otherwise we have to find a better estimate for the radius
			double newRadius = radius;
			//(warning: we consider below that the number of points is proportional to the SURFACE of the neighborhood)
			assert(meanPop >= 1.0);
			if (attempt == 0)
			{
				// this is our best (only) guess for the moment
				bestRadius = radius;

				newRadius = radius * sqrt(aimedPop / meanPop);
			}
			else
			{
				// keep track of our best guess nevertheless
				if (std::abs(meanPop - aimedPop) < std::abs(bestRadius - aimedPop))
				{
					bestRadius = radius;
				}

				double slope           = (radius * radius - lastRadius * lastRadius) / (meanPop - lastMeanPop);
				double newSquareRadius = static_cast<double>(lastRadius) * lastRadius + (aimedPop - lastMeanPop) * slope;
				if (newSquareRadius > 0)
				{
					newRadius = sqrt(newSquareRadius);
				}
				else
				{
					// can't do any better!
					break;
				}
			}

			lastRadius  = radius;
			lastMeanPop = meanPop;

			radius = static_cast<PointCoordinateType>(newRadius);
		}
	}

	if (nullptr == cloudOctree)
	{
		delete octree;
		octree = nullptr;
	}

	return bestRadius;
}
