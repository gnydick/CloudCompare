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

#include "GLTestHarness.h"

// qCC_db
#include <ccColorScale.h>
#include <ccColorScalesManager.h>
#include <ccGLBufferSlot.h>
#include <ccGLCacheList.h>
#include <ccGLProcessObjects.h>
#include <ccGenericMesh.h>
#include <ccGenericPointCloud.h>
#include <ccMaterial.h>
#include <ccMaterialSet.h>
#include <ccPointCloud.h>

// Qt
#include <QDir>
#include <QOffscreenSurface>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLVersionFunctionsFactory>
#include <QSurfaceFormat>

// System
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
	// Clear color of the framebuffer
	constexpr int ClearRed   = 32;
	constexpr int ClearGreen = 64;
	constexpr int ClearBlue  = 96;

	//! Name of the texture of the Texture mode in the material database
	const char* TextureName = "GLTestHarness.texture";

	//! Adds one textured material to a mesh without materials
	/** \return false if the per-triangle material indexes cannot be reserved
	 **/
	bool AddTexturedMaterial(ccMesh& mesh)
	{
		if (mesh.hasMaterials())
		{
			return true;
		}

		QImage texture(16, 16, QImage::Format_RGB32);
		for (int y = 0; y < texture.height(); ++y)
		{
			for (int x = 0; x < texture.width(); ++x)
			{
				texture.setPixel(x, y, qRgb(40 + x * 13, 250 - y * 11, ((x + y) % 2) * 200 + 30));
			}
		}

		ccMaterial::Shared material(new ccMaterial("GLTestHarness.material"));
		material->setTexture(texture, TextureName, false);

		auto materials = std::make_shared<ccMaterialSet>("GLTestHarness.materials");
		materials->addMaterial(material);
		mesh.setMaterialSet(materials);

		if (!mesh.hasPerTriangleMtlIndexes())
		{
			if (!mesh.reservePerTriangleMtlIndexes())
			{
				return false;
			}
			for (unsigned i = 0; i < mesh.size(); ++i)
			{
				mesh.addTriangleMtlIndex(0);
			}
		}
		mesh.resetHasUniqueMaterial();

		return mesh.hasMaterials();
	}

	//! The route of the harness to the GL texture that a color scale keeps (#245)
	/** A scale builds one texture at its first draw and keeps it (ccColorScale::getTexture), with no look at the
	    context. ccColorScale has no call that drops the texture alone, and the member is protected: this type names
	    it as a derived class does. No object of this type exists.
	**/
	struct ColorScaleTexture : ccColorScale
	{
		//! Destroys the texture of a scale (a GL context of the share group of the texture is current)
		static void Release(ccColorScale& scale)
		{
			(scale.*(&ColorScaleTexture::m_texture)).clear();
		}
	};

	//! Destroys the texture of every scale of the manager: the default scales, and the scales added to it
	/** These scales are one object each for the whole process. The next draw of a scale builds its texture again. **/
	void ReleaseColorScaleTextures()
	{
		if (ccColorScalesManager* manager = ccColorScalesManager::GetUniqueInstance())
		{
			for (const ccColorScale::Shared& scale : manager->map())
			{
				if (scale)
				{
					ColorScaleTexture::Release(*scale);
				}
			}
		}
	}

	//! Whether a GL_RENDERER string names a software renderer
	bool IsSoftwareRenderer(const QString& renderer)
	{
		static const char* const s_names[] = {"GDI Generic", "llvmpipe", "softpipe", "SwiftShader", "Basic Render"};
		for (const char* name : s_names)
		{
			if (renderer.contains(QLatin1String(name), Qt::CaseInsensitive))
			{
				return true;
			}
		}
		return false;
	}
} // namespace

namespace
{
	//! The objects that the harnesses of each live share group drew (the entities given to a render, and their children)
	/** The last harness of a group checks them all: also those that a harness of the group that ended before drew. **/
	std::unordered_map<const QOpenGLContextGroup*, std::vector<ccGLCacheList::Owner>>& DrawnOwnersOfGroups()
	{
		static std::unordered_map<const QOpenGLContextGroup*, std::vector<ccGLCacheList::Owner>> s_owners;
		return s_owners;
	}
} // namespace

