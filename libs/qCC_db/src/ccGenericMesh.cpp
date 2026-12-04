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

#include "../include/ccGenericMesh.h"

// Local
#include "../include/ccBlockBoxes.h"
#include "../include/ccChunk.h"
#include "../include/ccColorScalesManager.h"
#include "../include/ccGLDrawStats.h"
#include "../include/ccGLMemoryResidency.h"
#include "../include/ccGLObjectPriority.h"
#include "../include/ccGLSLHelper.h"
#include "../include/ccGenericGLDisplay.h"
#include "../include/ccGenericPointCloud.h"
#include "../include/ccHObjectCaster.h"
#include "../include/ccMesh.h"
#include "../include/ccMeshGLCache.h"
#include "../include/ccPointCloud.h"
#include "../include/ccScalarField.h"
#include "../include/ccSubMesh.h"

// CCCoreLib
#include <GenericProgressCallback.h>
#include <GenericTriangle.h>
#include <MeshSamplingTools.h>
#include <PointCloud.h>
#include <ReferenceCloud.h>

// Qt
#include <QOpenGLShader>
#include <QPainter>

// System
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <optional>

#if defined(_OPENMP)
// OpenMP
#include <omp.h>
#endif

ccGenericMesh::ccGenericMesh(QString name /*=QString()*/, unsigned uniqueID /*=ccUniqueIDGenerator::InvalidUniqueID*/)
    : GenericIndexedMesh()
    , ccShiftedObject(name, uniqueID)
    , m_triNormsShown(false)
    , m_materialsShown(false)
    , m_showWired(false)
    , m_stippling(false)
    , m_forceSunLightOn(false)
    , m_hasUniqueMaterial{}
{
	setVisible(true);
	lockVisibility(false);
}

// defined here: the type of the index cache is complete
ccGenericMesh::~ccGenericMesh() = default;

void ccGenericMesh::showNormals(bool state)
{
	showTriNorms(state);
	ccHObject::showNormals(state);
}

// stipple mask (for semi-transparent display of meshes)
static const GLubyte s_byte0               = 1 | 4 | 16 | 64;
static const GLubyte s_byte1               = 2 | 8 | 32 | 128;
static const GLubyte s_stippleMask[4 * 32] = {s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1, s_byte0, s_byte0, s_byte0, s_byte0, s_byte1, s_byte1, s_byte1, s_byte1};

void ccGenericMesh::EnableGLStippleMask(QOpenGLContext* context, bool state)
{
	// get the set of OpenGL functions (version 2.1)
	auto* glFunc = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_1>(context);
	if (glFunc == nullptr)
	{
		assert(false);
		return;
	}

	if (state)
	{
		glFunc->glPolygonStipple(s_stippleMask);
		glFunc->glEnable(GL_POLYGON_STIPPLE);
	}
	else
	{
		glFunc->glDisable(GL_POLYGON_STIPPLE);
	}
}

void ccGenericMesh::handleColorRamp(CC_DRAW_CONTEXT& context)
{
	if (MACRO_Draw2D(context))
	{
		if (MACRO_Foreground(context) && !context.sfColorScaleToDisplay)
		{
			if (sfShown())
			{
				ccGenericPointCloud* vertices = getAssociatedCloud();
				if (!vertices || !vertices->isA(CC_TYPES::POINT_CLOUD))
					return;

				ccPointCloud* cloud = static_cast<ccPointCloud*>(vertices);

				// we just need to 'display' the current SF scale if the vertices cloud is hidden
				//(otherwise, it will be taken in charge by the cloud itself)
				if (!cloud->sfColorScaleShown() || (cloud->sfShown() && cloud->isEnabled() && cloud->isVisible()))
					return;

				// we must also check that the parent is not a mesh itself with the same vertices! (in
				// which case it will also take that in charge)
				ccHObject* parent = getParent();
				if (parent && parent->isKindOf(CC_TYPES::MESH) && (ccHObjectCaster::ToGenericMesh(parent)->getAssociatedCloud() == vertices))
					return;

				cloud->addColorRampInfo(context);
				// cloud->drawScale(context);
			}
		}
	}
}

CCVector3* ccGenericMesh::GetVertexBuffer()
{
	static CCVector3 s_xyzBuffer[ccChunk::SIZE * 3];
	return s_xyzBuffer;
}

CCVector3* ccGenericMesh::GetNormalsBuffer()
{
	static CCVector3 s_normBuffer[ccChunk::SIZE * 3];
	return s_normBuffer;
}

ColorCompType* ccGenericMesh::GetColorsBuffer()
{
	static ColorCompType s_rgbBuffer[ccChunk::SIZE * 3 * 4];
	return s_rgbBuffer;
}

float* ccGenericMesh::GetTexCoordsBuffer()
{
	static float s_texCoordsBuffer[ccChunk::SIZE * 3 * 2];
	return s_texCoordsBuffer;
}

unsigned* ccGenericMesh::GetWireVertexIndexes()
{
	static unsigned s_vertWireIndexes[ccChunk::SIZE * 6];
	static bool     s_vertIndexesInitialized = false;
	// on first call, we init the array
	if (!s_vertIndexesInitialized)
	{
		unsigned* _vertWireIndexes = s_vertWireIndexes;
		for (unsigned i = 0; i < ccChunk::SIZE * 3; ++i)
		{
			*_vertWireIndexes++ = i;
			*_vertWireIndexes++ = (((i + 1) % 3) == 0 ? i - 2 : i + 1);
		}
		s_vertIndexesInitialized = true;
	}

	return s_vertWireIndexes;
}

void ccGenericMesh::resetHasUniqueMaterial()
{
	m_hasUniqueMaterial.reset();
}

bool ccGenericMesh::hasUniqueMaterial()
{
	if (m_hasUniqueMaterial.has_value())
	{
		return m_hasUniqueMaterial.value();
	}

	if (size() == 0 || !hasMaterials())
	{
		return false;
	}

	int firstIndex = getTriangleMtlIndex(0);
	if (firstIndex < 0)
	{
		m_hasUniqueMaterial = false;
		return false;
	}

	for (unsigned i = 1; i < size(); ++i)
	{
		if (getTriangleMtlIndex(i) != firstIndex)
		{
			m_hasUniqueMaterial = false;
			return false;
		}
	}

	m_hasUniqueMaterial = true;
	return true;
}

// Global OpenGL resources
static QOpenGLBuffer s_vboVertex;
static QOpenGLBuffer s_vboNormals;
static QOpenGLBuffer s_vboColor;
static QOpenGLBuffer s_vboTexCoords;

void ccGenericMesh::ReleaseOpenGLRessources()
{
	if (!QOpenGLContext::currentContext())
	{
		ccLog::Warning("[ccGenericMesh::ReleaseOpenGLRessources] No valid OpenGL context");
		return;
	}

	ccGLSL::ReleaseOpenGLRessources();

	auto releaseVBO = [](QOpenGLBuffer& vbo)
	{
		if (vbo.isCreated())
		{
			vbo.destroy();
		}
	};

	releaseVBO(s_vboVertex);
	releaseVBO(s_vboNormals);
	releaseVBO(s_vboColor);
	releaseVBO(s_vboTexCoords);
}

// Failed marks of the shader display (each one sends the later draws to the glBegin path)
// - the normal acceleration texture (for fast normals display) could not be created
static bool s_normalLUTTextureFailed = false;
// - a global VBO could not be created
static bool s_globalVBOCreationFailed = false;

bool ccGenericMesh::DecimationOnMoveAllowed(const CC_DRAW_CONTEXT& context)
{
	return context.decimateMeshOnMove && MACRO_LODActivated(context);
}

bool ccGenericMesh::lodWanted(const CC_DRAW_CONTEXT& context) const
{
	return (size() > context.minLODTriangleCount && DecimationOnMoveAllowed(context));
}

ccGenericMesh::DisplayFlags ccGenericMesh::evaluateDisplayFlags(const CC_DRAW_CONTEXT& context, ccPointCloud& vertices, bool lodEnabled)
{
	DisplayFlags flags;

	// get default display parameters (we'll refine them later)
	glDrawParams& glParams = flags.glParams;
	getDrawingParameters(glParams);

	// a per-vertex table with less entries than the vertices is dropped: the mesh draws as if it were hidden (#209, #216;
	// as ccPointCloud::getDrawingParameters). The draw paths read only the tables that the flags show: none reads it.
	// An overridden color reads no table (the temporary color replaces the colors). The normals: below
	const unsigned vertexCount = vertices.size();
	if (!isColorOverridden())
	{
		if (glParams.showSF)
		{
			const ccScalarField::Shared sf = vertices.getCurrentDisplayedScalarField();
			if (sf && sf->currentSize() < vertexCount)
			{
				glParams.showSF = false;
				flags.droppedShortTables |= static_cast<unsigned>(ShortTable::ScalarField);
				// as if the SF were hidden: the colors are shown if they are on
				glParams.showColors = hasColors() && colorsShown();
			}
		}
		if (glParams.showColors && (!vertices.rgbaColors() || vertices.rgbaColors()->currentSize() < vertexCount))
		{
			glParams.showColors = false;
			flags.droppedShortTables |= static_cast<unsigned>(ShortTable::Colors);
		}
	}

	// L.O.D.
	const size_t triNum = size();
	assert(!lodEnabled || context.minLODTriangleCount > 0); // the step below divides by it
	flags.lodEnabled = lodEnabled;
	flags.decimStep  = (lodEnabled ? static_cast<unsigned>(ceil(static_cast<double>(triNum * 3) / context.minLODTriangleCount)) : 1);

	// wireframe ? (not compatible with LOD)
	flags.showWired = !lodEnabled && isShownAsWire();

	// vertices visibility: a table with one entry per vertex hides the triangles of its hidden vertices
	flags.filterHiddenVertices = (std::as_const(vertices).getTheVisibilityArray().size() >= vertices.size()); // const: a read must not touch the stamp

	// other dispaly parameters
	flags.applyMaterials     = false;
	flags.uniqueMaterial     = false;
	flags.showOverridenColor = false;
	flags.lightIsEnabled     = false;
	// the per-triangle data: read once, for the buffer layout and for showTextures and showTriNormals (#213)
	flags.perTriangle = perTriangleShown();

	// in the case we need to display scalar field colors (this can also impact the entity picking mode)
	flags.sfMayHaveHiddenValues = false;

	if (glParams.showSF)
	{
		flags.displayedSF = vertices.getCurrentDisplayedScalarField();
		if (flags.displayedSF)
		{
			flags.sfMayHaveHiddenValues = flags.displayedSF->mayHaveHiddenValues();
			flags.colorScale            = flags.displayedSF->getColorScale();

			// get default color ramp if vertices have no scale associated?!
			if (!flags.colorScale)
			{
				assert(false);
				flags.colorScale = ccColorScalesManager::GetUniqueInstance()->getDefaultScale(ccColorScalesManager::BGYR);
			}
		}
		else
		{
			glParams.showSF = false;
		}
	}

	// color-based entity picking
	flags.entityPickingMode = MACRO_EntityPicking(context);

	// the Moving sequence of a cached draw (#118): a moving frame only (R3), never in entity picking (R5), and
	// "Decimate meshes on move" and the L.O.D. of the window gate it, as they gate the per-frame path (#200: one rule,
	// DecimationOnMoveAllowed). The limit is the setting "When moved, decimate meshes over": the moving frame draws
	// at most that number of triangles (#198, owner 2026-12-04: "A, remove the factors")
	flags.movingLimit = (context.cameraMoving && DecimationOnMoveAllowed(context) && !flags.entityPickingMode)
	                        ? ccGLMovingLimit::Of(context.minLODTriangleCount)
	                        : ccGLMovingLimit::None();

	if (flags.entityPickingMode)
	{
		// minimal display for picking mode!
		glParams.showNorms  = false;
		glParams.showColors = false;
		if (!flags.sfMayHaveHiddenValues)
		{
			glParams.showSF = false; // we keep it only if point with 'NaN' SF values are hidden)
		}
		flags.applyMaterials = false;
		flags.lightIsEnabled = false;
	}
	else
	{
		// per-triangle or per-vertex normals?
		bool showVertexNormals = (vertices.hasNormals() && m_normalsDisplayed);
		// a short normals table is dropped (see above); the per-triangle normals do not read it
		if (showVertexNormals && !flags.showTriNormals() && vertices.normals()->currentSize() < vertexCount)
		{
			showVertexNormals = false;
			flags.droppedShortTables |= static_cast<unsigned>(ShortTable::Normals);
		}
		// fix 'showNorms'
		glParams.showNorms = flags.showTriNormals() || showVertexNormals;

		// materials & textures
		flags.applyMaterials = (hasMaterials() && materialsShown());
		flags.uniqueMaterial = (flags.applyMaterials && hasUniqueMaterial());

		// whether to enable light or not
		flags.lightIsEnabled = m_forceSunLightOn || MACRO_LightIsEnabled(context);

		// if there's no light, no use showing normals, and vice versa
		if (!flags.lightIsEnabled)
		{
			glParams.showNorms = false;
		}
		else if (!glParams.showNorms)
		{
			flags.lightIsEnabled = false;
		}

		// color override: the temporary color replaces the colors (a displayed SF comes first)
		if (!glParams.showSF && glParams.showColors && isColorOverridden())
		{
			glParams.showColors      = false;
			flags.showOverridenColor = true;
		}
	}

	// hidden SF values (read after the picking block, which keeps 'showSF' in this case)
	flags.filterHiddenSF = (glParams.showSF && flags.sfMayHaveHiddenValues);

	// the filters (hidden SF values, hidden vertices) do not refuse the cache: its kept kinds hide the same triangles (#7).
	// Several materials do not refuse it either: its run table changes the material at each run (#9)
	flags.cacheRefused = (glParams.showNorms && s_normalLUTTextureFailed)
	                     || s_globalVBOCreationFailed
	                     || MACRO_NoShader(context);

	// "Use VBOs" off (the user setting, or the automatic switch-off) closes the cache for a reason of its own (#206, owner
	// ruling of 2026-12-01): the draw keeps the per-frame shader path; the immediate mode comes when that path fails (above)
	flags.useVBOsOff = !context.useVBOs;

	return flags;
}

