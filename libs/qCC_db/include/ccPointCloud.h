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
#include "ccChangeStamp.h"
#include "ccColorScale.h"
#include "ccGLCacheList.h"
#include "ccGLMemoryBudget.h"
#include "ccNormalVectors.h"
#include "ccScalarField.h"
#include "ccWaveform.h"

// CCCoreLib
#include <PointCloudTpl.h>

// Qt
#include <QOpenGLBuffer>

// System
#include <memory>
#include <optional>
#include <vector>

#ifdef _MSC_VER
// To get rid of the warnings about dominant inheritance
#pragma warning(disable : 4250)
#endif

class ccPolyline;
class ccMesh;
class QOpenGLContextGroup;
class ccProgressDialog;
class ccPointCloudLOD;
class ccPointCloudGLCache;

/***************************************************
                ccPointCloud
***************************************************/

//! Max number of points per cloud (point cloud will be chunked above this limit)
#if defined(CC_ENV_32)
const unsigned CC_MAX_NUMBER_OF_POINTS_PER_CLOUD = 128000000;
#else // CC_ENV_64 (but maybe CC_ENV_128 one day ;)
const unsigned CC_MAX_NUMBER_OF_POINTS_PER_CLOUD = 2000000000; // we must keep it below MAX_INT to avoid probable issues ;)
#endif

//! A 3D cloud and its associated features (color, normals, scalar fields, etc.)
/** A point cloud can have multiple features:
    - colors (RGB)
    - normals (compressed)
    - scalar fields
    - an octree structure
    - per-point visibility information (to hide/display subsets of points)
    - other children objects (meshes, calibrated pictures, etc.)
**/
class QCC_DB_LIB_API ccPointCloud : public CCCoreLib::PointCloudTpl<ccGenericPointCloud, QString>
{
  public:
	//! Base class (shortcut)
	using BaseClass = CCCoreLib::PointCloudTpl<ccGenericPointCloud, QString>;

	//! Default constructor
	/** Creates an empty cloud without any feature. Each of them should be
	    specifically instantiated/created (once the points have been
	    added to this cloud, at least partially).
	    \param name cloud name (optional)
	    \param uniqueID unique ID (handle with care)
	**/
	ccPointCloud(QString name = QString(), unsigned uniqueID = ccUniqueIDGenerator::InvalidUniqueID);

	//! Default destructor
	~ccPointCloud() override;

	//! Returns class ID
	CC_CLASS_ENUM getClassID() const override
	{
		return CC_TYPES::POINT_CLOUD;
	}

  public: // clone, copy, etc.
	//! Creates a new point cloud object from a GenericIndexedCloud
	/** "GenericIndexedCloud" is an extension of GenericCloud (from CCCoreLib)
	    which provides a const random accessor to points.
	    See CClib documentation for more information about GenericIndexedCloud.
	    As the GenericIndexedCloud interface is very simple, only points are imported.
	    Note: throws an 'int' exception in case of error (see CTOR_ERRORS)
	    \param cloud a GenericIndexedCloud structure
	    \param sourceCloud cloud from which main parameters will be imported (optional)
	**/
	static ccPointCloud* From(const CCCoreLib::GenericIndexedCloud* cloud, const ccGenericPointCloud* sourceCloud = nullptr);

	//! Creates a new point cloud object from a GenericCloud
	/** "GenericCloud" is a very simple and light interface from CCCoreLib. It is
	    meant to give access to points coordinates of any cloud (on the
	    condition it implements the GenericCloud interface of course).
	    See CClib documentation for more information about GenericClouds.
	    As the GenericCloud interface is very simple, only points are imported.
	    Note: throws an 'int' exception in case of error (see CTOR_ERRORS)
	    \param cloud a GenericCloud structure
	    \param sourceCloud cloud from which main parameters will be imported (optional)
	**/
	static ccPointCloud* From(CCCoreLib::GenericCloud* cloud, const ccGenericPointCloud* sourceCloud = nullptr);

	//! Warnings for the partialClone method (bit flags)
	enum CLONE_WARNINGS
	{
		WRN_OUT_OF_MEM_FOR_COLORS  = 1,
		WRN_OUT_OF_MEM_FOR_NORMALS = 2,
		WRN_OUT_OF_MEM_FOR_SFS     = 4,
		WRN_OUT_OF_MEM_FOR_FWF     = 8
	};

	//! Creates a new point cloud object from a ReferenceCloud (selection)
	/** "Reference clouds" are a set of indexes referring to a real point cloud.
	    See CClib documentation for more information about ReferenceClouds.
	    Warning: the ReferenceCloud structure must refer to this cloud.
	    \param[in]  selection			a ReferenceCloud structure (pointing to source)
	    \param[out] warnings			[optional] to determine if warnings (CTOR_ERRORS) occurred during the duplication process
	    \param[in]  withChildEntities	whether child entities should be transferred as well (see ccHObjectCaster::CloneChildren)
	**/
	ccPointCloud* partialClone(const CCCoreLib::ReferenceCloud* selection, int* warnings = nullptr, bool withChildEntities = true) const;

	//! Clones this entity
	/** All the main features of the entity are cloned, except from the octree and
	    the points visibility information.
	    \param destCloud [optional] the destination cloud can be provided here
	    \param ignoreChildren [optional] whether to ignore the cloud's children or not (in which case they will be cloned as well)
	    \return a copy of this entity
	**/
	ccPointCloud* cloneThis(ccPointCloud* destCloud = nullptr, bool ignoreChildren = false);

	// inherited from ccGenericPointCloud
	ccGenericPointCloud* clone(ccGenericPointCloud* destCloud = nullptr, bool ignoreChildren = false) override;

	//! Fuses another 3D entity with this one
	/** All the main features of the given entity are added, except from the octree and
	    the points visibility information. Those features are deleted on this cloud.
	**/
	const ccPointCloud& operator+=(ccPointCloud*);

  public: // features deletion/clearing
	//! Clears the entity from all its points and features
	/** Display parameters are also reset to their default values.
	 **/
	void clear() override;

	//! Erases the cloud points
	/** Prefer ccPointCloud::clear by default.
	    \warning DANGEROUS
	**/
	void unallocatePoints();

	//! Erases the cloud colors
	void unallocateColors();

	//! Erases the cloud normals
	void unallocateNorms();

	//! Notify a modification of color / scalar field display parameters or contents
	inline void colorsHaveChanged()
	{
		m_vboManager.updateFlags |= vboSet::UPDATE_COLORS;
		m_colorsStamp.touch();
	}
	//! Notify a modification of normals display parameters or contents
	inline void normalsHaveChanged()
	{
		m_vboManager.updateFlags |= vboSet::UPDATE_NORMALS;
		decompressNormals();
		m_normalsStamp.touch();
	}
	//! Notify a modification of points display parameters or contents
	inline void pointsHaveChanged()
	{
		m_vboManager.updateFlags |= vboSet::UPDATE_POINTS;
		m_pointsStamp.touch();
	}

