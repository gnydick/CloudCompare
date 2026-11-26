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
#include <ccHObject.h>
#include <ccMesh.h>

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
	    \return false when no 2.1 compatibility context exists
	**/
	bool create(QOpenGLContext* shareWith = nullptr);

	//! Makes the context current on the calling thread
	void makeCurrent();
	//! Releases the context from the calling thread
	void doneCurrent();

	//! The draw context (drawingFlags = CC_DRAW_3D; display = nullptr; qGLContext = the context of the harness)
	CC_DRAW_CONTEXT& context();

	//! The GL functions of the context (nullptr before a successful 'create')
	QOpenGLFunctions_2_1* gl();

	//! Clears a 256 x 256 FBO, sets an orthographic view on the entity's box, draws, reads back.
	/** The view looks down the Z axis. X and Y are scaled separately, so the box fills the image.
	    The context stays current on return.
	    When the environment variable CC_TEST_DUMP_DIR is set and the entity has a name,
	    the image is also written to '<CC_TEST_DUMP_DIR>/<name>.png'.
	    \return the image (format RGBA8888, first row on top), or a null image if the harness
	            has no context or the PNG file cannot be written
	**/
	QImage render(ccHObject& entity);

	//! The image that 'render' gives when nothing is drawn
	static QImage BlankImage();

	//! Current GL_ARRAY_BUFFER binding
	GLint arrayBufferBinding();
	//! Current GL_ELEMENT_ARRAY_BUFFER binding
	GLint elementArrayBufferBinding();

  private:
	std::unique_ptr<QOffscreenSurface>        m_surface;
	std::unique_ptr<QOpenGLContext>           m_context;
	std::unique_ptr<QOpenGLFramebufferObject> m_fbo;
	QOpenGLFunctions_2_1*                     m_gl;
	CC_DRAW_CONTEXT                           m_drawContext;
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
**/
void applyMode(ccMesh& mesh, CC_DRAW_CONTEXT& ctx, Mode mode);