// Whether meshes draw from their per-mesh GPU caches
static bool s_glCacheEnabled = true;

void ccGenericMesh::SetGLCacheEnabled(bool state)
{
	s_glCacheEnabled = state;
}

bool ccGenericMesh::IsGLCacheEnabled()
{
	return s_glCacheEnabled;
}

// Whether the cached draws skip the blocks outside the view (#19)
static bool s_meshBlockCullingEnabled = true;

void ccGenericMesh::SetBlockCullingEnabled(bool state)
{
	s_meshBlockCullingEnabled = state;
}

bool ccGenericMesh::IsBlockCullingEnabled()
{
	return s_meshBlockCullingEnabled;
}

ccMeshVertexCache* ccGenericMesh::vertexCacheForDraw()
{
	return nullptr;
}

ccMeshIndexCache& ccGenericMesh::indexCache()
{
	if (!m_indexCache)
	{
		m_indexCache = std::make_unique<ccMeshIndexCache>(*this);
	}
	return *m_indexCache;
}

void ccGenericMesh::releaseGLCache()
{
	if (m_indexCache)
	{
		m_indexCache->releaseAll();
	}
}

void ccGenericMesh::setDisplay(ccGenericGLDisplay* win)
{
	if (m_currentDisplay && win != m_currentDisplay)
	{
		// the buffers belong to the GL context of the display that the mesh leaves
		releaseGLCache();
	}

	ccShiftedObject::setDisplay(win);
}

void ccGenericMesh::removeFromDisplay(const ccGenericGLDisplay* win)
{
	if (win == m_currentDisplay)
	{
		releaseGLCache();
	}

	ccShiftedObject::removeFromDisplay(win);
}

ccMeshBufferFill::Layout ccGenericMesh::PerTriangleShown::layout() const
{
	return (triNormals || textures) ? ccMeshBufferFill::Layout::Expanded : ccMeshBufferFill::Layout::Indexed;
}

ccGenericMesh::PerTriangleShown ccGenericMesh::perTriangleShown() const
{
	PerTriangleShown shown;
	shown.triNormals = (hasTriNormals() && triNormsShown());
	shown.textures   = (hasTextures() && materialsShown());
	return shown;
}

ccMeshBufferFill::Layout ccGenericMesh::cacheLayout() const
{
	return perTriangleShown().layout();
}

//! Attributes of the GLSL program that draws a mesh with the given flags
/** The cached draw binds one vertex array per attribute of this set, and no other.
 **/
static int DisplayProgramAttributes(const ccGenericMesh::DisplayFlags& flags)
{
	int attributes = ccGLSL::ATTR_POS_FLAG;
	if (flags.glParams.showNorms)
	{
		attributes |= ccGLSL::ATTR_NOR_FLAG;
	}
	// in entity picking a shown SF only filters the triangles (the picking color is glColor)
	if (!flags.entityPickingMode && (flags.glParams.showColors || flags.glParams.showSF))
	{
		attributes |= ccGLSL::ATTR_COL_FLAG;
	}
	if (flags.showTextures())
	{
		// the cached draw also uses the program without this attribute, for its runs with no texture
		attributes |= ccGLSL::ATTR_TEX_FLAG;
	}
	return attributes;
}

//! Binds a display program and sets its uniforms: the texture on unit 0 (a program with the texture attribute),
//! the light and the normal LUT on unit 1 (when 'lutTex' is not null). The one place that sets them.
/** The bind (glUseProgram) is made at each draw: the draw releases its program at its end, so the draws that follow
    (bounding boxes, labels, other entities) never draw with it (#59: a skip that changes a pixel is not done).
    The uniforms cost no GL call when the program already holds their values: a program keeps them while it is not
    bound (ccGLProgramUniforms, through the ccGLSL setters).
**/
static void UseDisplayProgram(QOpenGLFunctions_2_1* glFunc, QOpenGLShaderProgram& prog, bool textured, QOpenGLTexture* lutTex)
{
	// a failed bind writes no uniform (the table records only the values that the program holds)
	std::optional<ccGLProgramUniforms::Bound> bound = ccGLProgramUniforms::Bind(glFunc, prog);
	if (!bound)
	{
		return;
	}
	if (textured)
	{
		ccGLSL::SetTextureUniforms(*bound, 0);
	}
	if (lutTex)
	{
		ccGLSL::SetLightUniforms(*bound);
		ccGLSL::SetLUTTextureUniforms(*bound, lutTex, 1);
	}
}

struct ccGenericMesh::CachedDraw
{
	//! GLSL program of the draw (not bound by prepareCachedDraw)
	QSharedPointer<QOpenGLShaderProgram> prog;
	//! Normal acceleration texture (null when no normal is shown)
	QSharedPointer<QOpenGLTexture> lutTex;
	//! Whether 'prog' is the result of a lookup of this frame (also a failed one), for 'progAttributes'
	/** A draw that leaves the cached path takes the result: a failed build is tried once per frame.
	 **/
	bool progLookedUp = false;
	//! Attributes of the lookup of 'prog'
	int progAttributes = 0;
	//! Whether 'lutTex' is the result of a lookup of this frame (also a failed one)
	bool lutTexLookedUp = false;

	//! One vertex attribute array and its buffer
	struct Attribute
	{
		ccGLBufferSlot* slot       = nullptr;
		GLuint          location   = 0;
		GLint           components = 0;
		GLenum          type       = GL_FLOAT;
		GLboolean       normalized = GL_FALSE;
	};
	//! Position, color, normal, texture coordinate (the first 'attributeCount' entries are used)
	std::array<Attribute, 4> attributes{};
	unsigned                 attributeCount = 0;

	//! Index buffer (null: the draw is glDrawArrays)
	ccGLBufferSlot* indexes = nullptr;
	//! GL_TRIANGLES or GL_LINES
	GLenum primitive = GL_TRIANGLES;
	//! Number of indexes (glDrawElements) or of vertices (glDrawArrays) of the whole sequence
	GLsizei count = 0;

	//! The program without the texture attribute, for the runs with no texture (null when 'prog' has no texture attribute)
	QSharedPointer<QOpenGLShaderProgram> progNoTexture;
	//! The triangle sequence of the draw (the triangles of the index buffer, or of the expanded set)
	ccMeshSequence sequence = ccMeshSequence::Full;
	//! The material runs of the sequence (ccMeshIndexCache::runs): valid until the next 'runs' or release of the index cache
	/** Null when no material is shown (also in entity picking): one run of the whole sequence, with no material state. **/
	const std::vector<ccMeshBufferFill::Run>* runs = nullptr;
	//! The blocks of the sequence that the draw sends (#19): one source for the draw calls and for the block counts
	ccBlockBoxes::Selection blocks = ccBlockBoxes::Selection::All(0);

	//! The draw calls of 'blocks' (the ranges of its drawn blocks): the mesh's own, set by prepareCachedDraw from 'blocks'
	/** Null when the draw has none (prepareCachedDraw returned false). **/
	ccMeshBufferFill::RunCuts* cuts = nullptr;
};

//! Index entries per triangle of a cached draw: 6 for a wire (3 edges), 3 for triangles (also the vertices of glDrawArrays)
static unsigned EntriesPerTriangle(GLenum primitive)
{
	return primitive == GL_LINES ? 6u : 3u;
}

//! The blocks of ccMeshBlockTriangles triangles of a cached draw that its view may show (#19)
/** One source for the draw and for its counts. Every block is drawn when culling is off (ccGenericMesh::SetBlockCullingEnabled),
    when no view test exists (no viewport, or a line width that is not finite), and when the index cache gives no box table
    (null: a box key that is not settled, as with points that change at each frame; an allocation failure, a failed index
    check, a sequence too large for the draw ranges): null never means "draw nothing".
    The view test reads the matrices that GL holds now (they include the GL transformation of the entity, and the picking view
    in picking mode) and the viewport. Margin: ccBlockBoxes::TriangleMarginPixels for triangles,
    ccBlockBoxes::WireMarginPixels of GL_LINE_WIDTH for a wire.
**/
static ccBlockBoxes::Selection SelectMeshBlocks(QOpenGLFunctions_2_1*       glFunc,
                                                ccMeshIndexCache&           indexes,
                                                ccMeshSequence              sequence,
                                                const ccMeshSequenceInputs& inputs,
                                                GLenum                      primitive,
                                                std::size_t                 blockCount)
{
	if (blockCount == 0 || !ccGenericMesh::IsBlockCullingEnabled())
	{
		return ccBlockBoxes::Selection::All(blockCount);
	}
	std::optional<double> margin = ccBlockBoxes::TriangleMarginPixels;
	if (primitive == GL_LINES)
	{
		GLfloat lineWidth = 1.0f;
		glFunc->glGetFloatv(GL_LINE_WIDTH, &lineWidth);
		margin = ccBlockBoxes::WireMarginPixels(lineWidth);
	}
	const std::optional<ccBlockBoxes::ViewTest> test = margin ? ccBlockBoxes::ViewTest::FromGLForPixels(glFunc, *margin) : std::nullopt;
	if (!test)
	{
		return ccBlockBoxes::Selection::All(blockCount);
	}
	const std::vector<ccBlockBoxes::Box>* boxes = indexes.blockBoxes(sequence, inputs);
	if (!boxes)
	{
		return ccBlockBoxes::Selection::All(blockCount);
	}
	return ccBlockBoxes::Selection::InView(*boxes, blockCount, *test);
}

//! Whether the GPU memory family of a ccMesh is selected: the mesh, or one of its sub-meshes (its children)
/** The same value whatever mesh of the family draws (#112: the draw order never decides). **/
static bool FamilySelected(const ccMesh& mesh)
{
	if (mesh.isSelected())
	{
		return true;
	}
	for (unsigned i = 0; i < mesh.getChildrenNumber(); ++i)
	{
		const ccHObject* child = mesh.getChild(i);
		if (child && child->isA(CC_TYPES::SUB_MESH) && static_cast<const ccSubMesh*>(child)->getAssociatedMesh() == &mesh && child->isSelected())
		{
			return true;
		}
	}
	return false;
}