GLTestHarness::GLTestHarness()
    : m_ownBufferObjects(0)
    , m_ownTextureObjects(0)
    , m_contextEndsFirst(false)
    , m_gl(nullptr)
{
	m_drawContext.drawingFlags = CC_DRAW_3D;
	m_drawContext.display      = nullptr;
	m_drawContext.glW          = ImageSize;
	m_drawContext.glH          = ImageSize;
}

GLTestHarness::~GLTestHarness()
{
	// the end of the last context of a share group is the end of its buffers
	const bool lastOfGroup = (m_context && m_context->shareGroup()->shares().size() == 1);
	// read before any release: the names of this context can be large when a store held buffers
	const bool     countedLive = (ccGLBufferSlot::LiveBufferCount() != 0 || ccGLBufferTestHooks::cloudChunkVBOsAlive.load() != 0);
	const unsigned lastName    = countedLive ? BufferNameScanLimit : BufferNameQuickScanLimit;

	// the objects that the harnesses of the group drew: the list ends with the group
	std::vector<ccGLCacheList::Owner> drawnOwners;
	if (lastOfGroup)
	{
		const auto it = DrawnOwnersOfGroups().find(m_context->shareGroup());
		if (it != DrawnOwnersOfGroups().end())
		{
			drawnOwners = std::move(it->second);
			DrawnOwnersOfGroups().erase(it);
		}
	}

	if (!m_context || !m_surface || !m_context->makeCurrent(m_surface.get()))
	{
		return;
	}

	// an object that a harness of this group drew and that still holds GPU bytes at the end of its share group: the test (or
	// the product code that it ran) did not destroy it. The release of its stores says so, with its bytes (#179).
	// The stores that qCC_db keeps for the process (the normal symbol of a plane) are of objects that no test gave
	// to 'render': they do not count here, and the end of the context releases them (#262)
	std::size_t bytesOfDrawnObjects = 0;
	if (lastOfGroup && !m_contextEndsFirst)
	{
		bytesOfDrawnObjects = ccGLCacheList::ReleaseOwnedBy(drawnOwners);
	}

	static_cast<void>(releaseStatics());
	m_fbo.reset();
	m_context->doneCurrent();

	// The GL objects die with the last context of their share group. The list of the GPU stores releases the stores
	// of the group when that context ends (QOpenGLContext::aboutToBeDestroyed); this connection is made after the
	// one of the list, so it runs after it: what GL still has then is no object of qCC_db, so it is of the test
	// (every name is read only when qCC_db counted a live buffer: that reading is slow)
	int left         = 0;
	int texturesLeft = 0;
	if (lastOfGroup)
	{
		QOpenGLContext*    context = m_context.get();
		QOffscreenSurface* surface = m_surface.get();
		const int          ownBufferObjects  = m_ownBufferObjects;
		const int          ownTextureObjects = m_ownTextureObjects;
		QObject::connect(
		    context, &QOpenGLContext::aboutToBeDestroyed, context, [&left, &texturesLeft, context, surface, lastName, ownBufferObjects, ownTextureObjects]()
		    {
			    // making the context current also deletes the buffers that were released with no current context
			    if (context->makeCurrent(surface))
			    {
				    left = CountBufferObjects(lastName) - ownBufferObjects;
				    // the same for the texture objects (#245): the one of the framebuffer is gone, those of qCC_db are released
				    texturesLeft = CountTextureObjects(TextureNameScanLimit) - ownTextureObjects;
				    context->doneCurrent();
			    } },
		    Qt::DirectConnection);
	}
	m_context.reset();

	if (m_contextEndsFirst)
	{
		return;
	}
	if (bytesOfDrawnObjects > 0)
	{
		ReportLeftAtEnd(QByteArray::number(static_cast<qulonglong>(bytesOfDrawnObjects)) + " byte(s) of GPU stores of objects that a harness of the share group drew are held at the end of the group");
	}
	if (left > 0)
	{
		ReportLeftAtEnd(QByteArray::number(left) + " GL buffer object(s) of test objects outlive the context of the harness (the names 1 to " + QByteArray::number(lastName) + " were read)");
	}
	if (texturesLeft > 0)
	{
		ReportLeftAtEnd(QByteArray::number(texturesLeft) + " GL texture object(s) of test objects outlive the context of the harness (the names 1 to " + QByteArray::number(TextureNameScanLimit) + " were read)");
	}
}

