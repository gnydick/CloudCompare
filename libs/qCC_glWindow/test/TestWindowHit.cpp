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

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccPaintedFrameHit.h>
#include <ccViewVolume.h>

// qCC_db
#include <ccBBox.h>
#include <ccPlane.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <TestControl.h>
#include <TestWindowFocus.h>

// tests of this folder
#include "GLWindowTestAccess.h"
#include "WindowTestHelpers.h"

// Qt
#include <QCursor>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSettings>
#include <QSignalSpy>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QWidget>

// System
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

namespace
{
	//! Distance from the camera to the plane
	constexpr double CameraDistance = 40.0;
	//! Half size of the plane
	constexpr double PlaneHalfSize = 5.0;

	//! The view of the tests: a ccGLWindow, plus access to protected states that no public function gives
	/** It is built as ccGLWindow::Create builds its window (same surface format).
	**/
	class TestWindow : public ccGLWindow
	{
	  public:
		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		static TestWindow* Create()
		{
			QSurfaceFormat format = QSurfaceFormat::defaultFormat();
			format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
			format.setStereo(false);
			return new TestWindow(&format);
		}

		bool hasMainFBO() const
		{
			return m_fbo != nullptr;
		}

		//! The view then paints to the default buffer
		void removeMainFBO()
		{
			m_alwaysUseFBO = false;
			removeFBO();
		}

		bool restoreMainFBO()
		{
			m_alwaysUseFBO = true;
			return initFBO(QOpenGLWidget::width(), QOpenGLWidget::height());
		}

		//! What the resize of the widget calls (with no paint after it)
		void resizeGLOnly(int w, int h)
		{
			onResizeGL(w, h);
		}

		//! A GL viewport of any size (0 too), with no change of the widget
		void setViewportOnly(int w, int h)
		{
			setGLViewport(0, 0, w, h);
		}

		void releaseGL()
		{
			uninitializeGL();
		}

		//! Whether an auto-pick request of the view waits for its depth
		bool requestPending() const
		{
			return autoPickRequestPending();
		}

		//! While held, the polls of the view leave its request pending, as when the GPU is behind
		void holdAutoPickPoll(bool state)
		{
			ccGLWindowTestAccess::HoldAutoPickPoll(*this, state);
		}
	};

	//! One 3D view that paints a plane of size 10 at z = 0, with the camera on +Z
	/** The widget has the attribute Qt::WA_DontShowOnScreen: no window comes on the screen.
	**/
	class View
	{
	  public:
		TestWindow* win    = nullptr;
		QWidget*    widget = nullptr;
		//! The shown widget, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		View()
		{
			win    = TestWindow::Create();
			widget = win;
			widget->resize(320, 240);

			// no camera write from the paint
			win->setAutoPickPivotAtCenter(false);

			m_plane.reset(new ccPlane(static_cast<PointCoordinateType>(2 * PlaneHalfSize), static_cast<PointCoordinateType>(2 * PlaneHalfSize)));
			win->addToOwnDB(m_plane.get());

			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
		}