bool ccGenericMesh::prepareCachedDraw(QOpenGLFunctions_2_1* glFunc, const DisplayFlags& flags, CachedDraw& draw)
{
	using Kind = ccMeshBufferKind;

	// step 2 of the frame order: is this mesh a candidate? (hidden SF values and hidden vertices are filtered by the kept index kind)
	// A draw with a closed cache (flags.cacheClosed) still marks the family drawn and gives back its buffers, below
	if (!s_glCacheEnabled)
	{
		return false;
	}

	// a sub-mesh draws from the vertex cache of its parent, with its own index cache
	// (a sub-mesh always has a parent, #213: 'parentMesh' is null only for a mesh that is not a sub-mesh)
	ccSubMesh* const subMesh    = dynamic_cast<ccSubMesh*>(this);
	ccMesh* const    parentMesh = subMesh ? subMesh->getAssociatedMesh() : nullptr;

	ccMeshVertexCache* vertexCache = nullptr;
	ccMeshIndexCache*  indexes     = nullptr;
	// the index cache of the mesh that owns the vertex cache: it knows the largest vertex number of all its triangles
	ccMeshIndexCache* ownerIndexes = nullptr;
	try
	{
		vertexCache = vertexCacheForDraw();
		if (!vertexCache)
		{
			return false;
		}
		indexes      = &indexCache();
		ownerIndexes = parentMesh ? &parentMesh->indexCache() : indexes;
	}
	catch (const std::bad_alloc&)
	{
		// no memory for a cache object: the mesh still draws on the per-frame path
		return false;
	}

	// the GPU memory budget (#112): a ccMesh and its sub-meshes are one object (owner ruling "Part of parent").
	// Every cache of the family uses the unique ID and the rank of the ccMesh; the IDs follow the mesh (setUniqueID)
	// before the rank reads them. The draw first (rank and selected flag), then an eviction request is served here.
	ccMesh* const familyMesh = parentMesh ? parentMesh : dynamic_cast<ccMesh*>(this);
	if (!familyMesh)
	{
		// only a ccMesh and a sub-mesh have a vertex cache
		assert(false);
		return false;
	}
	const std::uint64_t familyId = familyMesh->getUniqueID();
	vertexCache->setOwnerId(familyId);
	indexes->setOwnerId(familyId);
	ccGLMemoryResidency& residency      = ccGLProcessMemoryResidency();
	const std::int64_t   familyRank     = ccGLRankOf(*familyMesh, residency);
	const bool           familySelected = FamilySelected(*familyMesh);
	vertexCache->markDrawn(familyRank, familySelected);
	indexes->markDrawn(familyRank, familySelected);
	if (flags.cacheClosed())
	{
		// the draw from RAM (no shader, a failed normal LUT or VBO, "Use VBOs" off...; the glBegin path when a filter is on, B3): no GPU buffer of
		// the family is used, so none is held (all or none); the family builds again when it returns to the cached path
		vertexCache->releaseFamilyForSlowPath(*indexes, getUniqueID(), residency.frame());
		return false;
	}
	assert(!flags.lodEnabled && flags.decimStep == 1);
	// all or none: the family gives back every buffer; no rebuild in the frame of an eviction
	const bool vertexEvicted = vertexCache->evictIfRequested();
	const bool indexEvicted  = indexes->evictIfRequested();
	if (vertexEvicted || indexEvicted)
	{
		// the other caches of the family (the index caches of the other meshes of the family) go now too
		residency.evictOwnerNow(familyId);
		return false;
	}
	// a family that the budget refused builds nothing until its bytes can fit
	if (vertexCache->budgetMarkHolds())
	{
		return false;
	}

	// the mark of the parent's index cache is not read: it sends only the parent to the per-frame path
	if (vertexCache->failed() || indexes->failed())
	{
		return false;
	}

	// step 3: the program and the normal acceleration texture (not bound here).
	// When one is missing, the caller takes today's path choice: it logs and keeps the failure.
	draw.progAttributes = DisplayProgramAttributes(flags);
	draw.prog           = ccGLSL::BuildDisplayProgram(glFunc, draw.progAttributes);
	draw.progLookedUp   = true;
	if (!draw.prog)
	{
		return false;
	}
	if (draw.progAttributes & ccGLSL::ATTR_TEX_FLAG)
	{
		// the runs with no texture: the same attributes without the texture (the arrays bound for both are those of 'prog')
		draw.progNoTexture = ccGLSL::BuildDisplayProgram(glFunc, draw.progAttributes & ~ccGLSL::ATTR_TEX_FLAG);
		if (!draw.progNoTexture)
		{
			return false;
		}
	}
	const glDrawParams& glParams = flags.glParams;
	if (glParams.showNorms)
	{
		draw.lutTex         = ccGLSL::GetNormalLUTTexture(glFunc);
		draw.lutTexLookedUp = true;
		if (draw.lutTex.isNull())
		{
			return false;
		}
	}

	// step 4: the buffers of this draw, from the layout and the flags
	// the layout of the flags: the per-triangle normals and the textures are shown only with the Expanded layout (#213)
	const bool expanded = (flags.cacheLayout() == ccMeshBufferFill::Layout::Expanded);

	struct Wanted
	{
		Kind      kind;
		GLuint    location;
		GLint     components;
		GLenum    type;
		GLboolean normalized;
	};
	std::array<Wanted, 4> wanted{};
	unsigned              wantedCount = 0;

	// one vertex array per attribute of the program: the program and the arrays cannot disagree
	const int attributes  = draw.progAttributes;
	wanted[wantedCount++] = Wanted{expanded ? Kind::ExpPosition : Kind::IdxPosition, ccGLSL::ATTR_POS_ARRAY, 3, GL_FLOAT, GL_FALSE};
	if ((attributes & ccGLSL::ATTR_COL_FLAG) && glParams.showSF)
	{
		// RGB: the fourth component (alpha) is 1
		wanted[wantedCount++] = Wanted{expanded ? Kind::ExpSFColor : Kind::IdxSFColor, ccGLSL::ATTR_COL_ARRAY, 3, GL_UNSIGNED_BYTE, GL_TRUE};
	}
	else if (attributes & ccGLSL::ATTR_COL_FLAG)
	{
		assert(glParams.showColors);
		wanted[wantedCount++] = Wanted{expanded ? Kind::ExpRGBA : Kind::IdxRGBA, ccGLSL::ATTR_COL_ARRAY, 4, GL_UNSIGNED_BYTE, GL_TRUE};
	}
	if (attributes & ccGLSL::ATTR_NOR_FLAG)
	{
		// one float per entry: the index of the normal in the LUT texture
		const Kind normalKind = flags.showTriNormals() ? Kind::ExpTriNormal : (expanded ? Kind::ExpVertexNormal : Kind::IdxVertexNormal);
		wanted[wantedCount++] = Wanted{normalKind, ccGLSL::ATTR_NOR_ARRAY, 1, GL_FLOAT, GL_FALSE};
	}
	if (attributes & ccGLSL::ATTR_TEX_FLAG)
	{
		wanted[wantedCount++] = Wanted{Kind::ExpTexCoord, ccGLSL::ATTR_TEX_ARRAY, 2, GL_FLOAT, GL_FALSE};
	}

	unsigned vertexBits = 0;
	for (unsigned i = 0; i < wantedCount; ++i)
	{
		vertexBits |= ccMeshBufferBit(wanted[i].kind);
	}

	// The sequence of the draw: Full, or Kept with a filter (hidden SF values, hidden vertices: the kept kind holds the kept
	// triangles only), or Moving in a moving frame (#118: every N-th triangle of the still sequence).
	// A ccMesh draws the Full triangles of its expanded set with glDrawArrays: no index kind. A sub-mesh draws them with
	// glDrawElements: its index buffer gives the entries of its triangles in the parent's expanded set. Every other sequence
	// of a ccMesh draws its expanded set with glDrawElements too.
	const ccMeshSequenceInputs     inputs{ccMeshKeepFilters{flags.filterHiddenSF, flags.filterHiddenVertices}, flags.movingLimit};
	const ccMeshBufferFill::Layout layout      = expanded ? ccMeshBufferFill::Layout::Expanded : ccMeshBufferFill::Layout::Indexed;
	auto                           indexBitsOf = [&](ccMeshSequence sequence) -> unsigned
	{
		const bool arrays = (sequence == ccMeshSequence::Full && expanded && !flags.showWired && !subMesh);
		return arrays ? 0u : ccMeshBufferBit(ccMeshIndexKind(sequence, flags.showWired, layout));
	};
	const ccMeshSequence stillSequence = inputs.stillSequence();
	const unsigned       stillBits     = indexBitsOf(stillSequence);

	// the checks and the bytes of both caches, before any build: the index cache first (it checks the vertex numbers
	// that the vertex cache relies on); the vertex number check of the vertex cache covers every triangle of its owner
	// (for a sub-mesh: the parent)
	QString                                 warning;
	const ccMeshBufferFill::ParentMaxVertex parentMax  = ownerIndexes->parentMaxVertex();
	std::uint64_t                           indexPeak  = 0;
	std::uint64_t                           vertexPeak = 0;
	const ccMeshCachePrepare                indexCheck = indexes->peakBytes(stillBits, inputs, indexPeak, warning);
	if (!warning.isEmpty())
	{
		ccLog::Warning(warning);
	}
	if (indexCheck != ccMeshCachePrepare::Ready)
	{
		return false;
	}
	const ccMeshCachePrepare vertexCheck = vertexCache->peakBytes(vertexBits, parentMax, vertexPeak, warning);
	if (!warning.isEmpty())
	{
		ccLog::Warning(warning);
	}
	if (vertexCheck != ccMeshCachePrepare::Ready)
	{
		return false;
	}

	// one reserve for the object, before any build (Refused or Evicting: every cache of the family is released)
	const ccMeshCachePrepare reserved = vertexCache->reserveForDraw(*indexes, vertexPeak, indexPeak, warning);
	if (!warning.isEmpty())
	{
		ccLog::Warning(warning);
	}
	if (reserved != ccMeshCachePrepare::Ready)
	{
		return false;
	}

	// the Moving sequence of a moving frame (#118): N > 1 only (else the Moving list is the still sequence), and only when its
	// kinds fit the room now (B5: optional, never an eviction target; the still kinds above stay resident). Else the draw
	// sends the still sequence
	ccMeshSequence sequence  = stillSequence;
	unsigned       indexBits = stillBits;
	if (flags.movingLimit.any() && indexes->movingStep(inputs) > 1)
	{
		const unsigned movingBits = indexBitsOf(ccMeshSequence::Moving);
		if (indexes->reserveOptional(stillBits | movingBits, inputs))
		{
			sequence  = ccMeshSequence::Moving;
			indexBits = stillBits | movingBits;
		}
	}
	const unsigned drawBits = indexBitsOf(sequence);

	// the builds: each cache holds its peak, so no 'prepare' asks the budget.
	// Each 'prepare' leaves both buffer bindings at 0, also when it fails.
	// A failed build of either cache: all or none, every holder of the family gives back its bytes (the failed mark stays).
	const ccMeshCachePrepare indexResult = indexes->prepare(glFunc, indexBits, inputs, warning);
	if (!warning.isEmpty())
	{
		ccLog::Warning(warning);
	}
	if (indexResult != ccMeshCachePrepare::Ready)
	{
		vertexCache->releaseFamilyAfterBuildFailure(*indexes);
		return false;
	}
	const ccMeshCachePrepare vertexResult = vertexCache->prepare(glFunc, vertexBits, parentMax, warning);
	if (!warning.isEmpty())
	{
		ccLog::Warning(warning);
	}
	if (vertexResult != ccMeshCachePrepare::Ready)
	{
		vertexCache->releaseFamilyAfterBuildFailure(*indexes);
		return false;
	}

	// the largest index of the draw must be below the entry count of every vertex buffer
	std::size_t entryLimit = std::numeric_limits<std::size_t>::max();
	for (unsigned i = 0; i < wantedCount; ++i)
	{
		ccGLBufferSlot& slot = vertexCache->slot(wanted[i].kind);
		entryLimit           = std::min(entryLimit, slot.entryCount());
		draw.attributes[i]   = CachedDraw::Attribute{&slot, wanted[i].location, wanted[i].components, wanted[i].type, wanted[i].normalized};
	}
	draw.attributeCount = wantedCount;

	const std::size_t expandedCount = 3 * static_cast<std::size_t>(size());
	if (expanded && subMesh)
	{
		// the draw reads entries up to 3 * g + 2, where g is the largest global triangle number
		unsigned maxTriangle = 0;
		if (!indexes->maxGlobalTriangle(maxTriangle) || 3 * static_cast<std::size_t>(maxTriangle) + 2 >= entryLimit)
		{
			assert(false);
			warnCachedDrawRefused(CachedDrawRefusal::ShortExpandedBuffer);
			return false;
		}
	}
	else if (expanded)
	{
		// the draw reads the entries 0 to 3 * size() - 1
		if (expandedCount > entryLimit)
		{
			assert(false);
			warnCachedDrawRefused(CachedDrawRefusal::ShortExpandedBuffer);
			return false;
		}
	}
	else
	{
		unsigned maxVertex = 0;
		if (!indexes->maxVertexIndex(maxVertex) || maxVertex >= entryLimit)
		{
			assert(false);
			warnCachedDrawRefused(CachedDrawRefusal::ShortIndexedBuffer);
			return false;
		}
	}

	if (drawBits != 0)
	{
		draw.indexes   = &indexes->slot(ccMeshIndexKind(sequence, flags.showWired, layout));
		draw.primitive = flags.showWired ? GL_LINES : GL_TRIANGLES;
		// an entry count is never above ccGLBufferSlot::MaxEntryCount
		draw.count = static_cast<GLsizei>(draw.indexes->entryCount());
	}
	else
	{
		draw.indexes   = nullptr;
		draw.primitive = GL_TRIANGLES;
		draw.count     = static_cast<GLsizei>(expandedCount);
	}

	// the sequence, its material runs and its ranges (#9)
	draw.sequence                       = sequence;
	const std::size_t sequenceTriangles = static_cast<std::size_t>(draw.count) / EntriesPerTriangle(draw.primitive);
	draw.runs                           = nullptr;
	if (flags.applyMaterials || flags.showTextures())
	{
		// the same list as the buffers of the sequence (kept, Moving): 'prepare' made it fresh for these inputs
		draw.runs = indexes->runs(draw.sequence, inputs);
		if (!draw.runs)
		{
			// no memory for the run table: the mesh draws from RAM in this frame
			return false;
		}
		const std::size_t runEnd = draw.runs->empty() ? 0 : static_cast<std::size_t>(draw.runs->back().first) + draw.runs->back().count;
		if (runEnd != sequenceTriangles)
		{
			assert(false);
			warnCachedDrawRefused(CachedDrawRefusal::RunTableMismatch);
			return false;
		}
	}
	// the blocks that the view may show (#19), and their calls. After the residency calls above: a mesh out of view
	// is still drawn for the budget (B-2), it only sends no triangle
	const std::size_t blockCount = (sequenceTriangles + ccMeshBlockTriangles - 1) / ccMeshBlockTriangles;
	draw.blocks                  = SelectMeshBlocks(glFunc, *indexes, draw.sequence, inputs, draw.primitive, blockCount);
	try
	{
		// the storage of the last frame is reused: no allocation once it has held as many ranges
		if (!m_drawCuts)
		{
			m_drawCuts = std::make_unique<ccMeshBufferFill::RunCuts>();
		}
		m_drawCuts->set(draw.blocks, ccMeshBlockTriangles, sequenceTriangles, EntriesPerTriangle(draw.primitive));
		draw.cuts = m_drawCuts.get();
	}
	catch (const std::bad_alloc&)
	{
		// no memory for the calls: the mesh draws from RAM in this frame
		return false;
	}

	// step 5: the mesh is on the cached path for this frame (a slow member of the family then keeps the family's buffers)
	vertexCache->noteCachedDraw(getUniqueID(), residency.frame());
	return true;
}

