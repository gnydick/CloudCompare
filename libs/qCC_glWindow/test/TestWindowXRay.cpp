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
// ##########################################################################

// The X-ray display of a cloud with the GPU cache, the GPU memory budget and the LOD cycle of the clouds of a 3D view:
// - an X-ray cloud draws from its GPU cache, and the picture is the one of the backup path (the cache switch off);
// - a view with no X-ray cloud holds no X-ray buffer; after the X-ray display of a cloud is off again, the view draws
//   as before it was on: same counters, same picture;
// - an edit of the colours, of the scalar field, of its colour scale, of the visibility table or of the points of an
//   X-ray cloud shows at the next paint, with the picture of the backup path;
// - in the paint of an eviction, no pass of an X-ray cloud builds a buffer;
// - a resize of the view during its LOD cycle gives the picture of a view of the new size;
// - an X-ray cloud beside an LOD cloud changes no frame of its LOD cycle, and runs no LOD pass itself;
// - a moving frame draws a uniform sample of the X-ray cloud, with the strength that makes up for the points not drawn;
// - an X-ray cloud that the GPU memory budget refuses draws a uniform sample (no LOD pass), with that strength too;
// - the depths of an X-ray cloud are in the buffer that the hit test of the painted frame reads;
// - a paint with an X-ray cloud is one frame of the GPU memory residency, and the cloud is shown in it;
// - the normal lines of an X-ray cloud are drawn once per paint, with the ordinary objects;
// - the star of the custom light stays at the LOD levels above 0.
// (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
// text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGuiParameters.h>
#include <ccXRaySettings.h>

// qCC_glWindow (the renderer is no public header of the library)
#include "../src/ccXRayRenderer.h"

// qCC_db
#include <ccColorScalesManager.h>
#include <ccGLDecimStep.h>
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>

