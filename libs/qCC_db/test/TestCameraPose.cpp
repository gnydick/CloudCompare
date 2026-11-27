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
#include <ccBBox.h>
#include <ccCameraPose.h>
#include <ccFiniteValues.h>
#include <ccGLMatrix.h>
#include <ccViewportParameters.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <array>
#include <cmath>
#include <limits>

namespace
{
	//! View mode of a test row
	enum class Mode
	{
		ObjectPerspective,
		ViewerPerspective,
		ObjectOrtho,
		ViewerOrtho,
	};

	//! Fault of a matrix that is not rigid
	enum class Fault
	{
		NaN,
		Infinite,
		Scale2,
		Shear,
		Reflection,
		LastRow,
	};

	const CCVector3d Pivot(1, 2, 3);
	const CCVector3d Center(4, 5, 16);

	//! Rotation 0.7 rad about (1,2,3), pivot (1,2,3), camera center (4,5,16)
	ccViewportParameters MakeParams(Mode mode)
	{
		ccViewportParameters p;
		p.objectCenteredView = (mode == Mode::ObjectPerspective || mode == Mode::ObjectOrtho);
		p.perspectiveView    = (mode == Mode::ObjectPerspective || mode == Mode::ViewerPerspective);
		p.viewMat.initFromParameters(0.7, CCVector3d(1, 2, 3), CCVector3d(0, 0, 0));
		p.setPivotPoint(Pivot, false);
		// in object-centered mode the focal distance becomes C.z - P.z (13)
		p.setCameraCenter(Center, true);
		return p;
	}

	void CompareMatrices(const ccGLMatrixd& a, const ccGLMatrixd& b, double tolerance)
	{
		for (int i = 0; i < 16; ++i)
		{
			QVERIFY2(std::abs(a.data()[i] - b.data()[i]) <= tolerance,
			         qPrintable(QString("index %1: %2 != %3").arg(i).arg(a.data()[i], 0, 'g', 17).arg(b.data()[i], 0, 'g', 17)));
		}
	}

	void CompareVectors(const CCVector3d& a, const CCVector3d& b, double tolerance)
	{
		for (int i = 0; i < 3; ++i)
		{
			QVERIFY2(std::abs(a.u[i] - b.u[i]) <= tolerance,
			         qPrintable(QString("component %1: %2 != %3").arg(i).arg(a.u[i], 0, 'g', 17).arg(b.u[i], 0, 'g', 17)));
		}
	}

	//! The 8 corners of a box
	std::array<CCVector3d, 8> Corners(const ccBBox& box)
	{
		const CCVector3&          mn = box.minCorner();
		const CCVector3&          mx = box.maxCorner();
		std::array<CCVector3d, 8> corners;
		for (unsigned i = 0; i < 8; ++i)
		{
			corners[i] = CCVector3d((i & 1) ? mx.x : mn.x, (i & 2) ? mx.y : mn.y, (i & 4) ? mx.z : mn.z);
		}
		return corners;
	}

	//! Depth of a world point in front of an eye with the rotation of params (the camera looks toward -Z)
	double DepthFrom(const ccViewportParameters& params, const CCVector3d& eye, const CCVector3d& X)
	{
		CCVector3d d = X - eye;
		params.viewMat.applyRotation(d);
		return -d.z;
	}
} // namespace

Q_DECLARE_METATYPE(Mode)
Q_DECLARE_METATYPE(Fault)

class TestCameraPose : public QObject
{
	Q_OBJECT

  private:
	static void addThreeModeRows()
	{
		QTest::addColumn<Mode>("mode");
		QTest::newRow("object-centered perspective") << Mode::ObjectPerspective;
		QTest::newRow("viewer-centered") << Mode::ViewerPerspective;
		QTest::newRow("orthographic") << Mode::ObjectOrtho;
	}