	//! Change stamp of the point coordinates (read by GPU buffer caches)
	inline ccChangeStamp& pointsStamp() const
	{
		return m_pointsStamp;
	}
	//! Change stamp of the colors (read by GPU buffer caches)
	inline ccChangeStamp& colorsStamp() const
	{
		return m_colorsStamp;
	}
	//! Change stamp of the normals (read by GPU buffer caches)
	inline ccChangeStamp& normalsStamp() const
	{
		return m_normalsStamp;
	}

  public: // features allocation/resize
	//! Reserves memory to store the points coordinates
	/** Before adding points to the cloud (with addPoint())
	    be sure to reserve the necessary amount of memory
	    with this method. If the number of new elements is
	    smaller than the actual one, nothing will happen.
	    \param _numberOfPoints number of points to reserve the memory for
	    \return true if ok, false if there's not enough memory
	**/
	bool reserveThePointsTable(unsigned newNumberOfPoints);

	//! Reserves memory to store the RGB colors
	/** Before adding colors to the cloud (with addColor())
	    be sure to reserve the necessary amount of memory
	    with this method. This method reserves memory for as
	    many colors as the number of points in the cloud
	    (effectively stored or reserved).
	    \return true if ok, false if there's not enough memory
	**/
	bool reserveTheRGBTable();

	//! Resizes the RGB colors array
	/** If possible, the colors array is resized to fit exactly the number
	    of points in the cloud (effectively stored or reserved). If the
	    new size is inferior to the actual one, the last elements will be
	    deleted. Otherwise, the array is filled with zeros (default behavior)
	    or "white" colors (is fillWithWhite).
	    \warning don't try to "add" any element on a resized array...
	    \param fillWithWhite whether to fill new array elements with zeros (false) or white color (true)
	    \return true if ok, false if there's not enough memory
	**/
	bool resizeTheRGBTable(bool fillWithWhite = false);

	//! Reserves memory to store the compressed normals
	/** Before adding normals to the cloud (with addNorm())
	    be sure to reserve the necessary amount of memory
	    with this method. This method reserves memory for as
	    many normals as the number of points in the cloud
	    (effectively stored or reserved).
	    \return true if ok, false if there's not enough memory
	**/
	bool reserveTheNormsTable();

	//! Resizes the compressed normals array
	/** If possible, the normals array is resized to fit exactly the number
	    of points in the cloud (effectively stored or reserved). If the
	    new size is inferior to the actual one, the last elements will be
	    deleted. Otherwise, the array is filled with blank elements.
	    \warning don't try to "add" any element on a resized array...
	    \return true if ok, false if there's not enough memory
	**/
	bool resizeTheNormsTable();

	//! Reserves memory for all the active features
	/** This method is meant to be called before increasing the cloud
	    population. Only the already allocated features will be re-reserved.
	    \return true if ok, false if there's not enough memory
	**/
	bool reserve(unsigned numberOfPoints) override;

	//! Resizes all the active features arrays
	/** This method is meant to be called after having increased the cloud
	    population (if the final number of inserted point is lower than the
	    reserved size). Otherwise, it fills all new elements with blank values.
	    \return true if ok, false if there's not enough memory
	**/
	bool resize(unsigned numberOfPoints) override;

	//! Removes unused capacity
	inline void shrinkToFit()
	{
		if (size() < capacity())
			resize(size());
	}

	//! Makes sure that the colors, normals, scalar fields and waveforms have one value per point
	/** Arrays of the wrong size should not happen, but they make CC crash later (e.g. when
	    cloning or segmenting the cloud). The missing values are set to white colors, (0,0,0)
	    normals, NaN scalar values or empty waveforms, and the extra values are removed.
	    A warning is issued for each fixed array.
	    \return whether all the arrays already had the right size
	**/
	bool fixPerPointArraySizes();

  public:
	//! Returns a shared pointer to the scalar field at the given index
	/** Shortcut to getScalarField() but returns a ccScalarField shared pointer instead of a CCCoreLib::ScalarField pointer.
	    \param index scalar field index
	    \return ccScalarField shared pointer (or nullptr if index is invalid)
	  **/
	ccScalarField::Shared getCCScalarField(int index) const
	{
		return ccScalarField::FromCCCoreLibShared(getScalarField(index));
	}

	//! Returns the currently displayed scalar (or 0 if none)
	ccScalarField::Shared getCurrentDisplayedScalarField() const;
	//! Returns the currently displayed scalar field index (or -1 if none)
	int getCurrentDisplayedScalarFieldIndex() const;
	//! Sets the currently displayed scalar field
	/** Warning: this scalar field will automatically be set as the OUTPUT one!
	 **/
	void setCurrentDisplayedScalarField(int index);

	// inherited from base class
	void deleteScalarField(int index) override;
	void deleteAllScalarFields() override;
	int  addScalarField(const std::string& uniqueName) override;

	//! Returns whether color scale should be displayed or not
	bool sfColorScaleShown() const;
	//! Sets whether color scale should be displayed or not
	void showSFColorsScale(bool state);

  public: // associated (scan) grid structure
	//! Grid structure
	struct QCC_DB_LIB_API Grid : public ccSerializableObject
	{
		//! Shared type
		using Shared = QSharedPointer<Grid>;

		//! Default constructor
		Grid();

		//! Copy constructor
		/** \warning May throw a bad_alloc exception
		 **/
		Grid(const Grid& grid) = default;

		//! Inits the grid
		bool init(unsigned rowCount, unsigned colCount, bool withRGB = false);

		//! Sets an index at a given position inside the grid
		void setIndex(unsigned row, unsigned col, int index);

		//! Sets a color at a given position inside the grid
		void setColor(unsigned row, unsigned col, const ccColor::Rgb& rgb);

		//! Updates the min and max valid indexes
		void updateMinAndMaxValidIndexes();

		//! Converts the grid to an RGB image (needs colors)
		QImage toImage() const;

		// inherited from ccSerializableObject
		inline bool isSerializable() const override
		{
			return true;
		}
		bool  toFile(QFile& out, short dataVersion) const override;
		bool  fromFile(QFile& in, LoadingContext& context) override;
		short minimumFileVersion() const override;

		//! Grid width
		unsigned w;
		//! Grid height
		unsigned h;

		//! Number of valid indexes
		unsigned validCount;
		//! Minimum valid index
		unsigned minValidIndex;
		//! Maximum valid index
		unsigned maxValidIndex;

		//! Grid indexes (size: w x h)
		std::vector<int> indexes;
		//! Grid colors (size: w x h, or 0 = no color)
		std::vector<ccColor::Rgb> colors;

