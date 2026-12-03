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
#include <ccPaintedFrameHit.h>

// qCC_db
#include <ccBBox.h>
#include <ccGenericGLDisplay.h>
#include <ccIncludeGL.h>

// Qt
#include <QObject>
#include <QPoint>
#include <QTest>

// System
#include <cmath>
#include <limits>

namespace
{
	const CCVector3d Eye(3, -2, 7);

	//! Camera rotation (world to camera) of the test views
	ccGLMatrixd Rotation()
	{
		ccGLMatrixd r;
		r.initFromParameters(0.6, CCVector3d(1, 2, 3), CCVector3d(0, 0, 0));
		return r;
	}

	//! Model-view matrix as the window builds it: scale * rotation * translation(-eye)
	/** The scale is not uniform (0.75, 0.75, 1), as computeScaleMatrix gives for a portrait view.
	**/
	ccGLMatrixd ModelView()
	{
		ccGLMatrixd scale;
		scale.toIdentity();
		scale.data()[0] = 0.75;
		scale.data()[5] = 0.75;

		ccGLMatrixd translation;
		translation.toIdentity();
		translation.setTranslation(-Eye);

		return scale * Rotation() * translation;
	}

	//! World view direction: the camera -Z axis
	CCVector3d ViewDir()
	{
		CCVector3d d(0, 0, -1);
		Rotation().transposed().applyRotation(d);
		return d;
	}

	ccGLCameraParameters PerspectiveCamera()
	{
		ccGLCameraParameters c;
		c.modelViewMat  = ModelView();
		c.projectionMat = ccGL::Frustum(-0.4, 0.4, -0.3, 0.3, 0.5, 100);
		c.viewport[0]   = 0;
		c.viewport[1]   = 0;
		c.viewport[2]   = 800;
		c.viewport[3]   = 600;
		c.perspective   = true;
		c.fov_deg       = 30.0f;
		return c;
	}

	ccGLCameraParameters OrthoCamera()
	{
		ccGLCameraParameters c = PerspectiveCamera();
		c.projectionMat        = ccGL::Ortho(-4, 4, -3, 3, 1, 100);
		c.perspective          = false;
		return c;
	}

	//! World point at the center of a pixel, at a normalized depth
	CCVector3d WorldOfPixel(const ccGLCameraParameters& c, int x, int y, double z)
	{
		CCVector3d world;
		const bool ok = c.unproject(CCVector3d(x + 0.5, y + 0.5, z), world);
		Q_ASSERT(ok);
		Q_UNUSED(ok);
		return world;
	}
} // namespace

class TestPaintedFrameHit : public QObject
{
	Q_OBJECT

  private slots:
	void rayThroughEyeGivesPixel()
	{
		const ccGLCameraParameters c = PerspectiveCamera();
		const CCVector3d           P = WorldOfPixel(c, 200, 450, 0.7);
		CCVector3d                 d = P - Eye;
		d.normalize();

		CCVector2i pixel(-1, -1);
		QVERIFY(ccPaintedFrameHit::RayToPixel(c, Eye, d, pixel));
		QCOMPARE(pixel.x, 200);
		QCOMPARE(pixel.y, 450);

		// an origin on the ray, in front of the eye, gives the same pixel
		const CCVector3d onRay = Eye + d * 2.0;
		QVERIFY(ccPaintedFrameHit::RayToPixel(c, onRay, d, pixel));
		QCOMPARE(pixel.x, 200);
		QCOMPARE(pixel.y, 450);
	}