  private slots:
	void identityCameraGivesExpectedValues()
	{
		ccViewportParameters p;
		p.viewMat.toIdentity();
		p.objectCenteredView = true;
		p.setPivotPoint(CCVector3d(0, 0, 0), false);
		p.setCameraCenter(CCVector3d(0, 0, 10), true);

		const ccGLMatrixd               m        = ccCameraPose::CameraToWorld(p);
		const std::array<double, 16>    expected = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 10, 1};
		for (int i = 0; i < 16; ++i)
		{
			QCOMPARE(m.data()[i], expected[i]);
		}
	}

	void cameraToWorldIsInverseOfViewMatrix_data()
	{
		addThreeModeRows();
	}

	void cameraToWorldIsInverseOfViewMatrix()
	{
		QFETCH(Mode, mode);
		const ccViewportParameters p = MakeParams(mode);

		const ccGLMatrixd c2w = ccCameraPose::CameraToWorld(p);
		ccGLMatrixd       identity;
		identity.toIdentity();
		CompareMatrices(c2w * p.computeViewMatrix(), identity, 1.0e-12);

		const CCVector3d eye = ccCameraPose::Eye(p);
		QCOMPARE(c2w.data()[12], eye.x);
		QCOMPARE(c2w.data()[13], eye.y);
		QCOMPARE(c2w.data()[14], eye.z);
	}

	void getThenSetGivesSameCamera_data()
	{
		addThreeModeRows();
		QTest::newRow("viewer-centered orthographic") << Mode::ViewerOrtho;
	}

	void getThenSetGivesSameCamera()
	{
		QFETCH(Mode, mode);
		const ccViewportParameters p = MakeParams(mode);

		ccCameraPose::CameraWrite out;
		QVERIFY(ccCameraPose::FromCameraToWorld(ccCameraPose::CameraToWorld(p), p, p.getPivotPoint(), p.getFocalDistance(), out));
		CompareMatrices(out.viewMat, p.viewMat, 1.0e-9);
		CompareVectors(out.cameraCenter, p.getCameraCenter(), 1.0e-9);
	}

	void pivotChangeKeepsEyeAndRotation()
	{
		const ccViewportParameters p        = MakeParams(Mode::ObjectPerspective);
		const CCVector3d           newPivot(7, -2, 5);

		const CCVector3d newCenter = ccCameraPose::CameraCenterForPivot(p, newPivot, p.getFocalDistance());

		ccViewportParameters moved = p;
		moved.setPivotPoint(newPivot, false);
		moved.setCameraCenter(newCenter, false);
		CompareVectors(ccCameraPose::Eye(moved), ccCameraPose::Eye(p), 1.0e-9);
		CompareMatrices(ccCameraPose::CameraToWorld(moved), ccCameraPose::CameraToWorld(p), 1.0e-9);
	}

	void orthoEyeHasEachCornerInFront()
	{
		ccViewportParameters p = MakeParams(Mode::ObjectOrtho);
		p.setPivotPoint(CCVector3d(0, 0, 0), false);
		p.setCameraCenter(CCVector3d(0, 0, 2), true);
		const ccBBox box(CCVector3(-10, -10, -10), CCVector3(10, 10, 10), true);

		const CCVector3d eye = ccCameraPose::Eye(p);
		QVERIFY(std::abs(eye.x) < 10 && std::abs(eye.y) < 10 && std::abs(eye.z) < 10); // the eye is inside the box

		const ccCameraPose::OrthoEye reported = ccCameraPose::ReportedOrthoEye(p, box);

		double farthest = -std::numeric_limits<double>::infinity();
		for (const CCVector3d& X : Corners(box))
		{
			const double depth = DepthFrom(p, reported.eye, X);
			QVERIFY2(depth > 0.0, qPrintable(QString("corner depth %1").arg(depth)));
			QVERIFY(depth >= 0.1 * box.getDiagNormd() - 1.0e-9);
			farthest = std::max(farthest, depth);
		}
		QVERIFY(std::abs(reported.farDepth - farthest) <= 1.0e-9);

		// the eye moved along the camera Z axis only
		CCVector3d shift = reported.eye - eye;
		p.viewMat.applyRotation(shift);
		QVERIFY(std::abs(shift.x) <= 1.0e-9);
		QVERIFY(std::abs(shift.y) <= 1.0e-9);
		QVERIFY(shift.z > 0.0);
	}

	void orthoEyeOfInvalidBoxIsFinite()
	{
		// the eye sits inside the 1-unit fallback box: only that box moves it back
		ccViewportParameters p = MakeParams(Mode::ObjectOrtho);
		p.setPivotPoint(CCVector3d(0, 0, 0), false);
		p.setCameraCenter(CCVector3d(0, 0, 0.05), true);

		const ccCameraPose::OrthoEye reported = ccCameraPose::ReportedOrthoEye(p, ccBBox());
		QVERIFY(std::isfinite(reported.eye.x));
		QVERIFY(std::isfinite(reported.eye.y));
		QVERIFY(std::isfinite(reported.eye.z));
		QVERIFY(std::isfinite(reported.farDepth));

		// each corner of the box from -0.5 to 0.5 is at a depth >= 0.1 * sqrt(3)
		const ccBBox unit(CCVector3(-0.5, -0.5, -0.5), CCVector3(0.5, 0.5, 0.5), true);
		for (const CCVector3d& X : Corners(unit))
		{
			const double depth = DepthFrom(p, reported.eye, X);
			QVERIFY2(depth >= 0.1 * std::sqrt(3.0) - 1.0e-9, qPrintable(QString("corner depth %1").arg(depth)));
		}
	}

	void orthoEyeOfOnePointBoxUsesFallback()
	{
		// owner ruling 2026-11-26: a valid box of size 0 is an empty scene
		const ccViewportParameters p = MakeParams(Mode::ObjectOrtho);

		// one point behind the eye: without the fallback, farDepth would be 0
		CCVector3d back(0, 0, 1);
		p.viewMat.transposed().applyRotation(back); // camera +Z in world
		const CCVector3d onePoint = ccCameraPose::Eye(p) + back * 5.0;
		const CCVector3  P(static_cast<PointCoordinateType>(onePoint.x), static_cast<PointCoordinateType>(onePoint.y), static_cast<PointCoordinateType>(onePoint.z));
		const ccBBox     box(P, P, true);
		QVERIFY(box.isValid());

		const ccCameraPose::OrthoEye reported = ccCameraPose::ReportedOrthoEye(p, box);
		const ccCameraPose::OrthoEye empty    = ccCameraPose::ReportedOrthoEye(p, ccBBox());
		QVERIFY2(reported.farDepth > 0.0, qPrintable(QString("farDepth %1").arg(reported.farDepth)));
		CompareVectors(reported.eye, empty.eye, 1.0e-12);
		QCOMPARE(reported.farDepth, empty.farDepth);
	}

	void orthoSetterIgnoresEyeDepth_data()
	{
		QTest::addColumn<Mode>("mode");
		QTest::newRow("object-centered") << Mode::ObjectOrtho;
		QTest::newRow("viewer-centered") << Mode::ViewerOrtho;
	}

	void orthoSetterIgnoresEyeDepth()
	{
		QFETCH(Mode, mode);
		const ccViewportParameters p = MakeParams(mode);

		const ccGLMatrixd nearEye = ccCameraPose::CameraToWorld(p);
		ccGLMatrixd       farEye  = nearEye;
		const CCVector3d  back = nearEye.getColumnAsVec3D(2);
		farEye.setTranslation(nearEye.getTranslationAsVec3D() + back * 37.5);

		ccCameraPose::CameraWrite a;
		ccCameraPose::CameraWrite b;
		QVERIFY(ccCameraPose::FromCameraToWorld(nearEye, p, p.getPivotPoint(), p.getFocalDistance(), a));
		QVERIFY(ccCameraPose::FromCameraToWorld(farEye, p, p.getPivotPoint(), p.getFocalDistance(), b));
		CompareMatrices(a.viewMat, b.viewMat, 1.0e-9);
		CompareVectors(a.cameraCenter, b.cameraCenter, 1.0e-9);
	}

	void refusesMatrixThatIsNotRigid_data()
	{
		QTest::addColumn<Fault>("fault");
		QTest::newRow("NaN value") << Fault::NaN;
		QTest::newRow("infinite value") << Fault::Infinite;
		QTest::newRow("scale 2") << Fault::Scale2;
		QTest::newRow("shear") << Fault::Shear;
		QTest::newRow("reflection") << Fault::Reflection;
		QTest::newRow("last row") << Fault::LastRow;
	}

	void refusesMatrixThatIsNotRigid()
	{
		QFETCH(Fault, fault);
		const ccViewportParameters p = MakeParams(Mode::ObjectPerspective);

		ccGLMatrixd m = ccCameraPose::CameraToWorld(p);
		// positive control: the same matrix before the fault is accepted
		QVERIFY(ccCameraPose::IsRigid(m));

		double* d = m.data();
		switch (fault)
		{
		case Fault::NaN:
			d[5] = std::numeric_limits<double>::quiet_NaN();
			break;
		case Fault::Infinite:
			d[13] = std::numeric_limits<double>::infinity();
			break;
		case Fault::Scale2:
			for (int i : {0, 1, 2, 4, 5, 6, 8, 9, 10})
			{
				d[i] *= 2.0;
			}
			break;
		case Fault::Shear:
			d[4] += 0.3;
			break;
		case Fault::Reflection:
			for (int i : {8, 9, 10})
			{
				d[i] = -d[i];
			}
			break;
		case Fault::LastRow:
			d[3] = 0.5;
			break;
		}

		QVERIFY(!ccCameraPose::IsRigid(m));

		ccCameraPose::CameraWrite out;
		out.viewMat.toZero();
		out.cameraCenter = CCVector3d(-1, -1, -1);
		QVERIFY(!ccCameraPose::FromCameraToWorld(m, p, p.getPivotPoint(), p.getFocalDistance(), out));
		// a refused matrix writes nothing
		for (int i = 0; i < 16; ++i)
		{
			QCOMPARE(out.viewMat.data()[i], 0.0);
		}
		QCOMPARE(out.cameraCenter.x, -1.0);
	}

	void finiteValuesOfVectorAndMatrix()
	{
		const double nan = std::numeric_limits<double>::quiet_NaN();
		const double inf = std::numeric_limits<double>::infinity();
		QVERIFY(ccFinite::IsFinite(CCVector3d(1, -2, 3))); // control
		QVERIFY(!ccFinite::IsFinite(CCVector3d(nan, 0, 0)));
		QVERIFY(!ccFinite::IsFinite(CCVector3d(0, inf, 0)));
		QVERIFY(!ccFinite::IsFinite(CCVector3d(0, 0, -inf)));

		ccGLMatrixd m;
		m.toIdentity();
		QVERIFY(ccFinite::IsFinite(m)); // control
		for (unsigned i = 0; i < 16; ++i)
		{
			ccGLMatrixd bad = m;
			bad.data()[i]   = (i % 2 ? nan : inf);
			QVERIFY2(!ccFinite::IsFinite(bad), qPrintable(QString("index %1").arg(i)));
		}
	}

	void emptySceneRule()
	{
		const CCVector3 P(1, 2, 3);
		QVERIFY(ccCameraPose::IsEmptyScene(ccBBox()));
		QVERIFY(ccCameraPose::IsEmptyScene(ccBBox(P, P, true))); // owner ruling 2026-11-26: size 0 is empty
		QVERIFY(!ccCameraPose::IsEmptyScene(ccBBox(CCVector3(0, 0, 0), CCVector3(1, 0, 0), true))); // control
	}
};

QTEST_GUILESS_MAIN(TestCameraPose)
#include "TestCameraPose.moc"