		//! Sensor position (expressed relatively to the cloud points)
		ccGLMatrixd sensorPosition;
	};

	//! Returns the number of associated grids
	size_t gridCount() const
	{
		return m_grids.size();
	}
	//! Returns an associated grid
	inline Grid::Shared& grid(size_t gridIndex)
	{
		return m_grids[gridIndex];
	}
	//! Returns an associated grid (const version)
	inline const Grid::Shared& grid(size_t gridIndex) const
	{
		return m_grids[gridIndex];
	}
	//! Adds an associated grid
	inline bool addGrid(Grid::Shared grid)
	{
		try
		{
			m_grids.push_back(grid);
		}
		catch (const std::bad_alloc&)
		{
			return false;
		}
		return true;
	}
	//! Remove all associated grids
	inline void removeGrids()
	{
		m_grids.resize(0);
	}

	//! Meshes a scan grid
	/** \warning The mesh vertices will be this cloud instance!
	 **/
	ccMesh* triangulateGrid(const Grid& grid, double minTriangleAngle_deg = 0.0) const;

  public: // normals computation/orientation
	//! Compute the normals with the associated grid structure(s)
	/** Can also orient the normals in the same run.
	 **/
	bool computeNormalsWithGrids(double                       minTriangleAngle_deg = 1.0,
	                             ccProgressDialog*            pDlg                 = nullptr,
	                             ccNormalVectors::Orientation preferredOrientation = ccNormalVectors::Orientation::UNDEFINED);

	//! Orient the normals with the associated grid structure(s)
	bool orientNormalsWithGrids(ccProgressDialog* pDlg = nullptr);

	//! Normals are forced to point to O
	bool orientNormalsTowardViewPoint(CCVector3& VP, ccProgressDialog* pDlg = nullptr);

	//! Compute the normals by approximating the local surface around each point
	bool computeNormalsWithOctree(CCCoreLib::LOCAL_MODEL_TYPES model,
	                              ccNormalVectors::Orientation preferredOrientation,
	                              PointCoordinateType          defaultRadius,
	                              ccProgressDialog*            pDlg = nullptr);

	//! Orient the normals with a Minimum Spanning Tree
	bool orientNormalsWithMST(unsigned          kNN  = 6,
	                          ccProgressDialog* pDlg = nullptr);

	//! Orient normals with Fast Marching
	bool orientNormalsWithFM(unsigned char     level,
	                         ccProgressDialog* pDlg = nullptr);

	//! Toggle the drawing of normals as small lines
	void showNormalsAsLines(bool state);

	//! Are normals drawn as vectors?
	bool normalsAreDrawn() const;

	//! Draws the normal lines of the cloud alone, when they are shown (its points belong to another pass: X-ray)
	/** The lines of this draw come from normalLinesOfDraw (as in drawMeOnly), and they draw from RAM:
	    this draw makes no 'prepare' of the GPU cache of the cloud.
	**/
	void drawNormalLinesOnly(CC_DRAW_CONTEXT& context);

	//! Set the length of the normals
	void setNormalLength(const float& value);

	//! Get the length of the normals
	float getNormalLength() const
	{
		return m_normalLineParameters.length;
	}

	//! Colors of the normals when they are displayed
	enum NormalLineColors
	{
		YELLOW,
		RED,
		GREEN,
		BLUE,
		BLACK
	};

	//! Set the color of the normals
	void setNormalLineColor(int colorIdx);

	//! Get the color of the normals
	int getNormalLineColor() const
	{
		return m_normalLineParameters.colorIdx;
	}

	//! Update the decompressed normals which are used by drawNormalsAsLines
	/** With a normals table that has less entries than the cloud has points, the copy is emptied and no entry is read
	    (#182): the draw shows no line (normalLinesOfDraw).
	**/
	void decompressNormals();

  public: // waveform (e.g. from airborne scanners)
	//! Returns whether the cloud has associated Full WaveForm data
	bool hasFWF() const;

	//! Returns a proxy on a given waveform
	ccWaveformProxy waveformProxy(unsigned index) const;

	//! Waveform descriptors set
	using FWFDescriptorSet = QMap<uint8_t, WaveformDescriptor>;

	//! Waveform data container
	using FWFDataContainer       = std::vector<uint8_t>;
	using SharedFWFDataContainer = QSharedPointer<const FWFDataContainer>;

	//! Gives access to the FWF descriptors
	FWFDescriptorSet& fwfDescriptors()
	{
		return m_fwfDescriptors;
	}
	//! Gives access to the FWF descriptors (const version)
	const FWFDescriptorSet& fwfDescriptors() const
	{
		return m_fwfDescriptors;
	}

	//! Gives access to the associated FWF data
	std::vector<ccWaveform>& waveforms()
	{
		return m_fwfWaveforms;
	}
	//! Gives access to the associated FWF data (const version)
	const std::vector<ccWaveform>& waveforms() const
	{
		return m_fwfWaveforms;
	}

	//! Reserves the FWF table
	bool reserveTheFWFTable();
	//! Resizes the FWF table
	bool resizeTheFWFTable();

	//! Gives access to the associated FWF data container
	SharedFWFDataContainer& fwfData()
	{
		return m_fwfData;
	}
	//! Gives access to the associated FWF data container (const version)
	const SharedFWFDataContainer& fwfData() const
	{
		return m_fwfData;
	}

	//! Compresses the associated FWF data container
	/** As the container is shared, the compressed version will be potentially added to the memory
	    resulting in a decrease of the available memory...
	**/
	bool compressFWFData();

	//! Computes the maximum amplitude of all associated waveforms
	bool computeFWFAmplitude(double& minVal, double& maxVal, ccProgressDialog* pDlg = nullptr) const;

	//! Clears all associated FWF data
	void clearFWFData();

  public: // X-ray rendering
	//! Returns whether X-ray display is enabled or not.
	bool isXRayEnabled() const;
	//! Sets whether X-ray display is enabled or not.
	void setXRayEnabled(bool enabled);
	//! Returns the X-ray exposure override (or NaN if none).
	double xRayExposureOverride() const;
	//! Sets the X-ray exposure override (NaN to disable).
	void setXRayExposureOverride(double value);

  public: // other methods
	//! Returns the cloud gravity center
	/** \return gravity center
	 **/
	CCVector3 computeGravityCenter();

	// inherited from base class
	void invalidateBoundingBox() override;

	// inherited from ccHObject
	void getDrawingParameters(glDrawParams& params) const override;

	// inherited from ccDrawableObject
	bool hasColors() const override;
	bool hasNormals() const override;
	bool hasScalarFields() const override;
	bool hasDisplayedScalarField() const override;
	void removeFromDisplay(const ccGenericGLDisplay* win) override; // for proper VBO release
	void setDisplay(ccGenericGLDisplay* win) override;

