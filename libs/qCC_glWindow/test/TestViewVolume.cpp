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
#include <ccViewVolume.h>

// qCC_db
#include <ccIncludeGL.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <cmath>
#include <limits>

namespace
{
	constexpr double Pi = 3.14159265358979323846;

	double DegToRad(double deg)
	{
		return deg * Pi / 180.0;
	}

	void CompareVolume(const ccViewVolume& v, double l, double r, double b, double t, double n, double f)
	{
		const double tolerance = 1.0e-9;
		QVERIFY2(std::abs(v.left - l) <= tolerance, qPrintable(QString("left %1 != %2").arg(v.left, 0, 'g', 17).arg(l)));
		QVERIFY2(std::abs(v.right - r) <= tolerance, qPrintable(QString("right %1 != %2").arg(v.right, 0, 'g', 17).arg(r)));
		QVERIFY2(std::abs(v.bottom - b) <= tolerance, qPrintable(QString("bottom %1 != %2").arg(v.bottom, 0, 'g', 17).arg(b)));
		QVERIFY2(std::abs(v.top - t) <= tolerance, qPrintable(QString("top %1 != %2").arg(v.top, 0, 'g', 17).arg(t)));
		QVERIFY2(std::abs(v.zNear - n) <= 1.0e-9 * std::max(1.0, n), qPrintable(QString("near %1 != %2").arg(v.zNear, 0, 'g', 17).arg(n)));
		QVERIFY2(std::abs(v.zFar - f) <= 1.0e-9 * std::max(1.0, f), qPrintable(QString("far %1 != %2").arg(v.zFar, 0, 'g', 17).arg(f)));
	}
} // namespace

class TestViewVolume : public QObject
{
	Q_OBJECT

  private slots:
	void frustumGivesSixValues()
	{
		const ccGLMatrixd proj = ccGL::Frustum(-2, 2, -1, 1, 0.5, 100);

		ccViewVolume v;
		QVERIFY(ccViewVolume::FromProjection(proj, true, 1.0, 1.0, v));
		QVERIFY(v.perspective);
		CompareVolume(v, -2, 2, -1, 1, 0.5, 100);

		ccViewVolume half;
		QVERIFY(ccViewVolume::FromProjection(proj, true, 0.5, 0.5, half));
		CompareVolume(half, -4, 4, -2, 2, 0.5, 100);
	}

	void asymmetricFrustumGivesSixValues()
	{
		// the stereo and center-offset paths build an asymmetric frustum
		const ccGLMatrixd proj = ccGL::Frustum(-1.5, 2.5, -0.5, 1.25, 2, 40);

		ccViewVolume v;
		QVERIFY(ccViewVolume::FromProjection(proj, true, 1.0, 1.0, v));
		CompareVolume(v, -1.5, 2.5, -0.5, 1.25, 2, 40);
	}

	void orthoGivesSixValues()
	{
		const ccGLMatrixd proj = ccGL::Ortho(-3, 3, -2, 2, 1, 50);

		ccViewVolume v;
		QVERIFY(ccViewVolume::FromProjection(proj, false, 1.0, 1.0, v));
		QVERIFY(!v.perspective);
		CompareVolume(v, -3, 3, -2, 2, 1, 50);
	}

	void fovConvertsBothWays_data()
	{
		QTest::addColumn<int>("width");
		QTest::addColumn<int>("height");
		QTest::addColumn<double>("scale");
		QTest::newRow("landscape 800x600") << 800 << 600 << 1.0;
		QTest::newRow("portrait 600x800") << 600 << 800 << 0.75;
	}

