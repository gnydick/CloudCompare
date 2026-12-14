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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// Local
#include "ccBBox.h"
#include "ccChangeStamp.h"
#include "ccGLDisplayList.h"
#include "ccGenericGLDisplay.h"
#include "ccOctreeDisplayStamps.h"

// CCCoreLib
#include <DgmOctree.h>
#include <ReferenceCloud.h>

// Qt
#include <QObject>

// System
#include <memory>
#include <optional>

class QOpenGLFunctions_2_1;
class ccGenericPointCloud;
class ccOctreeCellPaint;
class ccOctreeGLCache;
class ccOctreeFrustumIntersector;
class ccCameraSensor;

//! Octree structure
/** Extends the CCCoreLib::DgmOctree class.
 **/
class QCC_DB_LIB_API ccOctree : public QObject
    , public CCCoreLib::DgmOctree
{
	Q_OBJECT

  public: // GENERAL METHODS
	//! Shared pointer
	using Shared = QSharedPointer<ccOctree>;

	//! Default constructor
	/** \param cloud a point cloud
	 **/
	explicit ccOctree(ccGenericPointCloud* cloud);

	//! Destructor
	~ccOctree() override;

	//! Multiplies the bounding-box of the octree
	/** If the cloud coordinates are simply multiplied by the same factor,
	    there is no use in recomputing the octree structure. It's sufficient
	    to update its bounding-box.
	    \param  multFactor multiplication factor
	**/
	void multiplyBoundingBox(PointCoordinateType multFactor);

	//! Translates the bounding-box of the octree
	/** If the cloud has been simply translated, there is no use to recompute
	    the octree structure. It's sufficient to update its bounding-box.
	    \param T translation vector
	**/
	void translateBoundingBox(const CCVector3& T);

	//! Returns the octree (square) bounding-box
	ccBBox getSquareBB() const;
	//! Returns the points bounding-box
	const ccBBox& getPointsBB() const
	{
		return m_pointsBoundingBox;
	}

	// inherited from DgmOctree
	void clear() override;
	int  build(CCCoreLib::GenericProgressCallback* progressCb = nullptr) override;
	int  build(const CCVector3&                    octreeMin,
	           const CCVector3&                    octreeMax,
	           const CCVector3*                    pointsMinFilter = nullptr,
	           const CCVector3*                    pointsMaxFilter = nullptr,
	           CCCoreLib::GenericProgressCallback* progressCb      = nullptr) override;

  public: // RENDERING
	//! Returns the currently displayed octree level
	int getDisplayedLevel() const
	{
		return m_displayedLevel;
	}
	//! Sets the currently displayed octree level
	void setDisplayedLevel(int level);

	//! Octree displaying methods
	enum DisplayMode
	{
		WIRE        = 0, /**< The octree is displayed as wired boxes (one box per cell) */
		MEAN_POINTS = 1, /**< The octree is displayed as points (one point per cell = the center of gravity of the points lying in it) */
		MEAN_CUBES  = 2  /**< The octree is displayed as plain 3D cubes (one cube per cell) */
	};
	//! Returns the currently display mode
	DisplayMode getDisplayMode() const
	{
		return m_displayMode;
	}
	//! Sets the currently display mode
	void setDisplayMode(DisplayMode mode);

	//! Draws the octree
	/** From its GPU buffers (ccOctreeGLCache, #176) when the GPU copies of the clouds are on (ccPointCloud::IsGLCacheEnabled
	    and the "use VBOs" setting of the context) and the cache can draw the display. Else on the old path: glBegin
	    for WIRE, a display list for the other modes. The picture is the same on both.
	    A shown draw that the cached path makes frees the display list (#272); an entity picking draw of the cached
	    path keeps it (the shown draw can still be on the old path).
	    The display list is compiled again when the level, the mode, what the cloud shows or a change stamp of the
	    cloud or of the octree differs from the ones of its compilation (#230).
	    \param pickingColor an entity picking draw: every cell is drawn in this color, with no light, on both paths
	    (the frustum intersector gives no color and no line width; the display list is neither used nor compiled)
	**/
	void draw(CC_DRAW_CONTEXT& context, ccColor::Rgb* pickingColor = nullptr);

	//! The path of a draw
	enum class DrawPath
	{
		None,    //!< nothing was drawn
		OldPath, //!< glBegin (WIRE) or the display list
		Cached   //!< the GPU buffers of the display
	};
	//! The path of the last call of draw()
	DrawPath lastDrawPath() const
	{
		return m_lastDrawPath;
	}

	//! Change stamp of the organization of the octree: its cells, their sizes and their places (read by the GPU buffer cache)
	/** Touched by clear(), build(), multiplyBoundingBox() and translateBoundingBox(). **/
	inline ccChangeStamp& structureStamp() const
	{
		return m_structureStamp;
	}

	//! Number of GPU buffer builds of the display of this octree, since its creation
	unsigned glBufferBuildCount() const;

	//! Number of compilations of the display list of the old path, since the creation of this octree
	unsigned glListBuildCount() const
	{
		return m_glList.buildCount();
	}

	//! Intersects octree with a camera sensor
	bool intersectWithFrustum(ccCameraSensor*        sensor,
	                          std::vector<unsigned>& inCameraFrustum);

	//! Octree-driven point picking algorithm
	bool pointPicking(const CCVector2d&           clickPos,
	                  const ccGLCameraParameters& camera,
	                  PointDescriptor&            output,
	                  double                      pickWidth_pix = 3.0) const;

  public: // HELPERS
	//! The color of the mean scalar value of a set of points (nullptr: the displayed scalar field shows no color for it)
	/** The mean reads the output scalar field of the cloud; the displayed scalar field gives the color. **/
	static const ccColor::Rgb* ComputeMeanSFColor(CCCoreLib::ReferenceCloud* subset,
	                                              ccGenericPointCloud*       sourceCloud);

	//! Computes the average color of a set of points
	static ccColor::Rgb ComputeAverageColor(CCCoreLib::ReferenceCloud* subset,
	                                        ccGenericPointCloud*       sourceCloud);

	//! Computes the average normal of a set of points
	static CCVector3 ComputeAverageNorm(CCCoreLib::ReferenceCloud* subset,
	                                    ccGenericPointCloud*       sourceCloud);

	//! Tries to guess a very naive 'local radius' for octree-based computation
	/** \param cloud	point cloud on which to process the normals.
	    \return naive radius (one percent of the cloud largest dimension by default, unless the cloud have very few points)
	**/
	static PointCoordinateType GuessNaiveRadius(ccGenericPointCloud* cloud);

	//! Parameters for the GuessBestRadius method
	struct BestRadiusParams
	{
		int    aimedPopulationPerCell = 16;   //!< Aimed poulation per octree cell
		int    aimedPopulationRange   = 4;    //!< Aimed poulation range per octree cell
		int    minCellPopulation      = 6;    //!< Minimum cell poulation
		double minAboveMinRatio       = 0.97; //!< Ratio of cells above the 'minCellPopulation' thershold
	};

	//! Tries to guess the best 'local radius' for octree-based computation
	/**	The ideal radius is determined by randomly sampling up to 200 points and looking at
	    their neighborhood.
	    \param cloud		point cloud on which to process the normals.
	    \param params		parameters
	    \param cloudOctree	input cloud octree (optional)
	    \param progressCb	progress notification (optional)
	    \return the best radius (strictly positive value) or 0 if an error occurred
	**/
	static PointCoordinateType GuessBestRadius(ccGenericPointCloud*                cloud,
	                                           const BestRadiusParams&             params,
	                                           CCCoreLib::DgmOctree*               cloudOctree = nullptr,
	                                           CCCoreLib::GenericProgressCallback* progressCb  = nullptr);

	//! Tries to guess the best 'local radius' for octree-based computation (auto-computes the octree if necessary)
	/**	The ideal radius is determined by randomly sampling up to 200 points and looking at
	    their neighborhood.
	    \param cloud		point cloud on which to process the normals.
	    \param params		parameters
	    \param parentWidget	parent widget (for the progress dialog, if any has to be shown)
	    \return the best radius (strictly positive value) or 0 if an error occurred
	**/
	static PointCoordinateType GuessBestRadiusAutoComputeOctree(ccGenericPointCloud*    cloud,
	                                                            const BestRadiusParams& params,
	                                                            QWidget*                parentWidget = nullptr);

  Q_SIGNALS:

	//! Signal sent when the octree organization is modified (cleared, etc.)
	void updated();

  protected: ////RENDERING
	static bool DrawCellAsABox(const CCCoreLib::DgmOctree::octreeCell& cell,
	                           void**                                  additionalParameters,
	                           CCCoreLib::NormalizedProgress*          nProgress = nullptr);

	static bool DrawCellAsAPoint(const CCCoreLib::DgmOctree::octreeCell& cell,
	                             void**                                  additionalParameters,
	                             CCCoreLib::NormalizedProgress*          nProgress = nullptr);

	static bool DrawCellAsAPrimitive(const CCCoreLib::DgmOctree::octreeCell& cell,
	                                 void**                                  additionalParameters,
	                                 CCCoreLib::NormalizedProgress*          nProgress = nullptr);

	//! The GPU buffer cache for a draw in this context (nullptr: the old path draws)
	ccOctreeGLCache* glCacheForDraw(const CC_DRAW_CONTEXT& context);

	//! Draws the cubes of MEAN_CUBES from the cache, with the GL state of the box draw of the old path
	/** \return false when nothing was drawn (the GL state is restored)
	 **/
	bool drawCubesFromCache(CC_DRAW_CONTEXT& context, QOpenGLFunctions_2_1* glFunc, ccOctreeGLCache& cache, const ccOctreeCellPaint& paint, const ccGLDisplayListTakeover& takeover);

	//! Sends the cells of MEAN_POINTS or MEAN_CUBES with glBegin (into the display list that is compiled, or to the screen)
	/** \return the number of glBegin/glEnd pairs
	 **/
	unsigned drawCellsOnOldPath(CC_DRAW_CONTEXT& context, QOpenGLFunctions_2_1* glFunc, const ccOctreeCellPaint& paint);

	//! What the display list of the old path is the picture of
	struct DisplayListKey
	{
		ccOctreeDisplayStamps stamps; //!< 'normals' is 0 when the list holds no normal
		DisplayMode           mode;
		bool                  lit;

		bool operator==(const DisplayListKey& other) const
		{
			return stamps == other.stamps && mode == other.mode && lit == other.lit;
		}
	};
	//! The key of the display list for the state of now (no value: the cloud has no change stamp)
	std::optional<DisplayListKey> readDisplayListKey(const ccOctreeCellPaint& paint) const;

  protected: // MEMBERS
	//! Associated cloud (as a ccGenericPointCloud)
	ccGenericPointCloud* m_theAssociatedCloudAsGPC;

	//! Displayed level
	int m_displayedLevel;

	//! Display mode
	DisplayMode m_displayMode;

	//! OpenGL display list of the old path, with the key of its compilation and its number of glBegin/glEnd pairs
	/** Compiled and replayed by draw() on the old path; freed by clear() (as upstream), and by the cached path when a
	    shown draw of it takes over (#272, through ccGLDisplayListTakeover). **/
	ccGLDisplayList<DisplayListKey> m_glList;

	//! GPU buffers of the display (made by the first draw that can use them)
	std::unique_ptr<ccOctreeGLCache> m_glCache;
	//! See structureStamp
	mutable ccChangeStamp m_structureStamp;
	//! Change stamp of the result of m_frustumIntersector (touched by intersectWithFrustum; read by the GPU buffer cache)
	mutable ccChangeStamp m_frustumStamp;
	//! See lastDrawPath
	DrawPath m_lastDrawPath;

	//! For frustum intersection
	ccOctreeFrustumIntersector* m_frustumIntersector;

	//! Bounding-box of the points projected in the octree
	ccBBox m_pointsBoundingBox;
};