	// inherited from CCCoreLib::GenericCloud
	unsigned char testVisibility(const CCVector3& P) const override;

	// inherited from CCCoreLib::GenericIndexedCloud
	bool normalsAvailable() const override
	{
		return hasNormals();
	}
	const CCVector3* getNormal(unsigned pointIndex) const override; // equivalent to getPointNormal, but for CCCoreLib

	// inherited from ccGenericPointCloud
	const ccColor::Rgb*        geScalarValueColor(ScalarType d) const override;
	const ccColor::Rgb*        getPointScalarValueColor(unsigned pointIndex) const override;
	ScalarType                 getPointDisplayedDistance(unsigned pointIndex) const override;
	const ccColor::Rgba&       getPointColor(unsigned pointIndex) const override;
	const CompressedNormType&  getPointNormalIndex(unsigned pointIndex) const override;
	const CCVector3&           getPointNormal(unsigned pointIndex) const override;
	CCCoreLib::ReferenceCloud* crop(const ccBBox& box, bool inside = true) override;
	void                       scale(PointCoordinateType fx, PointCoordinateType fy, PointCoordinateType fz, CCVector3 center = CCVector3(0, 0, 0)) override;
	/** \warning if removeSelectedPoints is true, any attached octree will be deleted, as well as the visibility table.
	    \warning If the visibility table selects all points from this point cloud, the return value will be the original point cloud
	             rather than a new one.
	**/
	ccGenericPointCloud* createNewCloudFromVisibilitySelection(bool                       removeSelectedPoints        = false,
	                                                           VisibilityTableType*       visTable                    = nullptr,
	                                                           std::vector<int>*          newIndexesOfRemainingPoints = nullptr,
	                                                           bool                       silent                      = false,
	                                                           CCCoreLib::ReferenceCloud* selection                   = nullptr) override;
	bool                 removeVisiblePoints(VisibilityTableType* visTable = nullptr, std::vector<int>* newIndexes = nullptr) override;
	void                 applyRigidTransformation(const ccGLMatrix& trans) override;
	inline void          refreshBB() override
	{
		invalidateBoundingBox();
	}

	//! Sets whether visibility check is enabled or not (e.g. during distances computation)
	/** See ccPointCloud::testVisibility.
	 **/
	inline void enableVisibilityCheck(bool state)
	{
		m_visibilityCheckEnabled = state;
	}

	//! Returns whether the mesh as an associated sensor or not
	bool hasSensor() const;

	//! Comptes the closest point of this cloud relatively to another cloud
	/** The output (reference) clouds will have as many points as this cloud
	    (with the indexes pointing on the closest point in the other cloud)
	**/
	QSharedPointer<CCCoreLib::ReferenceCloud> computeCPSet(ccGenericPointCloud&                otherCloud,
	                                                       CCCoreLib::GenericProgressCallback* progressCb  = nullptr,
	                                                       unsigned char                       octreeLevel = 0);

	//! Interpolate colors from another cloud (nearest neighbor only)
	bool interpolateColorsFrom(ccGenericPointCloud*                cloud,
	                           CCCoreLib::GenericProgressCallback* progressCb  = nullptr,
	                           unsigned char                       octreeLevel = 0);

	//! Sets a particular point color
	/** \warning colors must be enabled.
	 **/
	void setPointColor(unsigned pointIndex, const ccColor::Rgba& col);

	//! Sets a particular point color
	/** \warning colors must be enabled.
	 **/
	inline void setPointColor(unsigned pointIndex, const ccColor::Rgb& col)
	{
		setPointColor(pointIndex, ccColor::Rgba(col, ccColor::MAX));
	}

	//! Sets a particular point compressed normal
	/** \warning normals must be enabled.
	 **/
	void setPointNormalIndex(unsigned pointIndex, CompressedNormType norm);

	//! Sets a particular point normal (shortcut)
	/** \warning normals must be enabled.
	    Normal is automatically compressed before storage.
	**/
	void setPointNormal(unsigned pointIndex, const CCVector3& N);

	//! Pushes a compressed normal vector
	/** \param index compressed normal vector
	 **/
	void addNormIndex(CompressedNormType index);

	//! Pushes a normal vector on stack (shortcut)
	/** \param N normal vector
	 **/
	void addNorm(const CCVector3& N);

	//! Adds a normal vector to the one at a specific index
	/** The resulting sum is automatically normalized and compressed.
	    \param N normal vector to add (size: 3)
	    \param index normal index to modify
	**/
	void addNormAtIndex(const PointCoordinateType* N, unsigned index);

	//! Sets the (compressed) normals table
	void setNormsTable(NormsIndexesTableType::Shared norms);

	//! Converts normals to RGB colors
	/** See ccNormalVectors::ConvertNormalToRGB
	    \return success
	**/
	bool convertNormalToRGB();

	//! Converts normals to two scalar fields: 'dip' and 'dip direction'
	/**	One input scalar field may be empty if the corresponding value is not required
	    \param[out] dipSF dip values
	    \param[out] dipDirSF dip direction values
	    \return success
	**/
	bool convertNormalToDipDirSFs(ccScalarField& dipSF, ccScalarField& dipDirSF);

	//! Pushes an RGBA color on stack
	/** \param C RGBA color
	 **/
	void addColor(const ccColor::Rgba& C);

	//! Pushes an RGB color on stack
	/** Will be converted to an RGBA color automatically.
	    \param C RGB color
	**/
	inline void addColor(const ccColor::Rgb& C)
	{
		addColor(ccColor::Rgba(C, ccColor::MAX));
	}

	//! Pushes an RGB color on stack (shortcut)
	/** \param r red component
	    \param g green component
	    \param b blue component
	    \param a alpha component
	**/
	inline void addColor(ColorCompType r, ColorCompType g, ColorCompType b, ColorCompType a = ccColor::MAX)
	{
		addColor(ccColor::Rgba(r, g, b, a));
	}

	//! Pushes a grey color on stack (shortcut)
	/** Shortcut: color is converted to RGB(g, g, g)
	    \param g grey component
	**/
	inline void addGreyColor(ColorCompType g)
	{
		addColor(ccColor::Rgba(g, g, g, ccColor::MAX));
	}

	//! Converts RGB to grey scale colors
	/** \return success
	 **/
	bool convertRGBToGreyScale();

	//! Multiplies all color components of all points by coefficients
	/** If the cloud has no color, all points are considered white and
	    the color array is automatically allocated.
	    \param r red component
	    \param g green component
	    \param b blue component
	    \param a alpha component
	    \return success
	**/
	bool colorize(float r, float g, float b, float a = 1.0f);

	enum RGB_FILTER_TYPES
	{
		NONE,
		BILATERAL,
		GAUSSIAN,
		MEAN,
		MEDIAN
	};

