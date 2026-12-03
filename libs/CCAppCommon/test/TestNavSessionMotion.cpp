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

// The Navlib session core, part 2: motion state, pivot, model, selection, hit and pointer
// (spec, "Tests", list "Session core, with a fake port, a fake view and a fake view finder", second half).
// No test shows a window. No SDK header, no GL.

// CCAppCommon (3D mouse core)
#include <ccNavSessionCore.h>
#include <ccNavTypes.h>

// qCC_db
#include <ccCameraPose.h>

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
using ccNavTest::FakeViewState;
using ccNavTest::Near;
using ccNavTest::Pose;
using ccNavTest::Rig;
using ccNavTest::SetOrtho;
using ccNavTest::SetPerspective;
using ccNavTest::ZAxis;

namespace
{
	const CCVector3d SavedPivot(1, 2, 3); // the pivot of SetPerspective and SetOrtho
	const CCVector3d DriverPivot(4, 5, 6);

	ccGLMatrixd SomePose()
	{
		return Pose(ZAxis, 0.9, -0.2, CCVector3d(3, -4, 20));
	}

	//! A motion on view 1 with a kept driver pivot and one applied frame
	void StartMotionWithFrame(Rig& rig)
	{
		QCOMPARE(rig.session->open(), 0L);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		rig.readAffine();
		rig.frame(SomePose());
		QVERIFY(Near(rig.view->params.getPivotPoint(), DriverPivot, 0.0));
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 0);
	}

	//! The pivot of the view after a motion end: the saved pivot, written before the release helper
	void CheckSavedPivotBack(const FakeViewState& view)
	{
		QVERIFY(Near(view.params.getPivotPoint(), SavedPivot, 0.0));
		const int end = view.writes.lastIndexOf(QStringLiteral("endMotion"));
		QVERIFY(end > 0);
		QVERIFY(view.writes.lastIndexOf(QStringLiteral("pivot")) < end);
		QVERIFY(view.writes.lastIndexOf(QStringLiteral("pivot")) >= 0);
	}

	//! The rows that make the target not valid
	enum class Loss
	{
		ModalWidget,
		InactiveApplication,
		ViewNotUsable,
		NoActiveView
	};

	void ApplyLoss(Rig& rig, Loss loss)
	{
		switch (loss)
		{
		case Loss::ModalWidget:
			rig.views.modalWidgetActive = true;
			break;
		case Loss::InactiveApplication:
			rig.views.applicationActive = false;
			break;
		case Loss::ViewNotUsable:
			rig.view->usable = false;
			break;
		case Loss::NoActiveView:
			rig.views.activeID.reset();
			break;
		}
	}

	void ClearLoss(Rig& rig)
	{
		rig.views.modalWidgetActive = false;
		rig.views.applicationActive = true;
		rig.view->usable            = true;
		rig.views.activeID          = rig.view->id;
	}

	CCVector3d ToDouble(const CCVector3& P)
	{
		return CCVector3d(P.x, P.y, P.z);
	}

	ccBBox MakeBox(double minValue, double maxValue)
	{
		const auto c = static_cast<PointCoordinateType>(minValue);
		const auto d = static_cast<PointCoordinateType>(maxValue);
		return ccBBox(CCVector3(c, c - 1, c - 2), CCVector3(d, d + 1, d + 2), true);
	}
} // namespace

class TestNavSessionMotion : public QObject
{
	Q_OBJECT

  private Q_SLOTS:

	void init()
	{
		ccNavTest::FinishedPortCalls().clear();
	}

	//! noPivotWriteToPort, for each test: the port holds no pivot.position write
	void cleanup()
	{
		QCOMPARE(ccNavSessionCore::CallbackDepth(), 0);
		for (const ccNavTest::PortCall& call : ccNavTest::FinishedPortCalls())
		{
			QVERIFY2(!(call.what == QStringLiteral("write") && call.property == Property::PivotPosition), "a pivot.position write reached the port");
		}
		ccNavTest::FinishedPortCalls().clear();
	}

	// ----- pivot -----