void GLTestHarness::DestroyContextBeforeTestObjects(std::unique_ptr<GLTestHarness>& harness)
{
	if (harness)
	{
		harness->m_contextEndsFirst = true;
		harness.reset();
	}
}

void GLTestHarness::ReportLeftAtEnd(const QByteArray& found)
{
	const QByteArray what = found + ": destroy the objects first, or, when that order is the subject of the test, "
	                                "end the harness with GLTestHarness::DestroyContextBeforeTestObjects";
	if (QTest::currentTestFunction())
	{
		// a failure of the running test (a verification, so a self-test can expect it: QEXPECT_FAIL)
		QTest::qVerify(false, "no GL object of the test is left at the end of the harness", what.constData(), __FILE__, __LINE__);
	}
	else
	{
		// no test to fail (a bench program): the same in every build type
		qFatal("GLTestHarness: %s", what.constData());
	}
}

bool GLTestHarness::releaseStatics()
{
	if (!m_context || !m_surface || !m_context->makeCurrent(m_surface.get()))
	{
		return false;
	}

	// the function of the product: this file names no part of it (CheckGLContextEndRelease.cmake)
	ccGLProcessObjects::Release();
	// the texture of each scale of the manager: the application has no such call, its contexts are one share group
	// that lives as long as the scales (#245)
	ReleaseColorScaleTextures();
	return true;
}

void GLTestHarness::recordDrawn(const ccHObject& entity)
{
	std::vector<ccGLCacheList::Owner>& drawn = DrawnOwnersOfGroups()[m_context->shareGroup()];
	const ccGLCacheList::Owner         owner(&entity);
	if (std::find(drawn.begin(), drawn.end(), owner) == drawn.end())
	{
		drawn.push_back(owner);
	}
	for (unsigned i = 0; i < entity.getChildrenNumber(); ++i)
	{
		recordDrawn(*entity.getChild(i));
	}
}

QString GLTestHarness::NoContextLack(const QString& detail /*=QString()*/)
{
	QString lack = QStringLiteral("No OpenGL 2.1 compatibility context");
	if (!detail.isEmpty())
	{
		lack += QStringLiteral(": ") + detail;
	}
	const QString noDesktop = TestMachine::NoDesktopReason();
	if (!noDesktop.isEmpty())
	{
		lack += QStringLiteral(" (") + noDesktop + QStringLiteral(")");
	}
	return lack;
}

//! The answer of the running test function for a machine with no usable OpenGL context (#79)
/** \return false: the result of GLTestHarness::create
 **/
static bool NoContext(const QString& detail = QString())
{
	TestMachine::Lacks(GLTestHarness::NoContextLack(detail), __FILE__, __LINE__);
	return false;
}

