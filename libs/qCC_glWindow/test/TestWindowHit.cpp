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
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccPaintedFrameHit.h>
#include <ccViewVolume.h>

// qCC_db
#include <ccBBox.h>
#include <ccPlane.h>

// qCC_db tests
#include <GLTestHarness.h>

// Qt
#include <QCursor>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>

// System
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace
{
	//! Distance from the camera to the plane
	constexpr double CameraDistance = 40.0;
	//! Half size of the plane
	constexpr double PlaneHalfSize = 5.0;

	QString GLString(GLenum name)
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		if (!context)
		{
			return {};
		}
		const GLubyte* text = context->functions()->glGetString(name);
		return text ? QString::fromLatin1(reinterpret_cast<const char*>(text)) : QString("(null)");
	}

	//! One 3D view that paints a plane of size 10 at z = 0, with the camera on +Z
	/** The widget has the attribute Qt::WA_DontShowOnScreen: no window comes on the screen.
	**/
	class View
	{
	  public:
		ccGLWindowInterface* win    = nullptr;
		QWidget*             widget = nullptr;

		View()
		{
			ccGLWindowInterface::Create(win, widget, false, true);
			widget->setAttribute(Qt::WA_DontShowOnScreen, true);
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
		void setCamera(bool perspective, double x = 0.0)
		{
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = perspective;
			params.objectCenteredView   = true;
			params.viewMat.toIdentity();
			params.setPivotPoint(CCVector3d(x, 0, 0), false);
			params.setCameraCenter(CCVector3d(x, 0, CameraDistance), true);
			win->setViewportParameters(params);
		}

		//! Puts the view in its start state and paints it: mono, 320 x 240, camera on the Z axis
		/** The first call shows the widget (not on the screen) and waits for the first 3D paint.
		**/
		bool show(bool perspective)
		{
			if (win->stereoModeIsEnabled())
			{
				win->disableStereoMode();
			}
			widget->resize(320, 240);
			widget->move(0, 0);
			setCamera(perspective);
			if (!widget->isVisible())
			{
				widget->show();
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
		if (!view.show(perspective)) \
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

	void noDataInStereoMode()
	{
		SHOW_VIEW(view, true);

		ccGLWindowInterface::StereoParams params;
		params.glassType = ccGLWindowInterface::StereoParams::RED_CYAN;
		QVERIFY(view.win->enableStereoMode(params));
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

	//! The pick of the pivot at the view center reads its depth through the same FBO rule (getGLDepth)
	void autoPickPivotStillReadsTheDepth()
	{
		SHOW_VIEW(view, true);

		// a pivot behind the plane
		ccViewportParameters params = view.win->getViewportParameters();
		params.setPivotPoint(CCVector3d(0, 0, -5), false);
		view.win->setViewportParameters(params);
		QVERIFY(view.paint());
		QCOMPARE(view.win->getViewportParameters().getPivotPoint().z, -5.0);

		view.win->setAutoPickPivotAtCenter(true);
		// two paints: the pick can read the depth of the frame before (PBO)
		QVERIFY(view.paint());
		QVERIFY(view.paint());
		const CCVector3d pivot = view.win->getViewportParameters().getPivotPoint();
		view.win->setAutoPickPivotAtCenter(false);
		QVERIFY2(std::abs(pivot.z) < 1e-3, qPrintable(QString("z = %1").arg(pivot.z, 0, 'g', 10)));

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

	void cursorOutsideViewGivesNoData()
	{
		SHOW_VIEW(view, true);

		// The test does not move the mouse cursor, and a widget that is not on the screen does not move.
		// The test changes the size of the widget, so that the cursor is inside it, then outside it.
		const QPoint cursor         = QCursor::pos();
		const QPoint local          = view.win->doMapFromGlobal(cursor);
		auto         userMovedMouse = [&cursor]()
		{
			return QCursor::pos() != cursor;
		};

		// positive control: a view that holds the cursor (possible when the cursor is right of and below the widget origin)
		if (local.x() >= 0 && local.y() >= 0 && local.x() < 3000 && local.y() < 3000)
		{
			view.widget->resize(std::max(320, local.x() + 50), std::max(240, local.y() + 50));
			QVERIFY(view.paint());
			QVERIFY(view.widget->rect().contains(local));

			CCVector3d P;
			const bool inside = view.win->getCursorPosOnNearPlane(P);
			if (userMovedMouse())
			{
				QSKIP("The mouse cursor moved during the test");
			}
			QVERIFY(inside);
			// the point is on the near plane (window depth 0), at the pixel of the cursor
			ccGLCameraParameters camera;
			view.win->getGLCameraParameters(camera);
			CCVector3d window;
			QVERIFY(camera.project(P, window));
			const CCVector2i pixel = ccPaintedFrameHit::CursorToGLPixel(local, view.win->getDevicePixelRatio(), view.win->glHeight());
			QVERIFY2(std::abs(window.x - pixel.x) < 1e-3, qPrintable(QString("x: %1 / %2").arg(window.x).arg(pixel.x)));
			QVERIFY2(std::abs(window.y - pixel.y) < 1e-3, qPrintable(QString("y: %1 / %2").arg(window.y).arg(pixel.y)));
			QVERIFY2(std::abs(window.z) < 1e-6, qPrintable(QString("z: %1").arg(window.z)));
		}
		else
		{
			qInfo("cursorOutsideViewGivesNoData: no positive control, the cursor is at %d, %d of the widget", local.x(), local.y());
		}

		// a view that does not hold the cursor
		QSize size(320, 240);
		if (QRect(QPoint(0, 0), size).contains(local))
		{
			if (local.x() >= 16)
			{
				size.setWidth(local.x());
			}
			else if (local.y() >= 16)
			{
				size.setHeight(local.y());
			}
			else
			{
				QSKIP("The mouse cursor is on the corner of the widget: no view size puts it outside");
			}
		}
		view.widget->resize(size);
		QVERIFY(view.paint());
		QVERIFY(!view.widget->rect().contains(local));

		CCVector3d P(1, 2, 3);
		const bool inside = view.win->getCursorPosOnNearPlane(P);
		if (userMovedMouse())
		{
			QSKIP("The mouse cursor moved during the test");
		}
		QVERIFY(!inside);
		QCOMPARE(P.x, 1.0);
	}
};

QTEST_MAIN(TestWindowHit)
#include "TestWindowHit.moc"