	void fovConvertsBothWays()
	{
		QFETCH(int, width);
		QFETCH(int, height);
		QFETCH(double, scale);

		const double fov_deg         = 30.0;
		const double heightOverWidth = static_cast<double>(height) / width;

		// the paint path (ccGLWindowInterface::computeProjectionMatrix): xMax = zNear tan(fov/2), yMax = xMax * h / w
		const double zNear = 0.5;
		const double xMax  = zNear * std::tan(DegToRad(fov_deg / 2));
		const double yMax  = xMax * heightOverWidth;

		ccViewVolume v;
		QVERIFY(ccViewVolume::FromProjection(ccGL::Frustum(-xMax, xMax, -yMax, yMax, zNear, 100), true, scale, scale, v));

		const double vertical = v.verticalFov_rad();
		QVERIFY(std::abs(vertical - 2 * std::atan(std::tan(DegToRad(fov_deg / 2)) * heightOverWidth / scale)) <= 1.0e-9);

		const double back_deg = ccViewVolume::FovDegFromVertical(vertical, heightOverWidth, scale);
		QVERIFY2(std::abs(back_deg - fov_deg) <= 1.0e-9, qPrintable(QString("fov %1").arg(back_deg, 0, 'g', 17)));
	}

	void orthoHalfWidthConvertsBothWays_data()
	{
		QTest::addColumn<double>("scale");
		QTest::newRow("scale 1") << 1.0;
		QTest::newRow("scale 0.75") << 0.75;
	}

	void orthoHalfWidthConvertsBothWays()
	{
		QFETCH(double, scale);

		const double focal   = 12.5;
		const double fov_deg = 30.0;

		// the paint path: xMax = |f| tan(fov/2), then the volume divides by the x scale
		const double xMax = focal * std::tan(DegToRad(fov_deg / 2));
		ccViewVolume v;
		QVERIFY(ccViewVolume::FromProjection(ccGL::Ortho(-xMax, xMax, -xMax, xMax, 1, 50), false, scale, scale, v));

		const double halfWidth = ccViewVolume::OrthoHalfWidthFromFocal(focal, fov_deg, scale);
		QVERIFY(std::abs(halfWidth - v.right) <= 1.0e-9);

		const double back = ccViewVolume::FocalFromOrthoHalfWidth(v.right, fov_deg, scale);
		QVERIFY2(std::abs(back - focal) <= 1.0e-9, qPrintable(QString("focal %1").arg(back, 0, 'g', 17)));

		// the sign of the focal distance has no effect on the half width
		QVERIFY(std::abs(ccViewVolume::OrthoHalfWidthFromFocal(-focal, fov_deg, scale) - halfWidth) <= 1.0e-12);
	}

	void zeroScaleOrNotFiniteIsRefused()
	{
		const ccGLMatrixd proj = ccGL::Frustum(-2, 2, -1, 1, 0.5, 100);
		ccViewVolume      v;

		// positive control: the same matrix with a valid scale is accepted
		QVERIFY(ccViewVolume::FromProjection(proj, true, 1.0, 1.0, v));

		QVERIFY(!ccViewVolume::FromProjection(proj, true, 0.0, 1.0, v));
		QVERIFY(!ccViewVolume::FromProjection(proj, true, 1.0, 0.0, v));
		QVERIFY(!ccViewVolume::FromProjection(proj, false, 0.0, 0.0, v));
		QVERIFY(!ccViewVolume::FromProjection(proj, true, std::numeric_limits<double>::quiet_NaN(), 1.0, v));

		ccGLMatrixd bad = proj;
		bad.data()[5]   = std::numeric_limits<double>::quiet_NaN();
		QVERIFY(!ccViewVolume::FromProjection(bad, true, 1.0, 1.0, v));
		QVERIFY(!ccViewVolume::FromProjection(bad, false, 1.0, 1.0, v));

		// a degenerate matrix gives an infinite value: refused, no division result escapes
		ccGLMatrixd zero;
		zero.toZero();
		QVERIFY(!ccViewVolume::FromProjection(zero, true, 1.0, 1.0, v));
		QVERIFY(!ccViewVolume::FromProjection(zero, false, 1.0, 1.0, v));
	}