bool GLTestHarness::create(QOpenGLContext* shareWith /*=nullptr*/)
{
	if (m_gl)
	{
		// already created
		makeCurrent();
		return true;
	}

	QSurfaceFormat format;
	format.setRenderableType(QSurfaceFormat::OpenGL);
	format.setVersion(2, 1);
	format.setProfile(QSurfaceFormat::NoProfile);
	format.setDepthBufferSize(24);
	format.setSamples(0);

	auto context = std::make_unique<QOpenGLContext>();
	context->setFormat(format);
	if (shareWith)
	{
		context->setShareContext(shareWith);
	}
	if (!context->create())
	{
		return NoContext();
	}

	auto surface = std::make_unique<QOffscreenSurface>();
	surface->setFormat(context->format());
	surface->create();
	if (!surface->isValid() || !context->makeCurrent(surface.get()))
	{
		return NoContext(QStringLiteral("the context cannot be made current on an offscreen surface"));
	}

	QOpenGLFunctions_2_1* gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_1>(context.get());
	if (!gl)
	{
		// no compatibility profile
		context->doneCurrent();
		return NoContext(QStringLiteral("the context has no compatibility profile"));
	}

	// which implementation draws (the images of two implementations are not comparable)
	auto glString = [gl](GLenum name)
	{
		const GLubyte* text = gl->glGetString(name);
		return text ? QString::fromLatin1(reinterpret_cast<const char*>(text)) : QString("(null)");
	};
	const QString renderer = glString(GL_RENDERER);
	qInfo("GLTestHarness: GL_VENDOR = '%s', GL_RENDERER = '%s', GL_VERSION = '%s'",
	      qPrintable(glString(GL_VENDOR)), qPrintable(renderer), qPrintable(glString(GL_VERSION)));
	if (TestMachine::MustHaveAll() && IsSoftwareRenderer(renderer))
	{
		context->doneCurrent();
		return NoContext(QStringLiteral("GL_RENDERER '%1' is a software renderer").arg(renderer));
	}

	// before the framebuffer, whose texture ends in the destructor before the count of the end
	// (a context that shares sees the textures of its group, which are of test objects)
	const int ownTextureObjects = shareWith ? 0 : CountTextureObjects(TextureNameScanLimit);

	QOpenGLFramebufferObjectFormat fboFormat;
	fboFormat.setAttachment(QOpenGLFramebufferObject::CombinedDepthStencil);
	fboFormat.setInternalTextureFormat(GL_RGBA8);
	fboFormat.setSamples(0);
	auto fbo = std::make_unique<QOpenGLFramebufferObject>(ImageSize, ImageSize, fboFormat);
	if (!fbo->isValid())
	{
		fbo.reset();
		context->doneCurrent();
		return NoContext(QStringLiteral("the context has no framebuffer object"));
	}
	fbo->release();

	m_surface                = std::move(surface);
	m_context                = std::move(context);
	m_fbo                    = std::move(fbo);
	m_gl                     = gl;
	m_drawContext.qGLContext = m_context.get();
	// (a context that shares sees the buffers of its group, which are of test objects)
	m_ownBufferObjects       = shareWith ? 0 : CountBufferObjects(BufferNameQuickScanLimit);
	m_ownTextureObjects      = ownTextureObjects;

	// the shader programs that qCC_db loads from files (the normal lines) come from the shader folder of the source tree
	ccPointCloud::SetShaderPath(ShaderDir());

	return true;
}

QString GLTestHarness::ShaderDir()
{
	return QString::fromUtf8(CC_TEST_SHADER_DIR);
}

void GLTestHarness::makeCurrent()
{
	if (m_context && m_surface)
	{
		m_context->makeCurrent(m_surface.get());
	}
}

void GLTestHarness::doneCurrent()
{
	if (m_context)
	{
		m_context->doneCurrent();
	}
}

CC_DRAW_CONTEXT& GLTestHarness::context()
{
	return m_drawContext;
}

QOpenGLFunctions_2_1* GLTestHarness::gl()
{
	return m_gl;
}

bool GLTestHarnessPair::createFirst()
{
	first = std::make_unique<GLTestHarness>();
	if (!first->create())
	{
		first.reset();
		return false;
	}
	return true;
}

bool GLTestHarnessPair::createSecond(Sharing sharing)
{
	QOpenGLContext* shareWith = nullptr;
	if (sharing == Sharing::Shared)
	{
		shareWith = first ? first->context().qGLContext : nullptr;
		if (!shareWith)
		{
			return false;
		}
	}
	else if (first && !first->releaseStatics())
	{
		// the statics of the first group would stay, and a draw in the second group would use them
		return false;
	}

	second = std::make_unique<GLTestHarness>();
	if (!second->create(shareWith))
	{
		second.reset();
		return false;
	}
	return true;
}

