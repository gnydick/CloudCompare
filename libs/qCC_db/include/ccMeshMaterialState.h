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
// ##########################################################################

// Local
#include "ccGenericMesh.h"
#include "ccMaterialSet.h"

// Qt
#include <QOpenGLContext> // GL types

// System
#include <cstddef>
#include <vector>

class QOpenGLFunctions_2_1;
class QOpenGLShaderProgram;
class QOpenGLTexture;

//! The GL state of a shader draw of a mesh: its program, and the material and the texture of each run (#154, #158)
/** The one place that sets this state (for internal use: the draw of ccGenericMesh). The cached draw and the per-frame
    shader draw both make one object per draw, and take the state of each run from 'apply'. So the two paths cannot
    draw one mesh with two looks: a frame that changes path (a budget refusal, an eviction) changes no pixel.
    A counted draw call of the shader paths takes an Applied, and only 'apply' makes one (ccGenericMesh.cpp). So a
    counted draw call cannot be written before a call of 'apply' of some state object. The proof is not tied to a run:
    unchecked, a draw can take one proof before its run loop and give it to the draw call of every run.
    No other product code calls ccMaterial::applyGL or ccMaterial::getTextureID for a material of a mesh, but the
    glBegin loop: the source check CheckMeshMaterialStateOwner.cmake reads it (a check of the text, not of the types).

    The look is the upstream one (owner: "don't change the behavior from upstream"). Upstream has two rules, one per
    path, and its path depends on the flags (DisplayFlags::materialLook):
    - Shader (one material, no filter): the rule of the one-material block of the upstream shader path.
      With textures shown, the diffuse term is skipped (the colour is glColor x the texel: white x the texel with the
      light off), and the texture of the material is bound also when its ID is 0 (no texture image: the sampler then
      gives black). There is one material, so every run sets the same state: no base state is taken.
    - GlBegin (a filter, or several materials): the state calls of the upstream glBegin loop, run by run.
      A run with a texture ID of 0 draws with GL_TEXTURE_2D off and the program without the texture attribute.
      With the light off, a run applies its diffuse colour (GL_MODULATE gives diffuse x texel; the shader gives
      vColor x texel). With the light on, a run with a texture skips the diffuse term (owner ruling "Keep shader look").
    In both rules, an overridden colour skips the diffuse term.
    In both rules, a run whose material index is not in the set (HasMaterial) draws the default material of the context
    with no texture, in a debug build and in a release build. For an index at or above the set size, the upstream
    shader path and the glBegin loop throw (std::vector::at). The glBegin loop of this project still does (#159).

    The GlBegin look: each run starts from the base state of the draw. A run that skips the diffuse term first sets the
    current color and the diffuse terms that the draw had before its first run. So the state of a run never depends on
    the run before it.

    The object binds its program when it is made, and the normal LUT on unit 1 (unit 0 is then the active unit). When
    it ends, it unbinds the textures and releases the program: the draws that follow never draw with it.
**/
class ccMeshMaterialState
{
  public:
	//! The proof that the state of a run is set: a draw call of the shader paths takes one
	/** Only ccMeshMaterialState::apply makes one. It cannot be copied or moved.
	    Its one constructor is private and has a body, so the type is no aggregate: 'Applied{}' does not compile.
	 **/
	class Applied
	{
	  public:
		Applied(const Applied&)            = delete;
		Applied& operator=(const Applied&) = delete;

	  private:
		friend class ccMeshMaterialState;
		Applied()
		{
		}
	};

	//! Binds the program of the draw and takes the base state
	/** \param glFunc GL functions of the current context
	    \param context draw context (its default material draws a run with no valid material)
	    \param flags the display flags of the draw: whether materials and textures are shown, the light, the look rule
	    \param materials the material set of the mesh (null: every run draws the default material)
	    \param colorOverridden whether the color of the mesh is overridden (ccDrawableObject::isColorOverridden)
	    \param prog the program of the flags (with the texture attribute when textures are shown)
	    \param progNoTexture the same program without the texture attribute, for the runs that draw with no texture: a
	           run with the texture ID 0 of the GlBegin look, and a run whose material index is not in the set.
	           Null: 'prog' draws them too. With textures shown, 'prog' then samples the texture 0 for such a run (black):
	           the caller gives the program whenever the draw can have such a run
	    \param lutTex the normal LUT texture (null when no normal is shown)
	**/
	ccMeshMaterialState(QOpenGLFunctions_2_1*              glFunc,
	                    const CC_DRAW_CONTEXT&             context,
	                    const ccGenericMesh::DisplayFlags& flags,
	                    const ccMaterialSet*               materials,
	                    bool                               colorOverridden,
	                    QOpenGLShaderProgram&              prog,
	                    QOpenGLShaderProgram*              progNoTexture,
	                    QOpenGLTexture*                    lutTex);

	//! Unbinds the textures and releases the program
	~ccMeshMaterialState();

	ccMeshMaterialState(const ccMeshMaterialState&)            = delete;
	ccMeshMaterialState& operator=(const ccMeshMaterialState&) = delete;

	//! Whether a material index is the index of a material of a set (else a run of it draws the default material)
	/** The one rule of it: 'apply' reads it, and so does a draw that must know whether it has such a run.
	 **/
	static bool HasMaterial(const ccMaterialSet* materials, int index)
	{
		return materials && index >= 0 && static_cast<std::size_t>(index) < materials->size();
	}

	//! Sets the state of a run of the material index 'index': the texture, the program and the material
	/** A draw with no material and no texture shown has no material state: the call only gives the proof.
	 **/
	[[nodiscard]] Applied apply(int index);

  private:
	//! The texture ID of a material of the set (asked once per draw and per material)
	GLuint textureId(std::size_t index);

	//! Binds a display program and sets its uniforms
	static void UseProgram(QOpenGLFunctions_2_1* glFunc, QOpenGLShaderProgram& prog, bool textured, QOpenGLTexture* lutTex);

	QOpenGLFunctions_2_1*  m_glFunc;
	const CC_DRAW_CONTEXT& m_context;
	const ccMaterialSet*   m_materials;
	//! Whether the draw shows materials or textures (else 'apply' sets no state)
	bool m_hasMaterialState;
	bool m_showTextures;
	bool m_light;
	bool m_colorOverridden;
	//! Whether the look is the one of the upstream shader path (else: of the upstream glBegin loop)
	bool                  m_shaderLook;
	QOpenGLShaderProgram& m_prog;
	QOpenGLShaderProgram* m_progNoTexture;
	QOpenGLTexture*       m_lutTex;
	QOpenGLShaderProgram* m_bound;
	//! Whether a run turned GL_TEXTURE_2D on, on unit 0
	bool m_textureOn = false;
	//! The texture bound on unit 0 by a run (0 with 'm_textureOn' false: none)
	GLuint              m_texture = 0;
	GLfloat             m_baseColor[4]{};
	GLfloat             m_baseDiffuseFront[4]{};
	GLfloat             m_baseDiffuseBack[4]{};
	std::vector<GLuint> m_textureIds;
};
