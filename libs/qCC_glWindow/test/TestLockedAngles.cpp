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
#include <ccGLUtils.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <cmath>

namespace
{
	constexpr double Pi = 3.14159265358979323846;

	//! Difference of two angles, modulo 2 pi, in [-pi, pi]
	double AngleDiff(double a, double b)
	{
		return std::remainder(a - b, 2 * Pi);
	}
} // namespace

Q_DECLARE_METATYPE(CCVector3d)

class TestLockedAngles : public QObject
{
	Q_OBJECT

  private slots:
	void returnsGeneratedAngles_data()
	{
		QTest::addColumn<CCVector3d>("axis");
		QTest::addColumn<double>("vertAngle");
		QTest::addColumn<double>("tilt");

		const CCVector3d axes[2]    = {CCVector3d(0, 0, 1), CCVector3d(0, 1, 0)};
		const char*      axisNames[2] = {"Z", "Y"};
		const double     verts[]    = {-3, -2, -1, 0, 1, 2, 3};
		const double     tilts[]    = {-1.5, -0.7, 0, 0.7, 1.5};
		for (int a = 0; a < 2; ++a)
		{
			for (double v : verts)
			{
				for (double t : tilts)
				{
					QTest::addRow("axis %s vert %g tilt %g", axisNames[a], v, t) << axes[a] << v << t;
				}
			}
		}
	}

	void returnsGeneratedAngles()
	{
		QFETCH(CCVector3d, axis);
		QFETCH(double, vertAngle);
		QFETCH(double, tilt);

		const ccGLMatrixd viewMat = ccGLUtils::GenerateViewMat(axis, vertAngle, tilt);

		double outVert = 0.0;
		double outTilt = 0.0;
		ccGLUtils::ViewMatToLockedAngles(viewMat, axis, outVert, outTilt);

		QVERIFY2(std::abs(AngleDiff(outVert, vertAngle)) <= 1.0e-9, qPrintable(QString("vertical %1").arg(outVert, 0, 'g', 17)));
		QVERIFY2(std::abs(outTilt - tilt) <= 1.0e-9, qPrintable(QString("tilt %1").arg(outTilt, 0, 'g', 17)));

		// the angles regenerate the same matrix
		const ccGLMatrixd again = ccGLUtils::GenerateViewMat(axis, outVert, outTilt);
		for (int i = 0; i < 16; ++i)
		{
			QVERIFY(std::abs(again.data()[i] - viewMat.data()[i]) <= 1.0e-9);
		}
	}

	void rollGivesAnglesInRange()
	{
		const CCVector3d axis(0, 0, 1);
		const double     vertAngle = 1.0;
		const double     tilt      = 0.7;

		ccGLMatrixd roll;
		roll.initFromParameters(0.3, CCVector3d(0, 0, 1), CCVector3d(0, 0, 0));
		const ccGLMatrixd viewMat = roll * ccGLUtils::GenerateViewMat(axis, vertAngle, tilt);

		double outVert = 0.0;
		double outTilt = 0.0;
		ccGLUtils::ViewMatToLockedAngles(viewMat, axis, outVert, outTilt);

		QVERIFY(std::isfinite(outVert));
		QVERIFY(std::isfinite(outTilt));
		QVERIFY(outTilt >= -Pi / 2 && outTilt <= Pi / 2);

		// a roll about the camera Z axis keeps the view direction, so the angles do not change
		QVERIFY2(std::abs(AngleDiff(outVert, vertAngle)) <= 1.0e-9, qPrintable(QString("vertical %1").arg(outVert, 0, 'g', 17)));
		QVERIFY2(std::abs(outTilt - tilt) <= 1.0e-9, qPrintable(QString("tilt %1").arg(outTilt, 0, 'g', 17)));
	}

	void lookAlongAxisGivesAnglesInRange()
	{
		// tilt +-pi/2: the view direction is the locked axis; the vertical angle comes from the other rows
		for (double tilt : {Pi / 2, -Pi / 2})
		{
			const ccGLMatrixd viewMat = ccGLUtils::GenerateViewMat(CCVector3d(0, 0, 1), 0.4, tilt);

			double outVert = 0.0;
			double outTilt = 0.0;
			ccGLUtils::ViewMatToLockedAngles(viewMat, CCVector3d(0, 0, 1), outVert, outTilt);

			QVERIFY(std::isfinite(outVert));
			QVERIFY(std::abs(outTilt - tilt) <= 1.0e-9);
			QVERIFY(std::abs(AngleDiff(outVert, 0.4)) <= 1.0e-9);
		}
	}
};

QTEST_GUILESS_MAIN(TestLockedAngles)
#include "TestLockedAngles.moc"