	void rayThatMissesEyeGivesNoData()
	{
		const ccGLCameraParameters c = PerspectiveCamera();
		const CCVector3d           P = WorldOfPixel(c, 200, 450, 0.7);
		CCVector3d                 d = P - Eye;
		d.normalize();

		// one unit sideways: perpendicular to the ray
		CCVector3d side = d.orthogonal();
		side.normalize();

		CCVector2i pixel(-1, -1);
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye + side, d, pixel));
	}

	void rayAwayFromViewGivesNoData()
	{
		// a ray through the eye that points behind the camera has no pixel
		const ccGLCameraParameters c = PerspectiveCamera();
		CCVector2i                 pixel;
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye, -ViewDir(), pixel));
		QVERIFY(!ccPaintedFrameHit::RayToPixel(OrthoCamera(), Eye, -ViewDir(), pixel));
	}

	void rayOutsideViewportGivesNoData()
	{
		const ccGLCameraParameters c = PerspectiveCamera();
		// a direction far to the side of the view direction, still in front of the eye
		CCVector3d side = ViewDir().orthogonal();
		side.normalize();
		CCVector3d d = ViewDir() + side * 5.0;
		d.normalize();

		CCVector2i pixel;
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye, d, pixel));
	}

	void orthoRayNotParallelGivesNoData()
	{
		const ccGLCameraParameters c      = OrthoCamera();
		const CCVector3d           origin = WorldOfPixel(c, 300, 100, 0.2);
		const CCVector3d           v      = ViewDir();

		// a parallel ray gives its pixel
		CCVector2i pixel(-1, -1);
		QVERIFY(ccPaintedFrameHit::RayToPixel(c, origin, v, pixel));
		QCOMPARE(pixel.x, 300);
		QCOMPARE(pixel.y, 100);

		// the same ray turned 0.01 rad
		CCVector3d axis = v.orthogonal();
		axis.normalize();
		ccGLMatrixd turn;
		turn.initFromParameters(0.01, axis, CCVector3d(0, 0, 0));
		CCVector3d turned = v;
		turn.applyRotation(turned);

		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, origin, turned, pixel));
	}

	void zeroViewportGivesNoData()
	{
		ccGLCameraParameters c = PerspectiveCamera();
		const CCVector3d     P = WorldOfPixel(c, 200, 450, 0.7);
		CCVector3d           d = P - Eye;
		d.normalize();

		CCVector2i pixel;
		c.viewport[2] = 0;
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye, d, pixel));

		c.viewport[2] = 800;
		c.viewport[3] = 0;
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye, d, pixel));

		ccGLCameraParameters o = OrthoCamera();
		o.viewport[2]          = 0;
		QVERIFY(!ccPaintedFrameHit::RayToPixel(o, Eye, ViewDir(), pixel));
	}

	void notFiniteRayGivesNoData()
	{
		const ccGLCameraParameters c = PerspectiveCamera();
		CCVector2i                 pixel;
		const double               nan = std::numeric_limits<double>::quiet_NaN();
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye, CCVector3d(nan, 0, -1), pixel));
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, CCVector3d(nan, 0, 0), ViewDir(), pixel));
		QVERIFY(!ccPaintedFrameHit::RayToPixel(c, Eye, CCVector3d(0, 0, 0), pixel));
	}

	void hitBehindOriginIsRefused()
	{
		const CCVector3d origin(0, 0, 0);
		const CCVector3d dir(0, 0, 1);
		QVERIFY(!ccPaintedFrameHit::AcceptHit(origin, dir, CCVector3d(0, 0, -1), nullptr));
		QVERIFY(!ccPaintedFrameHit::AcceptHit(origin, dir, origin, nullptr));
		// positive control
		QVERIFY(ccPaintedFrameHit::AcceptHit(origin, dir, CCVector3d(0, 0, 5), nullptr));
	}

	void hitOutsideSelectionBoxIsRefused()
	{
		const ccBBox     box(CCVector3(0, 0, 0), CCVector3(1, 1, 1), true);
		const CCVector3d origin(0.5, 0.5, -1);
		const CCVector3d dir(0, 0, 1);

		QVERIFY(!ccPaintedFrameHit::AcceptHit(origin, dir, CCVector3d(0.5, 0.5, 5), &box));
		// positive control
		QVERIFY(ccPaintedFrameHit::AcceptHit(origin, dir, CCVector3d(0.5, 0.5, 0.5), &box));

		// an invalid box contains nothing
		const ccBBox invalid;
		QVERIFY(!ccPaintedFrameHit::AcceptHit(origin, dir, CCVector3d(0.5, 0.5, 0.5), &invalid));
	}

	void windowHalfSizeIsClamped()
	{
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(0.0, 10.0, 800), ccPaintedFrameHit::MinHalfSize);
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(0.0, 10.0, 800), 2);
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(1.0e9, 10.0, 800), ccPaintedFrameHit::MaxHalfSize);
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(1.0e9, 10.0, 800), 16);
		// inside the range: ceil(1 * 100 / 10 / 2) = 5
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(1.0, 10.0, 100), 5);
		// no value leaves the range, and no division by zero escapes
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(1.0, 0.0, 100), 2);
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(1.0, 10.0, 0), 2);
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(std::numeric_limits<double>::quiet_NaN(), 10.0, 100), 2);
		QCOMPARE(ccPaintedFrameHit::WindowHalfSize(std::numeric_limits<double>::infinity(), 10.0, 100), 16);
	}

	void cursorPixelUsesDevicePixelRatio()
	{
		const CCVector2i p = ccPaintedFrameHit::CursorToGLPixel(QPoint(100, 50), 2.0, 1200);
		QCOMPARE(p.x, 200);
		QCOMPARE(p.y, 1099);

		const CCVector2i q = ccPaintedFrameHit::CursorToGLPixel(QPoint(100, 50), 1.0, 600);
		QCOMPARE(q.x, 100);
		QCOMPARE(q.y, 549);
	}
};

QTEST_GUILESS_MAIN(TestPaintedFrameHit)
#include "TestPaintedFrameHit.moc"