void ccGenericMesh::warnCachedDrawRefused(CachedDrawRefusal refusal)
{
	const char* reason = "unknown";
	switch (refusal)
	{
	case CachedDrawRefusal::ShortExpandedBuffer:
		reason = "a GPU buffer has less entries than the triangles need";
		break;
	case CachedDrawRefusal::ShortIndexedBuffer:
		reason = "a GPU buffer has less entries than the largest vertex number of the triangles";
		break;
	case CachedDrawRefusal::RunTableMismatch:
		reason = "the material runs do not cover the triangles of the draw";
		break;
	}

	try
	{
		if (!m_cachedDrawWarnings)
		{
			m_cachedDrawWarnings = std::make_unique<ccGLCacheFailureState>();
		}
		// constant values: once per mesh and per reason
		if (!m_cachedDrawWarnings->warningIsDue(static_cast<int>(refusal), ccGLCacheFailureState::Values{}))
		{
			return;
		}
	}
	catch (const std::bad_alloc&)
	{
		// not remembered: the warning comes again
	}

	ccLog::Warning(QString("[Mesh GPU cache] Mesh '%1' is drawn without GPU cache: %2").arg(getName(), reason));
}

void ccGenericMesh::warnShortTablesDropped(unsigned droppedShortTables)
{
	static const std::array<std::pair<ShortTable, const char*>, 3> Names{{{ShortTable::ScalarField, "scalar field"},
	                                                                       {ShortTable::Colors, "colors"},
	                                                                       {ShortTable::Normals, "normals"}}};
	for (const auto& [table, name] : Names)
	{
		const unsigned bit = static_cast<unsigned>(table);
		if ((droppedShortTables & bit) == 0 || (m_warnedShortTables & bit) != 0)
		{
			continue;
		}
		m_warnedShortTables |= bit;
		ccLog::Warning(QString("[Mesh] Mesh '%1' is drawn without its %2: the table has less entries than the vertices").arg(getName(), name));
	}
}

// The mesh counters of the draw statistics ('stats' null: nothing is counted).
// CountMeshDraw is the only writer of meshDrawCalls and trianglesSent: DrawMeshArrays, DrawMeshElements,
// DrawMeshMultiArrays, DrawMeshMultiElements and MeshGLBeginBlocks call it. Every GL draw call of this file goes through one of them; nothing stops a new raw
// glDraw* or glBegin call from skipping the count (TestMeshDrawStats covers the calls of today, one per path).
static void CountMeshDraw(ccGLDrawStats* stats, std::uint64_t triangles)
{
	if (stats)
	{
		stats->meshDrawCalls += 1;
		stats->trianglesSent += triangles;
	}
}

//! glDrawArrays of a mesh, counted ('triangles': the triangles whose vertices the call sends)
static void DrawMeshArrays(QOpenGLFunctions_2_1* glFunc, ccGLDrawStats* stats, GLenum mode, GLint first, GLsizei count, std::uint64_t triangles)
{
	glFunc->glDrawArrays(mode, first, count);
	CountMeshDraw(stats, triangles);
}

//! glDrawElements of a mesh (32-bit indexes), counted ('triangles': the triangles whose vertices the call sends)
static void DrawMeshElements(QOpenGLFunctions_2_1* glFunc, ccGLDrawStats* stats, GLenum mode, GLsizei count, const void* indexes, std::uint64_t triangles)
{
	glFunc->glDrawElements(mode, count, GL_UNSIGNED_INT, indexes);
	CountMeshDraw(stats, triangles);
}

//! glMultiDrawArrays of a mesh: one call ('triangles': the triangles whose vertices the call sends)
static void DrawMeshMultiArrays(QOpenGLFunctions_2_1* glFunc, ccGLDrawStats* stats, GLenum mode, const GLint* firsts, const GLsizei* counts, GLsizei rangeCount, std::uint64_t triangles)
{
	glFunc->glMultiDrawArrays(mode, firsts, counts, rangeCount);
	CountMeshDraw(stats, triangles);
}

//! glMultiDrawElements of a mesh (32-bit indexes): one call ('triangles': the triangles whose vertices the call sends)
static void DrawMeshMultiElements(QOpenGLFunctions_2_1* glFunc, ccGLDrawStats* stats, GLenum mode, const GLsizei* counts, const void* const* offsets, GLsizei rangeCount, std::uint64_t triangles)
{
	glFunc->glMultiDrawElements(mode, counts, GL_UNSIGNED_INT, offsets, rangeCount);
	CountMeshDraw(stats, triangles);
}

namespace
{
//! The glBegin/glEnd pairs of the glBegin path, counted: a pair that holds a triangle is one draw call
/** The path opens and closes its pairs through begin() and end() only, and calls triangle() once per triangle it sends.
 **/
class MeshGLBeginBlocks
{
  public:
	MeshGLBeginBlocks(QOpenGLFunctions_2_1* glFunc, ccGLDrawStats* stats, GLenum type)
	    : m_glFunc(glFunc)
	    , m_stats(stats)
	    , m_type(type)
	{
	}

	MeshGLBeginBlocks(const MeshGLBeginBlocks&)            = delete;
	MeshGLBeginBlocks& operator=(const MeshGLBeginBlocks&) = delete;

	void begin()
	{
		m_glFunc->glBegin(m_type);
		m_triangles = 0;
	}

	void triangle()
	{
		++m_triangles;
	}

	void end()
	{
		m_glFunc->glEnd();
		if (m_triangles != 0)
		{
			CountMeshDraw(m_stats, m_triangles);
		}
		m_triangles = 0;
	}

  private:
	QOpenGLFunctions_2_1* m_glFunc;
	ccGLDrawStats*        m_stats;
	GLenum                m_type;
	std::uint64_t         m_triangles = 0;
};

//! The GL state of the runs of one cached draw: the material, the texture and the program of each run (#9)
/** The state calls of the glBegin loop, run by run. With the light on, 'applyGL' takes the arguments of the cached draw of
    one material (owner ruling "Keep shader look"): a run with a texture skips the diffuse term. With the light off, a run
    with a texture applies its diffuse colour as glBegin does (R1: diffuse x texture).
    A material index below 0, or at or above the set size, applies the default material (as glBegin does for an index below 0).
    A run with a texture ID of 0 (or no texture shown) draws with GL_TEXTURE_2D off and the program without the texture attribute.
    Each run starts from the base state of the draw: a run that skips the diffuse term first sets the current color and the
    diffuse terms that the draw had before its first run. So the state of a run never depends on the run before it.
**/
class MeshRunState
{
  public:
	MeshRunState(QOpenGLFunctions_2_1*  glFunc,
	             const CC_DRAW_CONTEXT& context,
	             const ccMaterialSet*   materials,
	             bool                   showTextures,
	             bool                   lightIsEnabled,
	             bool                   colorOverridden,
	             QOpenGLShaderProgram&  prog,
	             QOpenGLShaderProgram*  progNoTexture,
	             QOpenGLTexture*        lutTex)
	    : m_glFunc(glFunc)
	    , m_context(context)
	    , m_materials(materials)
	    , m_showTextures(showTextures)
	    , m_light(lightIsEnabled)
	    , m_colorOverridden(colorOverridden)
	    , m_prog(prog)
	    , m_progNoTexture(progNoTexture)
	    , m_lutTex(lutTex)
	    , m_bound(&prog) // the caller bound it (UseDisplayProgram)
	{
		// the base state of the draw, before its first run
		m_glFunc->glGetFloatv(GL_CURRENT_COLOR, m_baseColor);
		m_glFunc->glGetMaterialfv(GL_FRONT, GL_DIFFUSE, m_baseDiffuseFront);
		m_glFunc->glGetMaterialfv(GL_BACK, GL_DIFFUSE, m_baseDiffuseBack);
		if (m_showTextures && m_materials)
		{
			try
			{
				m_textureIds.assign(m_materials->size(), Unknown);
			}
			catch (const std::bad_alloc&)
			{
				// no memory: each run asks the material for its texture ID
				m_textureIds.clear();
			}
		}
	}

	MeshRunState(const MeshRunState&)            = delete;
	MeshRunState& operator=(const MeshRunState&) = delete;

	//! The state calls of a run of the material index 'index'
	void apply(int index)
	{
		const bool        valid    = (m_materials && index >= 0 && static_cast<std::size_t>(index) < m_materials->size());
		const ccMaterial* material = valid ? m_materials->at(static_cast<std::size_t>(index)).get() : m_context.defaultMat.get();
		const GLuint      texture  = (m_showTextures && valid) ? textureId(static_cast<std::size_t>(index)) : 0;

		// the texture: the bind and unbind rules of glBegin
		if (texture != m_texture)
		{
			m_glFunc->glActiveTexture(GL_TEXTURE0);
			if (texture != 0)
			{
				m_glFunc->glEnable(GL_TEXTURE_2D);
				m_glFunc->glBindTexture(GL_TEXTURE_2D, texture);
			}
			else
			{
				m_glFunc->glBindTexture(GL_TEXTURE_2D, 0);
				m_glFunc->glDisable(GL_TEXTURE_2D);
			}
			m_texture = texture;
		}

		// the program: with the texture attribute only when a texture is bound
		QOpenGLShaderProgram* const prog = (texture != 0 || !m_progNoTexture) ? &m_prog : m_progNoTexture;
		if (prog != m_bound)
		{
			UseDisplayProgram(m_glFunc, *prog, prog == &m_prog && m_progNoTexture, m_lutTex);
			m_bound = prog;
		}

		// the material, from the base state of the draw.
		// Light on, a texture: no diffuse term (the shader look). Light off: glColor is the diffuse colour, as glBegin
		// (GL_MODULATE gives diffuse x texture; the shader gives vColor x texture): R1
		const bool skipDiffuse = (texture != 0 && m_light) || m_colorOverridden;
		if (skipDiffuse)
		{
			m_glFunc->glColor4fv(m_baseColor);
			m_glFunc->glMaterialfv(GL_FRONT, GL_DIFFUSE, m_baseDiffuseFront);
			m_glFunc->glMaterialfv(GL_BACK, GL_DIFFUSE, m_baseDiffuseBack);
		}
		if (material)
		{
			material->applyGL(m_context.qGLContext, m_light, skipDiffuse);
		}
	}

  private:
	static constexpr GLuint Unknown = std::numeric_limits<GLuint>::max();

	//! The texture ID of a material of the set (asked once per draw and per material)
	GLuint textureId(std::size_t index)
	{
		if (index >= m_textureIds.size())
		{
			return m_materials->at(index)->getTextureID();
		}
		if (m_textureIds[index] == Unknown)
		{
			m_textureIds[index] = m_materials->at(index)->getTextureID();
		}
		return m_textureIds[index];
	}

	QOpenGLFunctions_2_1*  m_glFunc;
	const CC_DRAW_CONTEXT& m_context;
	const ccMaterialSet*   m_materials;
	bool                   m_showTextures;
	bool                   m_light;
	bool                   m_colorOverridden;
	QOpenGLShaderProgram&  m_prog;
	QOpenGLShaderProgram*  m_progNoTexture;
	QOpenGLTexture*        m_lutTex;
	QOpenGLShaderProgram*  m_bound;
	//! The texture bound on unit 0 by a run (0: none, GL_TEXTURE_2D off)
	GLuint              m_texture = 0;
	GLfloat             m_baseColor[4]{};
	GLfloat             m_baseDiffuseFront[4]{};
	GLfloat             m_baseDiffuseBack[4]{};
	std::vector<GLuint> m_textureIds;
};
} // namespace