		~View()
		{
			m_spy.reset();
			if (win && m_plane)
			{
				win->removeFromOwnDB(m_plane.get());
				if (win->getOpenGLContext())
				{
					// the plane owns GL objects
					win->doMakeCurrent();
				}
			}
			m_plane.reset();
			delete widget;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		//! Sets the camera on +Z at a lateral position. It paints nothing.
		/** setViewportParameters writes no setting (setPerspectiveState does).
		**/
		void setCamera(bool perspective, double x = 0.0, double pivotZ = 0.0)
		{
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = perspective;
			params.objectCenteredView   = true;
			params.viewMat.toIdentity();
			params.setPivotPoint(CCVector3d(x, 0, pivotZ), false);
			params.setCameraCenter(CCVector3d(x, 0, CameraDistance), true);
			win->setViewportParameters(params);
		}

		//! Puts the view in its start state and paints it: mono, 320 x 240, camera on the Z axis
		/** The first call shows the widget (not on the screen) and waits for the first 3D paint.
		**/
		bool showAndPaint(bool perspective)
		{
			if (win->stereoModeIsEnabled())
			{
				win->disableStereoMode();
			}
			if (widget->isVisible() && !win->hasMainFBO() && !win->restoreMainFBO())
			{
				return false;
			}
			widget->resize(320, 240);
			widget->move(0, 0);
			setCamera(perspective);
			if (!shown)
			{
				shown = ShownTestWindow::OffScreen(*widget);
				if (!shown)
				{
					return false;
				}
				if (!QTest::qWaitFor([this]()
				                     { return m_spy->count() > 0; },
				                     10000))
				{
					return false;
				}
			}
			// one more paint: the first one can come before the final size
			return paint();
		}

		//! Asks for a 3D paint and waits for it
		bool paint()
		{
			const qsizetype count = m_spy->count();
			win->redraw();
			return QTest::qWaitFor([this, count]()
			                       { return m_spy->count() > count; },
			                       10000);
		}

		//! An auto-pick of the view that has started: the auto-pick is on, and one paint of the view ran its pick
		/** Only startAutoPick makes an object, and only pivotAtEndOf gives the pivot of the pick: the object is
		    the way of a test to the pivot of an auto-pick.
		**/
		class StartedAutoPick
		{
		  public:
			StartedAutoPick(StartedAutoPick&&)            = default;
			StartedAutoPick& operator=(StartedAutoPick&&) = default;

		  private:
			friend class View;
			StartedAutoPick() = default;
		};

		//! Turns the auto-pick on and paints once: the pick of that paint asks the GPU for the depth at the view centre
		/** eturn no object when no paint came
		 **/
		[[nodiscard]] std::optional<StartedAutoPick> startAutoPick()
		{
			win->setAutoPickPivotAtCenter(true);
			if (!paint())
			{
				win->setAutoPickPivotAtCenter(false);
				return std::nullopt;
			}
			return StartedAutoPick();
		}

		//! The pivot of the view at the end of a started auto-pick. It turns the auto-pick off.
		/** The pick asks the GPU for the depth, and the view takes the answer at a later poll (a paint or its poll
		    timer). The GPU answers when it can: under the load of other programs, later than the next paint (#263).
		    The function waits for the end of the request, with no paint, then reads the pivot.
		    eturn no value when the request did not end in the wait, or a paint came in it
		**/
		[[nodiscard]] std::optional<CCVector3d> pivotAtEndOf(StartedAutoPick&&)
		{
			// control (TestWindowHitPivotReadBeforeTheEndControl): the read of before #263, with no wait for the end
			const bool ended = TestControl::Is("pivot-read-before-the-end")
			                   || WaitWithoutPaint(
			                       *widget,
			                       *m_spy,
			                       [this]()
			                       { return !win->requestPending(); },
			                       10000);
			win->setAutoPickPivotAtCenter(false);
			if (!ended)
			{
				return std::nullopt;
			}
			return win->getViewportParameters().getPivotPoint();
		}

		//! Takes the plane out of the scene (the scene is then empty), or puts it back
		void setPlaneInScene(bool state)
		{
			if (state)
			{
				win->addToOwnDB(m_plane.get());
			}
			else
			{
				win->removeFromOwnDB(m_plane.get());
			}
		}

		//! Moves the plane to a scene tree, as the application has one (the view draws the pivot symbol only then), or back
		/** setSceneDB changes the camera: set the camera after this call.
		**/
		void setPlaneInSceneTree(bool state)
		{
			if (state)
			{
				win->removeFromOwnDB(m_plane.get());
				m_sceneRoot.addChild(m_plane.get(), ccHObject::DP_NONE);
				win->setSceneDB(&m_sceneRoot);
			}
			else
			{
				win->setSceneDB(nullptr);
				m_sceneRoot.removeChild(m_plane.get());
				win->addToOwnDB(m_plane.get());
			}
		}

		//! Ray of the live camera to a world point
		void rayTo(const CCVector3d& target, CCVector3d& origin, CCVector3d& direction) const
		{
			const ccViewportParameters& params = win->getViewportParameters();
			if (params.perspectiveView)
			{
				origin    = params.getCameraCenter();
				direction = target - origin;
			}
			else
			{
				origin    = target + CCVector3d(0, 0, CameraDistance);
				direction = CCVector3d(0, 0, -1);
			}
		}

		//! Hit of the ray of the live camera to a world point
		bool hitTo(const CCVector3d& target, CCVector3d& hit, double aperture = 0.0, const ccBBox* selectionBox = nullptr) const
		{
			CCVector3d origin;
			CCVector3d direction;
			rayTo(target, origin, direction);
			return win->hitTestPaintedFrame(origin, direction, aperture, selectionBox, hit);
		}

		//! Size of one GL pixel on the plane z = 0, in world units
		double pixelSizeOnPlane() const
		{
			ccViewVolume volume;
			if (!win->getViewVolume(volume) || win->glWidth() <= 0)
			{
				return std::numeric_limits<double>::quiet_NaN();
			}
			const double width = volume.right - volume.left;
			return (volume.perspective ? width / volume.zNear * CameraDistance : width) / win->glWidth();
		}

	  private:
		ccHObject                   m_sceneRoot;
		std::unique_ptr<ccPlane>    m_plane;
		std::unique_ptr<QSignalSpy> m_spy;
	};