	void motionStartWritesKeptDriverPivot()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		const CCVector3d  eye     = ccCameraPose::Eye(rig.view->params);
		const ccGLMatrixd viewMat = rig.view->params.viewMat;

		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		QVERIFY(rig.view->writes.isEmpty());
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);

		QVERIFY(Near(rig.view->params.getPivotPoint(), DriverPivot, 0.0));
		QVERIFY(Near(ccCameraPose::Eye(rig.view->params), eye, 1.0e-9));
		QVERIFY(Near(rig.view->params.viewMat, viewMat, 1.0e-9));
		QCOMPARE(rig.view->writes.first(), QStringLiteral("beginMotion"));
		QVERIFY(rig.view->writes.contains(QStringLiteral("pivot")));
	}

	void motionEndGivesBackSavedPivot_data()
	{
		QTest::addColumn<bool>("autoPick");
		QTest::addColumn<bool>("candidate");
		QTest::newRow("auto-pick off") << false << false;
		QTest::newRow("auto-pick on, no candidate") << true << false;
		QTest::newRow("auto-pick on, a candidate") << true << true;
	}

	void motionEndGivesBackSavedPivot()
	{
		QFETCH(bool, autoPick);
		QFETCH(bool, candidate);
		Rig rig;
		const CCVector3d picked(7, 8, 9);
		rig.view->autoPick = autoPick;
		if (candidate)
		{
			rig.view->autoPickCandidate = picked;
		}
		StartMotionWithFrame(rig);
		const CCVector3d eye = ccCameraPose::Eye(rig.view->params);

		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QCOMPARE(rig.view->writes.last(), QStringLiteral("endMotion"));
		const int end = rig.view->writes.lastIndexOf(QStringLiteral("endMotion"));
		QVERIFY(rig.view->writes.lastIndexOf(QStringLiteral("pivot")) >= 0);
		QVERIFY(rig.view->writes.lastIndexOf(QStringLiteral("pivot")) < end);
		QVERIFY(Near(rig.view->params.getPivotPoint(), candidate ? picked : SavedPivot, 0.0));
		if (!candidate)
		{
			// the end's pivot write keeps the eye
			QVERIFY(Near(ccCameraPose::Eye(rig.view->params), eye, 1.0e-9));
		}

		// the driver asked for this end: no motion = false write
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 0);
	}

	void pivotWriteOutsideMotionKeepsViewPivot()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		rig.set(Property::Transaction, 1L);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		rig.set(Property::Transaction, 0L);

		QVERIFY(rig.view->writes.isEmpty());
		QVERIFY(Near(rig.view->params.getPivotPoint(), SavedPivot, 0.0));

		// control: in a motion, the same write reaches the view through the commit
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{CCVector3d(-1, -2, -3)}), Result::Ok);
		QVERIFY(Near(rig.view->params.getPivotPoint(), CCVector3d(-1, -2, -3), 0.0));
	}

	void pivotGetGivesKeptPivotOrViewPivot()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		Value value;
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, SavedPivot, 0.0));

		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, DriverPivot, 0.0));

		// a pending pivot inside a transaction
		rig.set(Property::Motion, true);
		rig.set(Property::Transaction, 1L);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{CCVector3d(-1, -2, -3)}), Result::Ok);
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, CCVector3d(-1, -2, -3), 0.0));
		rig.set(Property::Transaction, 0L);

		// a target change clears the kept driver pivot
		auto other = rig.views.add(2);
		SetPerspective(*other);
		other->params.setPivotPoint(CCVector3d(9, 9, 9), false);
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, CCVector3d(9, 9, 9), 0.0));
		rig.views.activeID = 1;
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, SavedPivot, 0.0));
	}

	void pivotVisibleOutsideMotionCallsNoView()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		QCOMPARE(rig.set(Property::PivotVisible, true), Result::Ok);
		QVERIFY(rig.view->writes.isEmpty());
		Value value;
		QCOMPARE(rig.get(Property::PivotVisible, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), true);
		QCOMPARE(rig.set(Property::PivotVisible, 1L), Result::InvalidArgument);
	}

	void motionStartShowsKeptSymbol()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.set(Property::PivotPosition, ccNav::Point{DriverPivot});
		rig.set(Property::PivotVisible, true);
		QVERIFY(rig.view->writes.isEmpty());

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		const int show = rig.view->writes.indexOf(QStringLiteral("showPivot"));
		QVERIFY(show > rig.view->writes.lastIndexOf(QStringLiteral("pivot")));
		QVERIFY(rig.view->writes.indexOf(QStringLiteral("redraw"), show) > show);

		// in a motion: the flag goes to the view at once
		rig.view->writes.clear();
		QCOMPARE(rig.set(Property::PivotVisible, false), Result::Ok);
		const QStringList expected = {QStringLiteral("hidePivot"), QStringLiteral("redraw")};
		QCOMPARE(rig.view->writes, expected);
	}

	// ----- motion end causes -----

	void modalWidgetDuringMotionEndsItOnce()
	{
		lossDuringMotionEndsItOnce(Loss::ModalWidget);
	}

	void inactiveApplicationDuringMotionEndsItOnce()
	{
		lossDuringMotionEndsItOnce(Loss::InactiveApplication);
	}

	void targetChangeDuringMotion()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		auto other = rig.views.add(2); // the active view is now view 2
		SetPerspective(*other);

		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Ok);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
		QVERIFY(other->writes.isEmpty());

		// a target change is an end that the driver did not ask for
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
	}

	void motionFalseWithoutValidTarget_data()
	{
		QTest::addColumn<int>("loss");
		QTest::addColumn<bool>("valid");
		QTest::newRow("valid target (control)") << int(Loss::ModalWidget) << true;
		QTest::newRow("modal widget") << int(Loss::ModalWidget) << false;
		QTest::newRow("inactive application") << int(Loss::InactiveApplication) << false;
		QTest::newRow("view not usable") << int(Loss::ViewNotUsable) << false;
		QTest::newRow("no active view") << int(Loss::NoActiveView) << false;
	}

	void motionFalseWithoutValidTarget()
	{
		QFETCH(int, loss);
		QFETCH(bool, valid);
		Rig rig;
		StartMotionWithFrame(rig);
		if (!valid)
		{
			ApplyLoss(rig, Loss(loss));
		}

		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 0);
	}

	void frameAfterForcedEndStartsMotionAgain()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		rig.views.modalWidgetActive = true;
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);

		rig.views.modalWidgetActive = false;
		rig.view->writes.clear();
		rig.readAffine();
		rig.frame(SomePose());
		QCOMPARE(rig.view->writes.first(), QStringLiteral("beginMotion"));
		QCOMPARE(rig.view->writes.last(), QStringLiteral("mark"));
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), SomePose()));

		// the start function filled the record again: the next end acts on this view
		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
	}

	void frameThatStartsMotionPlansAfterTheStart()
	{
		// the start writes the kept driver pivot; the frame must use it, or the eye lands off the driver's eye
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		rig.readAffine();
		rig.frame(SomePose()); // no motion = true: the commit runs the start
		QCOMPARE(rig.view->writes.first(), QStringLiteral("beginMotion"));
		QVERIFY(Near(rig.view->params.getPivotPoint(), DriverPivot, 0.0));
		QVERIFY(Near(ccCameraPose::CameraToWorld(rig.view->params), SomePose()));
	}

	void timerRunWithoutValidTargetEndsMotion()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		rig.view->usable = false;

		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
	}

	void closedViewDuringMotion()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		const std::shared_ptr<FakeViewState> closed = rig.view;
		closed->writes.clear();
		rig.views.remove(1);

		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::InvalidOperation);
		QCOMPARE(rig.set(Property::ViewAffine, SomePose()), Result::InvalidOperation);
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::InvalidOperation);
		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QVERIFY(closed->writes.isEmpty());
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);

		// the record is empty: a new view with the same ID gets no motion end
		auto reborn = rig.views.add(1);
		SetPerspective(*reborn);
		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QVERIFY(reborn->writes.isEmpty());
	}

	void viewAboutToCloseDuringMotionEndsIt()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		rig.session->onViewAboutToClose(99); // another view: no effect (control)
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 0);

		rig.session->onViewAboutToClose(1);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
	}

	void closeDuringMotionEndsItOnce()
	{
		Rig rig;
		StartMotionWithFrame(rig);

		rig.session->close();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 0); // the write of a dead session is dropped

		rig.session.reset();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
	}

	void noPivotWriteToPort()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		rig.set(Property::PivotVisible, true);
		rig.set(Property::PivotPosition, ccNav::Point{CCVector3d(-1, -2, -3)});
		rig.views.add(2);
		rig.readAffine(); // a target change: a forced end
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1); // control: the port does receive writes
		for (const ccNavTest::PortCall& call : rig.port.writes())
		{
			QVERIFY(call.property != Property::PivotPosition);
		}
	}

	// ----- model and selection -----

	void modelExtentsOfVisibleBox()
	{
		Rig rig;
		rig.view->visibleBox = MakeBox(-2, 3);
		QCOMPARE(rig.session->open(), 0L);
		Value value;
		QCOMPARE(rig.get(Property::ModelExtents, value), Result::Ok);
		const ccNav::Box box = std::get<ccNav::Box>(value);
		QVERIFY(Near(box.min, CCVector3d(-2, -3, -4), 0.0));
		QVERIFY(Near(box.max, CCVector3d(3, 4, 5), 0.0));
		QCOMPARE(rig.set(Property::ModelExtents, box), Result::InvalidOperation);
	}

	void modelExtentsOfEmptySceneIsNoData_data()
	{
		QTest::addColumn<bool>("zeroSize");
		QTest::newRow("invalid box") << false;
		QTest::newRow("valid box of size 0 (one point)") << true;
	}

	void modelExtentsOfEmptySceneIsNoData()
	{
		QFETCH(bool, zeroSize);
		Rig rig;
		SetOrtho(*rig.view, true);
		const CCVector3 P(1, 2, 3);
		rig.view->visibleBox = zeroSize ? ccBBox(P, P, true) : ccBBox();
		QCOMPARE(rig.session->open(), 0L);

		Value value;
		QCOMPARE(rig.get(Property::ModelExtents, value), Result::NoDataAvailable);

		// Review Focus 5: the orthographic eye is finite
		const ccGLMatrixd affine = rig.readAffine();
		for (unsigned i = 0; i < 16; ++i)
		{
			QVERIFY(std::isfinite(affine.data()[i]));
		}
	}

	void selectionExtentsAndEmpty()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		Value value;
		QCOMPARE(rig.get(Property::SelectionEmpty, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), true);
		QCOMPARE(rig.get(Property::SelectionExtents, value), Result::NoDataAvailable);

		rig.views.selectionBoxes[1] = MakeBox(0, 1);
		QCOMPARE(rig.get(Property::SelectionEmpty, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), false);
		QCOMPARE(rig.get(Property::SelectionExtents, value), Result::Ok);
		const ccNav::Box box = std::get<ccNav::Box>(value);
		QVERIFY(Near(box.min, CCVector3d(0, -1, -2), 0.0));
		QVERIFY(Near(box.max, CCVector3d(1, 2, 3), 0.0));

		// a camera accessor: no valid target, no answer
		rig.views.modalWidgetActive = true;
		QCOMPARE(rig.get(Property::SelectionEmpty, value), Result::InvalidOperation);
		QCOMPARE(rig.get(Property::SelectionExtents, value), Result::InvalidOperation);
		QCOMPARE(rig.get(Property::ModelExtents, value), Result::InvalidOperation);
	}

	// ----- hit test -----

	void hitLookAtUsesStoredRay()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		const CCVector3d origin(1, 2, 30);
		const CCVector3d direction(0, 0, -1);
		rig.view->hitPoint = CCVector3d(1, 2, 0.5);

		QCOMPARE(rig.set(Property::HitLookFrom, ccNav::Point{origin}), Result::Ok);
		QCOMPARE(rig.set(Property::HitDirection, ccNav::Vector{direction}), Result::Ok);
		QCOMPARE(rig.set(Property::HitAperture, 0.02), Result::Ok);
		QCOMPARE(rig.set(Property::HitSelectionOnly, false), Result::Ok);

		Value value;
		QCOMPARE(rig.get(Property::HitLookAt, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, *rig.view->hitPoint, 0.0));
		QVERIFY(Near(rig.view->lastHitOrigin, origin, 0.0));
		QVERIFY(Near(rig.view->lastHitDirection, direction, 0.0));
		QCOMPARE(rig.view->lastHitAperture, 0.02);
		QVERIFY(!rig.view->lastHitSelectionBox);

		// selectionOnly passes the selection box
		rig.views.selectionBoxes[1] = MakeBox(0, 1);
		QCOMPARE(rig.set(Property::HitSelectionOnly, true), Result::Ok);
		QCOMPARE(rig.get(Property::HitLookAt, value), Result::Ok);
		QVERIFY(rig.view->lastHitSelectionBox.has_value());
		QVERIFY(Near(ToDouble(rig.view->lastHitSelectionBox->minCorner()), CCVector3d(0, -1, -2), 0.0));
		QVERIFY(Near(ToDouble(rig.view->lastHitSelectionBox->maxCorner()), CCVector3d(1, 2, 3), 0.0));

		// the stored values read back
		QCOMPARE(rig.get(Property::HitAperture, value), Result::Ok);
		QCOMPARE(std::get<double>(value), 0.02);
		QCOMPARE(rig.get(Property::HitSelectionOnly, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), true);
	}

	void hitLookAtNoData()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		Value value;

		// no ray yet: no hit test
		QCOMPARE(rig.get(Property::HitLookAt, value), Result::NoDataAvailable);
		QVERIFY(!rig.view->reads.contains(QStringLiteral("hitTest")));

		rig.set(Property::HitLookFrom, ccNav::Point{CCVector3d(1, 2, 30)});
		rig.set(Property::HitDirection, ccNav::Vector{CCVector3d(0, 0, -1)});
		rig.set(Property::HitAperture, 0.02);

		// the view has no hit
		QCOMPARE(rig.get(Property::HitLookAt, value), Result::NoDataAvailable);
		QVERIFY(rig.view->reads.contains(QStringLiteral("hitTest")));

		// selectionOnly with no selection
		rig.view->hitPoint = CCVector3d(1, 2, 0.5);
		rig.set(Property::HitSelectionOnly, true);
		QCOMPARE(rig.get(Property::HitLookAt, value), Result::NoDataAvailable);

		// values that are not valid are refused
		const double inf = std::numeric_limits<double>::infinity();
		QCOMPARE(rig.set(Property::HitLookFrom, ccNav::Point{CCVector3d(inf, 0, 0)}), Result::InvalidArgument);
		QCOMPARE(rig.set(Property::HitDirection, ccNav::Vector{CCVector3d(0, 0, 0)}), Result::InvalidArgument);
		QCOMPARE(rig.set(Property::HitAperture, -1.0), Result::InvalidArgument);
		QCOMPARE(rig.set(Property::HitSelectionOnly, 1.0), Result::InvalidArgument);

		// control: the same ray without selectionOnly gives the hit
		rig.set(Property::HitSelectionOnly, false);
		QCOMPARE(rig.get(Property::HitLookAt, value), Result::Ok);
	}

	void hitOnEmptySceneIsNoData_data()
	{
		QTest::addColumn<int>("scene");
		QTest::newRow("visible box (control)") << 0;
		QTest::newRow("invalid box") << 1;
		QTest::newRow("valid box of size 0") << 2;
	}

	void hitOnEmptySceneIsNoData()
	{
		QFETCH(int, scene);
		Rig rig;
		const CCVector3 P(1, 2, 3);
		if (scene == 1)
		{
			rig.view->visibleBox = ccBBox();
		}
		else if (scene == 2)
		{
			rig.view->visibleBox = ccBBox(P, P, true);
		}
		rig.view->hitPoint = CCVector3d(1, 2, 0.5); // a stale depth: the core must not trust it
		QCOMPARE(rig.session->open(), 0L);
		rig.set(Property::HitLookFrom, ccNav::Point{CCVector3d(1, 2, 30)});
		rig.set(Property::HitDirection, ccNav::Vector{CCVector3d(0, 0, -1)});
		rig.set(Property::HitAperture, 0.02);

		Value value;
		QCOMPARE(rig.get(Property::HitLookAt, value), scene == 0 ? Result::Ok : Result::NoDataAvailable);
	}

	// ----- pointer -----

	void pointerOutsideViewIsNoData()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		Value value;
		QCOMPARE(rig.get(Property::PointerPosition, value), Result::NoDataAvailable);

		rig.view->cursorPoint = CCVector3d(0.1, 0.2, 14);
		QCOMPARE(rig.get(Property::PointerPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, CCVector3d(0.1, 0.2, 14), 0.0));
		QCOMPARE(rig.set(Property::PointerPosition, ccNav::Point{CCVector3d(0, 0, 0)}), Result::InvalidOperation);
	}

	// ----- Task 8 review, fix round 1 -----

	//! Important 1: a throw inside the end still runs the release helper, posts motion = false, and clears the kept pivot
	void exceptionInsideMotionEndStillReleases()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		auto other = rig.views.add(2); // a different view: a forced end and a cleared kept pivot
		SetPerspective(*other);
		other->params.setPivotPoint(CCVector3d(9, 9, 9), false);
		rig.view->reads.clear();
		rig.view->throwOnRead = true; // the saved-pivot write reads the view state: it throws

		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::Ok); // view 2 answers
		rig.view->throwOnRead = false;
		QVERIFY(rig.view->reads.contains(QStringLiteral("viewportParameters"))); // the saved-pivot write was tried
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QCOMPARE(ccNavSessionCore::CallbackDepth(), 0);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, CCVector3d(9, 9, 9), 0.0));

		// the record is empty: the driver's end does nothing more
		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
	}

	//! Important 2, case A: the motion = false write of a dropped frame also ends the motion, one time
	void droppedFrameInMotionEndsIt()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		rig.session->onExternalCameraChange(1);
		rig.frame(Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21))); // dropped
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
		rig.frame(Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21))); // dropped again: no record, no second end
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);

		// the next frame after a new read starts the motion again
		rig.view->writes.clear();
		rig.readAffine();
		rig.frame(SomePose());
		QCOMPARE(rig.view->writes.first(), QStringLiteral("beginMotion"));
	}

	//! Important 2, case B (and any held motion): no driver frame for one supervisor period ends the motion
	void heldMotionEndsAfterOneTimerPeriod_data()
	{
		QTest::addColumn<bool>("driverMotion");
		QTest::addColumn<bool>("refusedFrame");
		QTest::newRow("motion = true, then frames") << true << false;
		QTest::newRow("frames with no motion = true") << false << false;
		QTest::newRow("a refused frame still shows the driver calls") << true << true;
	}

	void heldMotionEndsAfterOneTimerPeriod()
	{
		QFETCH(bool, driverMotion);
		QFETCH(bool, refusedFrame);
		QCOMPARE(cc3DMouse::SupervisorPeriod_ms, 2000);
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		if (driverMotion)
		{
			QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		}
		rig.readAffine();
		rig.frame(SomePose());
		QVERIFY(rig.view->writes.contains(QStringLiteral("beginMotion")));

		rig.views.now_ms = 1999;
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 0);
		if (refusedFrame)
		{
			// a frame at 1999 that passes the stamp test and that the plan refuses (fov_deg below the float epsilon)
			rig.view->heightOverWidth = 1.0e12;
			QCOMPARE(rig.set(Property::ViewFov, 0.5), Result::NoDataAvailable);
			rig.view->heightOverWidth = 0.75;
		}
		else
		{
			rig.frame(Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21))); // a frame at 1999
		}

		rig.views.now_ms = 3998;
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 0); // 1999 ms after the last frame

		rig.views.now_ms = 3999;
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QVERIFY(Near(rig.view->params.getPivotPoint(), SavedPivot, 0.0));
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
	}

	//! Minor 3: close off the GUI thread runs on the GUI thread (queued), with its motion end
	void offThreadCloseRunsOnGuiThread()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		ccNavSessionCore* session = rig.session.get();
		QThread*          thread  = QThread::create([session]()
                                          { session->close(); });
		thread->start();
		QVERIFY(thread->wait(10000));
		delete thread;
		QVERIFY(rig.session->isOpen());
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 0);

		QCoreApplication::processEvents();
		QVERIFY(!rig.session->isOpen());
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);
		int closes = 0;
		for (const ccNavTest::PortCall& call : rig.port.calls)
		{
			closes += (call.what == QStringLiteral("close")) ? 1 : 0;
		}
		QCOMPARE(closes, 1);
		QCOMPARE(rig.motionFalseWrites(), 0);
	}

	//! Minor 5: a "no valid target" interlude keeps the kept driver pivot; another view clears it
	void keptPivotSurvivesNoTargetInterlude()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{DriverPivot}), Result::Ok);
		Value value;

		rig.views.modalWidgetActive = true;
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::InvalidOperation);
		rig.views.modalWidgetActive = false;
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, DriverPivot, 0.0));

		rig.views.applicationActive = false;
		rig.session->checkTarget();
		rig.views.applicationActive = true;
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		QVERIFY(Near(rig.view->params.getPivotPoint(), DriverPivot, 0.0)); // the start still writes it

		auto other = rig.views.add(2);
		SetPerspective(*other);
		rig.session->checkTarget();
		rig.views.activeID = 1;
		QCOMPARE(rig.get(Property::PivotPosition, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Point>(value).p, SavedPivot, 0.0)); // cleared by view 2
	}

	// ----- Task 7 review: branches with no test -----

	void sendWritesAtCallbackDepthWaits()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.session->onExternalCameraChange(1);
		rig.frame(SomePose()); // dropped: one motion = false write waits

		// an event loop inside an accessor: the queued send runs at depth 1 and posts itself again
		int  writesInside = -1;
		bool ran          = false;
		rig.view->onRead  = [&]()
		{
			if (!ran)
			{
				ran = true;
				QCoreApplication::processEvents();
				writesInside = int(rig.port.writes().size());
			}
		};
		rig.readAffine();
		QVERIFY(ran);
		QCOMPARE(writesInside, 0);

		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
		for (const ccNavTest::PortCall& call : rig.port.calls)
		{
			QVERIFY2(call.depth == 0, qPrintable(call.what));
		}
	}

	void closeDropsQueuedWrites_data()
	{
		QTest::addColumn<int>("closeCase");
		QTest::newRow("no close (control)") << 0;
		QTest::newRow("close") << 1;
		QTest::newRow("close, then open") << 2;
	}

	void closeDropsQueuedWrites()
	{
		QFETCH(int, closeCase);
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.session->onExternalCameraChange(1);
		rig.frame(SomePose()); // dropped: one motion = false write waits
		if (closeCase >= 1)
		{
			rig.session->close();
		}
		if (closeCase == 2)
		{
			QCOMPARE(rig.session->open(), 0L);
		}
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), closeCase == 0 ? 1 : 0);
	}

	void viewAboutToCloseOfTargetIsEpochChange()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.session->onViewAboutToClose(99); // control: another view
		rig.frame(SomePose());
		QVERIFY(!rig.view->writes.isEmpty());

		rig.view->writes.clear();
		rig.readAffine();
		rig.session->onViewAboutToClose(1); // also a motion end (the frame above started a motion)
		rig.frame(Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21)));
		QVERIFY(!rig.view->writes.contains(QStringLiteral("mark")));
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1); // the forced end and the dropped frame: one waiting motion = false write
	}

	void checkTargetSeesTargetChange()
	{
		Rig rig;
		auto other = rig.views.add(2);
		SetPerspective(*other);
		rig.views.activeID = 1;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.session->checkTarget(); // control: the same target
		rig.frame(SomePose());
		QVERIFY(!rig.view->writes.isEmpty());

		rig.view->writes.clear();
		rig.readAffine();
		rig.views.activeID = 2;
		rig.session->checkTarget();
		rig.views.activeID = 1;
		rig.frame(Pose(ZAxis, 1.1, -0.1, CCVector3d(2, -3, 21)));
		QVERIFY(!rig.view->writes.contains(QStringLiteral("mark")));
	}

	void pendingGetOfExtents()
	{
		Rig rig;
		SetOrtho(*rig.view, true);
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();
		rig.set(Property::Transaction, 1L);
		const ccNav::Box written{CCVector3d(-5, -3, -1), CCVector3d(5, 3, 1)};
		QCOMPARE(rig.set(Property::ViewExtents, written), Result::Ok);
		Value value;
		QCOMPARE(rig.get(Property::ViewExtents, value), Result::Ok);
		QVERIFY(Near(std::get<ccNav::Box>(value).min, written.min, 0.0));
		QVERIFY(Near(std::get<ccNav::Box>(value).max, written.max, 0.0));
		rig.set(Property::Transaction, 0L);
	}

	void openRefusedAtCallbackDepth()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		const quint64 cookie = rig.session->cookie();
		long          inside = 0;
		rig.view->onRead     = [&]()
		{ inside = rig.session->open(); };
		rig.readAffine();
		QCOMPARE(inside, ccNavSessionCore::OpenRefused);
		QVERIFY(rig.session->isOpen());
		QCOMPARE(rig.session->cookie(), cookie);

		// control: at depth 0 the open works
		rig.view->onRead = {};
		QCOMPARE(rig.session->open(), 0L);
		QVERIFY(rig.session->cookie() != cookie);
	}

	void fovBelowFloatEpsilonIsRefused()
	{
		Rig rig;
		QCOMPARE(rig.session->open(), 0L);
		rig.readAffine();

		// the record refuses it
		QCOMPARE(rig.set(Property::ViewFov, 1.0e-9), Result::InvalidArgument);
		QVERIFY(rig.view->writes.isEmpty());

		// a valid vertical angle whose fov_deg is below the float epsilon: setFov would refuse it, so the frame is refused
		rig.view->heightOverWidth = 1.0e12;
		QCOMPARE(rig.set(Property::ViewFov, 0.5), Result::NoDataAvailable);
		QVERIFY(rig.view->writes.isEmpty());

		// control
		rig.view->heightOverWidth = 0.75;
		QCOMPARE(rig.set(Property::ViewFov, 0.5), Result::Ok);
		QVERIFY(rig.view->writes.contains(QStringLiteral("fov")));
	}

	void slotsRefuseOtherThreadAndCatch()
	{
		Rig rig;
		StartMotionWithFrame(rig);
		rig.views.modalWidgetActive = true;

		ccNavSessionCore* session = rig.session.get();
		QThread*          thread  = QThread::create([session]()
                                          {
			session->checkTarget();
			session->onViewAboutToClose(1);
			session->onExternalCameraChange(1); });
		thread->start();
		QVERIFY(thread->wait(10000));
		delete thread;
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 0);

		// control: on the GUI thread the slot ends the motion
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);

		// an exception inside a slot's motion end does not escape
		rig.views.modalWidgetActive = false;
		rig.readAffine();
		rig.frame(SomePose()); // a new motion
		rig.view->throwOnRead       = true;
		rig.views.modalWidgetActive = true;
		rig.session->checkTarget();
		rig.view->throwOnRead = false;
		QCOMPARE(ccNavSessionCore::CallbackDepth(), 0);
	}

  private:
	void lossDuringMotionEndsItOnce(Loss loss)
	{
		Rig rig;
		StartMotionWithFrame(rig);
		ApplyLoss(rig, loss);

		Value value;
		QCOMPARE(rig.get(Property::ViewAffine, value), Result::InvalidOperation);
		QCOMPARE(rig.set(Property::ViewAffine, SomePose()), Result::InvalidOperation);
		rig.session->checkTarget(); // the applicationStateChanged or timer run
		rig.session->checkTarget();
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		CheckSavedPivotBack(*rig.view);

		// the driver's own end afterwards does nothing more
		QCOMPARE(rig.set(Property::Motion, false), Result::Ok);
		QCOMPARE(rig.view->writes.count(QStringLiteral("endMotion")), 1);
		QCoreApplication::processEvents();
		QCOMPARE(rig.motionFalseWrites(), 1);
		ClearLoss(rig);
	}
};

QTEST_MAIN(TestNavSessionMotion)
#include "TestNavSessionMotion.moc"