	void zeroFovOrScaleGivesNaN()
	{
		// no division by zero escapes as a finite or infinite number
		QVERIFY(std::isnan(ccViewVolume::FocalFromOrthoHalfWidth(1.0, 0.0, 1.0)));
		QVERIFY(std::isnan(ccViewVolume::OrthoHalfWidthFromFocal(1.0, 30.0, 0.0)));
		QVERIFY(std::isnan(ccViewVolume::FovDegFromVertical(0.5, 0.0, 1.0)));
		// a scale of 0 is refused by each conversion
		QVERIFY(std::isnan(ccViewVolume::FocalFromOrthoHalfWidth(1.0, 30.0, 0.0)));
		QVERIFY(std::isnan(ccViewVolume::FovDegFromVertical(0.5, 0.75, 0.0)));
		// positive control
		QVERIFY(std::isfinite(ccViewVolume::FocalFromOrthoHalfWidth(1.0, 30.0, 1.0)));
		QVERIFY(std::isfinite(ccViewVolume::FovDegFromVertical(0.5, 0.75, 1.0)));
	}

	void perspectiveNearNotPositiveIsRefused()
	{
		ccViewVolume v;

		// m[14] = 0 gives zNear = zFar = 0: every other value is finite
		ccGLMatrixd nearZero = ccGL::Frustum(-2, 2, -1, 1, 0.5, 100);
		nearZero.data()[14]  = 0.0;
		QVERIFY(!ccViewVolume::FromProjection(nearZero, true, 1.0, 1.0, v));

		// zFar <= zNear
		QVERIFY(!ccViewVolume::FromProjection(ccGL::Frustum(-2, 2, -1, 1, 100, 0.5), true, 1.0, 1.0, v));
	}

	void zeroHeightViewIsRefused()
	{
		// the paint path with glHeight() = 0: ar = 0, so yMax = 0 (ccGLWindowInterface::computeProjectionMatrix)
		const double zNear = 0.5;
		const double zFar  = 100;
		const double xMax  = zNear * std::tan(DegToRad(15));
		const double yMax  = xMax * 0.0;

		// the values of ccGL::Frustum(-xMax, xMax, -yMax, yMax, zNear, zFar), written out: ccGL::Frustum asserts bottom != top
		const double dY = 2 * yMax;
		ccGLMatrixd  persp;
		persp.toZero();
		double* m = persp.data();
		m[0]      = (2 * zNear) / (2 * xMax);
		m[5]      = (2 * zNear) / dY; // infinite
		m[9]      = 0.0 / dY;         // NaN
		m[10]     = -(zFar + zNear) / (zFar - zNear);
		m[11]     = -1.0;
		m[14]     = (-2 * zFar * zNear) / (zFar - zNear);
		QVERIFY(std::isinf(m[5]));

		ccViewVolume v;
		QVERIFY(!ccViewVolume::FromProjection(persp, true, 1.0, 1.0, v));

		// orthographic: ccGL::Ortho gives the identity for a height of 0
		const double focal = 12.5;
		const double oxMax = focal * std::tan(DegToRad(15));
		QVERIFY(!ccViewVolume::FromProjection(ccGL::Ortho(-oxMax, oxMax, -oxMax * 0.0, oxMax * 0.0, 1, 50), false, 1.0, 1.0, v));
	}

	void orthoVolumeHasNoVerticalFov()
	{
		ccViewVolume v;
		QVERIFY(ccViewVolume::FromProjection(ccGL::Ortho(-3, 3, -2, 2, 1, 50), false, 1.0, 1.0, v));
		QVERIFY(std::isnan(v.verticalFov_rad()));

		// positive control: a perspective volume has one
		ccViewVolume p;
		QVERIFY(ccViewVolume::FromProjection(ccGL::Frustum(-2, 2, -1, 1, 0.5, 100), true, 1.0, 1.0, p));
		QVERIFY(std::isfinite(p.verticalFov_rad()));
	}
};

QTEST_GUILESS_MAIN(TestViewVolume)
#include "TestViewVolume.moc"
