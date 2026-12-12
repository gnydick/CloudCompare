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
#include "ccAdvancedTypes.h"
#include "ccGenericGLDisplay.h"
#include "ccGLDecimStep.h"
#include "ccMaterialSet.h"
#include "ccShiftedObject.h"

// CCCoreLib
#include <GenericIndexedMesh.h>

// Qt
#include <QSharedPointer>

// System
#include <memory>

namespace CCCoreLib
{
	class GenericProgressCallback;
	class ReferenceCloud;
} // namespace CCCoreLib

class ccColorScale;
class ccGenericPointCloud;
class ccGLCacheFailureState;
class ccMeshIndexCache;
class ccMeshMaterialState;
class ccMeshVertexCache;
class ccPointCloud;
class ccScalarField;
class QOpenGLFunctions_2_1;
struct ccGLDrawStats;

namespace ccMeshBufferFill
{
	// defined in ccMeshBufferFill.h
	enum class Layout;
	class RunCuts;
} // namespace ccMeshBufferFill

//! Generic mesh interface
class QCC_DB_LIB_API ccGenericMesh : public CCCoreLib::GenericIndexedMesh
    , public ccShiftedObject
{

  public:
	//! Default constructor
	/** \param name object name
	    \param uniqueID unique ID (handle with care)
	**/
	ccGenericMesh(QString name = QString(), unsigned uniqueID = ccUniqueIDGenerator::InvalidUniqueID);

	//! Destructor
	/** Defined in the source file: the GPU caches are incomplete types here.
	 **/
	~ccGenericMesh() override;

	// inherited methods (ccDrawableObject)
	void showNormals(bool state) override;
	void setDisplay(ccGenericGLDisplay* win) override;            // releases the GPU caches
	void removeFromDisplay(const ccGenericGLDisplay* win) override; // releases the GPU caches

	//! Releases the GPU buffers that this mesh owns, and clears the failed marks of their caches
	/** Here: the index buffers. The next draw that needs a buffer builds it again.
	    It needs no current GL context, and makes none current.
	    A mesh never releases buffers that another mesh owns: a sub-mesh keeps the vertex buffers of its parent.
	    The memory of the "drawn without GPU cache" warnings of this mesh stays: only the marks of the caches are cleared.
	**/
	virtual void releaseGLCache();

	// inherited methods (ccHObject)
	bool isSerializable() const override
	{
		return true;
	}

	//! Returns the vertices cloud
	virtual ccGenericPointCloud* getAssociatedCloud() const = 0;

	//! Forces bounding-box update
	virtual void refreshBB() = 0;

	//! Notifies that the triangle data of this mesh has changed
	/** Call it after a write to the mesh tables through a pointer or a
	    shared table (the change stamps of the mesh do not see such a write).
	    The default does nothing.
	**/
	virtual void notifyMeshDataChanged()
	{
	}

	//! Returns max capacity
	virtual unsigned capacity() const = 0;

	//! Returns whether the mesh has materials/textures
	virtual bool hasMaterials() const = 0;

	//! Returns associated material set
	virtual ccMaterialSet::Shared getMaterialSet() const = 0;

	//! Returns a given triangle material indexes
	virtual int getTriangleMtlIndex(unsigned triangleIndex) const = 0;

	//! Returns whether textures are available for this mesh
	virtual bool hasTextures() const = 0;

	//! Returns per-triangle texture coordinates array
	virtual TextureCoordsContainer::Shared getTexCoordinatesTable() const = 0;

	//! Returns per-triangle texture coordinates (pointer to)
	virtual void getTriangleTexCoordinates(unsigned            triIndex,
	                                       const TexCoords2D*& tx1,
	                                       const TexCoords2D*& tx2,
	                                       const TexCoords2D*& tx3) const = 0;

	//! Returns whether this mesh as per-triangle triplets of tex coords indexes
	virtual bool hasPerTriangleTexCoordIndexes() const = 0;

	//! Returns the triplet of tex coords indexes for a given triangle
	/** \param triangleIndex triangle index
	    \param i1 first vertex tex coords index
	    \param i2 second vertex tex coords index
	    \param i3 third vertex tex coords index
	**/
	virtual void getTriangleTexCoordinatesIndexes(unsigned triangleIndex,
	                                              int&     i1,
	                                              int&     i2,
	                                              int&     i3) const = 0;

	//! Returns whether the mesh has per-triangle normals
	virtual bool hasTriNormals() const = 0;

	//! Returns a triplet of normal indexes for a given triangle
	/** \param[in] triangleIndex triangle index
	    \param[out] i1 first vertex normal index
	    \param[out] i2 second vertex normal index
	    \param[out] i3 third vertex normal index
	**/
	virtual void getTriangleNormalIndexes(unsigned triangleIndex,
	                                      int&     i1,
	                                      int&     i2,
	                                      int&     i3) const = 0;

	//! Returns a given triangle compressed normals
	/** Mesh must have triangle normals associated (see hasTriNormals)
	 **/
	virtual void getTriangleCompressedNormals(unsigned            triangleIndex,
	                                          CompressedNormType& Na,
	                                          CompressedNormType& Nb,
	                                          CompressedNormType& Nc) const = 0;

	//! Returns a given triangle normals
	/** Mesh must have triangle normals associated (see hasTriNormals)
	 **/
	virtual void getTriangleNormals(unsigned          triangleIndex,
	                                const CCVector3*& Na,
	                                const CCVector3*& Nb,
	                                const CCVector3*& Nc) const = 0;

	//! Returns per-triangle normals shared array
	virtual NormsIndexesTableType::Shared getTriNormsTable() const = 0;

	//! Returns the (barycentric) interpolation weights for a given triangle
	virtual void computeInterpolationWeights(unsigned         triIndex,
	                                         const CCVector3& P,
	                                         CCVector3d&      weights) const;

	//! Interpolates normal(s) inside a given triangle
	/** \param triIndex triangle index
	    \param w barycentric coordinates
	    \param[out] N interpolated normal
	    \return success
	**/
	virtual bool interpolateNormalsBC(unsigned          triIndex,
	                                  const CCVector3d& w,
	                                  CCVector3&        N) = 0;

	//! Interpolates RGB colors inside a given triangle
	/** \param triIndex triangle index
	    \param P point where to interpolate (should be inside the triangle!)
	    \param[out] color interpolated color
	    \return success
	**/
	virtual bool interpolateColors(unsigned         triIndex,
	                               const CCVector3& P,
	                               ccColor::Rgb&    color) = 0;

	//! Interpolates RGB colors inside a given triangle
	/** \param triIndex triangle index
	    \param w barycentric coordinates
	    \param[out] color interpolated color
	    \return success
	**/
	virtual bool interpolateColorsBC(unsigned          triIndex,
	                                 const CCVector3d& w,
	                                 ccColor::Rgb&     color) = 0;

	//! Interpolates RGBA colors inside a given triangle
	/** \param triIndex triangle index
	    \param P point where to interpolate (should be inside the triangle!)
	    \param[out] color interpolated color
	    \return success
	**/
	virtual bool interpolateColors(unsigned         triIndex,
	                               const CCVector3& P,
	                               ccColor::Rgba&   color) = 0;

	//! Interpolates RGBA colors inside a given triangle
	/** \param triIndex triangle index
	    \param w barycentric coordinates
	    \param[out] color interpolated color
	    \return success
	**/
	virtual bool interpolateColorsBC(unsigned          triIndex,
	                                 const CCVector3d& w,
	                                 ccColor::Rgba&    color) = 0;

	//! Returns RGB color fom a given triangle material/texture
	/** \param triIndex triangle index
	    \param P point where to grab color (should be inside the triangle!)
	    \param[out] color texel color
	    \param interpolateColorIfNoTexture whether to return the color interpolated from the RGB field if no texture/material is associated to the given triangles
	    \return success
	**/
	virtual bool getColorFromMaterial(unsigned         triIndex,
	                                  const CCVector3& P,
	                                  ccColor::Rgba&   color,
	                                  bool             interpolateColorIfNoTexture) = 0;

	//! Returns RGB color of a vertex fom a given triangle material/texture
	/** \param triIndex triangle index
	    \param vertIndex vertex index inside triangle (i.e. 0, 1 or 2!)
	    \param[out] color texel color
	    \param returnColorIfNoTexture whether to return the color from the vertex RGB field if no texture/material is associated to the given triangle
	    \return success
	**/
	virtual bool getVertexColorFromMaterial(unsigned       triIndex,
	                                        unsigned char  vertIndex,
	                                        ccColor::Rgba& color,
	                                        bool           returnColorIfNoTexture) = 0;

	//! Returns whether the mesh is displayed as wired or with plain facets
	virtual bool isShownAsWire() const
	{
		return m_showWired;
	}

	//! Sets whether mesh should be displayed as a wire or with plain facets
	virtual void showWired(bool state)
	{
		m_showWired = state;
	}

	//! Returns whether per-triangle normals are shown or not
	virtual bool triNormsShown() const
	{
		return m_triNormsShown;
	}

	//! Sets whether to show or not per-triangle normals
	virtual void showTriNorms(bool state)
	{
		m_triNormsShown = state;
	}

	//! Sets whether textures/material should be displayed or not
	virtual bool materialsShown() const
	{
		return m_materialsShown;
	}

	//! Sets whether textures should be displayed or not
	virtual void showMaterials(bool state)
	{
		m_materialsShown = state;
	}

	//! Returns whether polygon stippling is enabled or not
	virtual bool stipplingEnabled() const
	{
		return m_stippling;
	}

	//! Enables polygon stippling
	void enableStippling(bool state)
	{
		m_stippling = state;
	}

	//! Forces the (sun) light (GL_LIGHT0) to be always on
	/** \warning Not saved to BIN files (for internal use only)
	 **/
	void forceSunLightOn(bool state)
	{
		m_forceSunLightOn = state;
	}

	//! Samples points on a mesh
	ccPointCloud* samplePoints(bool                                densityBased,
	                           double                              samplingParameter,
	                           bool                                withNormals,
	                           bool                                withRGB,
	                           bool                                withTexture,
	                           CCCoreLib::GenericProgressCallback* pDlg = nullptr);

	//! Imports the parameters from another mesh
	/** Only the specific parameters are imported.
	 **/
	void importParametersFrom(const ccGenericMesh& mesh);

	//! Brute force triangle picking
	virtual bool trianglePicking(const CCVector2d&           clickPos,
	                             const ccGLCameraParameters& camera,
	                             bool                        edgeOnly,
	                             int&                        nearestTriIndex,
	                             double&                     nearestSquareDist,
	                             CCVector3d&                 nearestPoint,
	                             CCVector3d*                 barycentricCoords = nullptr) const;

	//! Triangle picking (specific triangle)
	virtual bool trianglePicking(unsigned                    triIndex,
	                             const CCVector2d&           clickPos,
	                             const ccGLCameraParameters& camera,
	                             bool                        edgeOnly,
	                             CCVector3d&                 point,
	                             CCVector3d*                 barycentricCoords = nullptr) const;

	//! Computes the point that corresponds to the given uv (barycentric) coordinates
	bool computePointPosition(unsigned triIndex, const CCVector2d& uv, CCVector3& P, bool warningIfOutside = true) const;

	//! Helper to determine if the input cloud acts as vertices of a mesh
	static bool IsCloudVerticesOfMesh(ccGenericPointCloud* cloud, ccGenericMesh** mesh = nullptr);

	// inherited methods (ccShiftedObject)
	void              setGlobalShift(const CCVector3d& shift) override;
	void              setGlobalScale(double scale) override;
	const CCVector3d& getGlobalShift() const override;
	double            getGlobalScale() const override;

	// inherited methods (GenericIndexedMesh)
	bool normalsAvailable() const override
	{
		return hasNormals();
	}

	//! Returns whether the mesh has a unique material (i.e. all triangles share the same material)
	virtual bool hasUniqueMaterial();

	//! Resets the unique material flag (so that it will be recomputed next time it is requested)
	/** Also the change notice of the per-triangle material indexes: ccMesh touches its materialIndexStamp here.
	 **/
	virtual void resetHasUniqueMaterial();

	//! Releases OpenGL ressources (textures, VBOs, etc.)
	static void ReleaseOpenGLRessources();

	//! Draw path of a mesh
	enum class DrawPath
	{
		None,           //!< no draw call yet
		Cached,         //!< cached GPU buffers
		PerFrameShader, //!< shader program, buffers filled on each frame
		Fallback        //!< immediate mode (glBegin)
	};

	//! Returns the path of the last drawMeOnly that reached a draw call
	DrawPath lastDrawPath() const
	{
		return m_lastDrawPath;
	}

	//! Returns whether meshes draw from their per-mesh GPU caches (default: true)
	/** No product code turns it off (#211): only the tests have a route to the switch (ccGLCacheTestAccess).
	 **/
	static bool IsGLCacheEnabled();

  private:
	//! The route of the tests to SetGLCacheEnabled. No product file defines this type (test TestOnlyNamesGLCache)
	friend struct ccGLCacheTestAccess;

	//! Sets whether meshes draw from their per-mesh GPU caches (test code only)
	/** With 'false', every mesh uses the per-frame shader path or the immediate mode, and keeps its L.O.D.
	    The buffers that exist stay as they are.
	**/
	static void SetGLCacheEnabled(bool state);

  public:

	//! Sets whether the cached draws skip the blocks of ccMeshBlockTriangles triangles that are outside the view (default: true)
	/** Read at each cached draw (#19). Off: every block is drawn. The draw of the visible blocks equals the draw of every block
	    in every pixel (R4): the same triangles of the view, in the same order, with the same state.
	**/
	static void SetBlockCullingEnabled(bool state);

	//! Returns whether the cached draws skip the blocks outside the view
	static bool IsBlockCullingEnabled();

	//! Vertex cache to draw from. Default: nullptr (the mesh uses the per-frame shader path).
	virtual ccMeshVertexCache* vertexCacheForDraw();

	//! Index cache of this mesh (created on the first call)
	ccMeshIndexCache& indexCache();

	//! The per-triangle data that a mesh shows (#213)
	/** The one source of the buffer layout and of the per-triangle display flags (DisplayFlags::showTriNormals and
	    DisplayFlags::showTextures): each of them is computed from these two values, so they cannot disagree.
	**/
	struct PerTriangleShown
	{
		//! Per-triangle normals: hasTriNormals() && triNormsShown()
		bool triNormals = false;
		//! Textures: hasTextures() && materialsShown()
		bool textures = false;

		//! Layout of the vertex buffers: Expanded when a per-triangle data is shown
		/** It does not depend on entity picking, on the light or on the L.O.D.
		 **/
		QCC_DB_LIB_API ccMeshBufferFill::Layout layout() const;
	};

	//! The per-triangle data that this mesh shows now (the one reader of the mesh for PerTriangleShown)
	PerTriangleShown perTriangleShown() const;

	//! Layout of the vertex buffers that this mesh draws from now: perTriangleShown().layout()
	/** A draw reads the layout of its flags (DisplayFlags::cacheLayout), not this one.
	 **/
	ccMeshBufferFill::Layout cacheLayout() const;

	//! A per-vertex table that a draw drops when it has less entries than the vertices (one bit each)
	enum class ShortTable : unsigned
	{
		ScalarField = 1u,
		Colors      = 2u,
		Normals     = 4u
	};

	//! Display flags of one draw of a mesh (for internal use)
	/** The result of ccGenericMesh::evaluateDisplayFlags.
	 **/
	struct DisplayFlags
	{
		//! What to show (SF, colors, normals), after all the rules below
		glDrawParams glParams{};
		//! Whether the draw is decimated (the input of the evaluation)
		bool lodEnabled = false;
		//! Step between two drawn triangles (1 without LOD)
		unsigned decimStep = 1;
		//! Wireframe (never with LOD)
		bool showWired = false;
		//! Whether the draw must hide the triangles with a hidden vertex (the vertices have a visibility table)
		/** The table has one entry per vertex, or more. A shorter table (points added after it) hides nothing.
		 **/
		bool filterHiddenVertices = false;
		//! Whether materials are applied
		bool applyMaterials = false;
		//! Whether materials are applied and all triangles share one material
		bool uniqueMaterial = false;
		//! The per-triangle data that the mesh shows (the input of showTextures, showTriNormals and cacheLayout)
		PerTriangleShown perTriangle{};
		//! Whether the light is on
		bool lightIsEnabled = false;
		//! Whether the temporary color replaces the colors (glParams.showColors is then false)
		bool showOverridenColor = false;
		//! Color-based entity picking
		bool entityPickingMode = false;
		//! The limit of the Moving sequence of a cached draw (#118): a limit only in a moving frame
		/** ccGLMovingLimit::Of(CC_DRAW_CONTEXT::minLODTriangleCount) when the camera moves (cameraMoving) and
		    DecimationOnMoveAllowed is true, out of entity picking (R5). Else none: the draw sends the Full or the Kept sequence (R3).
		**/
		ccGLMovingLimit movingLimit = ccGLMovingLimit::None();
		//! Whether the displayed SF may hide some values
		bool sfMayHaveHiddenValues = false;
		//! Displayed scalar field (null if no SF is found for glParams.showSF)
		/** The type is ccScalarField::Shared (spelled out, so this header does not include ccScalarField.h).
		 **/
		std::shared_ptr<ccScalarField> displayedSF;
		//! Color scale of the displayed scalar field (null if 'displayedSF' is null)
		/** The type is ccColorScale::Shared (spelled out, so this header does not include ccColorScale.h).
		 **/
		QSharedPointer<ccColorScale> colorScale;
		//! Whether the draw must hide the triangles with a hidden SF value (glParams.showSF && sfMayHaveHiddenValues)
		/** Also in entity picking: there, glParams.showSF stays on for a SF with hidden values.
		 **/
		bool filterHiddenSF = false;
		//! Whether the per-mesh GPU cache cannot draw this mesh (fallBackDisplay without the filter and material reasons)
		/** The filters (filterHiddenSF, filterHiddenVertices) do not refuse the cache: its kept kinds hide the same triangles.
		    Several materials do not refuse it either: its run table changes the material at each run (#9).
		 **/
		bool cacheRefused = false;
		//! Whether "Use VBOs" is off (CC_DRAW_CONTEXT::useVBOs false: the user setting, or the automatic switch-off; #206)
		/** The mesh leaves its GPU cache (cacheClosed) and draws on the per-frame shader path: this reason is not a
		    reason of fallBackDisplay. The immediate mode comes only when the per-frame path fails (cacheRefused).
		 **/
		bool useVBOsOff = false;
		//! The per-vertex tables that the evaluation dropped (ShortTable bits): each has less entries than the vertices
		/** A dropped table is not shown: the mesh draws as if it were hidden (#209, #216; as ccPointCloud::getDrawingParameters).
		    Every draw path reads only the tables that glParams shows, so no path reads a dropped table.
		 **/
		unsigned droppedShortTables = 0;

		//! Whether textures are shown (never with LOD, never in entity picking)
		/** Computed from the flags: true only with the Expanded layout (cacheLayout). **/
		bool showTextures() const
		{
			return perTriangle.textures && !lodEnabled && !entityPickingMode;
		}

		//! Whether the shown normals are the per-triangle ones (never in entity picking)
		/** Computed from the flags: true only with the Expanded layout (cacheLayout). **/
		bool showTriNormals() const
		{
			return perTriangle.triNormals && !entityPickingMode;
		}

		//! Layout of the vertex buffers of this draw
		/** Computed from the flags: it cannot disagree with showTextures and showTriNormals (#213). **/
		ccMeshBufferFill::Layout cacheLayout() const
		{
			return perTriangle.layout();
		}

		//! Whether the evaluation dropped this table
		bool dropped(ShortTable table) const
		{
			return (droppedShortTables & static_cast<unsigned>(table)) != 0;
		}

		//! Whether materials or textures are shown and the triangles do not share one material
		/** The per-frame shader path applies one material: a draw from RAM then uses the immediate mode. **/
		bool severalMaterials() const
		{
			return (applyMaterials || showTextures()) && !uniqueMaterial;
		}

		//! Whether the mesh cannot draw from its per-mesh GPU cache: the cache is refused, or "Use VBOs" is off
		/** Computed from the flags: it cannot disagree with them. A closed cache holds no buffer (prepareCachedDraw). **/
		bool cacheClosed() const
		{
			return cacheRefused || useVBOsOff;
		}

		//! Whether a draw from RAM must use the immediate mode (glBegin): the cache is refused, a filter is on, or several materials
		/** Computed from the flags: it cannot disagree with them. **/
		bool fallBackDisplay() const
		{
			return cacheRefused || filterHiddenSF || filterHiddenVertices || severalMaterials();
		}

		//! The rule of the look of the materials and the textures of a draw
		enum class MaterialLook
		{
			Shader,  //!< the rule of the one-material block of the upstream shader path
			GlBegin, //!< the rule of the upstream glBegin loop, run by run
		};

		//! The rule of the material look of a shader draw: the rule of the path that upstream takes for these flags (#158)
		/** Computed from the flags: it cannot disagree with them. Upstream draws from RAM only, so its path is the
		    choice of fallBackDisplay: its shader for one material with no filter, its glBegin loop for the others.
		    The cached draw also draws the meshes that upstream draws with glBegin (a filter, several materials), so
		    it takes the rule from here and not from its own path (ccMeshMaterialState).
		 **/
		MaterialLook materialLook() const
		{
			return fallBackDisplay() ? MaterialLook::GlBegin : MaterialLook::Shader;
		}
	};

	//! Evaluates the display flags of one draw (for internal use)
	/** No GL call. No registerEntity call. No write to a static.
	    The method is not const: hasUniqueMaterial() keeps its result in a member of the mesh.
	    It drops a color, normal or SF table with less entries than the vertices (DisplayFlags::droppedShortTables).
	    \param context draw context
	    \param vertices the vertices of this mesh
	    \param lodEnabled whether the draw is decimated (see ccGenericMesh::lodWanted)
	**/
	DisplayFlags evaluateDisplayFlags(const CC_DRAW_CONTEXT& context, ccPointCloud& vertices, bool lodEnabled);

	//! Returns whether the draw of this mesh is decimated in the given context (for internal use)
	/** True for a mesh above CC_DRAW_CONTEXT::minLODTriangleCount, when the context decimates meshes
	    on move and the LOD is activated.
	**/
	bool lodWanted(const CC_DRAW_CONTEXT& context) const;

	//! Returns whether the context lets a moving mesh be decimated (for internal use)
	/** True when "Decimate meshes on move" is on and the LOD is activated (CC_LOD_ACTIVATED).
	    The one rule of both draw paths: lodWanted (per-frame) and DisplayFlags::movingLimit (cached) read it (#200).
	**/
	static bool DecimationOnMoveAllowed(const CC_DRAW_CONTEXT& context);

  protected:
	// inherited from ccHObject
	bool  toFile_MeOnly(QFile& out, short dataVersion) const override;
	bool  fromFile_MeOnly(QFile& in, LoadingContext& context) override;
	short minimumFileVersion_MeOnly() const override;
	void  drawMeOnly(CC_DRAW_CONTEXT& context) override;

	//! Triangle picking (single triangle)
	virtual bool trianglePicking(unsigned                    triIndex,
	                             const CCVector2d&           clickPos,
	                             const ccGLMatrix&           trans,
	                             bool                        noGLTrans,
	                             const ccGenericPointCloud&  vertices,
	                             const ccGLCameraParameters& camera,
	                             bool                        edgeOnly,
	                             CCVector3d&                 point,
	                             CCVector3d*                 barycentricCoords = nullptr) const;

	// Static arrays for OpenGL drawing
	static CCVector3*     GetVertexBuffer();
	static CCVector3*     GetNormalsBuffer();
	static ColorCompType* GetColorsBuffer();
	static float*         GetTexCoordsBuffer();

	//! Returns a pre-initialized array of vertex indexes for wired display
	/** Array size is ccChunk::SIZE * 6 by default
	 **/
	static unsigned* GetWireVertexIndexes();

	//! Enables (OpenGL) stipple mask
	static void EnableGLStippleMask(QOpenGLContext* context, bool state);

	//! Handles the color ramp display
	void handleColorRamp(CC_DRAW_CONTEXT& context);

	//! Per-triangle normals display flag
	bool m_triNormsShown;

	//! Texture/material display flag
	bool m_materialsShown;

	//! Wireframe display mode
	bool m_showWired;

	//! Polygon stippling state
	bool m_stippling;

	//! Forces the GL_LIGHT0 on if true
	bool m_forceSunLightOn;

  private:
	//! What one cached draw binds and draws (defined in the source file)
	struct CachedDraw;

	//! Steps 2 to 5 of the frame order: decides whether this draw uses the GPU caches, and makes its buffers fresh
	/** It changes no GL state: the buffer bindings are 0 on return.
	    \param glFunc the GL functions of the current context
	    \param flags the display flags of the evaluation with no L.O.D.
	    \param[out] draw the program, the texture and the buffers of the draw (valid when the result is true)
	    \return false if the mesh must use another path for this frame
	**/
	bool prepareCachedDraw(QOpenGLFunctions_2_1* glFunc, const DisplayFlags& flags, CachedDraw& draw);

	//! Draws the visible blocks of the sequence of a cached draw from the GPU caches: one draw call per run, in sequence order
	/** 'state' holds the bound program of the draw (drawMeOnly makes it). Each run with a visible triangle first takes the
	    state of its material from it: the material (the default one for an index outside the set), the texture and the program.
	    No run table: one run of the whole sequence, with no material state. No visible block: no draw call, no bind.
	    A run with one visible range: glDrawArrays or glDrawElements; with more: glMultiDrawArrays or glMultiDrawElements.
	    Leaves both buffer bindings at 0.
	    The draw statistics go to context.drawStats (null: nothing is counted).
	**/
	void drawSequence(QOpenGLFunctions_2_1* glFunc, const CC_DRAW_CONTEXT& context, const CachedDraw& draw, ccMeshMaterialState& state);

	//! Reasons why prepareCachedDraw refuses a draw whose buffers are ready (they show a defect of the caches)
	enum class CachedDrawRefusal
	{
		ShortExpandedBuffer,
		ShortIndexedBuffer,
		RunTableMismatch
	};

	//! Logs a warning for a refused cached draw, once per mesh and per reason
	void warnCachedDrawRefused(CachedDrawRefusal refusal);

	//! Logs a warning for each table that a draw dropped (DisplayFlags::droppedShortTables), once per mesh and per table
	void warnShortTablesDropped(unsigned droppedShortTables);

	//! The tables that warnShortTablesDropped already named (ShortTable bits)
	unsigned m_warnedShortTables = 0;

	//! Index buffers of this mesh (null until the first call of indexCache)
	std::unique_ptr<ccMeshIndexCache> m_indexCache;

	//! The draw calls of the visible blocks of the last cached draw (null until the first one), kept for the next frames:
	//! a frame reuses its storage (#19, no allocation per frame)
	std::unique_ptr<ccMeshBufferFill::RunCuts> m_drawCuts;

	//! Memory of the warnings of warnCachedDrawRefused (null until the first warning)
	std::unique_ptr<ccGLCacheFailureState> m_cachedDrawWarnings;

	//! Whether the mesh has a unique material (i.e. all triangles share the same material)
	std::optional<bool> m_hasUniqueMaterial;

	//! Path of the last drawMeOnly that reached a draw call
	DrawPath m_lastDrawPath = DrawPath::None;
};