	struct RgbFilterOptions
	{
		bool             applyToSFduringRGB      = false;
		RGB_FILTER_TYPES filterType              = RGB_FILTER_TYPES::NONE;
		unsigned char    burntOutColorThreshold  = 0;
		double           sigmaSF                 = -1;
		double           spatialSigma            = -1;
		bool             blendGrayscale          = false;
		unsigned char    blendGrayscaleThreshold = 0;
		double           blendGrayscalePercent   = 0.5;
	};

	//! Applies a spatial Gaussian filter on RGB colors
	/** The "amplitutde" of the Gaussian filter must be specified (sigma).
	    As 99% of the Gaussian distribution is between -3*sigma and +3*sigma around the mean value,
	    this filter will only look for neighbors within a sphere of radius 3*sigma.
	    One can also use the filter as a Bilateral filter. In this case the weights are computed considering the
	    difference of the neighbors SF values with the current point SF value (also following a Gaussian distribution).
	    Warning: this method assumes the output scalar field is set.
	    \param sigma filter variance
	    \param sigmaRGB if strictly positive, the variance for the Bilateral filter
	    \param applyToSF if true, it will apply filter to the displayed scalar field as well
	    \param burntOutColorThreshold if >0 color values which are outside of the [threshold:255-threshold] range will be filtered out
	    \param progressCb the client application can get some notification of the process progress through this callback mechanism (see GenericProgressCallback)
	    \return success
	**/
	bool applyFilterToRGB(PointCoordinateType                 sigma,
	                      PointCoordinateType                 sigmaSF,
	                      RgbFilterOptions                    filterParams,
	                      CCCoreLib::GenericProgressCallback* progressCb = nullptr);

	//! Assigns color to points proportionally to their 'height'
	/** Height is defined wrt to the specified dimension (heightDim).
	    Color array is automatically allocated if necessary.
	    \param heightDim ramp dimension (0:X, 1:Y, 2:Z)
	    \param colorScale color scale to use
	    \return success
	**/
	bool setRGBColorByHeight(unsigned char heightDim, ccColorScale::Shared colorScale);

	//! Assigns color to points by 'banding'
	/** Banding is performed along the specified dimension
	    Color array is automatically allocated if necessary.
	    \param dim banding dimension (0:X, 1:Y, 2:Z)
	    \param freq banding frequency
	    \return success
	**/
	bool setRGBColorByBanding(unsigned char dim, double freq);

	//! Converts current scalar field (values & display parameters) to RGB colors
	/** \return success
	 **/
	bool convertCurrentScalarFieldToColors(bool mixWithExistingColor = false);

	//! Set a unique color for the whole cloud (shortcut)
	/** Color array is automatically allocated if necessary.
	    \param r red component
	    \param g green component
	    \param b blue component
	    \param a alpha component
	    \return success
	**/
	inline bool setColor(ColorCompType r, ColorCompType g, ColorCompType b, ColorCompType a = ccColor::MAX)
	{
		return setColor(ccColor::Rgba(r, g, b, a));
	}

	//! Set a unique color for the whole cloud (RGB version)
	/** Color array is automatically allocated if necessary.
	    \param col RGB color
	    \return success
	**/
	inline bool setColor(const ccColor::Rgb& col)
	{
		return setColor(ccColor::Rgba(col, ccColor::MAX));
	}

	//! Set a unique color for the whole cloud (RGBA version)
	/** Color array is automatically allocated if necessary.
	    \param col RGBA color
	    \return success
	**/
	bool setColor(const ccColor::Rgba& col);

	//! Inverts normals (if any)
	void invertNormals();

	//! Translates cloud
	/** \param T translation vector
	 **/
	void translate(const CCVector3& T);

	//! Filters out points whose scalar values falls into an interval
	/** Threshold values should be expressed relatively to the current displayed scalar field.
	    \param minVal minimum value
	    \param maxVal maximum value
	    \param outside whether to select the points inside or outside of the specified interval
	    \return resulting cloud (remaining points) or the cloud itself if all points fall inside the input range
	**/
	ccPointCloud* filterPointsByScalarValue(ScalarType minVal, ScalarType maxVal, bool outside = false);

	//! Hides points whose scalar values falls into an interval
	/** Values are taken from the current OUTPUT scalar field.
	    \param minVal minimum value (below, points are hidden)
	    \param maxVal maximum value (above, points are hidden)
	**/
	void hidePointsByScalarValue(ScalarType minVal, ScalarType maxVal);

	//! Unrolling mode (see ccPointCloud::unroll)
	enum UnrollMode
	{
		CYLINDER                         = 0,
		CONE_CONICAL                     = 1,
		CONE_CYLINDRICAL_FIXED_RADIUS    = 2,
		CONE_CYLINDRICAL_ADAPTIVE_RADIUS = 3
	};

	//! Base unrolling parameters
	struct UnrollBaseParams
	{
		PointCoordinateType radius = 0; //!< Unrolling cylinder radius (or cone base radius)
		CCVector3           axisDir;    //!< Unrolling cylinder/cone axis direction
	};

	//! Cylinder unrolling parameters
	struct UnrollCylinderParams : public UnrollBaseParams
	{
		CCVector3 center; //!< A point belonging to the cylinder axis
	};

	//! Cone unrolling parameters
	struct UnrollConeParams : public UnrollBaseParams
	{
		CCVector3 apex;                //!< Cone apex
		double    coneAngle_deg = 0.0; //!< Cone aperture angle (in degrees)
		double    spanRatio     = 0.5; //!< Conical projection span ratio
	};

	//! Unrolls the cloud and its normals on a cylinder or a cone
	/** This method is redundant with the "developCloudOnCylinder" method of CCCoreLib,
	    apart that it can also handle the cloud normals.
	    \param mode unrolling mode
	    \param params unrolling parameters (must match the unrolling mode)
	    \param exportDeviationSF to export the deviations from the ideal shape as a scalar field
	    \param startAngle_deg start angle (in degrees) - 0 corresponds to +X (east)
	    \param stopAngle_deg stop angle (in degrees)
	    \param arbitraryOutputCS whether the output cloud should be exported in an arbitrary coordinate system or not
	    \param progressCb for progress notification
	    \return the unrolled point cloud
	**/
	ccPointCloud* unroll(UnrollMode                          mode,
	                     UnrollBaseParams*                   params,
	                     bool                                exportDeviationSF = false,
	                     double                              startAngle_deg    = 0.0,
	                     double                              stopAngle_deg     = 360.0,
	                     bool                                arbitraryOutputCS = false,
	                     CCCoreLib::GenericProgressCallback* progressCb        = nullptr) const;

	//! Adds associated SF color ramp info to current GL context
	void addColorRampInfo(CC_DRAW_CONTEXT& context) const;