QImage GLTestHarness::BlankImage()
{
	QImage image(ImageSize, ImageSize, QImage::Format_RGBA8888);
	image.fill(QColor(ClearRed, ClearGreen, ClearBlue, 255));
	return image;
}

double GLTestHarness::DrawnFraction(const QImage& image)
{
	if (image.isNull())
	{
		return 0.0;
	}

	const QImage rgba  = image.convertToFormat(QImage::Format_RGBA8888);
	qsizetype    drawn = 0;
	for (int y = 0; y < rgba.height(); ++y)
	{
		const uchar* row = rgba.constScanLine(y);
		for (int x = 0; x < rgba.width(); ++x)
		{
			const uchar* pixel = row + x * 4;
			if (pixel[0] != ClearRed || pixel[1] != ClearGreen || pixel[2] != ClearBlue)
			{
				++drawn;
			}
		}
	}

	return static_cast<double>(drawn) / (static_cast<double>(rgba.width()) * rgba.height());
}

ccBBox GLTestHarness::DrawnBox(ccHObject& entity)
{
	// the box that the display fits its view to (ccGLWindowInterface::getVisibleObjectsBB): the display box,
	// with the GL features (the cubes of an octree, not only its points) and the GL transformations of the children
	ccBBox box = entity.getDisplayBB_recursive(true);
	// 'draw' applies the entity's own GL transformation, and none of its ancestors'
	if (box.isValid() && entity.isGLTransEnabled())
	{
		box = box * entity.getGLTransformation();
	}
	return box;
}

QImage GLTestHarness::render(ccHObject& entity)
{
	return renderImpl(entity, nullptr, nullptr);
}

QImage GLTestHarness::renderWithView(ccHObject& entity, const ccGLMatrixd& projection, const ccGLMatrixd& modelView)
{
	return renderImpl(entity, &projection, &modelView);
}

