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

// The Navlib session core, part 1: guard, session life, target, frame pipeline and commit
// (spec, "Tests", list "Session core, with a fake port, a fake view and a fake view finder").
// No test shows a window. No SDK header, no GL.

// CCAppCommon (3D mouse core)
#include <ccNavSessionCore.h>
#include <ccNavTypes.h>

// qCC_db
#include <ccCameraPose.h>

// qCC_glWindow
#include <ccGLUtils.h>
#include <ccViewVolume.h>

// Qt
#include <QCoreApplication>
#include <QObject>
#include <QTest>
#include <QThread>

// System
#include <cmath>
#include <limits>
#include <memory>

// Test helpers
#include "FakeNav.h"

using ccNav::Property;
using ccNav::Result;
using ccNav::Value;
using ccNavTest::FakePort;
using ccNavTest::FakeViews;
using ccNavTest::FakeViewState;

namespace ccNav
{
	//! QTest prints a Result by name
	char* toString(const Result& result)
	{
		switch (result)
		{
		case Result::Ok:
			return qstrdup("Ok");
		case Result::InvalidOperation:
			return qstrdup("InvalidOperation");
		case Result::NoDataAvailable:
			return qstrdup("NoDataAvailable");
		case Result::InvalidArgument:
			return qstrdup("InvalidArgument");
		case Result::Failed:
			return qstrdup("Failed");
		}
		return qstrdup("?");
	}
} // namespace ccNav

namespace
{
	constexpr double Tolerance = 1.0e-9;

	const CCVector3d ZAxis(0, 0, 1);

	//! A camera-to-world matrix: the inverse rotation of GenerateViewMat(axis, vert, ortho), at the eye
	ccGLMatrixd Pose(const CCVector3d& axis, double vertAngle_rad, double orthoAngle_rad, const CCVector3d& eye)
	{
		ccGLMatrixd pose = ccGLUtils::GenerateViewMat(axis, vertAngle_rad, orthoAngle_rad).transposed();
		pose.setTranslation(eye);
		return pose;
	}

	bool Near(const ccGLMatrixd& a, const ccGLMatrixd& b, double tolerance = Tolerance)
	{
		for (unsigned i = 0; i < 16; ++i)
		{
			if (std::abs(a.data()[i] - b.data()[i]) > tolerance)
			{
				return false;
			}
		}
		return true;
	}

	bool Near(const CCVector3d& a, const CCVector3d& b, double tolerance = Tolerance)
	{
		return (a - b).normd() <= tolerance;
	}

	ccGLMatrixd RotationOf(const ccGLMatrixd& mat)
	{
		ccGLMatrixd rotation = mat;
		rotation.clearTranslation();
		return rotation;
	}

	//! Perspective, object-centered, a turned camera; a perspective volume
	void SetPerspective(FakeViewState& view)
	{
		view.params.perspectiveView    = true;
		view.params.objectCenteredView = true;
		view.params.viewMat            = ccGLUtils::GenerateViewMat(ZAxis, 0.4, 0.3);
		view.params.setPivotPoint(CCVector3d(1, 2, 3), false);
		view.params.setCameraCenter(CCVector3d(0.5, -0.2, 15), true);
		view.params.fov_deg = 30.0f;

		view.volume.left        = -0.4;
		view.volume.right       = 0.4;
		view.volume.bottom      = -0.3;
		view.volume.top         = 0.3;
		view.volume.zNear       = 1.0;
		view.volume.zFar        = 100.0;
		view.volume.perspective = true;
		view.heightOverWidth    = 0.75;

		view.visibleBox = ccBBox(CCVector3(-1, -1, -1), CCVector3(1, 1, 1), true);
	}

	//! Orthographic, focal distance 10, fov 30 degrees; an orthographic volume with a far value of 1000
	void SetOrtho(FakeViewState& view, bool objectCentered)
	{
		SetPerspective(view);
		view.params.perspectiveView    = false;
		view.params.objectCenteredView = objectCentered;
		view.params.setPivotPoint(CCVector3d(1, 2, 3), false);
		view.params.setCameraCenter(CCVector3d(0.5, -0.2, 13), false);
		view.params.setFocalDistance(10.0);

		view.volume.left        = -4.0;
		view.volume.right       = 4.0;
		view.volume.bottom      = -3.0;
		view.volume.top         = 3.0;
		view.volume.zNear       = -1000.0;
		view.volume.zFar        = 1000.0;
		view.volume.perspective = false;
	}

