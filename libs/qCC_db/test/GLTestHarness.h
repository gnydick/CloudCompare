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
#include "TestMachine.h"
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
    The harness owns its context: the context ends in the destructor only, and the destructor first makes it
    current and releases the static GL resources of qCC_db (releaseProcessStatics: shader programs, textures,
    the per-frame VBOs of the meshes and of the clouds, the texture of each color scale of ccColorScalesManager).
    A test has no release call to make for them (#179, #245).
    A test destroys its objects that hold GL buffers or GL textures (an entity with a GPU cache, a slot, a color
    scale of its own that was drawn) before the harness, with the context of the harness current.
    The destructor checks it: when the last context of a share group ends and GL still has a buffer object or a
    texture object in it, the current test fails (with no running test: qFatal). The check reads GL itself
    (glIsBuffer): the names up to BufferNameQuickScanLimit at each end, and the names up to BufferNameScanLimit when
    a counter of qCC_db says that a buffer of a slot or a chunk VBO of a cloud is alive (the full reading takes
    about 20 ms). For the textures (glIsTexture): the names up to TextureNameScanLimit.
    Unchecked here: a buffer that qCC_db does not count, with a name above BufferNameQuickScanLimit; a texture with
    a name above TextureNameScanLimit.
    The one way past the check is DestroyContextBeforeTestObjects, for a test whose subject is that order.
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

	//! Destroys a harness while objects of the test still hold GL buffers of its context: the check of the destructor is off
	/** Only for a test whose subject is a context that ends before the objects drawn in it (a window closed with
	    its entities alive, a static primitive at the end of the process). Every other test destroys its objects first.
	    The permission is this one destruction: it cannot be given ahead, or to a harness on the stack.
	    \param harness the harness to destroy (null on return)
	**/
	static void DestroyContextBeforeTestObjects(std::unique_ptr<GLTestHarness>& harness);

	//! Creates the surface, the context and the framebuffer. The context is current on return.
	/** \param shareWith optional context to share GL objects with
	    It prints the GL_VENDOR, GL_RENDERER and GL_VERSION strings (qInfo).
	    On a machine that must have all (TestMachine::MustHaveAll: CC_TEST_REQUIRE_GL is "1"), a software renderer
	    is refused.
	    It gives the shader folder (ShaderDir) to qCC_db: ccPointCloud::SetShaderPath.
	    With no usable context, it gives the answer of the running test function (TestMachine::Lacks, #79): the
	    function is skipped with the text of the lack, or fails on a machine that must have all. The caller then
	    returns from the test function: if (!h.create()) CC_GL_SKIP();
	    \return false when no 2.1 compatibility context exists, or when the renderer is refused
	**/
	[[nodiscard]] bool create(QOpenGLContext* shareWith = nullptr);

	//! The text of the lack of a machine with no usable OpenGL context: 'detail' says which part is missing
	/** The text names the missing desktop too, when the machine has none (TestMachine::NoDesktopReason). **/
	static QString NoContextLack(const QString& detail = QString());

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

	//! Largest buffer name that LiveBufferObjectCount reads
	static constexpr unsigned BufferNameScanLimit = 65536;
	//! Largest buffer name that the check of the destructor reads when no counter of qCC_db reports a live buffer
	static constexpr unsigned BufferNameQuickScanLimit = 4096;

	//! Number of buffer objects of the current context (of its share group), as GL itself reports them
	/** It asks GL for each name from 1 to BufferNameScanLimit (glIsBuffer), so it sees every buffer object: those of
	    the slots (ccGLBufferSlot), the per-frame VBOs of the clouds and of the meshes, and the buffers of a test.
	    A name is a buffer object from its first binding to its deletion.
	    Unchecked here: a buffer with a name above the limit is not counted. A reader proves that the count sees the
	    buffers it speaks about (the count grows when they are created).
	    \return the count, or -1 with no current context
	**/
	static int LiveBufferObjectCount();

  private:
	// GLTestHarnessPair releases the statics of its first harness before it creates an unshared second one
	friend struct GLTestHarnessPair;

	//! Makes the context current and releases the static GL resources of qCC_db, which are of its share group
	/** The one place of the test code that lists them. The same three calls as the quit of the application
	    (ccApplicationBase): textures, then the statics of the meshes, then the statics of the clouds.
	    Then one more, which the application does not make: the texture of each color scale of ccColorScalesManager.
	    The contexts of the application are one share group for the whole process; each harness is a group (#245).
	    The context stays current on return.
	    \return false when the harness has no context, or the context cannot be made current (nothing is released)
	**/
	bool releaseProcessStatics();

	//! Number of buffer objects of the current context with a name from 1 to 'lastName' (glIsBuffer); -1 with no current context
	static int CountBufferObjects(unsigned lastName);

	//! Largest texture name that the check of the destructor reads
	static constexpr unsigned TextureNameScanLimit = 4096;

	//! Number of texture objects of the current context with a name from 1 to 'lastName' (glIsTexture); -1 with no current context
	static int CountTextureObjects(unsigned lastName);

	//! Fails the running test (no running test: qFatal) for 'count' objects of a kind ("buffer", "texture") left at the end of the harness
	static void ReportObjectsLeft(int count, const char* kind);

	//! The body of 'render' and 'renderWithView': no matrices given means the fit view of 'render'
	QImage renderImpl(ccHObject& entity, const ccGLMatrixd* projection, const ccGLMatrixd* modelView);

	//! Buffer objects that the context had after 'create', names up to BufferNameQuickScanLimit (none of a test object);
	//! 0 for a context that shares
	int m_ownBufferObjects;
	//! Texture objects that the context had after its creation, before the framebuffer of the harness; 0 for a context that shares
	int m_ownTextureObjects;
	//! Set by DestroyContextBeforeTestObjects only: the destructor does not check the buffer objects left
	bool m_contextEndsFirst;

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
    With Sharing::NotShared, 'createSecond' releases the statics of the first group before it creates the
    second harness, so a draw in the second group creates its own (#179). A test has no release call to make.
    Unchecked here: the test then draws no more in the first harness (a draw there would create the statics
    again in the first group).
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
	[[nodiscard]] bool createFirst();

	//! Creates the second harness. Its context is current on return.
	/** With Sharing::NotShared and a first harness, it first releases the statics of qCC_db in the first group.
	    \return false when GLTestHarness::create fails, with Sharing::Shared and no first harness,
	            or with Sharing::NotShared when the first context cannot be made current
	**/
	[[nodiscard]] bool createSecond(Sharing sharing);
};

//! Ends a GL test function when no GL context exists
/** GLTestHarness::create gave the answer of the function already (TestMachine: a skip, or a failure when the
    environment variable CC_TEST_REQUIRE_GL is "1"). A function with no answer yet gets it here, so a use after
    another refusal (GLTestHarnessPair::createSecond) is no silent pass.
    Use: if (!h.create()) CC_GL_SKIP();
**/
#define CC_GL_SKIP() \
	do \
	{ \
		TestMachine::Lacks(GLTestHarness::NoContextLack(), __FILE__, __LINE__); \
		return; \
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