	//! Adds an existing scalar field to this cloud
	/** Warning: the cloud takes ownership of it!
	    \param sf existing scalar field
	    \return index of added scalar field (or -1 if an error occurred)
	**/
	int addScalarField(ccScalarField::Shared sf);

	//! Returns pointer on RGBA colors table
	RGBAColorsTableType::Shared rgbaColors() const
	{
		return m_rgbaColors;
	}

	//! Returns pointer on compressed normals indexes table
	NormsIndexesTableType::Shared normals() const
	{
		return m_normals;
	}

	//! Crops the cloud inside (or outside) a 2D polyline
	/** \warning Always returns a selection (potentially empty) if successful.
	    \param poly cropping polyline
	    \param orthoDim dimension orthogonal to the plane in which the segmentation should occur (X=0, Y=1, Z=2)
	    \param inside whether selected points are inside or outside the polyline
	    \return points falling inside (or outside) as a selection
	**/
	CCCoreLib::ReferenceCloud* crop2D(const ccPolyline* poly, unsigned char orthoDim, bool inside = true);

	//! Appends a cloud to this one
	/** Same as the += operator with pointCountBefore == size()
	    \param cloud cloud to be added
	    \param pointCountBefore the number of points previously contained in this cloud
	    \param ignoreChildren whether to copy input cloud's children or not
	    \param recomputeMinAndMax whether to compute min and max of scalar fields after append or not
	    \return the resulting point cloud
	**/
	const ccPointCloud& append(ccPointCloud* cloud, unsigned pointCountBefore, bool ignoreChildren = false, bool recomputeMinAndMax = true);

	//! Enhances the RGB colors with the current scalar field (assuming it's intensities)
	bool enhanceRGBWithIntensitySF(int sfIdx, bool useCustomIntensityRange = false, double minI = 0.0, double maxI = 1.0);

	//! Exports the specified coordinate dimension(s) to scalar field(s)
	bool exportCoordToSF(const bool exportDims[3]);

	//! Sets coordinate(s) from a scalar field
	bool setCoordFromSF(const bool importDims[3], const CCCoreLib::ScalarField& sf, PointCoordinateType defaultValueForNaN);

	//! Exports the specified normal dimension(s) to scalar field(s)
	bool exportNormalToSF(const bool exportDims[3]);

	//! Sets normals from scalar fields
	bool setNormalsFromSF(const CCCoreLib::ScalarField* sfX, const CCCoreLib::ScalarField* sfY, const CCCoreLib::ScalarField* sfZ);

	//! Release VBOs
	void releaseVBOs();

	//! Returns the VBOs size (if any)
	size_t vboSize() const;

	//! Number of releaseVBOs calls that freed built VBOs (for the tests and diagnostics)
	unsigned vboReleaseCount() const
	{
		return m_vboReleaseCount;
	}

	//! Whole-cloud GPU buffers of this cloud (created on the first call; the cloud owns it)
	ccPointCloudGLCache& glCache();

	//! Releases the buffers of the whole-cloud GPU cache, and clears its failed mark (no GL call; no current context needed)
	/** Makes no cache object when none exists.
	 **/
	void releaseGLCache();

	//! The bytes of GPU memory that a release of clouds freed (#269)
	/** Only a release makes one (releaseGPUMemory, ReleaseGPUMemoryOfCloudsUnder): the constructor is private.
	    So a size that a command reports as freed is the size that the release freed.
	    [[nodiscard]] on the type: the compiler reports each call that returns one and drops it, the release
	    functions below and any later one. In this build the report is a warning (C4834), not an error.
	 **/
	class [[nodiscard]] FreedGPUBytes
	{
	  public:
		//! The bytes freed
		[[nodiscard]] size_t bytes() const
		{
			return m_bytes;
		}

		//! A message of the "Reset all VBOs" command: its kind only (the command has the text and the log level)
		enum class ResetVBOsMessage
		{
			Released,           //!< bytes were freed: their size (bytes())
			SuggestDisableVBOs, //!< the next draw fills the GPU memory again while the 'use VBOs' option is on
			NothingAllocated    //!< no byte was freed
		};

		//! The messages of the "Reset all VBOs" command for this release, in their order (the choice of upstream)
		/** Bytes freed: Released, then SuggestDisableVBOs when the option is on. No byte freed: NothingAllocated only.
		    \param useVBOsOption the 'use VBOs' option of the Display Settings (ccGui::Parameters().useVBOs)
		 **/
		[[nodiscard]] QCC_DB_LIB_API std::vector<ResetVBOsMessage> resetAllVBOsMessages(bool useVBOsOption) const;

	  private:
		friend class ccPointCloud;
		explicit FreedGPUBytes(size_t bytes)
		    : m_bytes(bytes)
		{
		}

		size_t m_bytes;
	};

	//! Releases all the GPU memory of the cloud: its VBOs and its whole-cloud GPU cache
	/** The stores of the list of the GPU stores whose owner is this cloud (ccGLCacheList::ReleaseOwnedBy, #273):
	    no list by hand, so a later GPU store of a cloud is released and counted here too. As releaseVBOs() and
	    releaseGLCache() for the two stores of today.
	    \return the bytes freed: for each store, the bytes held before its release minus the bytes held after it
	 **/
	[[nodiscard]] FreedGPUBytes releaseGPUMemory();

	//! Releases all the GPU memory of each cloud below 'root' (the "Reset all VBOs" command)
	/** The clouds: the descendants of 'root' of the exact type CC_TYPES::POINT_CLOUD ('root' itself is not one of them).
	    The stores that each cloud shows (ccGLCacheList::ReleaseShownBy): its own, and those of its octree (#299).
	    \return the sum of the bytes freed
	 **/
	[[nodiscard]] static FreedGPUBytes ReleaseGPUMemoryOfCloudsUnder(const ccHObject& root);

	//! Returns whether clouds draw from their whole-cloud GPU caches (default: true)
	/** drawMeOnly reads it at each draw (the path choice). No product code turns it off (#211): only the tests have a
	    route to the switch (ccGLCacheTestAccess).
	 **/
	static bool IsGLCacheEnabled();

  private:
	//! The route of the tests to SetGLCacheEnabled. No product file defines this type
	friend struct ccGLCacheTestAccess;

	//! Sets whether clouds draw from their whole-cloud GPU caches (test code only)
	static void SetGLCacheEnabled(bool state);

  public:

	//! Sets whether the cached full and decimated draws skip the blocks of ccChunk::SIZE points that are outside the view (default: true)
	/** Read at each cached draw. Off: every block is drawn (as before #69). The LOD passes never skip blocks.
	 **/
	static void SetBlockCullingEnabled(bool state);

	//! Returns whether the cached draws skip the blocks outside the view
	static bool IsBlockCullingEnabled();