	//! One session with a fake port and one fake view (ID 1, active); the session dies first
	struct Rig
	{
		FakePort                          port;
		FakeViews                         views;
		std::shared_ptr<FakeViewState>    view;
		std::unique_ptr<ccNavSessionCore> session;

		Rig()
		{
			view = views.add(1);
			SetPerspective(*view);
			session = std::make_unique<ccNavSessionCore>(views.config(&port), nullptr);
		}

		Result get(Property property, Value& value) const
		{
			return ccNavSessionCore::Get(session->cookie(), property, value);
		}

		Result set(Property property, const Value& value) const
		{
			return ccNavSessionCore::Set(session->cookie(), property, value);
		}

		//! A view.affine read (it sets the read stamp)
		ccGLMatrixd readAffine() const
		{
			Value value;
			const Result result = get(Property::ViewAffine, value);
			if (result != Result::Ok || !std::holds_alternative<ccGLMatrixd>(value))
			{
				qFatal("view.affine read failed");
			}
			return std::get<ccGLMatrixd>(value);
		}

		//! One frame: transaction 1, the writes, transaction 0
		void frame(const ccGLMatrixd& affine) const
		{
			set(Property::Transaction, 1L);
			set(Property::ViewAffine, affine);
			set(Property::Transaction, 0L);
		}

		//! The motion = false writes that the port received
		int motionFalseWrites() const
		{
			int count = 0;
			for (const ccNavTest::PortCall& call : port.writes())
			{
				if (call.property == Property::Motion && std::holds_alternative<bool>(call.value) && !std::get<bool>(call.value))
				{
					++count;
				}
			}
			return count;
		}
	};

	//! The rows of the target tests
	enum class TargetCase
	{
		Valid,
		NoView,
		ModalWidget,
		InactiveApplication,
		ViewNotUsable
	};

	void ApplyTargetCase(Rig& rig, TargetCase targetCase)
	{
		switch (targetCase)
		{
		case TargetCase::Valid:
			break;
		case TargetCase::NoView:
			rig.views.activeID.reset();
			break;
		case TargetCase::ModalWidget:
			rig.views.modalWidgetActive = true;
			break;
		case TargetCase::InactiveApplication:
			rig.views.applicationActive = false;
			break;
		case TargetCase::ViewNotUsable:
			rig.view->usable = false;
			break;
		}
	}

	void AddTargetRows()
	{
		QTest::addColumn<int>("targetCase");
		QTest::newRow("valid target (control)") << int(TargetCase::Valid);
		QTest::newRow("no view") << int(TargetCase::NoView);
		QTest::newRow("modal widget") << int(TargetCase::ModalWidget);
		QTest::newRow("inactive application") << int(TargetCase::InactiveApplication);
		QTest::newRow("view not usable") << int(TargetCase::ViewNotUsable);
	}
} // namespace

class TestNavSessionFrame : public QObject
{
	Q_OBJECT

  private Q_SLOTS:

	void cleanup()
	{
		QCOMPARE(ccNavSessionCore::CallbackDepth(), 0);
	}

	// ----- constants -----

	void coordinateSystemEqualsDocumentedMatrix()
	{
		const double documented[16] = {1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1};
		const ccGLMatrixd front    = RotationOf(ccGLUtils::GenerateViewMat(CC_FRONT_VIEW));
		for (unsigned i = 0; i < 16; ++i)
		{
			QCOMPARE(ccNav::CoordinateSystem().data()[i], documented[i]);
			// if this fails, the documented matrix and the code differ: stop and tell the controller
			QVERIFY2(std::abs(front.data()[i] - documented[i]) < 1.0e-12, qPrintable(QString("index %1").arg(i)));
		}
	}

	void coordinateSystemTimesViewsFrontIsIdentity()
	{
		ccGLMatrixd identity;
		identity.toIdentity();
		QVERIFY(Near(ccNav::CoordinateSystem() * ccNav::ViewsFront(), identity, 1.0e-12));
		QVERIFY(Near(ccNav::ViewsFront() * ccNav::CoordinateSystem(), identity, 1.0e-12));
	}