QImage GLTestHarness::renderImpl(ccHObject& entity, const ccGLMatrixd* projection, const ccGLMatrixd* modelView)
{
	// a render that does not draw reports no view (never the view of an older render)
	// (a render with given matrices reports none: the view rule is the test's to assert on its fit view)
	m_lastView = OrthoViewVolume{};

	if (!m_gl)
	{
		return {};
	}

	// the end of the harness asks these objects for the GPU bytes that they still hold
	recordDrawn(entity);

	makeCurrent();
	if (!m_fbo->bind())
	{
		return {};
	}

	m_gl->glViewport(0, 0, ImageSize, ImageSize);
	m_gl->glClearColor(ClearRed / 255.0f, ClearGreen / 255.0f, ClearBlue / 255.0f, 1.0f);
	m_gl->glClearDepth(1.0);
	m_gl->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	m_gl->glEnable(GL_DEPTH_TEST);

	m_gl->glMatrixMode(GL_PROJECTION);
	m_gl->glLoadIdentity();
	m_gl->glMatrixMode(GL_MODELVIEW);
	m_gl->glLoadIdentity();

	// the 'sun' light (the display does the same before it draws the entities)
	if (MACRO_LightIsEnabled(m_drawContext))
	{
		const GLfloat position[4] = {0.3f, 0.4f, 1.0f, 0.0f};
		const GLfloat diffuse[4]  = {1.0f, 1.0f, 1.0f, 1.0f};
		const GLfloat ambient[4]  = {0.2f, 0.2f, 0.2f, 1.0f};
		const GLfloat specular[4] = {0.5f, 0.5f, 0.5f, 1.0f};
		m_gl->glLightfv(GL_LIGHT0, GL_POSITION, position);
		m_gl->glLightfv(GL_LIGHT0, GL_DIFFUSE, diffuse);
		m_gl->glLightfv(GL_LIGHT0, GL_AMBIENT, ambient);
		m_gl->glLightfv(GL_LIGHT0, GL_SPECULAR, specular);
		m_gl->glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, GL_TRUE);
		m_gl->glEnable(GL_LIGHT0);
	}
	else
	{
		m_gl->glDisable(GL_LIGHT0);
	}

	const ccBBox box = DrawnBox(entity);
	if (box.isValid() && projection && modelView)
	{
		m_gl->glMatrixMode(GL_PROJECTION);
		m_gl->glLoadMatrixd(projection->data());
		m_gl->glMatrixMode(GL_MODELVIEW);
		m_gl->glLoadMatrixd(modelView->data());

		entity.draw(m_drawContext);
	}
	else if (box.isValid())
	{
		// orthographic view on the drawn box, with a margin of 5% on each side
		const OrthoViewVolume view = OrthoFitVolume(box);
		m_gl->glMatrixMode(GL_PROJECTION);
		m_gl->glOrtho(view.minCorner.x, view.maxCorner.x,
		              view.minCorner.y, view.maxCorner.y,
		              -view.maxCorner.z, -view.minCorner.z);
		m_gl->glMatrixMode(GL_MODELVIEW);

		m_lastView = view;

		entity.draw(m_drawContext);
	}

	m_gl->glFinish();

	// read back (GL gives the bottom row first)
	std::vector<unsigned char> pixels(static_cast<size_t>(ImageSize) * ImageSize * 4);
	m_gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
	m_gl->glReadPixels(0, 0, ImageSize, ImageSize, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	m_fbo->release();

	QImage image(ImageSize, ImageSize, QImage::Format_RGBA8888);
	for (int y = 0; y < ImageSize; ++y)
	{
		std::memcpy(image.scanLine(y), pixels.data() + static_cast<size_t>(ImageSize - 1 - y) * ImageSize * 4, static_cast<size_t>(ImageSize) * 4);
	}

	const QString dumpDir = qEnvironmentVariable("CC_TEST_DUMP_DIR");
	const QString name    = entity.getName();
	if (!dumpDir.isEmpty() && !name.isEmpty())
	{
		if (!QDir().mkpath(dumpDir) || !image.save(QDir(dumpDir).filePath(name + ".png"), "PNG"))
		{
			qCritical("GLTestHarness: cannot write '%s.png' in '%s'", qPrintable(name), qPrintable(dumpDir));
			return {};
		}
	}

	return image;
}

GLint GLTestHarness::arrayBufferBinding()
{
	GLint binding = -1;
	if (m_gl)
	{
		m_gl->glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &binding);
	}
	return binding;
}

GLint GLTestHarness::elementArrayBufferBinding()
{
	GLint binding = -1;
	if (m_gl)
	{
		m_gl->glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING, &binding);
	}
	return binding;
}

int GLTestHarness::LiveBufferObjectCount()
{
	return CountBufferObjects(BufferNameScanLimit);
}

int GLTestHarness::CountBufferObjects(unsigned lastName)
{
	QOpenGLContext* current = QOpenGLContext::currentContext();
	if (!current)
	{
		return -1;
	}

	// the functions of the context itself: they stay valid until the end of its destruction (see QOpenGLContext::aboutToBeDestroyed)
	QOpenGLFunctions* gl    = current->functions();
	int               count = 0;
	for (GLuint name = 1; name <= lastName; ++name)
	{
		if (gl->glIsBuffer(name) == GL_TRUE)
		{
			++count;
		}
	}
	return count;
}

int GLTestHarness::CountTextureObjects(unsigned lastName)
{
	QOpenGLContext* current = QOpenGLContext::currentContext();
	if (!current)
	{
		return -1;
	}

	QOpenGLFunctions* gl    = current->functions();
	int               count = 0;
	for (GLuint name = 1; name <= lastName; ++name)
	{
		if (gl->glIsTexture(name) == GL_TRUE)
		{
			++count;
		}
	}
	return count;
}