	//! Draw path of a cloud
	enum class DrawPath
	{
		Cached, //!< the whole-cloud GPU cache (ccPointCloudGLCache)
		Old     //!< the per-block draw (VBOs of the cloud, buffers filled on each frame, or immediate mode)
	};

	//! Returns the path of the last 3D draw of drawMeOnly (Old before the first one)
	DrawPath lastDrawPath() const
	{
		return m_lastDrawPath;
	}

	//! Removes the duplicate points and return the corresponding cloud (if any, or the same cloud if there's no duplicate point)
	ccPointCloud* removeDuplicatePoints(double minDistanceBetweenPoints, ccProgressDialog* pDlg = nullptr);

	//! Shift the points of a given quantity along their normals
	bool shiftPointsAlongNormals(PointCoordinateType shift);

	//! Set the path for shaders
	static void SetShaderPath(const QString& path);

	//! Release shaders (if any)
	/** Must be called before the OpenGL context is released.
	 **/
	static void ReleaseShaders();

	//! Releases OpenGL ressources (textures, VBOs, etc.)
	static void ReleaseOpenGLRessources();

  protected:
	// inherited from ccHObject
	void  drawMeOnly(CC_DRAW_CONTEXT& context) override;

	//! Whether the normals table has one entry or more for each point (false with no table)
	/** The only comparison of the normals table with the points for a draw: getDrawingParameters (the normals of the
	    point draw), normalLinesOfDraw and decompressNormals (the normal lines) read it.
	**/
	bool normalsCoverPoints() const;

	class NormalLines;

	//! The normal lines that this draw shows, or nothing
	/** Nothing: the lines are off, or the cloud has no point or no normals, or the normals table has less entries than
	    the cloud has points. A short table is dropped, as getDrawingParameters drops the normals of the point draw
	    (#182, owner rule of #209): the cloud draws as if its lines were hidden, with one warning per cloud.
	**/
	std::optional<NormalLines> normalLinesOfDraw();

	//! The normal lines of one draw: one line per point, and the normals table has an entry for each (#182)
	/** Only normalLinesOfDraw makes one (the constructor is private), after it compared the table with the points.
	    drawNormalsAsLines takes one, so no draw of the lines skips that comparison.
	    It is good for the draw that made it: not kept across a change of the cloud.
	**/
	class NormalLines
	{
	  public:
		//! Number of lines: the number of points (never 0)
		unsigned count() const
		{
			return m_count;
		}

	  private:
		friend std::optional<NormalLines> ccPointCloud::normalLinesOfDraw();

		explicit NormalLines(unsigned count)
		    : m_count(count)
		{
		}

		unsigned m_count;
	};

	//! The RAM copy of the normals for the lines of this draw (one entry per line), or null: not enough memory
	/** A copy of another size (the points changed with no call of normalsHaveChanged) is filled again first. **/
	const std::vector<CCVector3>* decompressedNormalsOf(const NormalLines& lines);

	//! Draws the normals as lines (the end of drawMeOnly)
	/** \param lines the lines of this draw (normalLinesOfDraw)
	    \param lineBuffers the cache whose Position and NormalVector buffers the 'prepare' of this draw made Ready
	                       (the lines read them, #63), or null: the lines draw from RAM (m_points, m_decompressedNormals)
	**/
	void drawNormalsAsLines(CC_DRAW_CONTEXT& context, const NormalLines& lines, ccPointCloudGLCache* lineBuffers);
	void  applyGLTransformation(const ccGLMatrix& trans) override;
	bool  toFile_MeOnly(QFile& out, short dataVersion) const override;
	bool  fromFile_MeOnly(QFile& in, LoadingContext& context) override;
	short minimumFileVersion_MeOnly() const override;
	void  notifyGeometryUpdate() override;

	// inherited from PointCloud
	/** \warning Doesn't handle scan grids!
	 **/
	void swapPoints(unsigned firstIndex, unsigned secondIndex) override;

  protected: // variable members
	//! Colors
	RGBAColorsTableType::Shared m_rgbaColors;

	//! Normals (compressed)
	NormsIndexesTableType::Shared m_normals;

	//! Used for drawing normals if needed
	std::vector<CCVector3> m_decompressedNormals;

	//! Specifies whether current scalar field color scale should be displayed or not
	bool m_sfColorScaleDisplayed;

	//! Currently displayed scalar field
	ccScalarField::Shared m_currentDisplayedScalarField;
	//! Currently displayed scalar field index
	int m_currentDisplayedScalarFieldIndex;

	//! Associated grid structure
	std::vector<Grid::Shared> m_grids;

	//! Whether visibility check is available or not (during comparison)
	/** See ccPointCloud::testVisibility
	 **/
	bool m_visibilityCheckEnabled;

  protected: // VBO
	//! Init/updates VBOs
	bool updateVBOs(const CC_DRAW_CONTEXT& context, const glDrawParams& glParams, bool noSF = false, bool noNormals = false);

	//! Composite VBO structure
	class VBO;
	class VBOStore;

	//! VBO set
	struct vboSet
	{
		//! States of the VBO(s)
		enum STATES
		{
			NEW,
			INITIALIZED,
			FAILED
		};

		//! Update flags
		enum UPDATE_FLAGS
		{
			UPDATE_POINTS  = 1,
			UPDATE_COLORS  = 2,
			UPDATE_NORMALS = 4,
			UPDATE_ALL     = UPDATE_POINTS | UPDATE_COLORS | UPDATE_NORMALS
		};

		vboSet()
		    : hasColors(false)
		    , colorIsSF(false)
		    , sourceSF(nullptr)
		    , hasNormals(false)
		    , updateFlags(0)
		    , shareGroup(nullptr)
		{
		}

		//! Destroys the GL buffers of a VBO, then deletes it
		struct VBODeleter
		{
			void operator()(VBO* vbo) const;
		};

		//! The one owner of the VBO of a chunk, or null: no VBO (the chunk draws from RAM)
		/** A handle that goes (reset, clear, a shorter vector) destroys and deletes its VBO once (#114). **/
		using VBOHandle = std::unique_ptr<VBO, VBODeleter>;

		//! Bytes of the VBOs held: the sum over the handles (the one count; vboSize())
		size_t heldBytes() const;

		//! Drops the VBOs of the chunks from 'firstChunk' on: a chunk that failed, and the chunks after it (#114)
		void dropFrom(size_t firstChunk);

		std::vector<VBOHandle> vbos; //!< one handle per chunk
		bool                   hasColors;
		bool                   colorIsSF;
		ccScalarField::Shared  sourceSF;
		bool                   hasNormals;
		int                    updateFlags;
		//! The GL share group of the context that built the VBOs (compared only, never read through; #112)
		const QOpenGLContextGroup* shareGroup;