void ccGenericMesh::drawSequence(QOpenGLFunctions_2_1* glFunc, const CC_DRAW_CONTEXT& context, const DisplayFlags& flags, const CachedDraw& draw)
{
	ccGLDrawStats* const stats = context.drawStats;
	// the blocks of the sequence (#19); those sent are counted once the bind is known
	if (stats)
	{
		stats->meshBlocksTotal += draw.blocks.blockCount();
	}

	if (!draw.cuts || draw.cuts->ranges().empty())
	{
		// no visible block, or every triangle is hidden (then the index buffer has no GL buffer): nothing to draw.
		// 'prepareCachedDraw' left both buffer bindings at 0.
		return;
	}

	// 'prepareCachedDraw' built every buffer in this context: each bind succeeds
	bool bound = true;
	for (unsigned i = 0; i < draw.attributeCount; ++i)
	{
		const CachedDraw::Attribute& attribute = draw.attributes[i];
		if (attribute.slot->bind())
		{
			glFunc->glEnableVertexAttribArray(attribute.location);
			glFunc->glVertexAttribPointer(attribute.location, attribute.components, attribute.type, attribute.normalized, 0, nullptr);
		}
		else
		{
			bound = false;
		}
	}
	if (draw.indexes && !draw.indexes->bind())
	{
		bound = false;
	}

	assert(bound);
	if (bound)
	{
		// no run table: one run of the whole sequence, with no material state
		std::unique_ptr<MeshRunState> state;
		const ccMaterialSet::Shared   materials = (draw.runs ? getMaterialSet() : nullptr);
		if (draw.runs)
		{
			state = std::make_unique<MeshRunState>(glFunc,
			                                       context,
			                                       materials.get(),
			                                       flags.showTextures(),
			                                       flags.lightIsEnabled,
			                                       isColorOverridden(),
			                                       *draw.prog,
			                                       draw.progNoTexture.data(),
			                                       draw.lutTex.data());
		}

		// the blocks that the calls below send: the selection that set the cuts
		if (stats)
		{
			stats->meshBlocksDrawn += draw.blocks.drawnCount();
		}
		// no run table: one run of the whole sequence
		const unsigned               entries = EntriesPerTriangle(draw.primitive);
		const ccMeshBufferFill::Run  whole{0u, static_cast<unsigned>(static_cast<std::size_t>(draw.count) / entries), -1};
		const ccMeshBufferFill::Run* runs     = draw.runs ? draw.runs->data() : &whole;
		const std::size_t            runCount = draw.runs ? draw.runs->size() : 1;
		std::uint64_t                runsSent = 0;
		draw.cuts->forEachRun(runs,
		                      runCount,
		                      [&](const ccMeshBufferFill::RunCuts::Call& call)
		                      {
			                      if (state)
			                      {
				                      state->apply(call.material);
			                      }
			                      // one range (every block visible, or one visible range in the run): the plain call
			                      if (draw.indexes && call.rangeCount == 1)
			                      {
				                      DrawMeshElements(glFunc, stats, draw.primitive, call.counts[0], call.offsets[0], call.triangles);
			                      }
			                      else if (draw.indexes)
			                      {
				                      DrawMeshMultiElements(glFunc, stats, draw.primitive, call.counts, call.offsets, call.rangeCount, call.triangles);
			                      }
			                      else if (call.rangeCount == 1)
			                      {
				                      DrawMeshArrays(glFunc, stats, draw.primitive, call.firsts[0], call.counts[0], call.triangles);
			                      }
			                      else
			                      {
				                      DrawMeshMultiArrays(glFunc, stats, draw.primitive, call.firsts, call.counts, call.rangeCount, call.triangles);
			                      }
			                      ++runsSent;
		                      });
		if (stats)
		{
			stats->meshRuns += runsSent;
		}
	}

	for (unsigned i = 0; i < draw.attributeCount; ++i)
	{
		glFunc->glDisableVertexAttribArray(draw.attributes[i].location);
	}

	// the per-frame path and the clouds give client pointers to GL: no buffer stays bound
	glFunc->glBindBuffer(GL_ARRAY_BUFFER, 0);
	glFunc->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

	ccGLDrawContext::CatchGLErrors(glFunc->glGetError(), "ccMesh::cached.draw");
}