const std::array<Mode, 12>& allModes()
{
	static const std::array<Mode, 12> s_modes = {Mode::NoColor, Mode::RGB, Mode::SF, Mode::VertexNormals, Mode::TriNormals, Mode::Picking, Mode::Wire, Mode::Texture, Mode::ColorOverride, Mode::Stipple, Mode::ClipPlane, Mode::GLTransform};
	return s_modes;
}

const char* modeName(Mode mode)
{
	switch (mode)
	{
	case Mode::NoColor:
		return "NoColor";
	case Mode::RGB:
		return "RGB";
	case Mode::SF:
		return "SF";
	case Mode::VertexNormals:
		return "VertexNormals";
	case Mode::TriNormals:
		return "TriNormals";
	case Mode::Picking:
		return "Picking";
	case Mode::Wire:
		return "Wire";
	case Mode::Texture:
		return "Texture";
	case Mode::ColorOverride:
		return "ColorOverride";
	case Mode::Stipple:
		return "Stipple";
	case Mode::ClipPlane:
		return "ClipPlane";
	case Mode::GLTransform:
		return "GLTransform";
	}
	return "Unknown";
}

void addModeRows()
{
	QTest::addColumn<Mode>("mode");
	for (Mode mode : allModes())
	{
		QTest::newRow(modeName(mode)) << mode;
	}
}

bool applyMode(ccMesh& mesh, CC_DRAW_CONTEXT& ctx, Mode mode)
{
	// common state
	ctx.drawingFlags = CC_DRAW_3D;
	ctx.entityPicking.reset();

	if (ccGenericPointCloud* vertices = mesh.getAssociatedCloud())
	{
		vertices->setEnabled(false);
	}

	mesh.setEnabled(true);
	mesh.setVisible(true);
	mesh.showColors(false);
	mesh.showSF(false);
	mesh.showNormals(false); // per-vertex and per-triangle
	mesh.showMaterials(false);
	mesh.showWired(false);
	mesh.enableStippling(false);
	mesh.enableTempColor(false);
	mesh.resetGLTransformation();
	mesh.removeAllClipPlanes();

	const CCVector3 center = mesh.getOwnBB().getCenter();

	switch (mode)
	{
	case Mode::NoColor:
		break;

	case Mode::RGB:
		mesh.showColors(true);
		break;

	case Mode::SF:
		mesh.showSF(true);
		break;

	case Mode::VertexNormals:
		mesh.showNormals(true);
		mesh.showTriNorms(false);
		ctx.drawingFlags |= CC_LIGHT_ENABLED;
		break;

	case Mode::TriNormals:
		mesh.showNormals(true);
		ctx.drawingFlags |= CC_LIGHT_ENABLED;
		break;

	case Mode::Picking:
		ctx.drawingFlags |= CC_ENTITY_PICKING;
		break;

	case Mode::Wire:
		mesh.showColors(true);
		mesh.showWired(true);
		break;

	case Mode::Texture:
		if (!AddTexturedMaterial(mesh))
		{
			return false;
		}
		mesh.showMaterials(true);
		break;

	case Mode::ColorOverride:
		mesh.showColors(true);
		mesh.setTempColor(ccColor::Rgba(255, 128, 0, 255), true);
		break;

	case Mode::Stipple:
		mesh.showColors(true);
		mesh.enableStippling(true);
		break;

	case Mode::ClipPlane:
	{
		// keeps the half of the box where x + y is above the value at the center
		mesh.showColors(true);
		ccClipPlane plane;
		plane.equation = Tuple4Tpl<double>(1.0, 1.0, 0.0, -(static_cast<double>(center.x) + center.y));
		mesh.addClipPlanes(plane);
		break;
	}

	case Mode::GLTransform:
	{
		// rotation of 30 degrees about the Z axis of the box center
		mesh.showColors(true);
		ccGLMatrix rotation;
		rotation.initFromParameters(static_cast<float>(M_PI / 6.0), CCVector3(0, 0, 1), CCVector3(0, 0, 0));
		rotation.setTranslation(center - rotation * center);
		mesh.setGLTransformation(rotation);
		break;
	}
	}

	return true;
}