	// ----- guard -----

	void guardRefusesOtherThread()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		const quint64 cookie = rig.session->cookie();
		rig.view->reads.clear();

		Result   getResult = Result::Ok;
		Result   setResult = Result::Ok;
		QThread* thread    = QThread::create([&]()
                                          {
			Value value;
			getResult = ccNavSessionCore::Get(cookie, Property::ViewAffine, value);
			setResult = ccNavSessionCore::Set(cookie, Property::ViewAffine, Pose(ZAxis, 0.1, 0.2, CCVector3d(1, 2, 30))); });
		thread->start();
		QVERIFY(thread->wait(10000));
		delete thread;

		QCOMPARE(getResult, Result::Failed);
		QCOMPARE(setResult, Result::Failed);
		QVERIFY(rig.view->reads.isEmpty());
		QVERIFY(rig.view->writes.isEmpty());

		// control: the same call on the GUI thread reaches the view
		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Ok);
		QVERIFY(!rig.view->reads.isEmpty());
	}

	void guardRefusesClosedSessionCookie()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		const quint64 first = rig.session->cookie();
		Value         value;
		QCOMPARE(ccNavSessionCore::Get(first, Property::CoordinateSystem, value), Result::Ok); // control

		rig.session->close();
		QVERIFY(!rig.session->isOpen());
		QCOMPARE(ccNavSessionCore::Get(first, Property::CoordinateSystem, value), Result::Failed);
		QCOMPARE(ccNavSessionCore::Set(first, Property::Motion, true), Result::Failed);

		// a new open gives a new cookie; the old one stays refused
		QCOMPARE(rig.session->open(), 0L);
		QVERIFY(rig.session->cookie() != first);
		QCOMPARE(ccNavSessionCore::Get(first, Property::CoordinateSystem, value), Result::Failed);
		QCOMPARE(ccNavSessionCore::Get(rig.session->cookie(), Property::CoordinateSystem, value), Result::Ok);
		QCOMPARE(ccNavSessionCore::Get(0, Property::CoordinateSystem, value), Result::Failed);
	}

	void exceptionBecomesErrorCode()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.view->throwOnRead = true;

		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Failed);
		QCOMPARE(ccNavSessionCore::CallbackDepth(), 0);

		rig.view->throwOnRead = false;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Ok); // control
	}

	// ----- session life -----

	void callbackInsideCreateGetsCoordinateSystem()
	{
		Rig rig;
		rig.views.activeID.reset(); // the session opens when no 3D view exists

		Result result      = Result::Failed;
		int    depthInside = -1;
		Value  value;
		rig.port.insideCreate = [&](quint64 cookie)
		{
			result      = ccNavSessionCore::Get(cookie, Property::CoordinateSystem, value);
			depthInside = ccNavSessionCore::CallbackDepth();
		};

		QCOMPARE(rig.session->open(), 0L);
		QCOMPARE(result, Result::Ok);
		QCOMPARE(depthInside, 0);
		QVERIFY(std::holds_alternative<ccGLMatrixd>(value));
		QVERIFY(Near(std::get<ccGLMatrixd>(value), ccNav::CoordinateSystem(), 0.0));
		QCOMPARE(rig.port.lastApplicationName, QStringLiteral("TestApp3DAccel"));
		QCOMPARE(rig.port.lastCookie, rig.session->cookie());
	}

	void failedCreateLeavesNoLiveSession_data()
	{
		QTest::addColumn<long>("createResult");
		QTest::newRow("create succeeds (control)") << 0L;
		QTest::newRow("create fails") << 42L;
	}

	void failedCreateLeavesNoLiveSession()
	{
		QFETCH(long, createResult);
		Rig rig;
		rig.port.createResult = createResult;

		// inside create: a frame with no read stamp is dropped, and one motion = false write waits
		Result insideResult   = Result::Failed;
		rig.port.insideCreate = [&](quint64 cookie)
		{ insideResult = ccNavSessionCore::Set(cookie, Property::ViewAffine, Pose(ZAxis, 0.1, 0.2, CCVector3d(1, 2, 30))); };

		QCOMPARE(rig.session->open(), createResult);
		QCOMPARE(insideResult, Result::Ok);
		QCoreApplication::processEvents();

		const bool live = (createResult == 0);
		QCOMPARE(rig.session->isOpen(), live);
		Value value;
		QCOMPARE(rig.get(Property::CoordinateSystem, value), live ? Result::Ok : Result::Failed);
		QCOMPARE(rig.motionFalseWrites(), live ? 1 : 0);
		QVERIFY(rig.view->writes.isEmpty());
	}

	void sessionOpenChangesNoCameraValue()
	{
		Rig rig;
		const ccViewportParameters before = rig.view->params;

		QCOMPARE(rig.session->open(), 0L);
		QCoreApplication::processEvents();

		QVERIFY(rig.view->writes.isEmpty());
		QVERIFY(Near(rig.view->params.viewMat, before.viewMat, 0.0));
		QVERIFY(Near(rig.view->params.getCameraCenter(), before.getCameraCenter(), 0.0));
		QVERIFY(Near(rig.view->params.getPivotPoint(), before.getPivotPoint(), 0.0));
		QCOMPARE(rig.view->params.getFocalDistance(), before.getFocalDistance());
		QCOMPARE(rig.view->params.fov_deg, before.fov_deg);
		QVERIFY(rig.port.writes().empty());
	}

	// ----- target -----

	void cameraAccessorsRefuseInvalidTarget_data()
	{
		AddTargetRows();
	}

	void cameraAccessorsRefuseInvalidTarget()
	{
		QFETCH(int, targetCase);
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		ApplyTargetCase(rig, TargetCase(targetCase));
		const bool valid = (TargetCase(targetCase) == TargetCase::Valid);

		const Property getters[] = {Property::ViewAffine,
		                            Property::ViewExtents,
		                            Property::ViewFov,
		                            Property::ViewFrustum,
		                            Property::ViewPerspective,
		                            Property::ViewRotatable,
		                            Property::ViewFocusDistance,
		                            Property::PivotPosition};
		for (Property property : getters)
		{
			Value        value;
			const Result result = rig.get(property, value);
			QVERIFY2(valid ? result != Result::InvalidOperation : result == Result::InvalidOperation,
			         qPrintable(QString("get of property %1").arg(int(property))));
		}

		const std::pair<Property, Value> setters[] = {
		    {Property::ViewAffine, Pose(ZAxis, 0.1, 0.2, CCVector3d(1, 2, 30))},
		    {Property::ViewExtents, ccNav::Box{CCVector3d(-5, -3, -1), CCVector3d(5, 3, 1)}},
		    {Property::ViewFov, 0.5},
		    {Property::PivotPosition, ccNav::Point{CCVector3d(4, 5, 6)}}};
		rig.set(Property::Transaction, 1L); // no view write in the valid row either
		for (const auto& [property, value] : setters)
		{
			const Result result = rig.set(property, value);
			QVERIFY2(valid ? result == Result::Ok : result == Result::InvalidOperation,
			         qPrintable(QString("set of property %1").arg(int(property))));
		}
		QVERIFY(rig.view->writes.isEmpty());
	}

	void motionAndTransactionAlwaysSucceed_data()
	{
		AddTargetRows();
	}

	void motionAndTransactionAlwaysSucceed()
	{
		QFETCH(int, targetCase);
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		ApplyTargetCase(rig, TargetCase(targetCase));

		Value value;
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		QCOMPARE(rig.get(Property::Motion, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), true);
		QCOMPARE(rig.set(Property::Transaction, 1L), Result::Ok);
		QCOMPARE(rig.get(Property::Transaction, value), Result::Ok);
		QCOMPARE(std::get<long>(value), 1L);
		QCOMPARE(rig.set(Property::Transaction, 0L), Result::Ok);
		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QCOMPARE(rig.get(Property::Motion, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), false);
	}

	// ----- transactions -----

	void transactionAppliesAtZero()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		const ccGLMatrixd pose = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));

		QCOMPARE(rig.set(Property::Transaction, 1L), Result::Ok);
		QCOMPARE(rig.set(Property::ViewAffine, pose), Result::Ok);
		QVERIFY(rig.view->writes.isEmpty());

		QCOMPARE(rig.set(Property::Transaction, 0L), Result::Ok);
		QVERIFY(!rig.view->writes.isEmpty());
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), pose));
	}

	void affineWithoutTransactionAppliesAtOnce()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		const ccGLMatrixd pose = Pose(ZAxis, -0.7, 0.4, CCVector3d(-2, 5, 18));

		QCOMPARE(rig.set(Property::ViewAffine, pose), Result::Ok);
		QVERIFY(!rig.view->writes.isEmpty());
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), pose));
	}

	void readAfterWriteGivesWrittenValue()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		const ccGLMatrixd pose = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));

		rig.set(Property::Transaction, 1L);
		rig.set(Property::ViewAffine, pose);
		rig.set(Property::ViewFov, 0.7);
		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Ok);
		QVERIFY(Near(std::get<ccGLMatrixd>(value), pose, 0.0));
		QCOMPARE(rig.get(Property::ViewFov, value), Result::Ok);
		QCOMPARE(std::get<double>(value), 0.7);
		QVERIFY(rig.view->writes.isEmpty());
	}

	void newTransactionStartsEmpty()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		const ccGLMatrixd camera = rig.readAffine();
		const ccGLMatrixd pose   = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));

		rig.set(Property::Transaction, 1L);
		rig.set(Property::ViewAffine, pose);
		rig.set(Property::Transaction, 1L); // a new transaction start
		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Ok);
		QVERIFY(Near(std::get<ccGLMatrixd>(value), camera, 0.0));

		rig.set(Property::Transaction, 0L);
		QVERIFY(rig.view->writes.isEmpty());
	}

	// ----- camera mapping and projection -----

	void viewAffineLayout()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);

		// perspective: the inverse of the view matrix, eye at index 12 to 14
		const ccGLMatrixd perspective = rig.readAffine();
		QVERIFY(Near(perspective, ccCameraPose::CameraToWorld(rig.view->params), 0.0));
		const CCVector3d eye = ccCameraPose::Eye(rig.view->params);
		QCOMPARE(perspective.data()[12], eye.x);
		QCOMPARE(perspective.data()[13], eye.y);
		QCOMPARE(perspective.data()[14], eye.z);

		// orthographic: the same rotation; the translation is the reported eye
		SetOrtho(*rig.view, true);
		const ccGLMatrixd ortho = rig.readAffine();
		QVERIFY(Near(RotationOf(ortho), RotationOf(ccCameraPose::CameraToWorld(rig.view->params)), 0.0));
		const CCVector3d reported = ccCameraPose::ReportedOrthoEye(rig.view->params, rig.view->visibleBox).eye;
		QVERIFY(Near(ortho.getTranslationAsVec3D(), reported, 0.0));
	}

	void orthoExtentsGiveFocalDistance_data()
	{
		QTest::addColumn<bool>("objectCentered");
		QTest::newRow("object-centered") << true;
		QTest::newRow("viewer-centered") << false;
	}

	void orthoExtentsGiveFocalDistance()
	{
		QFETCH(bool, objectCentered);
		Rig rig;
		SetOrtho(*rig.view, objectCentered);
		QCOMPARE(rig.view->params.fov_deg, 30.0f);
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		// half width 5, fov_deg 30
		QCOMPARE(rig.set(Property::ViewExtents, ccNav::Box{CCVector3d(-5, -3, -1), CCVector3d(5, 3, 1)}), Result::Ok);

		const double expected = 5.0 / std::tan(CCCoreLib::DegreesToRadians(15.0));
		QVERIFY(std::abs(rig.view->params.getFocalDistance() - expected) < Tolerance);
		QVERIFY(rig.view->writes.contains(QStringLiteral("focal")));
		if (objectCentered)
		{
			QVERIFY(std::abs(rig.view->params.getCameraCenter().z - (rig.view->params.getPivotPoint().z + expected)) < Tolerance);
		}
	}

	void orthoPivotWriteKeepsFocalDistance()
	{
		Rig rig;
		SetOrtho(*rig.view, true);
		QCOMPARE(rig.view->params.getFocalDistance(), 10.0);
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{CCVector3d(4, 5, 6)}), Result::Ok);
		QVERIFY(Near(rig.view->params.getPivotPoint(), CCVector3d(4, 5, 6), 0.0));
		QVERIFY(std::abs(rig.view->params.getFocalDistance() - 10.0) < Tolerance);
	}

	void extentsZComeFromReportedEye()
	{
		Rig rig;
		SetOrtho(*rig.view, true);
		QCOMPARE(rig.session->open(), 0L);

		Value value;
		QCOMPARE(rig.get(Property::ViewExtents, value), Result::Ok);
		const ccNav::Box extents  = std::get<ccNav::Box>(value);
		const double     farDepth = ccCameraPose::ReportedOrthoEye(rig.view->params, rig.view->visibleBox).farDepth;
		QCOMPARE(extents.min.z, -farDepth);
		QCOMPARE(extents.max.z, farDepth);
		QVERIFY(std::abs(farDepth - rig.view->volume.zFar) > 1.0); // not the far value
		QCOMPARE(extents.min.x, rig.view->volume.left);
		QCOMPARE(extents.max.x, rig.view->volume.right);
		QCOMPARE(extents.min.y, rig.view->volume.bottom);
		QCOMPARE(extents.max.y, rig.view->volume.top);
	}

	void frustumAndFovFromViewVolume()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);

		Value value;
		QCOMPARE(rig.get(Property::ViewFrustum, value), Result::Ok);
		const ccNav::Frustum frustum = std::get<ccNav::Frustum>(value);
		QCOMPARE(frustum.left, rig.view->volume.left);
		QCOMPARE(frustum.right, rig.view->volume.right);
		QCOMPARE(frustum.bottom, rig.view->volume.bottom);
		QCOMPARE(frustum.top, rig.view->volume.top);
		QCOMPARE(frustum.zNear, rig.view->volume.zNear);
		QCOMPARE(frustum.zFar, rig.view->volume.zFar);

		QCOMPARE(rig.get(Property::ViewFov, value), Result::Ok);
		QCOMPARE(std::get<double>(value), rig.view->volume.verticalFov_rad());
	}

	void fovSetCallsSetFovWithFovDeg()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		QCOMPARE(rig.set(Property::ViewFov, 0.6), Result::Ok);
		QVERIFY(rig.view->writes.contains(QStringLiteral("fov")));
		const double expected = ccViewVolume::FovDegFromVertical(0.6, rig.view->heightOverWidth, rig.view->scaleY);
		QCOMPARE(rig.view->lastFov_deg, static_cast<float>(expected));
	}

	void focusDistanceNoDataInViewerCenteredMode()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);

		Value value;
		QCOMPARE(rig.get(Property::ViewFocusDistance, value), Result::Ok); // control: object-centered
		QCOMPARE(std::get<double>(value), std::abs(rig.view->params.getFocalDistance()));

		rig.view->params.objectCenteredView = false;
		QCOMPARE(rig.get(Property::ViewFocusDistance, value), Result::NoDataAvailable);
	}

	// ----- read stamp and camera epoch -----

	void frameAfterTargetChangeIsDropped()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		auto other = rig.views.add(2); // the active view is now view 2
		SetPerspective(*other);

		rig.frame(Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20)));
		QVERIFY(rig.view->writes.isEmpty());
		QVERIFY(other->writes.isEmpty());

		QVERIFY(rig.port.writes().empty()); // the write waits for the queued call
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
		QCOMPARE(int(rig.port.writes().size()), 1);
	}

	void frameAfterExternalCameraSignalIsDropped()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.session->onExternalCameraChange(rig.view->id);

		rig.frame(Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20)));
		QVERIFY(rig.view->writes.isEmpty());
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
		QCOMPARE(int(rig.port.writes().size()), 1);

		// control: after a new read, the next frame applies
		rig.readAffine();
		rig.frame(Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20)));
		QVERIFY(!rig.view->writes.isEmpty());
	}

	void ownWriteSignalIsNotExternal()
	{
		Rig rig;
		ccNavSessionCore* session = rig.session.get();
		rig.view->cameraSignal    = [session](int viewID)
		{ session->onExternalCameraChange(viewID); };
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		const ccGLMatrixd first  = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));
		const ccGLMatrixd second = Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21));
		rig.frame(first);
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), first));
		rig.frame(second);
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), second));
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 0);

		// control: a signal outside the commit is external
		rig.view->emitCamera();
		rig.view->writes.clear();
		rig.frame(first);
		QVERIFY(rig.view->writes.isEmpty());
	}

	void twoFramesInSequenceBothApply()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		const ccGLMatrixd first  = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));
		const ccGLMatrixd second = Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21));
		rig.frame(first);
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), first));
		rig.frame(second);
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), second));
		QCOMPARE(rig.view->writes.count(QStringLiteral("mark")), 2);
	}

	// ----- commit -----

	void commitSetsMotionFrameMark()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		QVERIFY(!rig.view->mouseActiveFlag);

		rig.frame(Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20)));
		QVERIFY(rig.view->mouseActiveFlag);
		QCOMPARE(rig.view->writes.last(), QStringLiteral("mark"));
	}

	void commitOrderIsFixed()
	{
		Rig rig;
		SetOrtho(*rig.view, true);
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		// the driver order inside the transaction differs from the commit order
		rig.set(Property::Transaction, 1L);
		QCOMPARE(rig.set(Property::ViewFov, 0.5), Result::Ok);
		QCOMPARE(rig.set(Property::ViewExtents, ccNav::Box{CCVector3d(-5, -3, -1), CCVector3d(5, 3, 1)}), Result::Ok);
		QCOMPARE(rig.set(Property::ViewAffine, Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20))), Result::Ok);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{CCVector3d(4, 5, 6)}), Result::Ok);
		rig.set(Property::Transaction, 0L);

		const QStringList expected = {QStringLiteral("pivot"),
		                              QStringLiteral("rotation"),
		                              QStringLiteral("camera"),
		                              QStringLiteral("focal"),
		                              QStringLiteral("fov"),
		                              QStringLiteral("mark")};
		QCOMPARE(rig.view->writes, expected);
	}

	// ----- locked rotation axis and bubble view -----

	void lockedAxisUsesLockedAngles()
	{
		Rig rig;
		const CCVector3d axis(1, 0, 0); // not +Z: a commit that used +Z would give other angles
		rig.view->locked         = true;
		rig.view->axis           = axis;
		rig.view->params.viewMat = ccGLUtils::GenerateViewMat(axis, 0.1, 0.05);
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		const CCVector3d eye(3, -4, 20);
		rig.frame(Pose(axis, 0.7, 0.3, eye));

		QVERIFY(rig.view->writes.contains(QStringLiteral("lockedRotation")));
		QVERIFY(!rig.view->writes.contains(QStringLiteral("rotation")));
		QVERIFY(std::abs(rig.view->lastVertAngle - 0.7) < Tolerance);
		QVERIFY(std::abs(rig.view->lastOrthoAngle - 0.3) < Tolerance);
		QVERIFY(Near(rig.view->params.viewMat, ccGLUtils::GenerateViewMat(axis, 0.7, 0.3)));
		QVERIFY(Near(ccCameraPose::Eye(rig.view->params), eye));
	}

	void bubbleViewAppliesRotationOnly()
	{
		Rig rig;
		rig.view->bubble              = true;
		const CCVector3d cameraBefore = rig.view->params.getCameraCenter();
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		const ccGLMatrixd pose = Pose(ZAxis, 0.9, -0.2, CCVector3d(300, -400, 2000));
		rig.frame(pose);

		const QStringList expected = {QStringLiteral("rotation"), QStringLiteral("mark")};
		QCOMPARE(rig.view->writes, expected);
		QVERIFY(Near(rig.view->params.getCameraCenter(), cameraBefore, 0.0));
		QVERIFY(Near(rig.view->params.viewMat, RotationOf(pose).transposed()));
	}

	// ----- port -----

	void noPortCallDuringAccessor()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.frame(Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20)));
		rig.session->onExternalCameraChange(rig.view->id);

		const size_t callsBefore = rig.port.calls.size();
		rig.frame(Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21))); // dropped: one write waits
		QCOMPARE(rig.port.calls.size(), callsBefore);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1); // control: the write did reach the port

		rig.session->close();
		for (const ccNavTest::PortCall& call : rig.port.calls)
		{
			QVERIFY2(call.depth == 0, qPrintable(call.what));
		}
	}

	// ----- Review Focus 2 and 3 -----

	void frameWithValueNotFiniteIsRefused_data()
	{
		const double nan = std::numeric_limits<double>::quiet_NaN();
		const double inf = std::numeric_limits<double>::infinity();

		ccGLMatrixd nanAffine = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));
		nanAffine.data()[12]  = nan;
		ccGLMatrixd scale     = Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));
		for (unsigned i = 0; i < 11; ++i)
		{
			scale.data()[i] *= 2.0;
		}

		QTest::addColumn<int>("property");
		QTest::addColumn<int>("row");
		QTest::addColumn<bool>("refused");
		QTest::newRow("valid affine (control)") << int(Property::ViewAffine) << 0 << false;
		QTest::newRow("NaN in view.affine") << int(Property::ViewAffine) << 1 << true;
		QTest::newRow("scale matrix") << int(Property::ViewAffine) << 2 << true;
		QTest::newRow("infinite extents") << int(Property::ViewExtents) << 3 << true;
		QTest::newRow("extents max.x <= min.x") << int(Property::ViewExtents) << 4 << true;
		QTest::newRow("NaN fov") << int(Property::ViewFov) << 5 << true;
		QTest::newRow("fov pi") << int(Property::ViewFov) << 6 << true;
		QTest::newRow("infinite pivot") << int(Property::PivotPosition) << 7 << true;

		m_refusedValues = {Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20)),
		                   nanAffine,
		                   scale,
		                   ccNav::Box{CCVector3d(-5, -3, -1), CCVector3d(inf, 3, 1)},
		                   ccNav::Box{CCVector3d(5, -3, -1), CCVector3d(5, 3, 1)},
		                   nan,
		                   M_PI,
		                   ccNav::Point{CCVector3d(inf, 0, 0)}};
	}

	void frameWithValueNotFiniteIsRefused()
	{
		QFETCH(int, property);
		QFETCH(int, row);
		QFETCH(bool, refused);
		Rig rig;
		SetOrtho(*rig.view, true); // the extents apply in orthographic mode
		QCOMPARE(rig.session->open(), 0L);
		const ccGLMatrixd camera = rig.readAffine();

		// inside a transaction
		rig.set(Property::Transaction, 1L);
		QCOMPARE(rig.set(Property(property), m_refusedValues[row]), refused ? Result::InvalidArgument : Result::Ok);
		rig.set(Property::Transaction, 0L);
		QCOMPARE(rig.view->writes.isEmpty(), refused);

		// outside a transaction
		rig.view->writes.clear();
		rig.readAffine();
		QCOMPARE(rig.set(Property(property), m_refusedValues[row]), refused ? Result::InvalidArgument : Result::Ok);
		QCOMPARE(rig.view->writes.isEmpty(), refused);
		if (refused)
		{
			QVERIFY(Near(rig.readAffine(), camera, 0.0));
		}
	}

	void zeroSizeViewGivesNoData()
	{
		Rig rig;
		// a zero-size view: no volume, and a height over width that is not finite
		rig.view->volumeValid     = false;
		rig.view->heightOverWidth = std::numeric_limits<double>::infinity();
		QCOMPARE(rig.session->open(), 0L);

		Value value;
		QCOMPARE(rig.get(Property::ViewFrustum, value), Result::NoDataAvailable);
		QCOMPARE(rig.get(Property::ViewFov, value), Result::NoDataAvailable);
		rig.readAffine();
		QCOMPARE(rig.set(Property::ViewFov, 0.5), Result::NoDataAvailable);
		QVERIFY(rig.view->writes.isEmpty());

		SetOrtho(*rig.view, true);
		rig.view->volumeValid = false;
		QCOMPARE(rig.get(Property::ViewExtents, value), Result::NoDataAvailable);
	}

  private:
	std::vector<Value> m_refusedValues;
};

QTEST_MAIN(TestNavSessionFrame)
#include "TestNavSessionFrame.moc"
