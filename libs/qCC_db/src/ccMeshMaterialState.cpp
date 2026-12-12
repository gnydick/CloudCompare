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

#include "../include/ccMeshMaterialState.h"

// Local
#include "../include/ccGLProgramUniforms.h"
#include "../include/ccGLSLHelper.h"
#include "../include/ccMaterial.h"

// Qt
#include <QOpenGLFunctions_2_1>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>

// System
#include <limits>
#include <new>
#include <optional>

namespace
{
	//! A texture ID that is not asked yet
	constexpr GLuint UnknownTexture = std::numeric_limits<GLuint>::max();
} // namespace

//! Binds a display program and sets its uniforms: the texture on unit 0 (a program with the texture attribute),
//! the light and the normal LUT on unit 1 (when 'lutTex' is not null). The one place that sets them.
/** The bind (glUseProgram) is made at each draw: the draw releases its program at its end, so the draws that follow
    (bounding boxes, labels, other entities) never draw with it (#59: a skip that changes a pixel is not done).
    The uniforms cost no GL call when the program already holds their values: a program keeps them while it is not
    bound (ccGLProgramUniforms, through the ccGLSL setters).
**/
void ccMeshMaterialState::UseProgram(QOpenGLFunctions_2_1* glFunc, QOpenGLShaderProgram& prog, bool textured, QOpenGLTexture* lutTex)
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

ccMeshMaterialState::ccMeshMaterialState(QOpenGLFunctions_2_1*              glFunc,
                                         const CC_DRAW_CONTEXT&             context,
                                         const ccGenericMesh::DisplayFlags& flags,
                                         const ccMaterialSet*               materials,
                                         bool                               colorOverridden,
                                         QOpenGLShaderProgram&              prog,
                                         QOpenGLShaderProgram*              progNoTexture,
                                         QOpenGLTexture*                    lutTex)
    : m_glFunc(glFunc)
    , m_context(context)
    , m_materials(materials)
    , m_hasMaterialState(flags.applyMaterials || flags.showTextures())
    , m_showTextures(flags.showTextures())
    , m_light(flags.lightIsEnabled)
    , m_colorOverridden(colorOverridden)
    , m_shaderLook(flags.materialLook() == ccGenericMesh::DisplayFlags::MaterialLook::Shader)
    , m_prog(prog)
    , m_progNoTexture(progNoTexture)
    , m_lutTex(lutTex)
    , m_bound(&prog)
{
	UseProgram(m_glFunc, m_prog, m_showTextures, m_lutTex);

	if (m_hasMaterialState)
	{
		if (!m_shaderLook)
		{
			// the base state of the draw, before its first run.
			// The Shader look takes none: its one material gives every run the same state
			m_glFunc->glGetFloatv(GL_CURRENT_COLOR, m_baseColor);
			m_glFunc->glGetMaterialfv(GL_FRONT, GL_DIFFUSE, m_baseDiffuseFront);
			m_glFunc->glGetMaterialfv(GL_BACK, GL_DIFFUSE, m_baseDiffuseBack);
		}
		if (m_showTextures && m_materials)
		{
			try
			{
				m_textureIds.assign(m_materials->size(), UnknownTexture);
			}
			catch (const std::bad_alloc&)
			{
				// no memory: each run asks the material for its texture ID
				m_textureIds.clear();
			}
		}
	}

	if (m_lutTex)
	{
		// bind texture to unit 1 (its uniforms: UseProgram)
		m_glFunc->glActiveTexture(GL_TEXTURE1);
		m_glFunc->glBindTexture(GL_TEXTURE_2D, m_lutTex->textureId());
		// the runs work on unit 0: a texture of a material that is made during the draw is made with unit 0 active
		m_glFunc->glActiveTexture(GL_TEXTURE0);
	}
}

ccMeshMaterialState::~ccMeshMaterialState()
{
	if (m_lutTex)
	{
		m_glFunc->glActiveTexture(GL_TEXTURE1);
		m_glFunc->glBindTexture(GL_TEXTURE_2D, 0);
	}
	if (m_showTextures)
	{
		m_glFunc->glDisable(GL_TEXTURE_2D);
		m_glFunc->glActiveTexture(GL_TEXTURE0);
		m_glFunc->glBindTexture(GL_TEXTURE_2D, 0);
	}
	m_prog.release();
}

GLuint ccMeshMaterialState::textureId(std::size_t index)
{
	if (index >= m_textureIds.size())
	{
		return m_materials->at(index)->getTextureID();
	}
	if (m_textureIds[index] == UnknownTexture)
	{
		m_textureIds[index] = m_materials->at(index)->getTextureID();
	}
	return m_textureIds[index];
}

ccMeshMaterialState::Applied ccMeshMaterialState::apply(int index)
{
	if (!m_hasMaterialState)
	{
		return Applied();
	}

	const bool        valid    = HasMaterial(m_materials, index);
	const ccMaterial* material = valid ? m_materials->at(static_cast<std::size_t>(index)).get() : m_context.defaultMat.get();
	const GLuint      texture  = (m_showTextures && valid) ? textureId(static_cast<std::size_t>(index)) : 0;
	// whether the run draws with a texture on unit 0.
	// The Shader look: whenever textures are shown, also for the ID 0 (the upstream one-material block binds it).
	// The GlBegin look: the bind and unbind rules of glBegin (the ID 0 turns GL_TEXTURE_2D off).
	// Both: a run whose index is not in the set has no texture
	const bool textureOn = valid && (m_shaderLook ? m_showTextures : (texture != 0));

	if (textureOn != m_textureOn || texture != m_texture)
	{
		m_glFunc->glActiveTexture(GL_TEXTURE0);
		if (textureOn)
		{
			m_glFunc->glEnable(GL_TEXTURE_2D);
			m_glFunc->glBindTexture(GL_TEXTURE_2D, texture);
		}
		else
		{
			m_glFunc->glBindTexture(GL_TEXTURE_2D, 0);
			m_glFunc->glDisable(GL_TEXTURE_2D);
		}
		m_textureOn = textureOn;
		m_texture   = texture;
	}

	// the program: with the texture attribute only when the run draws with a texture
	QOpenGLShaderProgram* const prog = (textureOn || !m_progNoTexture) ? &m_prog : m_progNoTexture;
	if (prog != m_bound)
	{
		UseProgram(m_glFunc, *prog, prog == &m_prog && m_showTextures, m_lutTex);
		m_bound = prog;
	}

	// the material, from the base state of the draw.
	// The Shader look: a draw with a texture has no diffuse term (the upstream one-material block).
	// The GlBegin look, light on, a texture: no diffuse term (owner ruling "Keep shader look"). Light off: glColor is
	// the diffuse colour, as glBegin (GL_MODULATE gives diffuse x texture; the shader gives vColor x texture): R1
	const bool skipDiffuse = m_colorOverridden || (textureOn && (m_shaderLook || m_light));
	if (skipDiffuse && !m_shaderLook)
	{
		// (the Shader look has one material: no run before this one set another diffuse term)
		m_glFunc->glColor4fv(m_baseColor);
		m_glFunc->glMaterialfv(GL_FRONT, GL_DIFFUSE, m_baseDiffuseFront);
		m_glFunc->glMaterialfv(GL_BACK, GL_DIFFUSE, m_baseDiffuseBack);
	}
	if (material)
	{
		material->applyGL(m_context.qGLContext, m_light, skipDiffuse);
	}
	return Applied();
}
