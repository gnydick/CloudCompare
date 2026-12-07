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

// qCC_db
#include <ccGLDrawContext.h>
#include <ccGLMatrix.h>
#include <ccHObject.h>
#include <ccMesh.h>

// Local
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QTest>

// System
#include <array>
#include <memory>

class QOffscreenSurface;
class QOpenGLFramebufferObject;

//! Offscreen OpenGL 2.1 context with a framebuffer, for the tests that draw
/** The process needs a QGuiApplication (QTEST_MAIN gives one).
    The destructor makes the context current, releases the static GL resources of qCC_db
    (shader programs, per-frame VBOs, textures), then releases the context.
    Destroy every entity that owns GL objects before the harness.
    Keep one harness alive at a time: the destructor releases process statics of qCC_db,
    and a draw in another live harness would use them. A harness created with 'shareWith'
    is the one exception (the statics are created again on the next draw).
**/
class GLTestHarness
{
  public:
	//! Width and height of the framebuffer (pixels)
	static constexpr int ImageSize = 256;

	GLTestHarness();
	~GLTestHarness();

	GLTestHarness(const GLTestHarness&)            = delete;
	GLTestHarness& operator=(const GLTestHarness&) = delete;

	//! Creates the surface, the context and the framebuffer. The context is current on return.
	/** \param shareWith optional context to share GL objects with
	    It prints the GL_VENDOR, GL_RENDERER and GL_VERSION strings (qInfo).
	    When the environment variable CC_TEST_REQUIRE_GL is "1", a software renderer is refused.
	    It gives the shader folder (ShaderDir) to qCC_db: ccPointCloud::SetShaderPath.
	    \return false when no 2.1 compatibility context exists, or when the renderer is refused
	**/
	bool create(QOpenGLContext* shareWith = nullptr);

	//! The shader folder of the source tree of this build (qCC/shaders; set by CMake: CC_TEST_SHADER_DIR)
	static QString ShaderDir();

	//! Makes the context current on the calling thread
	void makeCurrent();
	//! Releases the context from the calling thread
	void doneCurrent();

	//! The draw context (drawingFlags = CC_DRAW_3D; display = nullptr; qGLContext = the context of the harness)
	CC_DRAW_CONTEXT& context();

	//! The GL functions of the context (nullptr before a successful 'create')
	QOpenGLFunctions_2_1* gl();

	//! The box that 'render' fits its view to: all that the entity and its enabled children draw
	/** The display box of the entity (ccHObject::getDisplayBB_recursive, as the 3D view uses it), in the frame
	    that 'render' draws in. It holds the display-only parts (the cubes of an octree, not only its points)
	    and follows the GL transformations of the entity and of its children.
	    The one source of that box: 'render' and the view rule check (RenderWithViewRule) both read it.
	**/
	static ccBBox DrawnBox(ccHObject& entity);

	//! Clears a 256 x 256 FBO, sets an orthographic view on the entity's drawn box (DrawnBox), draws, reads back.
	/** The view looks down the Z axis. X and Y are scaled separately, so the box fills the image.
	    The context stays current on return.
	    When the environment variable CC_TEST_DUMP_DIR is set and the entity has a name,
	    the image is also written to '<CC_TEST_DUMP_DIR>/<name>.png'.
	    \return the image (format RGBA8888, first row on top), or a null image if the harness
	            has no context or the PNG file cannot be written
	**/
	QImage render(ccHObject& entity);

	//! Clears the FBO, loads the two matrices as they are, draws, reads back. For a partial view.
	/** Same framebuffer, clear color, light and dump file as 'render'.
	    The view rule is not checked: 'lastView' reports no view after this call, so RenderWithViewRule
	    refuses the image. A test builds its matrices from the fit view of a 'render' that passed
	    the rule (ZoomedTowardPivot of 'lastView'), and asserts that view first.
	    \param projection loaded in GL_PROJECTION
	    \param modelView loaded in GL_MODELVIEW
	    \return the image, or a null image when GL fails or the PNG file cannot be written
	**/
	QImage renderWithView(ccHObject& entity, const ccGLMatrixd& projection, const ccGLMatrixd& modelView);

	//! The view volume of the last 'render' (valid = false before any, and when the last one did not draw)
	/** The view rule check (CheckOrthoViewHoldsBox) reads it. **/
	const OrthoViewVolume& lastView() const
	{
		return m_lastView;
	}

	//! The image that 'render' gives when nothing is drawn
	static QImage BlankImage();

	//! Fraction (0 to 1) of the pixels of an image that differ from the clear color
	/** \return 0 for a null image
	 **/
	static double DrawnFraction(const QImage& image);