void ccGenericMesh::drawMeOnly(CC_DRAW_CONTEXT& context)
{
	handleColorRamp(context);

	// 3D pass only
	if (!MACRO_Draw3D(context))
	{
		return;
	}

	// get the set of OpenGL functions (version 2.1)
	QOpenGLFunctions_2_1* glFunc = context.glFunctions<QOpenGLFunctions_2_1>();
	if (glFunc == nullptr)
	{
		assert(false);
		return;
	}

	// check that we have valid vertices
	ccGenericPointCloud* associatedCloud = getAssociatedCloud();
	if (!associatedCloud || !associatedCloud->isA(CC_TYPES::POINT_CLOUD))
	{
		assert(false);
		return;
	}
	ccPointCloud* vertices = static_cast<ccPointCloud*>(associatedCloud);

	// check that we have some triangles to display
	size_t triNum = size();
	if (triNum == 0)
	{
		return;
	}

	// color-based entity picking
	ccColor::Rgb pickingColor;
	if (MACRO_EntityPicking(context))
	{
		// not fast at all!
		if (MACRO_FastEntityPicking(context))
		{
			return;
		}

		pickingColor = context.entityPicking.registerEntity(this);
	}

	// display flags (L.O.D., wireframe, materials, light, etc.)
	// - a mesh that draws from its GPU caches has no L.O.D.: it keeps the flags of the evaluation with no L.O.D. (A)
	// - every other mesh keeps the flags of the evaluation with today's L.O.D. (B)
	// Nothing below changes the choice: the GL state, the program and the textures depend on the kept flags.
	CachedDraw   cachedDrawData;
	DisplayFlags chosenFlags;
	bool         cachedDraw = false;
	if (s_glCacheEnabled)
	{
		chosenFlags = evaluateDisplayFlags(context, *vertices, false);
		cachedDraw  = prepareCachedDraw(glFunc, chosenFlags, cachedDrawData);
	}
	if (!cachedDraw)
	{
		chosenFlags = evaluateDisplayFlags(context, *vertices, lodWanted(context));
	}
	const DisplayFlags& flags = chosenFlags;
	// both evaluations drop the same tables (the L.O.D. does not change them)
	warnShortTablesDropped(flags.droppedShortTables);

	const glDrawParams&          glParams                    = flags.glParams;
	const bool                   lodEnabled                  = flags.lodEnabled;
	const unsigned               decimStep                   = flags.decimStep;
	const bool                   showWired                   = flags.showWired;
	const bool                   filterHiddenVertices        = flags.filterHiddenVertices;
	const bool                   applyMaterials              = flags.applyMaterials;
	const bool                   uniqueMaterial              = flags.uniqueMaterial;
	const bool                   showTextures                = flags.showTextures();
	const bool                   showTriNormals              = flags.showTriNormals();
	const bool                   lightIsEnabled              = flags.lightIsEnabled;
	const bool                   showOverridenColor          = flags.showOverridenColor;
	const bool                   entityPickingMode           = flags.entityPickingMode;
	const ccScalarField::Shared& currentDisplayedScalarField = flags.displayedSF;
	const ccColorScale::Shared&  colorScale                  = flags.colorScale;
	const bool                   fallBackDisplay             = flags.fallBackDisplay();

	// vertices visibility (const: a read must not touch the stamp)
	const ccGenericPointCloud::VisibilityTableType& verticesVisibility = std::as_const(*vertices).getTheVisibilityArray();

	glFunc->glPushAttrib(GL_LIGHTING_BIT | GL_TRANSFORM_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT);

	// by default with a program, we don't want to mess with the material properties
	glFunc->glDisable(GL_COLOR_MATERIAL); // covered by GL_LIGHTING_BIT

	if (lightIsEnabled)
	{
		if (m_forceSunLightOn)
		{
			glFunc->glEnable(GL_LIGHT0); // covered by GL_LIGHTING_BIT
		}
		glFunc->glEnable(GL_LIGHTING); // covered by GL_LIGHTING_BIT
	}

	// whether the draw applies its own material: one material for all, or one per run on the cached path (#9).
	// Else the default material is the base. So each run of a cached draw starts from the base of a draw of its one material.
	const bool ownMaterial = uniqueMaterial || (cachedDraw && cachedDrawData.runs != nullptr);

	// glColor must be set whenever there's no scalar field nor RGBA colors to be displayed
	// - in the GLSL programs, the 'vColor' input for the vertex program comes either from glColor or from the vertex color array,
	// or is derived from SF values
	// - it is then optionally multiplied by the texture color (if any) and by the light & material properties (if any)
	ccColor::Rgb defaultColor = ccColor::whiteRGB;

	// materials or color?
	bool applyDefaultMaterial = false;
	auto materials            = getMaterialSet();
	bool skipDiffuse          = true; // if applyDefaultMaterial is true but lights are off, the default material diffuse color is set as the current glColor by default
	// |--------|-----------|----------|-----|-------|-----------------||--------------|----------|-------------|
	// |        |  unique   |          |     |       |                 ||              |defaultMat|             |
	// | light? | material? | texture? | SF? | RGBA? | entity picking? ||   glColor    |->applyGL | skipDiffuse |
	// |--------|-----------|----------|-----|-------|-----------------||--------------|----------|-------------|
	// |   0    |     0     |    0     |  0  |   0   |        1        || pickingColor |     0    |    ?        |
	// |   0    |     0     |    0     |  1  |   0   |        1        || pickingColor |     0    |    ?        |
	if (entityPickingMode)
	{
		assert(!lightIsEnabled);
		defaultColor = pickingColor;
	}
	// |   0    |     0     |    0     |  1  |   0   |        0        ||      ?       |     ?    |    ?        |
	// |   0    |     1     |    0     |  1  |   0   |        0        ||      ?       |     ?    |    ?        |
	// |   0    |     1     |    1     |  1  |   0   |        0        ||      ?       |     0    |    ?        |
	// |   1    |     0     |    0     |  1  |   0   |       N/A       ||      ?       |     1    |    ?        |
	// |   1    |     1     |    0     |  1  |   0   |       N/A       ||      ?       |     ?    |    ?        |
	// |   1    |     1     |    1     |  1  |   0   |       N/A       ||      ?       |     ?    |    ?        |
	else if (glParams.showSF)
	{
		applyDefaultMaterial = (lightIsEnabled && !ownMaterial);
		if (lightIsEnabled)
		{
			// we must get rid of lights 'color' if a scalar field is displayed!
			ccMaterial::MakeLightsNeutral(context.qGLContext); // covered by GL_LIGHTING_BIT
		}
	}
	// |   0    |     0     |    0     |  0  |   1   |        0        ||      ?       |     ?    |    ?        |
	// |   0    |     1     |    0     |  0  |   1   |        0        ||      ?       |     ?    |    ?        |
	// |   0    |     1     |    1     |  0  |   1   |        0        ||      ?       |     0    |    ?        |
	// |   1    |     0     |    0     |  0  |   1   |       N/A       ||      ?       |     1    |    ?        |
	// |   1    |     1     |    0     |  0  |   1   |       N/A       ||      ?       |     ?    |    ?        |
	// |   1    |     1     |    1     |  0  |   1   |       N/A       ||      ?       |     ?    |    ?        |
	else if (glParams.showColors || showOverridenColor) // an overridden color is a color ('showColors' is then false)
	{
		if (showOverridenColor)
		{
			defaultColor = m_tempColor;
		}
		applyDefaultMaterial = (lightIsEnabled && !ownMaterial);
	}
	// |   0    |     0     |    0     |  0  |   0   |        0        ||     N/A      |     1    |    false    | // with no light, defaultMat->applyGL will call glColor with the default material diffuse color
	// |   0    |     1     |    0     |  0  |   0   |        0        ||      ?       |     ?    |    ?        |
	// |   0    |     1     |    1     |  0  |   0   |        0        ||   whiteRGB   |     0    |    ?        |
	// |   1    |     0     |    0     |  0  |   0   |       N/A       ||   whiteRGB   |     1    |    false    |
	// |   1    |     1     |    0     |  0  |   0   |       N/A       ||   whiteRGB   |     ?    |    ?        |
	// |   1    |     1     |    1     |  0  |   0   |       N/A       ||   whiteRGB   |     ?    |    ?        |
	else
	{
		applyDefaultMaterial = !ownMaterial;
		if (applyDefaultMaterial)
		{
			skipDiffuse = false;
		}
	}

	// apply default color and material (if necessary)
	ccGL::Color(glFunc, defaultColor);
	if (applyDefaultMaterial && context.defaultMat)
	{
		context.defaultMat->applyGL(context.qGLContext, lightIsEnabled, skipDiffuse);
	}

	if (!entityPickingMode)
	{
		glFunc->glEnable(GL_BLEND); // covered by GL_COLOR_BUFFER_BIT
	}

	// in the case we need normals (i.e. lighting)
	auto             normalsIndexesTable = (glParams.showNorms ? vertices->normals() : nullptr);
	ccNormalVectors* compressedNormals   = (glParams.showNorms ? ccNormalVectors::GetUniqueInstance() : nullptr);

	// stipple mask
	bool stippling = (m_stippling && !entityPickingMode);
	if (stippling)
	{
		EnableGLStippleMask(context.qGLContext, true);
	}

	// normal acceleration texture (for fast normals display)
	QSharedPointer<QOpenGLTexture> lutTex;

	QSharedPointer<QOpenGLShaderProgram> prog;
	if (cachedDraw)
	{
		// the program and the texture that 'prepareCachedDraw' got for these flags (no per-frame VBO is needed)
		prog   = cachedDrawData.prog;
		lutTex = cachedDrawData.lutTex;
	}
	else if (!fallBackDisplay)
	{
		// get the right GLSL program
		const int attributes = DisplayProgramAttributes(flags);

		// a lookup that 'prepareCachedDraw' made on this frame is not made again (a failed build warns once per frame)
		const bool progKnown = cachedDrawData.progLookedUp && cachedDrawData.progAttributes == attributes;
		prog                 = progKnown ? cachedDrawData.prog : ccGLSL::BuildDisplayProgram(glFunc, attributes);

		if (prog)
		{
			if (glParams.showNorms)
			{
				// create or retrieve the LUT texture
				lutTex = cachedDrawData.lutTexLookedUp ? cachedDrawData.lutTex : ccGLSL::GetNormalLUTTexture(glFunc);
				if (lutTex.isNull())
				{
					ccLog::Warning("Failed to create normals LUT texture! Cannot render fast normals.");
					s_normalLUTTextureFailed = true;
					prog.clear();
				}
			}

			// static VBO handles reused between calls
			auto createVBOIfNeeded = [&](QOpenGLBuffer& vbo, int sizeBytes)
			{
				if (prog && !vbo.isCreated())
				{
					// a test can refuse one creation (as a driver that cannot create the buffer)
					const bool refusedByTest = std::exchange(ccGLBufferTestHooks::failNextMeshStreamBufferCreation, false);
					if (!refusedByTest && vbo.create())
					{
						vbo.setUsagePattern(QOpenGLBuffer::StreamDraw);
						vbo.bind();
						vbo.allocate(sizeBytes);
						vbo.release();
					}
					else
					{
						s_globalVBOCreationFailed = true;
						prog.clear();
					}
				}
			};
			createVBOIfNeeded(s_vboVertex, static_cast<int>(ccChunk::SIZE * 3 * 3 * sizeof(PointCoordinateType)));
			if (attributes & ccGLSL::ATTR_NOR_FLAG)
			{
				createVBOIfNeeded(s_vboNormals, static_cast<int>(ccChunk::SIZE * 3 * sizeof(float)));
			}
			if (attributes & ccGLSL::ATTR_COL_FLAG)
			{
				createVBOIfNeeded(s_vboColor, static_cast<int>(ccChunk::SIZE * 4 * 3 * sizeof(unsigned char)));
			}
			if (attributes & ccGLSL::ATTR_TEX_FLAG)
			{
				createVBOIfNeeded(s_vboTexCoords, static_cast<int>(ccChunk::SIZE * 2 * 3 * sizeof(float)));
			}
		}
	}

	// the path of this draw (a record only: it changes no draw behaviour)
	m_lastDrawPath = cachedDraw ? DrawPath::Cached : (prog ? DrawPath::PerFrameShader : DrawPath::Fallback);

	if (prog)
	{
		// in entity picking, a shown SF reaches only the cached path: its index kind filters the hidden triangles, and its program has no color
		assert(!entityPickingMode || !glParams.showSF || cachedDraw);
		assert(prog.isNull() == false);

		auto*  verticesBuffer = GetVertexBuffer();
		float* normalIndexes  = reinterpret_cast<float*>(GetNormalsBuffer());
		auto*  rgbColors      = GetColorsBuffer();
		auto*  texCoords      = GetTexCoordsBuffer();

		UseDisplayProgram(glFunc, *prog, showTextures, lutTex.data());

		// the cached draw makes the material state of each run (drawSequence); the per-frame path draws one material
		if (!cachedDraw && (applyMaterials || showTextures))
		{
			assert(uniqueMaterial && materials && getTriangleMtlIndex(0) >= 0 && static_cast<size_t>(getTriangleMtlIndex(0)) < materials->size());
			auto material = materials->at(getTriangleMtlIndex(0));

			material->applyGL(context.qGLContext, lightIsEnabled, showTextures || isColorOverridden());

			if (showTextures)
			{
				GLuint texID = material->getTextureID();
				glFunc->glEnable(GL_TEXTURE_2D);
				glFunc->glActiveTexture(GL_TEXTURE0);
				glFunc->glBindTexture(GL_TEXTURE_2D, texID);
			}
		}

		if (lutTex)
		{
			// bind texture to unit 1 (its uniforms: UseDisplayProgram)
			glFunc->glActiveTexture(GL_TEXTURE1);
			glFunc->glBindTexture(GL_TEXTURE_2D, lutTex->textureId());
		}

		// a mesh on the cached path draws from its GPU buffers, and skips the chunk loop
		if (cachedDraw)
		{
			drawSequence(glFunc, context, flags, cachedDrawData);
		}

		// we can scan and process each chunk separately in an optimized way
		size_t chunkCount = cachedDraw ? 0 : ccChunk::Count(size());
		for (size_t k = 0; k < chunkCount; ++k)
		{
			const size_t chunkSize  = ccChunk::Size(k, size());
			size_t       chunkStart = ccChunk::StartPos(k);

			// vertices
			size_t vertexCount = 0;
			{
				CCVector3* _vertices = verticesBuffer;
				for (size_t n = 0; n < chunkSize; n += decimStep)
				{
					unsigned                          triangleIndex = static_cast<unsigned>(chunkStart + n);
					const CCCoreLib::VerticesIndexes* ti            = getTriangleVertIndexes(triangleIndex);
					assert(ti->i1 < vertices->size());
					assert(ti->i2 < vertices->size());
					assert(ti->i3 < vertices->size());
					*_vertices++ = *vertices->getPoint(ti->i1);
					*_vertices++ = *vertices->getPoint(ti->i2);
					*_vertices++ = *vertices->getPoint(ti->i3);
					vertexCount += 3;
				}
			}

			// texture coordinates
			size_t texCoordCount = 0;
			if (showTextures)
			{
				assert(uniqueMaterial && hasPerTriangleTexCoordIndexes() && getTexCoordinatesTable());

				const TexCoords2D* Tx1 = nullptr;
				const TexCoords2D* Tx2 = nullptr;
				const TexCoords2D* Tx3 = nullptr;

				float* _texCoords = texCoords;
				for (size_t n = 0; n < chunkSize; n += decimStep)
				{
					unsigned triangleIndex = static_cast<unsigned>(chunkStart + n);
					getTriangleTexCoordinates(triangleIndex, Tx1, Tx2, Tx3);
					if (Tx1 && Tx2 && Tx3)
					{
						*_texCoords++ = Tx1->tx;
						*_texCoords++ = Tx1->ty;
						*_texCoords++ = Tx2->tx;
						*_texCoords++ = Tx2->ty;
						*_texCoords++ = Tx3->tx;
						*_texCoords++ = Tx3->ty;
					}
					else
					{
						assert(false);
						*_texCoords++ = 0.0;
						*_texCoords++ = 0.0;
						*_texCoords++ = 0.0;
						*_texCoords++ = 0.0;
						*_texCoords++ = 0.0;
						*_texCoords++ = 0.0;
					}
					texCoordCount += 3;
				}
			}

			// scalar field
			size_t rgbColorCount = 0;
			if (glParams.showSF)
			{
				ccColor::Rgb* _rgbColors = reinterpret_cast<ccColor::Rgb*>(rgbColors);
				assert(colorScale);

				for (size_t n = 0; n < chunkSize; n += decimStep)
				{
					unsigned                          triangleIndex = static_cast<unsigned>(chunkStart + n);
					const CCCoreLib::VerticesIndexes* ti            = getTriangleVertIndexes(triangleIndex);
					assert(ti->i1 < currentDisplayedScalarField->size());
					assert(ti->i2 < currentDisplayedScalarField->size());
					assert(ti->i3 < currentDisplayedScalarField->size());
					*_rgbColors++ = *currentDisplayedScalarField->getValueColor(ti->i1);
					*_rgbColors++ = *currentDisplayedScalarField->getValueColor(ti->i2);
					*_rgbColors++ = *currentDisplayedScalarField->getValueColor(ti->i3);
					rgbColorCount += 3;
				}
			}
			else if (glParams.showColors) // colors
			{
				ccColor::Rgba* _rgbaColors     = reinterpret_cast<ccColor::Rgba*>(rgbColors);
				const auto     rgbaColorsTable = vertices->rgbaColors();
				for (size_t n = 0; n < chunkSize; n += decimStep)
				{
					unsigned                          triangleIndex = static_cast<unsigned>(chunkStart + n);
					const CCCoreLib::VerticesIndexes* ti            = getTriangleVertIndexes(triangleIndex);
					assert(ti->i1 < rgbaColorsTable->size());
					assert(ti->i2 < rgbaColorsTable->size());
					assert(ti->i3 < rgbaColorsTable->size());
					*(_rgbaColors)++ = rgbaColorsTable->at(ti->i1);
					*(_rgbaColors)++ = rgbaColorsTable->at(ti->i2);
					*(_rgbaColors)++ = rgbaColorsTable->at(ti->i3);
					rgbColorCount += 3;
				}
			}

			// normals (indexes)
			size_t normalCount = 0;
			if (glParams.showNorms)
			{
				float* _normalIndexes = normalIndexes;
				if (showTriNormals)
				{
					assert(hasTriNormals());
					CompressedNormType nc1 = 0;
					CompressedNormType nc2 = 0;
					CompressedNormType nc3 = 0;

					for (size_t n = 0; n < chunkSize; n += decimStep)
					{
						unsigned triangleIndex = static_cast<unsigned>(chunkStart + n);
						getTriangleCompressedNormals(triangleIndex, nc1, nc2, nc3);
						*_normalIndexes++ = static_cast<float>(nc1);
						*_normalIndexes++ = static_cast<float>(nc2);
						*_normalIndexes++ = static_cast<float>(nc3);
						normalCount += 3;
					}
				}
				else
				{
					for (size_t n = 0; n < chunkSize; n += decimStep)
					{
						unsigned                          triangleIndex = static_cast<unsigned>(chunkStart + n);
						const CCCoreLib::VerticesIndexes* ti            = getTriangleVertIndexes(triangleIndex);
						assert(ti->i1 < normalsIndexesTable->size());
						assert(ti->i2 < normalsIndexesTable->size());
						assert(ti->i3 < normalsIndexesTable->size());
						*_normalIndexes++ = static_cast<float>(normalsIndexesTable->at(ti->i1));
						*_normalIndexes++ = static_cast<float>(normalsIndexesTable->at(ti->i2));
						*_normalIndexes++ = static_cast<float>(normalsIndexesTable->at(ti->i3));

						normalCount += 3;
					}
				}
			}

			// Upload to VBOs and draw with shader

			// Vertexes are 3D floats or doubles (depending on the cloud's precision)
			{
				s_vboVertex.bind();
				s_vboVertex.write(0, verticesBuffer, static_cast<int>(vertexCount * 3 * sizeof(PointCoordinateType)));
				glFunc->glEnableVertexAttribArray(ccGLSL::ATTR_POS_ARRAY);
				glFunc->glVertexAttribPointer(ccGLSL::ATTR_POS_ARRAY, 3, sizeof(PointCoordinateType) == 4 ? GL_FLOAT : GL_DOUBLE, GL_FALSE, 0, nullptr);
				s_vboVertex.release();
			}

			// Normal (indexes) is a single float per vertex (the index of the normal in the LUT texture)
			if (glParams.showNorms)
			{
				s_vboNormals.bind();
				s_vboNormals.write(0, normalIndexes, static_cast<int>(normalCount * sizeof(float)));
				glFunc->glEnableVertexAttribArray(ccGLSL::ATTR_NOR_ARRAY);
				glFunc->glVertexAttribPointer(ccGLSL::ATTR_NOR_ARRAY, 1, GL_FLOAT, GL_FALSE, 0, nullptr);
				s_vboNormals.release();
			}

			// Texture coordinates
			if (showTextures)
			{
				// texture coordinates are 2D floats
				s_vboTexCoords.bind();
				s_vboTexCoords.write(0, texCoords, static_cast<int>(texCoordCount * 2 * sizeof(float)));
				glFunc->glEnableVertexAttribArray(ccGLSL::ATTR_TEX_ARRAY);
				glFunc->glVertexAttribPointer(ccGLSL::ATTR_TEX_ARRAY, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
				s_vboTexCoords.release();
			}

			// Colors
			if (glParams.showSF)
			{
				// colors are RGB unsigned bytes (3 components)
				s_vboColor.bind();
				s_vboColor.write(0, rgbColors, static_cast<int>(rgbColorCount * 3 * sizeof(unsigned char)));
				glFunc->glEnableVertexAttribArray(ccGLSL::ATTR_COL_ARRAY);
				// we upload 3-component unsigned bytes; align to vec4 in shader by setting alpha = 1.0 via glVertexAttrib4f if needed
				glFunc->glVertexAttribPointer(ccGLSL::ATTR_COL_ARRAY, 3, GL_UNSIGNED_BYTE, GL_TRUE, 0, nullptr);
				// ensure alpha = 1.0 for all vertices
				// Note: can't set alpha per-vertex when only 3 components provided; shader expects vec4 but attribute with 3 components will get implicit 1.0 as 4th component
				s_vboColor.release();
			}
			else if (glParams.showColors)
			{
				// colors are RGBA unsigned bytes
				s_vboColor.bind();
				s_vboColor.write(0, rgbColors, static_cast<int>(rgbColorCount * 4 * sizeof(unsigned char)));
				glFunc->glEnableVertexAttribArray(ccGLSL::ATTR_COL_ARRAY);
				glFunc->glVertexAttribPointer(ccGLSL::ATTR_COL_ARRAY, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, nullptr);
				s_vboColor.release();
			}

			// draw
			// the chunk sends the vertices of vertexCount / 3 triangles (as triangles, lines or L.O.D. points)
			const std::uint64_t chunkTriangles = vertexCount / 3;
			if (!showWired)
			{
				DrawMeshArrays(glFunc, context.drawStats, lodEnabled ? GL_POINTS : GL_TRIANGLES, 0, static_cast<GLsizei>(vertexCount), chunkTriangles);
			}
			else
			{
				DrawMeshElements(glFunc, context.drawStats, GL_LINES, (static_cast<int>(chunkSize) / decimStep) * 6, GetWireVertexIndexes(), chunkTriangles);
			}

			// cleanup per-chunk state
			glFunc->glDisableVertexAttribArray(ccGLSL::ATTR_POS_ARRAY);
			if (glParams.showNorms)
			{
				glFunc->glDisableVertexAttribArray(ccGLSL::ATTR_NOR_ARRAY);
			}
			if (showTextures)
			{
				glFunc->glDisableVertexAttribArray(ccGLSL::ATTR_TEX_ARRAY);
			}
			if (glParams.showSF || glParams.showColors)
			{
				glFunc->glDisableVertexAttribArray(ccGLSL::ATTR_COL_ARRAY);
			}

			ccGLDrawContext::CatchGLErrors(glFunc->glGetError(), "ccMesh::shader.program.end");
		}

		if (lutTex)
		{
			glFunc->glActiveTexture(GL_TEXTURE1);
			glFunc->glBindTexture(GL_TEXTURE_2D, 0);
		}
		if (showTextures)
		{
			glFunc->glDisable(GL_TEXTURE_2D);
			glFunc->glActiveTexture(GL_TEXTURE0);
			glFunc->glBindTexture(GL_TEXTURE_2D, 0);
		}
		prog->release();
	}
	else
	{
		// current vertex color (RGB)
		const ccColor::Rgb* rgb1 = nullptr;
		const ccColor::Rgb* rgb2 = nullptr;
		const ccColor::Rgb* rgb3 = nullptr;
		// current vertex color (RGBA)
		const ccColor::Rgba* rgba1 = nullptr;
		const ccColor::Rgba* rgba2 = nullptr;
		const ccColor::Rgba* rgba3 = nullptr;
		// current vertex normal
		const CCVector3* N1 = nullptr;
		const CCVector3* N2 = nullptr;
		const CCVector3* N3 = nullptr;
		// current vertex texture coordinates
		const TexCoords2D* Tx1 = nullptr;
		const TexCoords2D* Tx2 = nullptr;
		const TexCoords2D* Tx3 = nullptr;

		int    lasMtlIndex  = -1;
		GLuint currentTexID = 0;

		if (glParams.showSF || glParams.showColors || showOverridenColor)
		{
			glFunc->glColorMaterial(GL_FRONT_AND_BACK, GL_DIFFUSE); // use color defined with glColor() as diffuse front and back material
			glFunc->glEnable(GL_COLOR_MATERIAL);                    // covered by GL_LIGHTING_BIT
		}
		if (glParams.showNorms)
		{
			glFunc->glEnable(GL_RESCALE_NORMAL); // not covered by glPushAttrib
		}
		const auto rgbaColorsTable = vertices->rgbaColors();

		GLenum triangleDisplayType = (lodEnabled ? GL_POINTS : showWired ? GL_LINE_LOOP
		                                                                 : GL_TRIANGLES);
		MeshGLBeginBlocks blocks(glFunc, context.drawStats, triangleDisplayType);
		blocks.begin();

		// loop on all triangles
		for (size_t n = 0; n < triNum; ++n)
		{
			// LOD: shall we display this triangle?
			if (n % decimStep)
			{
				continue;
			}

			// current triangle vertices
			const CCCoreLib::VerticesIndexes* tsi = getTriangleVertIndexes(static_cast<unsigned>(n));
			assert(tsi);

			if (filterHiddenVertices)
			{
				// we skip the triangle if at least one vertex is hidden
				if ((verticesVisibility[tsi->i1] != CCCoreLib::POINT_VISIBLE)
				    || (verticesVisibility[tsi->i2] != CCCoreLib::POINT_VISIBLE)
				    || (verticesVisibility[tsi->i3] != CCCoreLib::POINT_VISIBLE))
				{
					continue;
				}
			}

			if (glParams.showSF)
			{
				assert(colorScale);
				rgb1 = currentDisplayedScalarField->getValueColor(tsi->i1);
				if (!rgb1)
					continue;
				rgb2 = currentDisplayedScalarField->getValueColor(tsi->i2);
				if (!rgb2)
					continue;
				rgb3 = currentDisplayedScalarField->getValueColor(tsi->i3);
				if (!rgb3)
					continue;

				if (entityPickingMode)
				{
					// in picking mode, we don't want to apply the colors, just filter the invisible triangles
					rgb1 = nullptr;
					rgb2 = nullptr;
					rgb3 = nullptr;
				}
			}
			else if (glParams.showColors)
			{
				rgba1 = &rgbaColorsTable->at(tsi->i1);
				rgba2 = &rgbaColorsTable->at(tsi->i2);
				rgba3 = &rgbaColorsTable->at(tsi->i3);
			}

			if (glParams.showNorms)
			{
				if (showTriNormals)
				{
					assert(hasTriNormals());
					getTriangleNormals(static_cast<unsigned>(n), N1, N2, N3);
				}
				else
				{
					N1 = &compressedNormals->getNormal(normalsIndexesTable->getValue(tsi->i1));
					N2 = &compressedNormals->getNormal(normalsIndexesTable->getValue(tsi->i2));
					N3 = &compressedNormals->getNormal(normalsIndexesTable->getValue(tsi->i3));
				}
			}

			if (applyMaterials || showTextures)
			{
				assert(materials);
				int newMatlIndex = this->getTriangleMtlIndex(static_cast<unsigned>(n));

				// do we need to change material?
				if (lasMtlIndex != newMatlIndex)
				{
					assert(newMatlIndex < static_cast<int>(materials->size()));
					blocks.end();
					if (showTextures)
					{
						if (newMatlIndex >= 0) // valid material index
						{
							GLuint newTexID = materials->at(newMatlIndex)->getTextureID();
							if (newTexID != currentTexID)
							{
								// the texture ID changes
								if (0 != newTexID)
								{
									// new and valid texture ID --> we bind it
									currentTexID = newTexID;
									glFunc->glEnable(GL_TEXTURE_2D); // it seems some driver now won't manage the case where no texture is bound and still try
									                                 // to display an (invalid) texture. So we have to enable texture mode only when necessary.
									glFunc->glBindTexture(GL_TEXTURE_2D, currentTexID);
								}
								else if (0 != currentTexID)
								{
									// the previous texture ID was valid --> we unbind it
									currentTexID = 0;
									glFunc->glBindTexture(GL_TEXTURE_2D, 0);
									glFunc->glDisable(GL_TEXTURE_2D); // it seems some driver now won't manage the case where no texture is bound and still
									                                  // try to display an (invalid) texture. So we disable the whole texture mode.
								}
							}
						}
						else if (0 != currentTexID)
						{
							currentTexID = 0;
							glFunc->glBindTexture(GL_TEXTURE_2D, 0);
							glFunc->glDisable(GL_TEXTURE_2D); // it seems some driver now won't manage the case where no texture is bound and still
							                                  // try to display an (invalid) texture. So we disable the whole texture mode.
						}
					}

					// if we don't have any current material, we apply the default one
					if (newMatlIndex >= 0)
						materials->at(newMatlIndex)->applyGL(context.qGLContext, lightIsEnabled, false);
					else
						context.defaultMat->applyGL(context.qGLContext, lightIsEnabled, false);

					blocks.begin();
					lasMtlIndex = newMatlIndex;
				}

				if (showTextures)
				{
					assert(hasPerTriangleTexCoordIndexes() && getTexCoordinatesTable());
					getTriangleTexCoordinates(static_cast<unsigned>(n), Tx1, Tx2, Tx3);
				}
			}

			if (showWired)
			{
				blocks.end();
				blocks.begin();
			}

			// vertex 1
			if (N1)
				ccGL::Normal3v(glFunc, N1->u);
			if (rgb1)
				ccGL::Color(glFunc, *rgb1);
			else if (rgba1)
				ccGL::Color(glFunc, *rgba1);
			if (Tx1)
				glFunc->glTexCoord2fv(Tx1->t);
			ccGL::Vertex3v(glFunc, vertices->getPoint(tsi->i1)->u);

			// vertex 2
			if (N2)
				ccGL::Normal3v(glFunc, N2->u);
			if (rgb2)
				ccGL::Color(glFunc, *rgb2);
			else if (rgba2)
				ccGL::Color(glFunc, *rgba2);
			if (Tx2)
				glFunc->glTexCoord2fv(Tx2->t);
			ccGL::Vertex3v(glFunc, vertices->getPoint(tsi->i2)->u);

			// vertex 3
			if (N3)
				ccGL::Normal3v(glFunc, N3->u);
			if (rgb3)
				ccGL::Color(glFunc, *rgb3);
			else if (rgba3)
				ccGL::Color(glFunc, *rgba3);
			if (Tx3)
				glFunc->glTexCoord2fv(Tx3->t);
			ccGL::Vertex3v(glFunc, vertices->getPoint(tsi->i3)->u);
			blocks.triangle();
		}

		blocks.end();

		if (showTextures)
		{
			if (0 != currentTexID)
			{
				currentTexID = 0;
				glFunc->glBindTexture(GL_TEXTURE_2D, 0);
				glFunc->glDisable(GL_TEXTURE_2D); // it seems some driver now won't manage the case where no texture is bound and still
				                                  // try to display an (invalid) texture. So we disable the whole texture mode.
			}
		}
	}

	if (stippling)
	{
		EnableGLStippleMask(context.qGLContext, false);
	}

	glFunc->glPopAttrib(); // GL_LIGHTING_BIT | GL_TRANSFORM_BIT | GL_COLOR_BUFFER_BIT | GL_TEXTURE_BIT
}

bool ccGenericMesh::toFile_MeOnly(QFile& out, short dataVersion) const
{
	assert(out.isOpen() && (out.openMode() & QIODevice::WriteOnly));
	if (dataVersion < 29)
	{
		assert(false);
		return false;
	}

	if (!ccHObject::toFile_MeOnly(out, dataVersion))
	{
		return false;
	}

	//'show wired' state (dataVersion>=20)
	if (out.write(reinterpret_cast<const char*>(&m_showWired), sizeof(bool)) < 0)
		return WriteError();

	//'per-triangle normals shown' state (dataVersion>=29))
	if (out.write(reinterpret_cast<const char*>(&m_triNormsShown), sizeof(bool)) < 0)
		return WriteError();

	//'materials shown' state (dataVersion>=29))
	if (out.write(reinterpret_cast<const char*>(&m_materialsShown), sizeof(bool)) < 0)
		return WriteError();

	//'polygon stippling' state (dataVersion>=29))
	if (out.write(reinterpret_cast<const char*>(&m_stippling), sizeof(bool)) < 0)
		return WriteError();

	return true;
}

bool ccGenericMesh::fromFile_MeOnly(QFile& in, LoadingContext& context)
{
	if (!ccHObject::fromFile_MeOnly(in, context))
	{
		return false;
	}

	//'show wired' state (dataVersion>=20)
	if (in.read(reinterpret_cast<char*>(&m_showWired), sizeof(bool)) < 0)
	{
		return ReadError();
	}

	//'per-triangle normals shown' state (dataVersion>=29))
	if (context.dataVersion >= 29)
	{
		if (in.read(reinterpret_cast<char*>(&m_triNormsShown), sizeof(bool)) < 0)
		{
			return ReadError();
		}

		//'materials shown' state (dataVersion>=29))
		if (in.read(reinterpret_cast<char*>(&m_materialsShown), sizeof(bool)) < 0)
		{
			return ReadError();
		}

		//'polygon stippling' state (dataVersion>=29))
		if (in.read(reinterpret_cast<char*>(&m_stippling), sizeof(bool)) < 0)
		{
			return ReadError();
		}
	}

	return true;
}

short ccGenericMesh::minimumFileVersion_MeOnly() const
{
	return std::max(static_cast<short>(29), ccHObject::minimumFileVersion_MeOnly());
}

ccPointCloud* ccGenericMesh::samplePoints(bool                                densityBased,
                                          double                              samplingParameter,
                                          bool                                withNormals,
                                          bool                                withRGB,
                                          bool                                withTexture,
                                          CCCoreLib::GenericProgressCallback* pDlg /*=nullptr*/)
{
	if (samplingParameter <= 0)
	{
		assert(false);
		return nullptr;
	}

	bool withFeatures = (withNormals || withRGB || withTexture);

	std::unique_ptr<std::vector<unsigned>> triIndices;
	if (withFeatures)
	{
		triIndices = std::make_unique<std::vector<unsigned>>();
	}

	CCCoreLib::PointCloud* sampledCloud = nullptr;
	if (densityBased)
	{
		sampledCloud = CCCoreLib::MeshSamplingTools::samplePointsOnMesh(this, samplingParameter, pDlg, triIndices.get());
	}
	else
	{
		sampledCloud = CCCoreLib::MeshSamplingTools::samplePointsOnMesh(this, static_cast<unsigned>(samplingParameter), pDlg, triIndices.get());
	}

	// convert to real point cloud
	ccPointCloud* cloud = nullptr;

	if (sampledCloud)
	{
		if (sampledCloud->size() == 0)
		{
			ccLog::Warning("[ccGenericMesh::samplePoints] No point was generated (sampling density is too low?)");
		}
		else
		{
			cloud = ccPointCloud::From(sampledCloud);
			if (!cloud)
			{
				ccLog::Warning("[ccGenericMesh::samplePoints] Not enough memory!");
			}
		}

		delete sampledCloud;
		sampledCloud = nullptr;
	}
	else
	{
		ccLog::Warning("[ccGenericMesh::samplePoints] Not enough memory!");
	}

	if (!cloud)
	{
		return nullptr;
	}

	if (withFeatures && triIndices && triIndices->size() >= cloud->size())
	{
		// generate normals
		if (withNormals && hasNormals())
		{
			if (cloud->reserveTheNormsTable())
			{
				for (unsigned i = 0; i < cloud->size(); ++i)
				{
					unsigned         triIndex = triIndices->at(i);
					const CCVector3* P        = cloud->getPoint(i);

					CCVector3 N(0, 0, 1);
					interpolateNormals(triIndex, *P, N);
					cloud->addNorm(N);
				}

				cloud->showNormals(true);
			}
			else
			{
				ccLog::Warning("[ccGenericMesh::samplePoints] Failed to interpolate normals (not enough memory?)");
			}
		}

		// generate colors
		if (withTexture && hasMaterials())
		{
			if (cloud->reserveTheRGBTable())
			{
				for (unsigned i = 0; i < cloud->size(); ++i)
				{
					unsigned         triIndex = triIndices->at(i);
					const CCVector3* P        = cloud->getPoint(i);

					ccColor::Rgba color;
					getColorFromMaterial(triIndex, *P, color, withRGB);
					cloud->addColor(color);
				}

				cloud->showColors(true);
			}
			else
			{
				ccLog::Warning("[ccGenericMesh::samplePoints] Failed to export texture colors (not enough memory?)");
			}
		}
		else if (withRGB && hasColors())
		{
			if (cloud->reserveTheRGBTable())
			{
				for (unsigned i = 0; i < cloud->size(); ++i)
				{
					unsigned         triIndex = triIndices->at(i);
					const CCVector3* P        = cloud->getPoint(i);

					ccColor::Rgb C;
					interpolateColors(triIndex, *P, C);
					cloud->addColor(C);
				}

				cloud->showColors(true);
			}
			else
			{
				ccLog::Warning("[ccGenericMesh::samplePoints] Failed to interpolate colors (not enough memory?)");
			}
		}
	}

	// we rename the resulting cloud
	cloud->setName(getName() + QString(".sampled"));
	cloud->setDisplay(getDisplay());
	cloud->prepareDisplayForRefresh();

	// import parameters from the source mesh
	cloud->copyGlobalShiftAndScale(*this);
	cloud->setGLTransformationHistory(getGLTransformationHistory());

	return cloud;
}

void ccGenericMesh::importParametersFrom(const ccGenericMesh& mesh)
{
	// original shift & scale
	copyGlobalShiftAndScale(mesh);

	// stippling
	enableStippling(mesh.stipplingEnabled());
	// wired style
	showWired(mesh.isShownAsWire());

	// keep the transformation history!
	setGLTransformationHistory(mesh.getGLTransformationHistory());
	// and meta-data
	setMetaData(mesh.metaData());
}

void ccGenericMesh::computeInterpolationWeights(unsigned triIndex, const CCVector3& P, CCVector3d& weights) const
{
	CCCoreLib::GenericTriangle* tri = const_cast<ccGenericMesh*>(this)->_getTriangle(triIndex);
	const CCVector3*            A   = tri->_getA();
	const CCVector3*            B   = tri->_getB();
	const CCVector3*            C   = tri->_getC();

	// barycentric interpolation weights
	weights.x = ((P - *B).cross(*C - *B)).normd() /*/2*/;
	weights.y = ((P - *C).cross(*A - *C)).normd() /*/2*/;
	weights.z = ((P - *A).cross(*B - *A)).normd() /*/2*/;

	// normalize weights
	double sum = weights.x + weights.y + weights.z;
	weights /= sum;
}

bool ccGenericMesh::trianglePicking(unsigned                    triIndex,
                                    const CCVector2d&           clickPos,
                                    const ccGLMatrix&           trans,
                                    bool                        noGLTrans,
                                    const ccGenericPointCloud&  vertices,
                                    const ccGLCameraParameters& camera,
                                    bool                        edgeOnly,
                                    CCVector3d&                 point,
                                    CCVector3d*                 barycentricCoords /*=nullptr*/) const
{
	assert(triIndex < size());

	CCVector3 A3D;
	CCVector3 B3D;
	CCVector3 C3D;
	getTriangleVertices(triIndex, A3D, B3D, C3D);

	CCVector3d A2D;
	CCVector3d B2D;
	CCVector3d C2D;
	bool       insideA = false;
	bool       insideB = false;
	bool       insideC = false;

	if (noGLTrans)
	{
		camera.project(A3D, A2D, &insideA);
		camera.project(B3D, B2D, &insideB);
		camera.project(C3D, C2D, &insideC);
	}
	else
	{
		CCVector3 A3Dp = trans * A3D;
		CCVector3 B3Dp = trans * B3D;
		CCVector3 C3Dp = trans * C3D;
		camera.project(A3Dp, A2D, &insideA);
		camera.project(B3Dp, B2D, &insideB);
		camera.project(C3Dp, C2D, &insideC);
	}

	// if none of the vertices fall inside the frustum, the triangle is (probably) not visible...
	if (!insideA && !insideB && !insideC)
	{
		// If there's one huge triangle or the user zoom in a lot, it's not true!
		// So we only use this if there are a lot of triangles
		if (size() > 10000)
		{
			return false;
		}
	}

	// barycentric coordinates
	GLdouble detT = (B2D.y - C2D.y) * (A2D.x - C2D.x) + (C2D.x - B2D.x) * (A2D.y - C2D.y);
	if (CCCoreLib::LessThanEpsilon(std::abs(detT)))
	{
		return false;
	}
	GLdouble l1 = ((B2D.y - C2D.y) * (clickPos.x - C2D.x) + (C2D.x - B2D.x) * (clickPos.y - C2D.y)) / detT;
	GLdouble l2 = ((C2D.y - A2D.y) * (clickPos.x - C2D.x) + (A2D.x - C2D.x) * (clickPos.y - C2D.y)) / detT;
	GLdouble l3 = 1.0 - l1 - l2;

	double l1l2 = l1 + l2;
	if (l1l2 > 1.0)
	{
		// we fall outside of the triangle!
		return false;
	}

	// does the point falls inside the triangle?
	if (edgeOnly)
	{
		double espilon = 15 / ((C2D - A2D).norm() + (B2D - A2D).norm() + (C2D - B2D).norm());
		bool   onEdge  = false;

		if (l1 > -espilon && l1 <= 1.0 && l2 > -espilon && l2 <= 1.0)
		{
			if (l1 < espilon)
			{
				l1     = 0;
				onEdge = true;
			}
			if (l2 < espilon)
			{
				l2     = 0;
				onEdge = true;
			}
			if (l3 < espilon)
			{
				l3     = 0;
				onEdge = true;
			}

			if (!onEdge)
			{
				// not on an edge
				return false;
			}

			// normalize
			double sum = l1 + l2 + l3;
			l1 /= sum;
			l2 /= sum;
			l3 /= sum;
		}
		else
		{
			return false;
		}
	}
	else if (l1 < 0 || l1 > 1.0 || l2 < 0.0 || l2 > 1.0)
	{
		return false;
	}

	// now deduce the 3D position
	point = CCVector3d(l1 * A3D.x + l2 * B3D.x + l3 * C3D.x,
	                   l1 * A3D.y + l2 * B3D.y + l3 * C3D.y,
	                   l1 * A3D.z + l2 * B3D.z + l3 * C3D.z);

	if (barycentricCoords)
	{
		*barycentricCoords = CCVector3d(l1, l2, l3);
	}

	return true;
}

bool ccGenericMesh::trianglePicking(const CCVector2d&           clickPos,
                                    const ccGLCameraParameters& camera,
                                    bool                        edgeOnly,
                                    int&                        nearestTriIndex,
                                    double&                     nearestSquareDist,
                                    CCVector3d&                 nearestPoint,
                                    CCVector3d*                 barycentricCoords /*=nullptr*/) const
{
	ccGLMatrix trans;
	bool       noGLTrans = !getAbsoluteGLTransformation(trans);

	// back project the clicked point in 3D
	CCVector3d clickPosd(clickPos.x, clickPos.y, 0);
	CCVector3d X(0, 0, 0);
	if (!camera.unproject(clickPosd, X))
	{
		return false;
	}

	nearestTriIndex   = -1;
	nearestSquareDist = -1.0;
	nearestPoint      = CCVector3d(0, 0, 0);
	if (barycentricCoords)
	{
		*barycentricCoords = CCVector3d(0, 0, 0);
	}

	ccGenericPointCloud* vertices = getAssociatedCloud();
	if (!vertices)
	{
		assert(false);
		return false;
	}

#if defined(_OPENMP) && !defined(_DEBUG) && !defined(TEST_PICKING)
#pragma omp parallel for num_threads(omp_get_max_threads())
#endif
	for (int i = 0; i < static_cast<int>(size()); ++i)
	{
		CCVector3d P;
		CCVector3d BC;
		if (!trianglePicking(i,
		                     clickPos,
		                     trans,
		                     noGLTrans,
		                     *vertices,
		                     camera,
		                     edgeOnly,
		                     P,
		                     barycentricCoords ? &BC : nullptr))
		{
			continue;
		}

		double squareDist = (X - P).norm2d();
		if (nearestTriIndex < 0 || squareDist < nearestSquareDist)
		{
			nearestSquareDist = squareDist;
			nearestTriIndex   = i;
			nearestPoint      = P;
			if (barycentricCoords)
			{
				*barycentricCoords = BC;
			}
		}
	}

	return (nearestTriIndex >= 0);
}

bool ccGenericMesh::trianglePicking(unsigned                    triIndex,
                                    const CCVector2d&           clickPos,
                                    const ccGLCameraParameters& camera,
                                    bool                        edgeOnly,
                                    CCVector3d&                 point,
                                    CCVector3d*                 barycentricCoords /*=nullptr*/) const
{
	if (triIndex >= size())
	{
		assert(false);
		return false;
	}

	ccGLMatrix trans;
	bool       noGLTrans = !getAbsoluteGLTransformation(trans);

	ccGenericPointCloud* vertices = getAssociatedCloud();
	if (!vertices)
	{
		assert(false);
		return false;
	}

	return trianglePicking(triIndex,
	                       clickPos,
	                       trans,
	                       noGLTrans,
	                       *vertices,
	                       camera,
	                       edgeOnly,
	                       point,
	                       barycentricCoords);
}

bool ccGenericMesh::computePointPosition(unsigned triIndex, const CCVector2d& uv, CCVector3& P, bool warningIfOutside /*=true*/) const
{
	if (triIndex >= size())
	{
		assert(false);
		ccLog::Warning("Index out of range");
		return true;
	}

	CCVector3 A;
	CCVector3 B;
	CCVector3 C;
	getTriangleVertices(triIndex, A, B, C);

	double z = 1.0 - uv.x - uv.y;
	if (warningIfOutside && ((z < -1.0e-6) || (z > 1.0 + 1.0e-6)))
	{
		ccLog::Warning("Point falls outside of the triangle");
	}

	P = CCVector3(static_cast<PointCoordinateType>(uv.x * A.x + uv.y * B.x + z * C.x),
	              static_cast<PointCoordinateType>(uv.x * A.y + uv.y * B.y + z * C.y),
	              static_cast<PointCoordinateType>(uv.x * A.z + uv.y * B.z + z * C.z));

	return true;
}

void ccGenericMesh::setGlobalShift(const CCVector3d& shift)
{
	if (getAssociatedCloud())
	{
		// auto transfer the global shift info to the vertices
		getAssociatedCloud()->setGlobalShift(shift);
	}
	else
	{
		// we normally don't want to store this information at
		// the mesh level as it won't be saved.
		assert(false);
		ccShiftedObject::setGlobalShift(shift);
	}
}

void ccGenericMesh::setGlobalScale(double scale)
{
	if (getAssociatedCloud())
	{
		// auto transfer the global scale info to the vertices
		getAssociatedCloud()->setGlobalScale(scale);
	}
	else
	{
		// we normally don't want to store this information at
		// the mesh level as it won't be saved.
		assert(false);
		ccShiftedObject::setGlobalScale(scale);
	}
}

const CCVector3d& ccGenericMesh::getGlobalShift() const
{
	return (getAssociatedCloud() ? getAssociatedCloud()->getGlobalShift() : ccShiftedObject::getGlobalShift());
}

double ccGenericMesh::getGlobalScale() const
{
	return (getAssociatedCloud() ? getAssociatedCloud()->getGlobalScale() : ccShiftedObject::getGlobalScale());
}

bool ccGenericMesh::IsCloudVerticesOfMesh(ccGenericPointCloud* cloud, ccGenericMesh** mesh /*=nullptr*/)
{
	if (!cloud)
	{
		assert(false);
		return false;
	}

	// check whether the input point cloud acts as the vertices of a mesh
	{
		ccHObject* parent = cloud->getParent();
		if (parent && parent->isKindOf(CC_TYPES::MESH) && static_cast<ccGenericMesh*>(parent)->getAssociatedCloud() == cloud)
		{
			if (mesh)
			{
				*mesh = static_cast<ccGenericMesh*>(parent);
			}
			return true;
		}
	}

	// now check the children
	for (unsigned i = 0; i < cloud->getChildrenNumber(); ++i)
	{
		ccHObject* child = cloud->getChild(i);
		if (child && child->isKindOf(CC_TYPES::MESH) && static_cast<ccGenericMesh*>(child)->getAssociatedCloud() == cloud)
		{
			if (mesh)
			{
				*mesh = static_cast<ccGenericMesh*>(child);
			}
			return true;
		}
	}

	return false;
}