// qCC_db tests
#include <CloudFixtures.h>
#include <GLCacheTestAccess.h>
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QApplication>
#include <QImage>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint, or for an LOD structure (ms)
	constexpr int WaitMs = 30000;
	//! A cycle of paints has ended when no paint comes for this time (ms): the view asks for the next LOD level 50 ms after a paint
	constexpr int QuietMs = 1000;

	//! A 3D view that records the 'mouse moved' state, the LOD level and the draw statistics of each paint
	class TestWindow : public ccGLWindow
	{
	  public:
		struct Frame
		{
			bool          mouseMoved;
			ccGLDrawStats stats;
			unsigned char lodLevel; //!< the LOD level of the view when the paint started
		};

		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		static TestWindow* Create()
		{
			QSurfaceFormat format = TestWindowFormat();
			return new TestWindow(&format);
		}

		std::vector<Frame> frames;

		//! Whether the view holds the buffers of the X-ray display
		bool hasXRayResources() const
		{
			const ccXRayRenderer* renderer = ccXRayRenderer::Find(*this);
			return renderer && renderer->hasResources();
		}

		//! The 3D layer of one LOD level, drawn to the main FBO over the level before it, as the LOD cycle of the view does
		/** Level 0 draws the background first. No paint of the widget: the picture is read from the main FBO.
		 **/
		QImage renderLODFrame(unsigned char level)
		{
			doMakeCurrent();
			if (!m_fbo && !initFBO(glWidth(), glHeight()))
			{
				return {};
			}
			ccFrameBufferObject* previousFbo = m_activeFbo;
			bindFBO(m_fbo);
			ccQOpenGLFunctions* gl = functions();
			CC_DRAW_CONTEXT     context;
			getContext(context);
			RenderingParams parameters;
			parameters.useFBO      = true;
			parameters.draw3DCross = false;
			if (level == 0)
			{
				gl->glDepthMask(GL_TRUE);
				drawBackground(context, parameters);
			}
			m_currentLODState.level      = level;
			m_currentLODState.inProgress = (level != 0);
			draw3D(context, parameters);
			// draw3D opened the frame of the GPU memory residency
			endResidencyFrame();

			const QImage result = readMainFBO();
			bindFBO(previousFbo);
			m_currentLODState = LODState();
			return result;
		}

		//! The picture of the 3D layer of the last paint: the colours of the main FBO (no text, no trihedron, no symbol of the 2D layer)
		QImage mainFBOPicture()
		{
			doMakeCurrent();
			if (!m_fbo)
			{
				return {};
			}
			ccFrameBufferObject* previousFbo = m_activeFbo;
			const QImage         result      = readMainFBO();
			bindFBO(previousFbo);
			return result;
		}

	  private:
		//! Reads the colours of the main FBO (it stays bound)
		QImage readMainFBO()
		{
			QImage result(glWidth(), glHeight(), QImage::Format_RGBA8888);
			result.fill(Qt::magenta);
			bindFBO(m_fbo);
			ccQOpenGLFunctions* gl = functions();
			gl->glReadBuffer(GL_COLOR_ATTACHMENT0);
			gl->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
			gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
			gl->glReadPixels(0, 0, glWidth(), glHeight(), GL_RGBA, GL_UNSIGNED_BYTE, result.bits());
			return result.mirrored();
		}

	  protected:
		void paintGL() override
		{
			const bool          mouseMoved = m_mouseMoved;
			const unsigned char lodLevel   = m_currentLODState.level;
			ccGLWindow::paintGL();
			frames.push_back({mouseMoved, lastDrawStats(), lodLevel});
		}
	};

	//! One 3D view on the screen, with its own objects (the caller keeps them)
	/** Black background, no light, no pivot symbol, no cross: a picture holds the objects only.
	    The display parameters are of this view only ('minLoDCloudSize': a cloud above it is an LOD cloud).
	**/
	class View
	{
	  public:
		TestWindow* win = nullptr;
		//! The shown view, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		explicit View(unsigned minLoDCloudSize, int width = ViewWidth, int height = ViewHeight)
		{
			win = TestWindow::Create();
			win->setWindowFlag(Qt::FramelessWindowHint, true);
			win->resize(width, height);
			win->move(0, 0);
			win->setAutoPickPivotAtCenter(false); // the pivot stays at the box centre (view rule)

			ccGui::ParamStruct params     = ccGui::Parameters();
			params.backgroundCol          = ccColor::black;
			params.drawBackgroundGradient = false;
			params.displayCross           = false;
			params.minLoDCloudSize        = minLoDCloudSize;
			params.decimateCloudOnMove    = true;
			win->setDisplayParameters(params, true);
			win->setSunLight(false);
			win->setCustomLight(false);
			win->setPivotVisibility(ccGLWindowInterface::PIVOT_HIDE);
		}

		~View()
		{
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent(); // the clouds own GL objects
				// the program of the normal lines is a child object of the GL context of the view that built it:
				// it is released before that context goes (the next view builds it again)
				ccPointCloud::ReleaseShaders();
			}
			for (ccHObject* object : m_objects)
			{
				win->removeFromOwnDB(object);
				// the object outlives the window: no pointer to it may stay
				object->setDisplay_recursive(nullptr);
			}
			delete win;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		//! Adds an object to the view; the objects draw in the order of their addition
		void add(ccHObject* object)
		{
			win->addToOwnDB(object);
			m_objects.push_back(object);
		}

		//! Shows the view, then applies the view rule with a perspective camera on +Z. \return empty, else the reason
		QString showAndFit(const TestDesktop& desktop)
		{
			shown = ShownTestWindow::OnScreen(desktop, *win, WaitMs);
			if (!shown)
			{
				return "the view is not on the screen";
			}
			if (!QTest::qWaitFor([this]()
			                     { return !win->frames.empty(); },
			                     WaitMs))
			{
				return "no paint of the view";
			}
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = true;
			params.objectCenteredView   = true;
			params.viewMat.toIdentity();
			win->setViewportParameters(params);
			const QString why = FitViewToObjects(*win);
			if (!why.isEmpty())
			{
				return "View rule: " + why;
			}
			win->setLODEnabled(true);
			return {};
		}

		//! One paint of the view now, at LOD level 0 (QOpenGLWidget::grabFramebuffer paints at once)
		/** The paint is a paint of the view as the event loop makes it (no capture mode): its statistics are in
		    win->frames.back() and win->lastDrawStats() until the next paint.
		    \return the picture of its 3D layer (the main FBO: no text and no trihedron of the 2D layer)
		**/
		QImage paintNow()
		{
			// as a change of the scene or of the camera: the LOD cycle starts again, the 3D layer is drawn again
			win->redraw();
			win->grabFramebuffer();
			return win->mainFBOPicture();
		}

		//! The frames of the paints that a redraw starts, until no paint comes for QuietMs (the LOD cycle of the view)
		std::vector<TestWindow::Frame> cycleFrames()
		{
			win->frames.clear();
			win->redraw();
			size_t count = 0;
			if (!QTest::qWaitFor([this]()
			                     { return !win->frames.empty(); },
			                     WaitMs))
			{
				return {};
			}
			do
			{
				count = win->frames.size();
			} while (QTest::qWaitFor([this, count]()
			                         { return win->frames.size() > count; },
			                         QuietMs));
			return win->frames;
		}

	  private:
		std::vector<ccHObject*> m_objects;
	};

	//! The cache switch of the clouds for the life of the object (the tests end with the switch on)
	struct CloudCacheSwitch
	{
		explicit CloudCacheSwitch(bool on)
		{
			ccGLCacheTestAccess::SetCloudCacheEnabled(on);
		}
		~CloudCacheSwitch()
		{
			ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		}
		CloudCacheSwitch(const CloudCacheSwitch&)            = delete;
		CloudCacheSwitch& operator=(const CloudCacheSwitch&) = delete;
	};

	//! A grid of n x n x nz points of one colour, 10 units wide, centred on the Z axis, from z0 up
	/** \tparam Cloud the class of the cloud (ccPointCloud, or a class of a test that derives from it) **/
	template <class Cloud = ccPointCloud>
	std::unique_ptr<Cloud> Slab(const QString& name, unsigned n, unsigned nz, PointCoordinateType z0, const ccColor::Rgb& colour)
	{
		std::unique_ptr<Cloud> cloud(new Cloud(name));
		if (!cloud->reserve(n * n * nz))
		{
			return {};
		}
		const PointCoordinateType step = static_cast<PointCoordinateType>(10) / n;
		for (unsigned k = 0; k < nz; ++k)
			for (unsigned j = 0; j < n; ++j)
				for (unsigned i = 0; i < n; ++i)
				{
					cloud->addPoint(CCVector3(i * step - 5, j * step - 5, z0 + k * step));
				}
		if (!cloud->setColor(colour))
		{
			return {};
		}
		cloud->showColors(true);
		return cloud;
	}

	//! Gives the cloud a scalar field (its value grows with the point index) and shows it
	bool ShowRampScalarField(ccPointCloud& cloud)
	{
		const int index = cloud.addScalarField("ramp");
		if (index < 0)
		{
			return false;
		}
		const auto sf = cloud.getScalarField(index);
		if (!sf)
		{
			return false;
		}
		for (unsigned i = 0; i < cloud.size(); ++i)
		{
			sf->setValue(i, static_cast<ScalarType>(i));
		}
		sf->computeMinAndMax();
		cloud.setCurrentDisplayedScalarField(index);
		cloud.showSF(true);
		return true;
	}

	//! The mean of the colour channels of a picture (0..255)
	double MeanLevel(const QImage& image)
	{
		if (image.isNull())
		{
			return 0.0;
		}
		double sum = 0.0;
		for (int y = 0; y < image.height(); ++y)
			for (int x = 0; x < image.width(); ++x)
			{
				const QRgb pixel = image.pixel(x, y);
				sum += qRed(pixel) + qGreen(pixel) + qBlue(pixel);
			}
		return sum / (3.0 * image.width() * image.height());
	}

	//! The number of pixels of a picture whose colour passes 'test'
	template <class Test>
	int CountPixels(const QImage& image, Test test)
	{
		int count = 0;
		for (int y = 0; y < image.height(); ++y)
			for (int x = 0; x < image.width(); ++x)
			{
				count += test(image.pixelColor(x, y)) ? 1 : 0;
			}
		return count;
	}

	//! The counters of two paints that differ (the times are no counters). Empty: the same counters
	QString CountersDiff(const ccGLDrawStats& a, const ccGLDrawStats& b)
	{
		QStringList diff;
#define CC_TEST_COUNTER_DIFF(type, name) \
	if (!QByteArray(#name).endsWith("Ns") && a.name != b.name) \
	{ \
		diff << QString("%1: %2 != %3").arg(#name).arg(a.name).arg(b.name); \
	}
		CC_GL_DRAW_STATS_FIELDS(CC_TEST_COUNTER_DIFF)
#undef CC_TEST_COUNTER_DIFF
		return diff.join("; ");
	}

	//! The X-ray settings of one view: 'exposure', light on dark
	void SetXRayExposure(ccGLWindowInterface& win, double exposure)
	{
		ccXRaySettings settings;
		settings.exposure = exposure;
		settings.reverse  = false;
		ccXRaySettings::Set(settings, &win);
	}
} // namespace

class TestWindowXRay : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir      m_settingsDir;
	ccGui::ParamStruct m_savedParams;
	//! The proof of a desktop, of initTestCase: the views are shown on the screen (#79)
	std::optional<TestDesktop> m_desktop;

	//! The proof of a desktop. No test function runs when initTestCase is skipped; with no proof, the call throws.
	const TestDesktop& desktop() const
	{
		return m_desktop.value();
	}

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowXRay"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
		// the views are shown on the screen: they need a desktop (#79)
		CC_NEED_DESKTOP(desktop);
		m_desktop = desktop;
		ccGLDrawStats::SetEnabled(true);
		m_savedParams = ccGui::Parameters();
	}

	void cleanup()
	{
		ccGui::Set(m_savedParams);
		ccGLProcessMemoryResidency().budget().setLimit(ccGLMemoryBudget::FallbackLimit);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	}

	void cleanupTestCase()
	{
		ccGLDrawStats::SetEnabled(false);
	}

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		View          view(1000);
		const QString why = view.showAndFit(desktop());
		// a view with no object has no box to fit: only the show counts here
		QVERIFY2(view.shown.has_value(), qPrintable(why));
		const QString fault = view.shown->keyboardFocusFault();
		QVERIFY2(fault.isEmpty(), qPrintable(fault));
	}

	void cachedPictureEqualsBackupPicture_data()
	{
		QTest::addColumn<bool>("scalarField");
		QTest::newRow("colours") << false;
		QTest::newRow("scalar field") << true;
	}

	//! An X-ray cloud draws from its GPU cache, and the picture is the picture of the backup path (the cache switch off)
	void cachedPictureEqualsBackupPicture()
	{
		QFETCH(bool, scalarField);
		std::unique_ptr<ccPointCloud> opaque = Slab("opaque", 60, 1, -3, ccColor::green);
		std::unique_ptr<ccPointCloud> xray   = Slab("xray", 150, 2, 0, ccColor::red); // 45,000 points
		QVERIFY(opaque && xray);
		if (scalarField)
		{
			QVERIFY(ShowRampScalarField(*xray));
		}

		View view(1000);
		view.add(opaque.get());
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		SetXRayExposure(*view.win, 4.0);

		const QImage ordinary = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(!view.win->hasXRayResources());

		xray->setXRayEnabled(true);
		const QImage cached = view.paintNow();
		QVERIFY(view.win->hasXRayResources());
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		// the two passes of the X-ray display (colours, then depths) send every point of the cloud each
		QCOMPARE(view.win->lastDrawStats().pointsSent, std::uint64_t(opaque->size()) + 2 * std::uint64_t(xray->size()));
		// positive controls: the X-ray picture is not the ordinary one, and it shows the cloud
		QVERIFY(cached != ordinary);
		QVERIFY2(MeanLevel(cached) > 1.0, "the X-ray picture is black");

		QImage backup;
		QImage backupOtherExposure;
		{
			CloudCacheSwitch off(false);
			backup = view.paintNow();
			QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Old);
			xray->setXRayExposureOverride(2.0);
			backupOtherExposure = view.paintNow();
			xray->setXRayExposureOverride(std::numeric_limits<double>::quiet_NaN());
		}
		// positive control: the comparison sees the strength of the X-ray display
		QVERIFY(backupOtherExposure != cached);
		if (cached != backup)
		{
			cached.save("xray-cached.png");
			backup.save("xray-backup.png");
		}
		QCOMPARE(cached, backup);

		// back on the cache: the same picture again
		QCOMPARE(view.paintNow(), cached);
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	}

	//! A view with no X-ray cloud holds no X-ray buffer. After the X-ray display of a cloud was on and is off again,
	//! the view draws as it did before it was on: the same counters, the same picture, no X-ray buffer.
	//! The X-ray display of a cloud builds no GPU buffer of the cloud again.
	//! (The test compares paints of this build. It does not compare with a build that has no X-ray display.)
	void noXRayCloudLeavesDrawUnchanged()
	{
		std::unique_ptr<ccPointCloud> opaque = Slab("opaque", 60, 1, -3, ccColor::green);
		std::unique_ptr<ccPointCloud> cloud  = Slab("cloud", 150, 2, 0, ccColor::red); // 45,000 points: an LOD cloud
		QVERIFY(opaque && cloud);

		View view(1000);
		view.add(opaque.get());
		view.add(cloud.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		QVERIFY2(WaitForLOD(*view.win, *cloud, WaitMs), "the LOD structure is not ready");

		view.paintNow();
		const QImage        before      = view.paintNow();
		const ccGLDrawStats statsBefore = view.win->lastDrawStats();
		QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QCOMPARE(statsBefore.pointsSent, std::uint64_t(opaque->size()) + std::uint64_t(cloud->size()));
		QCOMPARE(statsBefore.bytesBufferBuilds, std::uint64_t(0));
		QVERIFY(!view.win->hasXRayResources());

		// positive control: with the X-ray display of the cloud, the counters and the picture change
		cloud->setXRayEnabled(true);
		const QImage        withXRay  = view.paintNow();
		const ccGLDrawStats statsXRay = view.win->lastDrawStats();
		QVERIFY(view.win->hasXRayResources());
		QVERIFY(withXRay != before);
		QVERIFY(!CountersDiff(statsXRay, statsBefore).isEmpty());
		QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		// the X-ray passes draw from the buffers that the cloud holds already
		QCOMPARE(statsXRay.bytesBufferBuilds, std::uint64_t(0));

		cloud->setXRayEnabled(false);
		const QImage        after      = view.paintNow();
		const ccGLDrawStats statsAfter = view.win->lastDrawStats();
		QVERIFY(!view.win->hasXRayResources());
		const QString diff = CountersDiff(statsAfter, statsBefore);
		QVERIFY2(diff.isEmpty(), qPrintable(diff));
		QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QCOMPARE(after, before);
	}

	//! An edit of the colours of an X-ray cloud shows at the next paint (no stale buffer of the cache)
	void colourEditShowsWithXRayOn()
	{
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 150, 2, 0, ccColor::red);
		QVERIFY(xray);
		xray->setXRayEnabled(true);

		View view(1000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		SetXRayExposure(*view.win, 4.0);

		const QImage red = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(CountPixels(red, [](const QColor& c)
		                    { return c.red() > 0 && c.blue() == 0; })
		        > 0);

		// the colour of each point changes (as a colour tool does: the values, then the notice)
		for (unsigned i = 0; i < xray->size(); ++i)
		{
			xray->setPointColor(i, ccColor::blue);
		}
		xray->colorsHaveChanged();
		const QImage blue = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(blue != red);
		QCOMPARE(CountPixels(blue, [](const QColor& c)
		                     { return c.red() > 0; }),
		         0);
		QVERIFY(CountPixels(blue, [](const QColor& c)
		                    { return c.blue() > 0; })
		        > 0);

		// the reference: the backup path reads the colours of the cloud at each paint
		CloudCacheSwitch off(false);
		QCOMPARE(view.paintNow(), blue);
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Old);
	}

	//! An edit of the scalar field of an X-ray cloud shows at the next paint (no stale buffer of the cache)
	void scalarFieldEditShowsWithXRayOn()
	{
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 150, 2, 0, ccColor::red);
		QVERIFY(xray);
		QVERIFY(ShowRampScalarField(*xray));
		xray->setXRayEnabled(true);

		View view(1000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		SetXRayExposure(*view.win, 4.0);

		const QImage ramp = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);

		// the ramp is turned over: each point takes the value of the point at the other end
		const auto sf = xray->getScalarField(xray->getCurrentDisplayedScalarFieldIndex());
		QVERIFY(sf);
		for (unsigned i = 0; i < xray->size(); ++i)
		{
			sf->setValue(i, static_cast<ScalarType>(xray->size() - 1 - i));
		}
		sf->computeMinAndMax();
		const QImage turned = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(turned != ramp);

		// the reference: the backup path reads the values of the cloud at each paint
		CloudCacheSwitch off(false);
		QCOMPARE(view.paintNow(), turned);
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Old);
	}

	void xRayCloudLeavesLODCycle_data()
	{
		QTest::addColumn<bool>("cacheOn");
		// the cache switch off: the LOD cloud runs LOD passes at the levels 0 and 1 (the X-ray cloud on the backup path)
		QTest::newRow("LOD passes, X-ray on the backup path") << false;
		// the cache switch on: the LOD cloud draws level 0 from its cache (the X-ray cloud from its cache)
		QTest::newRow("cached level 0, X-ray on the cache") << true;
	}

	//! An X-ray cloud beside an LOD cloud changes no frame of the LOD cycle of the view: the same levels, the same LOD
	//! passes, and the points of the LOD cloud. The X-ray cloud adds its points (two passes) and runs no LOD pass.
	//! While the camera moves, it draws a uniform sample: one point in 'step'.
	void xRayCloudLeavesLODCycle()
	{
		QFETCH(bool, cacheOn);
		constexpr unsigned MinLOD = 1000;
		// 1,280,000 points: above one LOD pass (1,048,576 points)
		std::unique_ptr<ccPointCloud> driver = Slab("driver", 400, 8, -3, ccColor::green);
		// 45,000 points: above MinLOD. The class tells whether its LOD structure is being built
		std::unique_ptr<CloudFixtures::LODBuildProbeCloud> xray = Slab<CloudFixtures::LODBuildProbeCloud>("xray", 150, 2, 2, ccColor::red);
		QVERIFY(driver && xray);
		xray->setXRayEnabled(true);
		const std::uint64_t xrayPoints = xray->size();
		// a moving frame: one point in 45 (one block of points: the two paths send floor(45,000 / 45) points)
		const std::uint64_t xrayMovingPoints = xrayPoints / ccGLDecimStepExact(xray->size(), MinLOD);
		QCOMPARE(xrayMovingPoints, std::uint64_t(1000));

		CloudCacheSwitch cache(cacheOn);
		View             view(MinLOD);
		view.add(driver.get());
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		QVERIFY2(WaitForLOD(*view.win, *driver, WaitMs), "the LOD structure is not ready");

		// the cycle of the LOD cloud alone (twice: the second one is the steady state)
		xray->setEnabled(false);
		view.cycleFrames();
		const std::vector<TestWindow::Frame> alone = view.cycleFrames();
		QVERIFY(!alone.empty());
		bool level1 = false;
		for (const TestWindow::Frame& frame : alone)
		{
			level1 = level1 || frame.lodLevel == 1;
		}
		if (!cacheOn)
		{
			// positive control: the cycle has a level above 0 that the X-ray cloud could disturb
			QVERIFY2(level1, "the LOD cycle of the view did not reach level 1");
		}

		// the same cycle with the X-ray cloud beside
		xray->setEnabled(true);
		view.cycleFrames();
		const std::vector<TestWindow::Frame> beside = view.cycleFrames();
		QVERIFY(view.win->hasXRayResources());
		QCOMPARE(xray->lastDrawPath(), cacheOn ? ccPointCloud::DrawPath::Cached : ccPointCloud::DrawPath::Old);
		QCOMPARE(beside.size(), alone.size());
		for (size_t i = 0; i < alone.size(); ++i)
		{
			const QString frame = QString("frame %1 (level %2): alone %3 points, %4 LOD passes; beside %5 points, %6 LOD passes")
			                          .arg(i)
			                          .arg(alone[i].lodLevel)
			                          .arg(alone[i].stats.pointsSent)
			                          .arg(alone[i].stats.lodPasses)
			                          .arg(beside[i].stats.pointsSent)
			                          .arg(beside[i].stats.lodPasses);
			QVERIFY2(!beside[i].mouseMoved && !alone[i].mouseMoved, qPrintable(frame));
			QVERIFY2(beside[i].lodLevel == alone[i].lodLevel, qPrintable(frame));
			QVERIFY2(beside[i].stats.lodPasses == alone[i].stats.lodPasses, qPrintable(frame));
			QVERIFY2(beside[i].stats.lodLevel == alone[i].stats.lodLevel, qPrintable(frame));
			// every point of the X-ray cloud, in each of its two passes, at each level
			QVERIFY2(beside[i].stats.pointsSent == alone[i].stats.pointsSent + 2 * xrayPoints, qPrintable(frame));
		}
		// the X-ray cloud has no LOD structure: nothing started its build
		QVERIFY(!xray->hasUsableLOD());
		QVERIFY(!xray->lodUnderConstruction());

		// the camera moves (as with a 3D mouse): the frames of the LOD cloud alone, then with the X-ray cloud beside
		constexpr int                  MovingFrames = 3;
		std::vector<TestWindow::Frame> movingAlone;
		std::vector<TestWindow::Frame> movingBeside;
		view.win->set3DMouseActive(true);
		xray->setEnabled(false);
		view.paintNow();
		for (int i = 0; i < MovingFrames; ++i)
		{
			view.paintNow();
			movingAlone.push_back(view.win->frames.back());
		}
		xray->setEnabled(true);
		view.paintNow();
		for (int i = 0; i < MovingFrames; ++i)
		{
			view.paintNow();
			movingBeside.push_back(view.win->frames.back());
		}
		view.win->set3DMouseActive(false);
		for (int i = 0; i < MovingFrames; ++i)
		{
			const TestWindow::Frame& a     = movingAlone[static_cast<size_t>(i)];
			const TestWindow::Frame& b     = movingBeside[static_cast<size_t>(i)];
			const QString            frame = QString("moving frame %1: alone %2 points, %3 LOD passes; beside %4 points, %5 LOD passes")
			                          .arg(i)
			                          .arg(a.stats.pointsSent)
			                          .arg(a.stats.lodPasses)
			                          .arg(b.stats.pointsSent)
			                          .arg(b.stats.lodPasses);
			QVERIFY2(a.mouseMoved && b.mouseMoved, qPrintable(frame));
			QVERIFY2(a.lodLevel == 0 && b.lodLevel == 0, qPrintable(frame));
			QVERIFY2(b.stats.lodLevel == a.stats.lodLevel, qPrintable(frame));
			QVERIFY2(b.stats.lodPasses == a.stats.lodPasses, qPrintable(frame));
			QVERIFY2(b.stats.pointsSent == a.stats.pointsSent + 2 * xrayMovingPoints, qPrintable(frame));
		}
		QVERIFY(!xray->hasUsableLOD());
		QVERIFY(!xray->lodUnderConstruction());
	}

	void movingFrameKeepsXRayBrightness_data()
	{
		QTest::addColumn<bool>("cacheOn");
		QTest::newRow("cache") << true;
		QTest::newRow("backup path") << false;
	}

	//! A moving frame draws one point in 'step' of an X-ray cloud, each with 'step' times the strength: the picture keeps
	//! its brightness. The first frame after the stop draws every point again.
	void movingFrameKeepsXRayBrightness()
	{
		QFETCH(bool, cacheOn);
		// 90,000 points on one layer, and at most a quarter of them in a moving frame
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 300, 1, 0, ccColor::white);
		QVERIFY(xray);
		xray->setXRayEnabled(true);
		const unsigned      minLOD = xray->size() / 4;
		const std::uint64_t points = xray->size();

		CloudCacheSwitch cache(cacheOn);
		View             view(minLOD);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		// a low strength: the sum of the points of a pixel stays below white, also with 4 times the strength
		SetXRayExposure(*view.win, 1.0);

		const QImage still = view.paintNow();
		QCOMPARE(view.win->lastDrawStats().pointsSent, 2 * points);
		const double stillLevel = MeanLevel(still);
		QVERIFY2(stillLevel > 2.0 && stillLevel < 100.0, qPrintable(QString("still frame: mean level %1").arg(stillLevel)));

		view.win->set3DMouseActive(true);
		view.paintNow();
		const QImage moving = view.paintNow();
		QVERIFY(view.win->frames.back().mouseMoved);
		QCOMPARE(view.win->lastDrawStats().pointsSent, 2 * (points / 4));
		QCOMPARE(view.win->lastDrawStats().lodPasses, std::uint64_t(0));
		const double movingLevel = MeanLevel(moving);
		view.win->set3DMouseActive(false);

		// with no change of the strength, the moving picture has a quarter of the brightness
		const QString levels = QString("mean level: still %1, moving %2").arg(stillLevel).arg(movingLevel);
		QVERIFY2(std::abs(movingLevel - stillLevel) <= 0.15 * stillLevel, qPrintable(levels));

		const QImage stopped = view.paintNow();
		QVERIFY(!view.win->frames.back().mouseMoved);
		QCOMPARE(view.win->lastDrawStats().pointsSent, 2 * points);
		QCOMPARE(stopped, still);
	}

	//! An X-ray cloud that the GPU memory budget refuses draws a uniform sample of its points in each paint: no LOD pass
	//! (an LOD pass shows a part of the cloud, and the X-ray picture is built again at each paint), also when the cloud
	//! has an LOD structure. Each point of the sample has the strength of the points that it stands for.
	void refusedXRayCloudDrawsUniformSample()
	{
		// 4,320,000 points: a cloud that is not resident draws one point in 2 (at most ccGLNotResidentCloudPointCount)
		std::unique_ptr<ccPointCloud> cloud = Slab("big", 600, 12, 0, ccColor::white);
		QVERIFY(cloud);
		const unsigned step = ccGLDecimStepExact(cloud->size(), ccGLNotResidentCloudPointCount);
		QCOMPARE(step, 2u);
		const std::uint64_t samplePoints = (std::uint64_t(cloud->size()) + step - 1) / step;

		View view(1000);
		view.add(cloud.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		// the cloud has its LOD structure before its X-ray display starts
		QVERIFY2(WaitForLOD(*view.win, *cloud, WaitMs), "the LOD structure is not ready");

		cloud->setXRayEnabled(true);
		// about 100 points per pixel: a low strength keeps their sum below white
		cloud->setXRayExposureOverride(-1.0);
		view.paintNow();
		const QImage resident = view.paintNow();
		QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QCOMPARE(view.win->lastDrawStats().pointsSent, 2 * std::uint64_t(cloud->size()));
		const double residentLevel = MeanLevel(resident);
		QVERIFY2(residentLevel > 10.0 && residentLevel < 150.0, qPrintable(QString("resident: mean level %1").arg(residentLevel)));

		// room for half of the cloud: the budget refuses it
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		const std::uint64_t  bytes     = residency.bytesOf(cloud->glResidencyKey());
		QVERIFY2(bytes > 0, "positive control: the cloud is not on the cached path");
		const std::uint64_t others = residency.budget().inUse() - bytes;
		ccGui::ParamStruct  params = ccGui::Parameters();
		params.cloudGPUBudgetBytes = others + bytes / 2;
		ccGui::Set(params);

		view.paintNow();
		view.paintNow();
		const QImage        refused = view.paintNow();
		const ccGLDrawStats stats   = view.win->lastDrawStats();
		QCOMPARE(residency.bytesOf(cloud->glResidencyKey()), std::uint64_t(0));
		QVERIFY(residency.budget().inUse() <= residency.budget().limit());
		QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Old);
		QVERIFY(view.win->hasXRayResources());

		// no LOD pass, and no work on the LOD structure
		QCOMPARE(stats.lodPasses, std::uint64_t(0));
		QCOMPARE(stats.lodVisibilityNs, std::int64_t(0));
		QCOMPARE(stats.lodIndexMapNs, std::int64_t(0));
		// the uniform sample, in each of the two passes
		QCOMPARE(stats.pointsSent, 2 * samplePoints);

		// with no change of the strength, the picture of the sample has half of the brightness
		const double  refusedLevel = MeanLevel(refused);
		const QString levels       = QString("mean level: resident %1, refused %2").arg(residentLevel).arg(refusedLevel);
		QVERIFY2(std::abs(refusedLevel - residentLevel) <= 0.15 * residentLevel, qPrintable(levels));
	}

	//! The depths of an X-ray cloud are in the buffer that the hit test of the painted frame reads (the pivot, the
	//! 3D mouse and the picking read them): a ray to the cloud hits it, as with its ordinary display
	void xRayCloudDepthIsInHitBuffer()
	{
		constexpr PointCoordinateType Z    = 1;
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 150, 1, Z, ccColor::red);
		QVERIFY(xray);
		xray->setPointSize(5);

		View view(1000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		// the ray of the camera to a world point (the camera looks down -Z)
		auto hitTo = [&](const CCVector3d& target, CCVector3d& hit)
		{
			const ccViewportParameters& params = view.win->getViewportParameters();
			if (params.perspectiveView)
			{
				const CCVector3d origin = params.getCameraCenter();
				return view.win->hitTestPaintedFrame(origin, target - origin, 0.0, nullptr, hit);
			}
			return view.win->hitTestPaintedFrame(target + CCVector3d(0, 0, 100), CCVector3d(0, 0, -1), 0.0, nullptr, hit);
		};
		// a point of the grid, off the centre of the view
		const CCVector3d onCloud(-5 + 40 * (10.0 / 150), -5 + 90 * (10.0 / 150), Z);
		const CCVector3d offCloud(6.0, 0.0, Z);

		// the ordinary display draws every point of the cloud when its LOD structure is ready (fewer points before)
		QVERIFY2(WaitForLOD(*view.win, *xray, WaitMs), "the LOD structure is not ready");
		view.paintNow();
		QCOMPARE(view.win->lastDrawStats().pointsSent, std::uint64_t(xray->size()));
		CCVector3d ordinaryHit;
		QVERIFY2(view.win->paintedCamera().valid, "the paint recorded no camera");
		QVERIFY2(hitTo(onCloud, ordinaryHit), "positive control: no hit of the cloud with its ordinary display");

		xray->setXRayEnabled(true);
		view.paintNow();
		QVERIFY(view.win->hasXRayResources());
		QCOMPARE(view.win->lastDrawStats().pointsSent, 2 * std::uint64_t(xray->size()));
		CCVector3d hit;
		QVERIFY2(hitTo(onCloud, hit), "no hit of the X-ray cloud");
		QVERIFY2((hit - ordinaryHit).norm() < 1.0e-3, qPrintable(QString("X-ray hit (%1, %2, %3), ordinary hit (%4, %5, %6)").arg(hit.x).arg(hit.y).arg(hit.z).arg(ordinaryHit.x).arg(ordinaryHit.y).arg(ordinaryHit.z)));
		QVERIFY(std::abs(hit.z - Z) < 0.05);
		// positive control: a ray beside the cloud hits nothing
		QVERIFY(!hitTo(offCloud, hit));
	}

	//! A paint with an X-ray cloud is one frame of the GPU memory residency (the cloud draws in two passes of that
	//! frame), and the cloud is shown in it: it holds its bytes, inside the budget
	void xRayPaintIsOneResidencyFrame()
	{
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 150, 2, 0, ccColor::red);
		QVERIFY(xray);

		View view(1000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();

		view.paintNow();
		const std::uint64_t ordinaryBytes = residency.bytesOf(xray->glResidencyKey());
		QVERIFY2(ordinaryBytes > 0, "positive control: the cloud is not on the cached path");
		std::uint64_t frame = residency.frame();
		view.paintNow();
		QCOMPARE(residency.frame(), frame + 1); // positive control: one frame per paint

		xray->setXRayEnabled(true);
		view.paintNow();
		QVERIFY(view.win->hasXRayResources());
		frame = residency.frame();
		view.paintNow();
		QCOMPARE(residency.frame(), frame + 1);
		QVERIFY(!residency.frameOpen() || residency.frame() == frame + 1);

		// the cloud is shown, with the bytes of its ordinary display (the same buffers), inside the budget
		QCOMPARE(residency.bytesOf(xray->glResidencyKey()), ordinaryBytes);
		QVERIFY(residency.budget().inUse() <= residency.budget().limit());
		bool holder = false;
		for (const ccGLMemoryResidency::HolderInfo& row : residency.snapshot())
		{
			if (row.key == xray->glResidencyKey().id() && row.bytes != 0)
			{
				holder = true;
				QVERIFY2(row.shown, "a holder of the X-ray cloud is not shown");
				QVERIFY(!row.evictRequested);
			}
		}
		QVERIFY2(holder, "the X-ray cloud has no holder with bytes");

		// positive control of 'shown': a hidden cloud is not shown after the next paint
		xray->setEnabled(false);
		view.paintNow();
		for (const ccGLMemoryResidency::HolderInfo& row : residency.snapshot())
		{
			if (row.key == xray->glResidencyKey().id())
			{
				QVERIFY2(!row.shown, "a holder of the hidden cloud is shown");
			}
		}
	}

	//! The normal lines of an X-ray cloud stay in the picture of the ordinary objects: one line per point, drawn once
	//! per paint (the two X-ray passes draw the points only)
	void normalLinesOfXRayCloudAreDrawnOnce()
	{
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 60, 1, 0, ccColor::red);
		QVERIFY(xray);
		QVERIFY(xray->reserveTheNormsTable());
		for (unsigned i = 0; i < xray->size(); ++i)
		{
			xray->addNorm(CCVector3(0, 0, 1));
		}
		xray->showNormalsAsLines(true);
		const std::uint64_t points = xray->size();

		// no LOD cloud
		View view(50000000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}

		view.paintNow();
		QCOMPARE(view.win->lastDrawStats().normalLinesSent, points); // positive control: the lines of the ordinary display
		QCOMPARE(view.win->lastDrawStats().pointsSent, points);

		xray->setXRayEnabled(true);
		view.paintNow();
		QVERIFY(view.win->hasXRayResources());
		QCOMPARE(view.win->lastDrawStats().pointsSent, 2 * points);
		QCOMPARE(view.win->lastDrawStats().normalLinesSent, points);

		xray->showNormalsAsLines(false);
		view.paintNow();
		QCOMPARE(view.win->lastDrawStats().normalLinesSent, std::uint64_t(0));
	}

	//! Two X-ray clouds that fit the GPU memory budget one at a time. In the paint in which the more important one asks
	//! for the room of the other one, no pass builds a buffer (no rebuild in the frame of an eviction): the colour pass
	//! and the depth pass of that paint draw each cloud from the same source. The cloud builds at the next paint.
	void xRayCloudBuildsNothingInEvictionPaint()
	{
		std::unique_ptr<ccPointCloud> a = Slab("a", 150, 2, 0, ccColor::red);
		std::unique_ptr<ccPointCloud> b = Slab("b", 150, 2, 2, ccColor::green);
		QVERIFY(a && b);
		a->setXRayEnabled(true);
		b->setXRayEnabled(true);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccGLSetRankOrder({b.get(), a.get()}, residency); // 'b' above 'a'

		// no LOD cloud; the draw order is 'a', then 'b'
		View view(50000000);
		view.add(a.get());
		view.add(b.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		view.paintNow();
		view.paintNow();
		const std::uint64_t bytesA = residency.bytesOf(a->glResidencyKey());
		const std::uint64_t bytesB = residency.bytesOf(b->glResidencyKey());
		QVERIFY2(bytesA > 0 && bytesB > 0, "positive control: both clouds on the cached path");
		const std::uint64_t others = residency.budget().inUse() - bytesA - bytesB;

		// room for one cloud and half of the other one: 'b' stays, 'a' gives way
		ccGui::ParamStruct params  = ccGui::Parameters();
		params.cloudGPUBudgetBytes = others + std::max(bytesA, bytesB) + std::min(bytesA, bytesB) / 2;
		ccGui::Set(params);
		for (int i = 0; i < 4; ++i)
		{
			view.paintNow();
		}
		QVERIFY2(residency.bytesOf(b->glResidencyKey()) == bytesB && residency.bytesOf(a->glResidencyKey()) == 0,
		         "positive control: 'b' is resident, 'a' is not");
		QCOMPARE(view.win->lastDrawStats().bytesBufferBuilds, std::uint64_t(0));

		// 'a' is now the more important one. The paint of the eviction: the colour pass of 'a' asks for the room and
		// names 'b'; 'b' gives back its buffers at its own colour pass; then the depth passes of the same paint
		ccGLSetRankOrder({a.get(), b.get()}, residency);
		const size_t paints = view.win->frames.size();
		view.paintNow();
		QCOMPARE(view.win->frames.size(), paints + 1);
		const ccGLDrawStats eviction = view.win->lastDrawStats();
		const QString       state    = QString("eviction paint: %1 bytes built; 'a' holds %2 of %3, 'b' holds %4 of %5")
		                          .arg(eviction.bytesBufferBuilds)
		                          .arg(residency.bytesOf(a->glResidencyKey()))
		                          .arg(bytesA)
		                          .arg(residency.bytesOf(b->glResidencyKey()))
		                          .arg(bytesB);
		// positive control: the eviction is of this paint
		QVERIFY2(residency.bytesOf(b->glResidencyKey()) == 0, qPrintable(state));
		QVERIFY2(eviction.bytesBufferBuilds == 0, qPrintable(state));
		QVERIFY2(residency.bytesOf(a->glResidencyKey()) == 0, qPrintable(state));
		QCOMPARE(a->lastDrawPath(), ccPointCloud::DrawPath::Old);
		// every point of each cloud, in each of the two passes
		QCOMPARE(eviction.pointsSent, 2 * (std::uint64_t(a->size()) + std::uint64_t(b->size())));

		// the next paint: 'a' builds and draws from the cache
		view.paintNow();
		QVERIFY(view.win->lastDrawStats().bytesBufferBuilds > 0);
		QCOMPARE(residency.bytesOf(a->glResidencyKey()), bytesA);
		QCOMPARE(residency.bytesOf(b->glResidencyKey()), std::uint64_t(0));
		QCOMPARE(a->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(residency.budget().inUse() <= residency.budget().limit());
	}

	//! A change of the visibility table of an X-ray cloud shows at the next paint, and the picture of the cache is the
	//! picture of the backup path (no stale list of the visible points)
	void visibilityChangeShowsWithXRayOn()
	{
		constexpr unsigned            N    = 150;
		std::unique_ptr<ccPointCloud> xray = Slab("xray", N, 2, 0, ccColor::red);
		QVERIFY(xray);
		xray->setXRayEnabled(true);

		View view(1000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		SetXRayExposure(*view.win, 4.0);
		const QImage all = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);

		// 'leftHidden': the points of the left half are hidden; else the points of the right half
		// (the same number of visible points in both cases)
		auto hideHalf = [&](bool leftHidden)
		{
			ccGenericPointCloud::VisibilityTableType& table = xray->getTheVisibilityArray(); // a write access
			for (unsigned i = 0; i < xray->size(); ++i)
			{
				const bool left = (i % N) < N / 2;
				table[i]        = (left == leftHidden) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
			}
		};
		auto backupPicture = [&]()
		{
			CloudCacheSwitch off(false);
			return view.paintNow();
		};

		QVERIFY(xray->resetVisibilityArray());
		hideHalf(true);
		const QImage cachedRight = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(cachedRight != all);
		const QImage backupRight = backupPicture();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Old);
		QCOMPARE(cachedRight, backupRight);

		// the other half, with the same number of visible points
		QCOMPARE(view.paintNow(), cachedRight);
		hideHalf(false);
		const QImage cachedLeft = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(cachedLeft != cachedRight);
		QCOMPARE(cachedLeft, backupPicture());
	}

	//! A change of the saturation or of the colour scale of the scalar field of an X-ray cloud shows at the next paint,
	//! and the picture of the cache is the picture of the backup path
	void colourScaleChangeShowsWithXRayOn()
	{
		std::unique_ptr<ccPointCloud> xray = Slab("xray", 150, 2, 0, ccColor::red);
		QVERIFY(xray);
		QVERIFY(ShowRampScalarField(*xray));
		xray->setXRayEnabled(true);

		View view(1000);
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		SetXRayExposure(*view.win, 1.0);
		auto backupPicture = [&]()
		{
			CloudCacheSwitch off(false);
			return view.paintNow();
		};

		const QImage ramp = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QCOMPARE(ramp, backupPicture());

		// saturation: the values above a quarter of the range take the last colour of the scale
		const ccScalarField::Shared sf = xray->getCurrentDisplayedScalarField();
		QVERIFY(sf);
		sf->setSaturationStop(sf->getMax() / 4);
		QCOMPARE(view.paintNow(), view.paintNow()); // the picture is stable
		const QImage saturated = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(saturated != ramp);
		QCOMPARE(saturated, backupPicture());

		// another colour scale
		sf->setColorScale(ccColorScalesManager::GetDefaultScale(ccColorScalesManager::GREY));
		const QImage grey = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(grey != saturated);
		// a grey scale: each pixel has equal channels
		QCOMPARE(CountPixels(grey, [](const QColor& c)
		                     { return c.red() != c.green() || c.green() != c.blue(); }),
		         0);
		QCOMPARE(grey, backupPicture());
	}

	//! Points of an X-ray cloud that move, and points added to it, show at the next paint, and the picture of the cache
	//! is the picture of the backup path
	void movedAndAddedPointsShowWithXRayOn()
	{
		constexpr unsigned            N    = 150;
		std::unique_ptr<ccPointCloud> xray = Slab("xray", N, 2, 0, ccColor::red);
		QVERIFY(xray);
		xray->setXRayEnabled(true);
		// a border that never moves: the view and the box of the cloud stay the same
		std::unique_ptr<ccPointCloud> frame = Slab("frame", 2, 1, 0, ccColor::white);
		QVERIFY(frame);
		for (unsigned i = 0; i < frame->size(); ++i)
		{
			CCVector3* P = const_cast<CCVector3*>(frame->getPointPersistentPtr(i));
			P->x *= 3;
			P->y *= 3;
		}
		frame->invalidateBoundingBox();

		View view(1000);
		view.add(frame.get());
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		SetXRayExposure(*view.win, 4.0);
		auto backupPicture = [&]()
		{
			CloudCacheSwitch off(false);
			return view.paintNow();
		};

		const QImage before = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);

		// the points of the upper layer move to the right (the same number of points)
		for (unsigned i = N * N; i < xray->size(); ++i)
		{
			const_cast<CCVector3*>(xray->getPointPersistentPtr(i))->x += 3;
		}
		xray->invalidateBoundingBox();
		xray->pointsHaveChanged();
		const QImage moved = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QVERIFY(moved != before);
		QCOMPARE(moved, backupPicture());

		// one more layer of points, to the left
		QCOMPARE(view.paintNow(), moved);
		const unsigned count = xray->size();
		QVERIFY(xray->reserve(count + N * N));
		QVERIFY(xray->reserveTheRGBTable());
		const PointCoordinateType step = static_cast<PointCoordinateType>(10) / N;
		for (unsigned j = 0; j < N; ++j)
			for (unsigned i = 0; i < N; ++i)
			{
				xray->addPoint(CCVector3(i * step - 8, j * step - 5, 1));
				xray->addColor(ccColor::red);
			}
		xray->invalidateBoundingBox();
		xray->pointsHaveChanged();
		xray->colorsHaveChanged();
		const QImage added = view.paintNow();
		QCOMPARE(xray->lastDrawPath(), ccPointCloud::DrawPath::Cached);
		QCOMPARE(view.win->lastDrawStats().pointsSent, std::uint64_t(frame->size()) + 2 * std::uint64_t(count + N * N));
		QVERIFY(added != moved);
		QCOMPARE(added, backupPicture());
	}

	void viewResizeDuringLODCycleKeepsXRayPicture_data()
	{
		QTest::addColumn<bool>("cacheOn");
		// the LOD cycle of the view has levels above 0: the resize comes between two levels
		QTest::newRow("LOD passes, X-ray on the backup path") << false;
		// the cached level 0 ends the cycle: the resize comes after it
		QTest::newRow("cached level 0, X-ray on the cache") << true;
	}

	//! A resize of the view while its LOD cycle runs, with an X-ray cloud: after the cycle of the new size, the picture
	//! is the picture of a view that had that size from its start (the X-ray buffers have the new size, and no
	//! picture of the old size is restored)
	void viewResizeDuringLODCycleKeepsXRayPicture()
	{
		QFETCH(bool, cacheOn);
		constexpr unsigned MinLOD    = 1000;
		constexpr int      NewWidth  = ViewWidth + 80;
		constexpr int      NewHeight = ViewHeight - 40;
		// 1,280,000 points: above one LOD pass (1,048,576 points)
		std::unique_ptr<ccPointCloud> driver = Slab("driver", 400, 8, -3, ccColor::green);
		std::unique_ptr<ccPointCloud> xray   = Slab("xray", 150, 2, 2, ccColor::red);
		QVERIFY(driver && xray);
		xray->setXRayEnabled(true);
		CloudCacheSwitch cache(cacheOn);

		// the reference: a view of the new size from its start
		QImage reference;
		size_t steadyFrames = 0;
		{
			View view(MinLOD, NewWidth, NewHeight);
			view.add(driver.get());
			view.add(xray.get());
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
			QVERIFY2(WaitForLOD(*view.win, *driver, WaitMs), "the LOD structure is not ready");
			view.cycleFrames();
			steadyFrames = view.cycleFrames().size();
			reference    = view.win->mainFBOPicture();
			QVERIFY(view.win->hasXRayResources());
			// positive control: the same cycle again gives the same picture
			view.cycleFrames();
			QCOMPARE(view.win->mainFBOPicture(), reference);
		}
		QVERIFY(steadyFrames > 0);
		QVERIFY2(MeanLevel(reference) > 1.0, "the reference picture is black");

		View view(MinLOD);
		view.add(driver.get());
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		view.cycleFrames();
		view.cycleFrames();
		const QImage small = view.win->mainFBOPicture();
		QVERIFY(small.size() != reference.size());

		// a new cycle; the resize comes after its first paint
		view.win->frames.clear();
		view.win->redraw();
		QVERIFY(QTest::qWaitFor([&]()
		                        { return !view.win->frames.empty(); },
		                        WaitMs));
		const size_t framesAtResize = view.win->frames.size();
		if (!cacheOn)
		{
			// positive control: the cycle was not at its end
			QVERIFY2(framesAtResize < steadyFrames, qPrintable(QString("%1 frames at the resize; the cycle has %2").arg(framesAtResize).arg(steadyFrames)));
		}
		view.win->resize(NewWidth, NewHeight);
		QVERIFY(QTest::qWaitFor([&]()
		                        { return view.win->mainFBOPicture().size() == reference.size(); },
		                        WaitMs));
		// the camera of the new size, as the reference view has it
		{
			const QString why = FitViewToObjects(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}
		view.cycleFrames();
		QVERIFY(view.win->hasXRayResources());
		const QImage resized = view.win->mainFBOPicture();
		if (resized != reference)
		{
			resized.save("xray-resized.png");
			reference.save("xray-resize-reference.png");
		}
		QCOMPARE(resized, reference);
	}

	//! The star of the custom light stays in the frames of the LOD levels above 0, also with an X-ray cloud in the view
	//! (the X-ray display draws the picture of the ordinary objects again at each level)
	void customLightStarStaysAtLODLevels()
	{
		std::unique_ptr<ccPointCloud> opaque = Slab("opaque", 60, 1, -3, ccColor::green);
		std::unique_ptr<ccPointCloud> xray   = Slab("xray", 60, 1, 0, ccColor::red);
		QVERIFY(opaque && xray);

		// no LOD cloud: each cloud draws all its points at each level
		View view(50000000);
		view.add(opaque.get());
		view.add(xray.get());
		{
			const QString why = view.showAndFit(desktop());
			QVERIFY2(why.isEmpty(), qPrintable(why));
		}
		// the star: beside the clouds, in the view
		view.win->setCustomLightPosition(CCVector3f(6.0f, 0.0f, 0.0f));
		view.win->setCustomLight(true);
		auto starPixels = [](const QImage& image)
		{
			return CountPixels(image, [](const QColor& c)
			                   { return c.red() > 200 && c.green() > 200 && c.blue() < 60; });
		};

		// with no X-ray cloud: level 1 draws over the frame of level 0
		const QImage level0 = view.win->renderLODFrame(0);
		QVERIFY(!view.win->hasXRayResources());
		const int star = starPixels(level0);
		QVERIFY2(star > 0, "positive control: the star of the light is not in the frame of level 0");
		QCOMPARE(starPixels(view.win->renderLODFrame(1)), star);

		xray->setXRayEnabled(true);
		const QImage xrayLevel0 = view.win->renderLODFrame(0);
		QVERIFY(view.win->hasXRayResources());
		QCOMPARE(starPixels(xrayLevel0), star);
		const QImage xrayLevel1 = view.win->renderLODFrame(1);
		QCOMPARE(starPixels(xrayLevel1), star);
		QCOMPARE(xrayLevel1, xrayLevel0);

		view.win->setCustomLight(false);
	}
};

int main(int argc, char** argv)
{
	// as the application (ccApplicationBase): every GL context of the process shares its objects.
	// The views of the tests come one after the other, and the display programs of the clouds are of the process
	QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
	QApplication   app(argc, argv);
	TestWindowXRay test;
	QTEST_SET_MAIN_SOURCE_PATH
	return QTest::qExec(&test, argc, argv);
}

#include "TestWindowXRay.moc"