		//! The state of the VBOs: it leaves NEW only with the VBO store of the cloud (#273)
		/** A cloud whose state is not NEW is in the list of the GPU stores. So "Reset all VBOs" and "Refresh GPU
		    cache" reach releaseVBOs for it, as upstream: for a failed state with no VBO built too. It reads as a
		    STATES value. A write of a STATES value does not compile. **/
		class State
		{
		  public:
			operator STATES() const
			{
				return m_value;
			}
			//! Sets INITIALIZED or FAILED
			/** \param listed the VBO store of the cloud (ccPointCloud::vboStore): the proof that the list reaches the cloud **/
			void set(STATES value, const ccGLCacheList::Listed<VBOStore>& listed)
			{
				(void)listed;
				m_value = value;
			}
			//! Sets NEW (releaseVBOs)
			void reset()
			{
				m_value = NEW;
			}

		  private:
			STATES m_value = NEW;
		};

		//! Current state
		State state;
	};

	//! Set of VBOs attached to this cloud
	vboSet m_vboManager;

	//! The bytes of the VBOs (m_vboManager) in the GPU memory budget (#112): always vboSize() outside updateVBOs
	/** A holder of the process residency for this cloud (its key: glResidencyKey()), beside the one of m_glCache.
	    The cache and the VBOs never both hold buffers. A refused cloud holds no VBO and draws from RAM.
	**/
	ccGLMemoryReservation m_vboReservation;

	//! The residency frame of the last draw of a paint in which the cloud was not resident (0: none)
	/** A later draw of the same paint reads it (ccGLDrawContext::residencyFrame): the depth pass of the X-ray display and
	    the second stereo eye use the source of the first draw of the paint, and build no buffer.
	**/
	std::uint64_t m_notResidentFrame = 0;

	//! The VBOs of the cloud (m_vboManager) as a store of the list of the GPU stores (#273)
	/** A VBO is built only with the seat of this store. So the "Refresh GPU cache" command reaches the VBOs of each
	    cloud that holds one (releaseVBOs), and the release of the GPU memory of the cloud counts them.
	**/
	class VBOStore
	{
	  public:
		VBOStore(ccGLCacheList::Seat seat, ccPointCloud& cloud)
		    : m_seat(seat)
		    , m_cloud(cloud)
		{
		}
		virtual ~VBOStore() = default;

		//! The seat that a new VBO takes
		ccGLCacheList::Seat seat() const
		{
			return m_seat;
		}

	  protected:
		// The store of ccGLCacheList::Listed: only the list calls these
		void releaseListed()
		{
			m_cloud.releaseVBOs();
		}
		std::size_t listedBytes() const
		{
			return m_cloud.vboSize();
		}
		ccGLCacheList::Owner listedOwner() const
		{
			return ccGLCacheList::Owner(&m_cloud);
		}

	  private:
		const ccGLCacheList::Seat m_seat;
		ccPointCloud&             m_cloud;
	};

	//! The place of the VBOs in the list (null until vboStore() makes it: a cloud whose VBO state never left NEW is not in the list)
	/** Declared after m_vboManager and m_vboReservation, which its release works on. The destructor of the cloud ends
	    it first: the list never runs releaseVBOs on a cloud that is going.
	**/
	std::unique_ptr<ccGLCacheList::Listed<VBOStore>> m_vboStore;

	//! The VBO store of the cloud, made at the first call: a new VBO takes its seat, and a VBO state other than NEW takes it
	ccGLCacheList::Listed<VBOStore>& vboStore();

	//! Whole-cloud GPU buffers (null until the first call of glCache)
	/** A ccGLCacheList::Listed<ccPointCloudGLCache>: in the list of the GPU stores for its whole life. **/
	std::unique_ptr<ccPointCloudGLCache> m_glCache;

	//! The mark of one 3D draw of the cloud in the residency (#112, #207 review): "the cloud is shown in this paint"
	/** The only caller of markDrawn of the two holders of the cloud (m_glCache, m_vboReservation). drawMeOnly makes one
	    before its LOD choice. The draw marks each holder at its own time (the order of the budget asks); the destructor
	    marks the ones that an exit with no draw left (a level above 0 of an LOD cycle that draws nothing).
	**/
	class ResidencyShownMark;

	//! Path of the last 3D draw (see lastDrawPath)
	DrawPath m_lastDrawPath = DrawPath::Old;

	//! See vboReleaseCount
	unsigned m_vboReleaseCount = 0;

	//! Touches the points, colors, normals and visibility stamps
	void touchAllStamps();

	//! Change stamps (see pointsStamp, colorsStamp, normalsStamp)
	mutable ccChangeStamp m_pointsStamp;
	mutable ccChangeStamp m_colorsStamp;
	mutable ccChangeStamp m_normalsStamp;

	// per-block data transfer to the GPU (VBO or standard mode)
	void glChunkVertexPointer(const CC_DRAW_CONTEXT& context, size_t chunkIndex, unsigned decimStep, bool useVBOs, bool useProg = false);
	void glChunkColorPointer(const CC_DRAW_CONTEXT& context, size_t chunkIndex, unsigned decimStep, bool useVBOs, bool useProg = false);
	void glChunkSFPointer(const CC_DRAW_CONTEXT& context, size_t chunkIndex, unsigned decimStep, bool useVBOs, bool useProg = false);
	void glChunkNormalPointer(const CC_DRAW_CONTEXT& context, size_t chunkIndex, unsigned decimStep, bool useVBOs, bool useProg = false);

  public: // Level of Detail (LOD)
	//! Initializes the LOD structure
	/** \return success
	 **/
	bool initLOD();

	//! Clears the LOD structure
	void clearLOD();

	//! Returns if the cloud has a valuable LOD
	bool hasUsableLOD() const;

	//! Getter for the m_useLODRendering member
	bool useLODRendering() const;

	//! Mutates the m_useLODRendering member (setter)
	void setLODRendering(bool);

  protected: // Level of Detail (LOD)
	//! L.O.D. structure
	ccPointCloudLOD* m_lod;

	//! Boolean flag indicating whether this specific cloud should
	//! be rendered using the LOD mechanism. (see its usage in DrawMeOnly)
	bool m_useLODRendering;

  protected: // waveform (e.g. from airborne scanners)
	//! General waveform descriptors
	FWFDescriptorSet m_fwfDescriptors;

	//! Per-point waveform accessors
	std::vector<ccWaveform> m_fwfWaveforms;

	//! Waveforms raw data storage
	SharedFWFDataContainer m_fwfData;

  protected: // Normals drawing
	bool m_normalsDrawnAsLines;

	//! Whether normalLinesOfDraw already warned that the normals table is short (one warning per cloud)
	bool m_warnedShortNormalLines = false;

	struct NormalLineParameters
	{
		float         length   = 1.0f;
		ccColor::Rgba color    = ccColor::yellow;
		int           colorIdx = YELLOW;
	} m_normalLineParameters;
};