	void AddProjectionRows()
	{
		QTest::addColumn<bool>("perspective");
		QTest::newRow("perspective") << true;
		QTest::newRow("orthographic") << false;
	}
} // namespace

//! Gives the view of the test case in its start state, and leaves the test when no paint runs
/** One view serves all the tests: a second view in the same process is not a part of these tests.
**/
#define SHOW_VIEW(view, perspective) \
	QVERIFY2(m_view, "No view"); \
	View& view = *m_view; \
	do \
	{ \
		if (!view.showAndPaint(perspective)) \
		{ \
			QFAIL("No 3D paint of a view with Qt::WA_DontShowOnScreen"); \
		} \
	} while (false)

//! Hit test of the last painted frame, view volume and cursor position of a 3D view (needs an OpenGL context)
class TestWindowHit : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir         m_settingsDir;
	std::unique_ptr<View> m_view;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(m_settingsDir.isValid());
		QCoreApplication::setOrganizationName("CCTestWindowHit");
		QCoreApplication::setApplicationName("TestWindowHit");
		QSettings::setDefaultFormat(QSettings::IniFormat);
		QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
		QVERIFY(QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(m_settingsDir.path())));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		QString harnessRenderer;
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
			harnessRenderer = GLString(GL_RENDERER);
		}

		// the view must draw with the renderer that passed the rule
		m_view.reset(new View);
		SHOW_VIEW(view, true);
		view.win->doMakeCurrent();
		const QString viewRenderer = GLString(GL_RENDERER);
		qInfo("TestWindowHit: view GL_VENDOR = '%s', GL_RENDERER = '%s', GL_VERSION = '%s', device pixel ratio = %g, GL size = %d x %d",
		      qPrintable(GLString(GL_VENDOR)), qPrintable(viewRenderer), qPrintable(GLString(GL_VERSION)),
		      view.win->getDevicePixelRatio(), view.win->glWidth(), view.win->glHeight());
		QCOMPARE(viewRenderer, harnessRenderer);
	}

	void cleanupTestCase()
	{
		m_view.reset();
	}

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		QVERIFY(m_view && m_view->shown);
		const QString why = m_view->shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	void noDataBeforeFirstPaint()
	{
		ccGLWindowInterface* win    = nullptr;
		QWidget*             widget = nullptr;
		ccGLWindowInterface::Create(win, widget, false, true);
		std::unique_ptr<QWidget> owner(widget);

		QVERIFY(!win->paintedCamera().valid);
		CCVector3d hit(1, 2, 3);
		QVERIFY(!win->hitTestPaintedFrame(CCVector3d(0, 0, CameraDistance), CCVector3d(0, 0, -1), 0.0, nullptr, hit));
		QCOMPARE(hit.x, 1.0);
	}

	void hitOnPaintedPlane_data()
	{
		AddProjectionRows();
	}

	void hitOnPaintedPlane()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		const ccGLWindowInterface::PaintedCamera& painted = view.win->paintedCamera();
		QVERIFY(painted.valid);
		QVERIFY(!painted.stereo);
		QCOMPARE(painted.camera.perspective, perspective);
		QCOMPARE(painted.camera.viewport[2], view.win->glWidth());
		QCOMPARE(painted.camera.viewport[3], view.win->glHeight());

		// the ray through the view center
		CCVector3d hit;
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
		QVERIFY2(std::abs(hit.z) < 1e-3, qPrintable(QString("z = %1").arg(hit.z, 0, 'g', 10)));
		QVERIFY(std::abs(hit.x) < 1e-3);
		QVERIFY(std::abs(hit.y) < 1e-3);

		// a ray off the center: the hit is on the ray
		QVERIFY(view.hitTo(CCVector3d(2, -1, 0), hit));
		QVERIFY2(std::abs(hit.z) < 1e-3, qPrintable(QString("z = %1").arg(hit.z, 0, 'g', 10)));
		QVERIFY(std::abs(hit.x - 2.0) < 1e-3);
		QVERIFY(std::abs(hit.y + 1.0) < 1e-3);

		// selection only
		const ccBBox around(CCVector3(1, -2, -1), CCVector3(3, 0, 1), true);
		const ccBBox away(CCVector3(-4, -4, -1), CCVector3(-3, -3, 1), true);
		QVERIFY(view.hitTo(CCVector3d(2, -1, 0), hit, 0.0, &around));
		QVERIFY(!view.hitTo(CCVector3d(2, -1, 0), hit, 0.0, &away));

		// a ray that points away from the plane
		QVERIFY(!view.win->hitTestPaintedFrame(CCVector3d(0, 0, CameraDistance), CCVector3d(0, 0, 1), 0.0, nullptr, hit));
	}

	void noDataOnEmptyPixel_data()
	{
		AddProjectionRows();
	}

	void noDataOnEmptyPixel()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		CCVector3d hit(1, 2, 3);
		// beside the plane, inside the view (half width of the view at the plane: 40 * tan(15 deg) = 10.7)
		QVERIFY(!view.hitTo(CCVector3d(8, 0, 0), hit));
		QCOMPARE(hit.x, 1.0);
		// positive control: the same view has data on the plane
		QVERIFY(view.hitTo(CCVector3d(4, 0, 0), hit));
	}

	void apertureSetsTheDepthWindow_data()
	{
		AddProjectionRows();
	}

	//! The window is larger than 3 x 3 pixels, and its size comes from the aperture
	void apertureSetsTheDepthWindow()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		const double pixelSize = view.pixelSizeOnPlane();
		QVERIFY(pixelSize > 0.0);
		ccViewVolume volume;
		QVERIFY(view.win->getViewVolume(volume));

		// 6 pixels beside the edge of the plane: out of the smallest window (half size 2), inside the largest one (half size 16)
		const CCVector3d target(PlaneHalfSize + 6 * pixelSize, 0, 0);
		CCVector3d       hit;
		QVERIFY(!view.hitTo(target, hit, 0.0));
		QVERIFY(view.hitTo(target, hit, volume.right - volume.left));
		QVERIFY2(std::abs(hit.z) < 1e-3, qPrintable(QString("z = %1").arg(hit.z, 0, 'g', 10)));
		// the hit is on the ray, not on the plane edge
		QVERIFY(std::abs(hit.x - target.x) < 1e-3);
	}

	void noDataAfterCameraChangeBeforePaint()
	{
		SHOW_VIEW(view, true);

		CCVector3d hit;
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));

		// another camera position, no paint
		// (the new camera sees the same point of the plane, at a pixel where the painted frame has a depth:
		//  a hit test with the live camera gives a point here)
		view.win->setCameraPos(CCVector3d(3, 0, CameraDistance));
		QCOMPARE(view.win->getViewportParameters().getCameraCenter().x, 3.0);
		hit = CCVector3d(1, 2, 3);
		QVERIFY(!view.hitTo(CCVector3d(0, 0, 0), hit));
		QCOMPARE(hit.x, 1.0);

		// positive control: after the paint, the same ray has data
		QVERIFY(view.paint());
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
		QVERIFY(std::abs(hit.z) < 1e-3);
	}

	//! After a resize, the record is the one of the new depth buffer
	/** QOpenGLWidget paints inside its resize event, so no state "after the resize, before the paint" exists for a test.
	**/
	void recordFollowsResize()
	{
		SHOW_VIEW(view, true);
		QVERIFY(view.win->paintedCamera().valid);
		const int oldWidth = view.win->glWidth();
		QCOMPARE(view.win->paintedCamera().camera.viewport[2], oldWidth);

		view.widget->resize(200, 160);
		QVERIFY(view.paint());
		QVERIFY(view.win->glWidth() < oldWidth);
		QVERIFY(view.win->paintedCamera().valid);
		QCOMPARE(view.win->paintedCamera().camera.viewport[2], view.win->glWidth());
		QCOMPARE(view.win->paintedCamera().camera.viewport[3], view.win->glHeight());

		CCVector3d hit;
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
		QVERIFY(std::abs(hit.z) < 1e-3);
		QVERIFY(view.hitTo(CCVector3d(2, -1, 0), hit));
		QVERIFY(std::abs(hit.x - 2.0) < 1e-3);
		QVERIFY(!view.hitTo(CCVector3d(8, 0, 0), hit));
	}

	//! The center cross of the orthographic view is not a hit
	void noDataBesideThePlaneAtViewCenter_data()
	{
		AddProjectionRows();
	}

	void noDataBesideThePlaneAtViewCenter()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		// the view center is beside the plane
		view.setCamera(perspective, 8.0);
		QVERIFY(view.paint());

		CCVector3d hit(1, 2, 3);
		QVERIFY(!view.hitTo(CCVector3d(8, 0, 0), hit));
		QCOMPARE(hit.x, 1.0);
		// positive control: this frame has data on the plane
		QVERIFY(view.hitTo(CCVector3d(4, 0, 0), hit));
		QVERIFY(std::abs(hit.z) < 1e-3);
	}

	void noDataInEmptyScene_data()
	{
		AddProjectionRows();
	}

	void noDataInEmptyScene()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		view.setPlaneInScene(false);
		const bool painted = view.paint();
		CCVector3d hit(1, 2, 3);
		const bool data = view.hitTo(CCVector3d(0, 0, 0), hit);
		view.setPlaneInScene(true);

		QVERIFY(painted);
		QVERIFY(!data);
		QCOMPARE(hit.x, 1.0);

		// positive control: with the plane again, the same ray has data
		QVERIFY(view.paint());
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
	}

	//! A ray through the pivot symbol hits the scene behind the symbol
	void pivotSymbolIsNotAHit_data()
	{
		AddProjectionRows();
	}

	void pivotSymbolIsNotAHit()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		const ccGLWindowInterface::PivotVisibility visibility = view.win->getPivotVisibility();
		view.setPlaneInSceneTree(true);
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		// the pivot is 5 units in front of the plane, on the ray
		view.setCamera(perspective, 0.0, 5.0);
		const bool painted = view.paint();
		CCVector3d hit(1, 2, 3);
		const bool data = view.hitTo(CCVector3d(0, 0, 0), hit);
		view.win->setPivotVisibility(visibility);
		view.setPlaneInSceneTree(false);

		QVERIFY(painted);
		QVERIFY(data);
		QVERIFY2(std::abs(hit.z) < 1e-3, qPrintable(QString("z = %1").arg(hit.z, 0, 'g', 10)));
	}

	//! A ray through the star of the custom light hits the scene behind the star
	void customLightSymbolIsNotAHit_data()
	{
		AddProjectionRows();
	}

	void customLightSymbolIsNotAHit()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		const CCVector3f position = view.win->getCustomLightPosition();
		// the light is 5 units in front of the plane, on the ray
		view.win->setCustomLightPosition(CCVector3f(0, 0, 5));
		view.win->setCustomLight(true);
		const bool painted = view.paint();
		CCVector3d hit(1, 2, 3);
		const bool data = view.hitTo(CCVector3d(0, 0, 0), hit);
		view.win->setCustomLight(false);
		view.win->setCustomLightPosition(position);

		QVERIFY(painted);
		QVERIFY(data);
		QVERIFY2(std::abs(hit.z) < 1e-3, qPrintable(QString("z = %1").arg(hit.z, 0, 'g', 10)));

		// the star is in the picture again after the change: the view still paints, and the scene still gives data
		QVERIFY(view.paint());
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
	}

	void noDataAfterCaptureAtZoom1()
	{
		SHOW_VIEW(view, true);
		QVERIFY(view.win->hasMainFBO());
		CCVector3d hit;
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));

		// a capture at zoom 1 draws to the main FBO of the view, with the overlay items
		const QImage image = view.win->renderToImage(1.0f, false, true, true);
		QVERIFY(!image.isNull());
		QVERIFY(!view.win->paintedCamera().valid);
		QVERIFY(!view.hitTo(CCVector3d(0, 0, 0), hit));

		QVERIFY(view.paint());
		QVERIFY(view.win->paintedCamera().valid);
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
	}

	//! No main FBO: no record and no data. A change of the main FBO clears the record.
	void noDataWithoutMainFBO()
	{
		SHOW_VIEW(view, true);
		QVERIFY(view.win->hasMainFBO());
		QVERIFY(view.win->paintedCamera().valid);

		view.win->removeMainFBO();
		QVERIFY(!view.win->hasMainFBO());
		QVERIFY(!view.win->paintedCamera().valid);

		// a paint with no main FBO writes no record
		const bool painted = view.paint();
		const bool valid   = view.win->paintedCamera().valid;
		CCVector3d hit(1, 2, 3);
		const bool data = view.hitTo(CCVector3d(0, 0, 0), hit);

		// a new main FBO: no record before the next paint
		const bool restored      = view.win->restoreMainFBO();
		const bool validRestored = view.win->paintedCamera().valid;

		QVERIFY(painted);
		QVERIFY(!valid);
		QVERIFY(!data);
		QVERIFY(restored);
		QVERIFY(view.win->hasMainFBO());
		QVERIFY(!validRestored);

		QVERIFY(view.paint());
		QVERIFY(view.win->paintedCamera().valid);
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
		QVERIFY(std::abs(hit.z) < 1e-3);
	}

	//! The resize function clears the record (the resize event of the widget paints at once, so the test calls the function)
	void recordClearedByResize()
	{
		SHOW_VIEW(view, true);
		QVERIFY(view.win->paintedCamera().valid);

		view.win->resizeGLOnly(view.widget->width(), view.widget->height());
		QVERIFY(!view.win->paintedCamera().valid);
		CCVector3d hit(1, 2, 3);
		QVERIFY(!view.hitTo(CCVector3d(0, 0, 0), hit));
		QCOMPARE(hit.x, 1.0);

		QVERIFY(view.paint());
		QVERIFY(view.win->paintedCamera().valid);
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
	}

	void noDataOnAnotherThread()
	{
		SHOW_VIEW(view, true);
		CCVector3d hit(1, 2, 3);
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));

		hit                           = CCVector3d(1, 2, 3);
		bool                     data = true;
		std::unique_ptr<QThread> thread(QThread::create([&view, &hit, &data]()
		                                                { data = view.hitTo(CCVector3d(0, 0, 0), hit); }));
		thread->start();
		QVERIFY(thread->wait(10000));
		QVERIFY(!data);
		QCOMPARE(hit.x, 1.0);
	}

	//! Review Focus 3: a view of width 0 or height 0 gives "no data"
	void noDataForAViewOfSizeZero()
	{
		SHOW_VIEW(view, true);
		ccViewVolume volume;
		CCVector3d   P(1, 2, 3);
		QVERIFY(view.win->getViewVolume(volume));
		QVERIFY(view.win->getNearPlanePos(QPoint(0, 0), P));

		P = CCVector3d(1, 2, 3);
		view.win->setViewportOnly(0, view.widget->height());
		const bool volumeW = view.win->getViewVolume(volume);
		const bool pointW  = view.win->getNearPlanePos(QPoint(0, 0), P);
		view.win->setViewportOnly(view.widget->width(), 0);
		const bool volumeH = view.win->getViewVolume(volume);
		const bool pointH  = view.win->getNearPlanePos(QPoint(0, 0), P);
		view.win->setViewportOnly(view.widget->width(), view.widget->height());

		QVERIFY(!volumeW);
		QVERIFY(!pointW);
		QVERIFY(!volumeH);
		QVERIFY(!pointH);
		QCOMPARE(P.x, 1.0);
		QVERIFY(view.win->getViewVolume(volume));
	}

	void noDataInStereoMode()
	{
		SHOW_VIEW(view, true);

		ccGLWindowInterface::StereoParams params;
		params.glassType = ccGLWindowInterface::StereoParams::RED_CYAN;
		QVERIFY(view.win->enableStereoMode(params));

		// before the first stereo paint: the record is the one of a mono frame, the view is in stereo mode
		CCVector3d early;
		QVERIFY(view.win->paintedCamera().valid);
		QVERIFY(!view.win->paintedCamera().stereo);
		QVERIFY(!view.hitTo(CCVector3d(0, 0, 0), early));

		QVERIFY(view.paint());
		QVERIFY(view.win->paintedCamera().valid);
		QVERIFY(view.win->paintedCamera().stereo);
		CCVector3d hit;
		QVERIFY(!view.hitTo(CCVector3d(0, 0, 0), hit));

		// positive control: the same view has data again in mono mode
		view.win->disableStereoMode();
		QVERIFY(view.paint());
		QVERIFY(!view.win->paintedCamera().stereo);
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
	}

	void autoPickPivotStillReadsTheDepth_data()
	{
		QTest::addColumn<bool>("paintBeforeTheEnd");
		QTest::newRow("no paint before the end of the read") << false;
		QTest::newRow("the GPU is behind over a paint") << true;
	}

	//! The pick of the pivot at the view center reads its depth through the same FBO rule (getGLDepth)
	/** The GPU gives the depth when it has it, and a paint in between does not end the read (#263): the test takes
	    the pivot at the end of the request (View::pivotAtEndOf), never after a count of paints.
	**/
	void autoPickPivotStillReadsTheDepth()
	{
		QFETCH(bool, paintBeforeTheEnd);
		SHOW_VIEW(view, true);

		// a pivot behind the plane
		ccViewportParameters params = view.win->getViewportParameters();
		params.setPivotPoint(CCVector3d(0, 0, -5), false);
		view.win->setViewportParameters(params);
		QVERIFY(view.paint());
		QCOMPARE(view.win->getViewportParameters().getPivotPoint().z, -5.0);

		// the GPU is behind: the polls of the view leave the request pending, over one more paint
		view.win->holdAutoPickPoll(paintBeforeTheEnd);
		std::optional<View::StartedAutoPick> pick              = view.startAutoPick();
		const bool                           painted           = (!paintBeforeTheEnd || view.paint());
		const bool                           pendingAfterPaint = view.win->requestPending();
		// the GPU has the depth now
		view.win->holdAutoPickPoll(false);
		const std::optional<CCVector3d> pivot = pick ? view.pivotAtEndOf(std::move(*pick)) : std::nullopt;

		QVERIFY2(pick, "no paint with the auto-pick");
		QVERIFY(painted);
		if (paintBeforeTheEnd)
		{
			// positive control: the request of the first paint was pending after the second one
			QVERIFY2(pendingAfterPaint, "the request was not pending after the paint: the row proves nothing");
		}
		QVERIFY2(pivot, "the auto-pick request did not end");
		QVERIFY2(std::abs(pivot->z) < 1e-3, qPrintable(QString("z = %1").arg(pivot->z, 0, 'g', 10)));

		// the pick left the FBO binding as it was: the hit test still reads the frame
		CCVector3d hit;
		QVERIFY(view.paint());
		QVERIFY(view.hitTo(CCVector3d(0, 0, 0), hit));
		QVERIFY(std::abs(hit.z) < 1e-3);
	}

	void viewVolumeMatchesProjection_data()
	{
		AddProjectionRows();
	}

	void viewVolumeMatchesProjection()
	{
		QFETCH(bool, perspective);
		SHOW_VIEW(view, perspective);

		ccViewVolume volume;
		QVERIFY(view.win->getViewVolume(volume));

		const ccGLWindowInterface::PaintedCamera& painted = view.win->paintedCamera();
		QVERIFY(painted.valid);
		const ccGLMatrixd scale = view.win->getViewportParameters().computeScaleMatrix(QRect(0, 0, view.win->glWidth(), view.win->glHeight()));
		ccViewVolume      expected;
		QVERIFY(ccViewVolume::FromProjection(painted.camera.projectionMat, perspective, scale.data()[0], scale.data()[5], expected));

		QCOMPARE(volume.perspective, perspective);
		QCOMPARE(volume.left, expected.left);
		QCOMPARE(volume.right, expected.right);
		QCOMPARE(volume.bottom, expected.bottom);
		QCOMPARE(volume.top, expected.top);
		QCOMPARE(volume.zNear, expected.zNear);
		QCOMPARE(volume.zFar, expected.zFar);

		// the volume is the one of this camera: half width at the plane = 40 * tan(fov / 2)
		const double halfWidth         = (volume.right - volume.left) / 2 * (perspective ? CameraDistance / volume.zNear : 1.0);
		const double expectedHalfWidth = CameraDistance * std::tan(CCCoreLib::DegreesToRadians(view.win->getViewportParameters().fov_deg / 2.0));
		QVERIFY2(std::abs(halfWidth - expectedHalfWidth) < 1e-6 * expectedHalfWidth, qPrintable(QString("%1 / %2").arg(halfWidth).arg(expectedHalfWidth)));
	}

	//! A position outside the view gives "no data". The test gives the position: it does not depend on the mouse.
	void cursorOutsideViewGivesNoData()
	{
		SHOW_VIEW(view, true);
		const int w = view.widget->width();
		const int h = view.widget->height();

		// positive control: a position inside the view
		const QPoint local(w / 3, h / 4);
		CCVector3d   P;
		QVERIFY(view.win->getNearPlanePos(local, P));
		// the point is on the near plane (window depth 0), at the GL pixel of the position (Review Focus 4)
		ccGLCameraParameters camera;
		view.win->getGLCameraParameters(camera);
		CCVector3d window;
		QVERIFY(camera.project(P, window));
		const CCVector2i pixel = ccPaintedFrameHit::CursorToGLPixel(local, view.win->getDevicePixelRatio(), view.win->glHeight());
		QVERIFY2(std::abs(window.x - pixel.x) < 1e-3, qPrintable(QString("x: %1 / %2").arg(window.x).arg(pixel.x)));
		QVERIFY2(std::abs(window.y - pixel.y) < 1e-3, qPrintable(QString("y: %1 / %2").arg(window.y).arg(pixel.y)));
		QVERIFY2(std::abs(window.z) < 1e-6, qPrintable(QString("z: %1").arg(window.z)));

		// the corners of the view are inside
		QVERIFY(view.win->getNearPlanePos(QPoint(0, 0), P));
		QVERIFY(view.win->getNearPlanePos(QPoint(w - 1, h - 1), P));

		// outside, on each side
		const QPoint outside[] = {QPoint(-1, h / 2), QPoint(w, h / 2), QPoint(w / 2, -1), QPoint(w / 2, h), QPoint(-4000, -4000), QPoint(4000, 4000)};
		for (const QPoint& position : outside)
		{
			P = CCVector3d(1, 2, 3);
			QVERIFY2(!view.win->getNearPlanePos(position, P), qPrintable(QString("%1, %2").arg(position.x()).arg(position.y())));
			QCOMPARE(P.x, 1.0);
		}

		// the cursor function is the same function at the position of the cursor
		const QPoint cursor = QCursor::pos();
		CCVector3d   fromCursor(1, 2, 3);
		CCVector3d   fromPosition(1, 2, 3);
		const bool   cursorResult   = view.win->getCursorPosOnNearPlane(fromCursor);
		const bool   positionResult = view.win->getNearPlanePos(view.win->doMapFromGlobal(cursor), fromPosition);
		if (QCursor::pos() == cursor) // the user did not move the mouse between the two calls
		{
			QCOMPARE(cursorResult, positionResult);
			QCOMPARE(fromCursor.x, fromPosition.x);
			QCOMPARE(fromCursor.y, fromPosition.y);
			QCOMPARE(fromCursor.z, fromPosition.z);
		}
	}

	//! Last test: the view has no GL state after it
	void zzReleaseOfTheGLStateClearsTheRecord()
	{
		SHOW_VIEW(view, true);
		QVERIFY(view.win->paintedCamera().valid);

		view.win->releaseGL();
		QVERIFY(!view.win->paintedCamera().valid);
		CCVector3d hit(1, 2, 3);
		QVERIFY(!view.hitTo(CCVector3d(0, 0, 0), hit));
		QCOMPARE(hit.x, 1.0);
	}
};

QTEST_MAIN(TestWindowHit)
#include "TestWindowHit.moc"