	//! Current GL_ARRAY_BUFFER binding
	GLint arrayBufferBinding();
	//! Current GL_ELEMENT_ARRAY_BUFFER binding
	GLint elementArrayBufferBinding();

  private:
	//! The body of 'render' and 'renderWithView': no matrices given means the fit view of 'render'
	QImage renderImpl(ccHObject& entity, const ccGLMatrixd* projection, const ccGLMatrixd* modelView);

	std::unique_ptr<QOffscreenSurface>        m_surface;
	std::unique_ptr<QOpenGLContext>           m_context;
	std::unique_ptr<QOpenGLFramebufferObject> m_fbo;
	QOpenGLFunctions_2_1*                     m_gl;
	CC_DRAW_CONTEXT                           m_drawContext;
	OrthoViewVolume                           m_lastView;
};

//! Draws an entity (GLTestHarness::render) and checks the view rule on the view of that render
/** The box of the rule is the box that 'render' fits: GLTestHarness::DrawnBox.
    \return the image, or a null image when GL fails or the rule does not hold (the reason goes to qWarning)
**/
inline QImage RenderWithViewRule(GLTestHarness& h, ccHObject& entity)
{
	const QImage  image = h.render(entity);
	const QString why   = CheckOrthoViewHoldsBox(h.lastView(), GLTestHarness::DrawnBox(entity));
	if (!why.isEmpty())
	{
		qWarning("view rule: %s", qPrintable(why));
		return {};
	}
	return image;
}

//! Two harnesses, for the tests of GL objects that change context or outlive one
/** Shared setup of the share-group tests and of the tests that delete with no context.
    Both harnesses are on the heap, so a test can destroy one before the objects it built
    ('first.reset()'). The second one is destroyed first.
    A draw creates process statics of qCC_db in one share group (see GLTestHarness).
    With Sharing::NotShared, a test may draw in the second harness only after the statics of the
    first group are released: it destroys the first harness, or, with the first context current,
    it calls ccGenericMesh::ReleaseOpenGLRessources() and ccMaterial::ReleaseTextures()
    before it creates the second one. It then draws no more in the first harness.
**/
struct GLTestHarnessPair
{
	//! Whether the second context shares its GL objects with the first one
	enum class Sharing
	{
		Shared,
		NotShared
	};

	std::unique_ptr<GLTestHarness> first;
	std::unique_ptr<GLTestHarness> second;

	//! Creates the first harness. Its context is current on return.
	/** \return false when GLTestHarness::create fails (the caller skips: CC_GL_SKIP)
	 **/
	bool createFirst();

	//! Creates the second harness. Its context is current on return.
	/** \return false when GLTestHarness::create fails, or with Sharing::Shared and no first harness
	 **/
	bool createSecond(Sharing sharing);
};

//! Skips a GL test when no GL context exists
/** Fails the test instead when the environment variable CC_TEST_REQUIRE_GL is "1".
    Use: if (!h.create()) CC_GL_SKIP();
**/
#define CC_GL_SKIP() \
	do \
	{ \
		if (qgetenv("CC_TEST_REQUIRE_GL") == "1") \
		{ \
			QFAIL("No OpenGL 2.1 compatibility context, and CC_TEST_REQUIRE_GL is 1"); \
		} \
		else \
		{ \
			QSKIP("No OpenGL 2.1 compatibility context"); \
		} \
	} while (false)

//! Display modes of a mesh
/** Wire, Stipple, ClipPlane and GLTransform also show the RGB colors, so the picture has content.
    VertexNormals and TriNormals also set the light flag.
**/
enum class Mode
{
	NoColor,
	RGB,
	SF,
	VertexNormals,
	TriNormals,
	Picking,
	Wire,
	Texture,
	ColorOverride,
	Stipple,
	ClipPlane,
	GLTransform
};

Q_DECLARE_METATYPE(Mode)

//! Every mode, in declaration order
const std::array<Mode, 12>& allModes();

//! Name of a mode (also the name of its PNG file)
const char* modeName(Mode mode);

//! Adds the column "mode" and one row per mode to the current data-driven test
void addModeRows();

//! Sets the display state of the mesh and the flags of the context for one mode
/** It first resets the state that any mode changes, so it can be called more than once.
    It disables the vertices cloud, so only the mesh is drawn.
    Texture adds one textured material to a mesh without materials.
    Picking resets the picking table of the context, so the picking color is the same on each call.
    \return false if the Texture mode cannot add its material (not enough memory)
**/
bool applyMode(ccMesh& mesh, CC_DRAW_CONTEXT& ctx, Mode mode);
