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

// The Navlib session back end with a fake port and a real 3D view (needs an OpenGL context; no SDK, no driver).
// The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.

// CCAppCommon (3D mouse core)
#include <cc3DMouseBackEnd.h>
#include <cc3DMouseGLView.h>
#include <cc3DMouseViewHelpers.h>
#include <ccNavSessionBackEnd.h>
#include <ccNavSessionCore.h>

// qCC_glWindow
#include <ccGLUtils.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>

// qCC_db
#include <ccBBox.h>
#include <ccPlane.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <TestWindowFocus.h>

// Qt
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>

// System
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "FakeNav.h"

using ccNav::Property;
using ccNav::Result;
using ccNavTest::FakePort;
using ccNavTest::Near;
using ccNavTest::Pose;
using ccNavTest::RotationOf;

namespace
{
	//! The camera states of the round trip and of the frame tests
	enum class CameraState
	{
		ObjectCenteredPerspective,
		ViewerCenteredPerspective,
		ObjectCenteredOrtho,
		ViewerCenteredOrtho
	};

	//! One 3D view that paints a plane of size 10 at z = 0 (no window on the screen)
	class GLView
	{
	  public:
		ccGLWindowInterface* win    = nullptr;
		QWidget*             widget = nullptr;
		//! The shown widget, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		GLView()
		{
			ccGLWindowInterface::Create(win, widget, false, true);
			widget->resize(320, 240);

			// no camera write from the paint
			win->setAutoPickPivotAtCenter(false);

			m_plane = std::make_unique<ccPlane>(static_cast<PointCoordinateType>(10), static_cast<PointCoordinateType>(10));
			win->addToOwnDB(m_plane.get());

			m_spy = std::make_unique<QSignalSpy>(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D);
		}

		~GLView()
		{
			m_spy.reset();
			win->removeFromOwnDB(m_plane.get());
			if (win->getOpenGLContext())
			{
				// the plane owns GL objects
				win->doMakeCurrent();
			}
			m_plane.reset();
			delete widget;
		}

		GLView(const GLView&)            = delete;
		GLView& operator=(const GLView&) = delete;

		//! Shows the widget (not on the screen) and waits for a 3D paint
		bool showAndPaint()
		{
			if (!shown)
			{
				shown = ShownTestWindow::OffScreen(*widget);
				if (!shown)
				{
					return false;
				}
			}
			return paint();
		}

		bool paint()
		{
			const qsizetype count = m_spy->count();
			win->redraw();
			return QTest::qWaitFor([this, count]()
			                       { return m_spy->count() > count; },
			                       10000);
		}

		//! A turned camera in one of the four states (it paints nothing; setViewportParameters writes no setting)
		void setCamera(CameraState state)
		{
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = (state == CameraState::ObjectCenteredPerspective || state == CameraState::ViewerCenteredPerspective);
			params.objectCenteredView   = (state == CameraState::ObjectCenteredPerspective || state == CameraState::ObjectCenteredOrtho);
			params.viewMat              = ccGLUtils::GenerateViewMat(ccNavTest::ZAxis, 0.4, 0.3);
			params.fov_deg              = 30.0f;
			params.setPivotPoint(CCVector3d(1, 2, 0), false);
			params.setCameraCenter(CCVector3d(0.5, -0.2, 30), true);
			if (!params.perspectiveView)
			{
				params.setFocalDistance(25.0);
			}
			win->setViewportParameters(params);
		}

	  private:
		std::unique_ptr<ccPlane>    m_plane;
		std::unique_ptr<QSignalSpy> m_spy;
	};

	//! One Navlib session back end with a fake port, on one real view
	struct Rig
	{
		FakePort*                 port = nullptr; // owned by the back end
		cc3DMouseOpenResult       opened;
		ccNavSessionBackEnd*      backEnd = nullptr;
		ccHObject::Container      selected;
		qint64                    now_ms = 0;

		explicit Rig(GLView& view, long createResult = 0)
		{
			auto fakePort          = std::make_unique<FakePort>();
			fakePort->createResult = createResult;
			port                   = fakePort.get();

			ccNavSessionBackEndConfig config;
			config.applicationName = QStringLiteral("TestApp3DAccel");
			config.activeWindow    = [&view]()
			{ return view.win; };
			config.viewFinder = [&view](int viewID)
			{ return viewID == view.win->getUniqueID() ? view.win : nullptr; };
			config.selectedEntities = [this]() -> const ccHObject::Container&
			{ return selected; };
			config.applicationActive = []()
			{ return true; };
			config.clock_ms = [this]()
			{ return now_ms; };

			opened  = ccNavSessionBackEnd::Open(config, std::move(fakePort), nullptr);
			backEnd = dynamic_cast<ccNavSessionBackEnd*>(opened.backEnd.get());
			if (!opened.backEnd)
			{
				port = nullptr; // the failed back end and its port are gone
			}
		}

		quint64 cookie() const
		{
			return port ? port->lastCookie : 0;
		}

		Result get(Property property, ccNav::Value& value) const
		{
			return ccNavSessionCore::Get(cookie(), property, value);
		}

		Result set(Property property, const ccNav::Value& value) const
		{
			return ccNavSessionCore::Set(cookie(), property, value);
		}

		ccGLMatrixd readAffine() const
		{
			ccNav::Value value;
			if (get(Property::ViewAffine, value) != Result::Ok || !std::holds_alternative<ccGLMatrixd>(value))
			{
				qFatal("view.affine read failed");
			}
			return std::get<ccGLMatrixd>(value);
		}

		//! One frame: transaction 1, the writes, transaction 0
		void frame(const ccGLMatrixd& affine, const ccNav::Box* extents = nullptr) const
		{
			set(Property::Transaction, 1L);
			set(Property::ViewAffine, affine);
			if (extents)
			{
				set(Property::ViewExtents, *extents);
			}
			set(Property::Transaction, 0L);
		}

		//! The motion = false writes that the port received (after the queued send)
		int motionFalseWrites() const
		{
			QCoreApplication::processEvents();
			int count = 0;
			for (const ccNavTest::PortCall& call : port->writes())
			{
				if (call.property == Property::Motion && std::holds_alternative<bool>(call.value) && !std::get<bool>(call.value))
				{
					++count;
				}
			}
			return count;
		}
	};

	//! The camera values of a view
	struct Camera
	{
		ccGLMatrixd viewMat;
		CCVector3d  center;
		CCVector3d  pivot;
		double      focal = 0.0;
		float       fov   = 0.0f;

		explicit Camera(const ccGLWindowInterface& win)
		{
			const ccViewportParameters& params = win.getViewportParameters();
			viewMat                            = params.viewMat;
			center                             = params.getCameraCenter();
			pivot                              = params.getPivotPoint();
			focal                              = params.getFocalDistance();
			fov                                = params.fov_deg;
		}
	};

	QString Describe(const CCVector3d& v)
	{
		return QString("(%1, %2, %3)").arg(v.x, 0, 'g', 17).arg(v.y, 0, 'g', 17).arg(v.z, 0, 'g', 17);
	}

	void AddCameraStateRows()
	{
		QTest::addColumn<CameraState>("state");
		QTest::newRow("object-centered perspective") << CameraState::ObjectCenteredPerspective;
		QTest::newRow("viewer-centered perspective") << CameraState::ViewerCenteredPerspective;
		QTest::newRow("object-centered orthographic") << CameraState::ObjectCenteredOrtho;
		QTest::newRow("viewer-centered orthographic") << CameraState::ViewerCenteredOrtho;
	}

	//! The camera signals of the spec ("Frame pipeline"), emitted with no camera change
	enum class CameraSignal
	{
		BaseViewMat,
		CameraPos,
		PivotPoint,
		PerspectiveState,
		Fov
	};

	void Emit(ccGLWindowInterface& win, CameraSignal cameraSignal)
	{
		ccGLWindowSignalEmitter*    emitter = win.signalEmitter();
		const ccViewportParameters& params  = win.getViewportParameters();
		switch (cameraSignal)
		{
		case CameraSignal::BaseViewMat:
			Q_EMIT emitter->baseViewMatChanged(params.viewMat);
			break;
		case CameraSignal::CameraPos:
			Q_EMIT emitter->cameraPosChanged(params.getCameraCenter());
			break;
		case CameraSignal::PivotPoint:
			Q_EMIT emitter->pivotPointChanged(params.getPivotPoint());
			break;
		case CameraSignal::PerspectiveState:
			Q_EMIT emitter->perspectiveStateChanged();
			break;
		case CameraSignal::Fov:
			Q_EMIT emitter->fovChanged(params.fov_deg);
			break;
		}
	}
} // namespace

Q_DECLARE_METATYPE(CameraState)
Q_DECLARE_METATYPE(CameraSignal)

//! Gives the view of the test case, painted, and leaves the test when no paint runs
#define SHOW_VIEW(view) \
	QVERIFY2(m_view, "No view"); \
	GLView& view = *m_view; \
	do \
	{ \
		if (!view.showAndPaint()) \
		{ \
			QFAIL("No 3D paint of a view with Qt::WA_DontShowOnScreen"); \
		} \
	} while (false)

//! The Navlib session back end on a real 3D view (needs an OpenGL context)
class Test3DMouseGLView : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir           m_settingsDir;
	std::unique_ptr<GLView> m_view;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(m_settingsDir.isValid());
		QCoreApplication::setOrganizationName("CCTest3DMouseGLView");
		QCoreApplication::setApplicationName("Test3DMouseGLView");
		QSettings::setDefaultFormat(QSettings::IniFormat);
		QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
		QVERIFY(QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(m_settingsDir.path())));

		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
		}

		m_view = std::make_unique<GLView>();
		SHOW_VIEW(view);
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

	void init()
	{
		if (m_view)
		{
			m_view->win->lockRotationAxis(false, CCVector3d(0, 0, 1));
		}
	}

	//! A failed create gives no back end and the create result
	void failedCreateGivesNoBackEnd()
	{
		SHOW_VIEW(view);
		Rig rig(view, -2);
		QVERIFY(!rig.opened.backEnd);
		QCOMPARE(rig.opened.errorCode, -2L);
	}

	void openedBackEndIsNavlib()
	{
		SHOW_VIEW(view);
		Rig rig(view);
		QVERIFY(rig.backEnd);
		QCOMPARE(rig.opened.errorCode, 0L);
		QCOMPARE(rig.backEnd->kind(), cc3DMouse::BackEndKind::Navlib);
		QCOMPARE(rig.port->lastApplicationName, QStringLiteral("TestApp3DAccel"));
	}

	//! One view.affine frame moves the camera of the real view (spec, "Camera mapping")
	void commitThroughRealViewMovesCamera()
	{
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		Rig rig(view);
		QVERIFY(rig.backEnd);

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		rig.readAffine();
		const CCVector3d  pivot = view.win->getViewportParameters().getPivotPoint();
		const CCVector3d  eye(3, -4, 22);
		const ccGLMatrixd pose = Pose(ccNavTest::ZAxis, 0.7, -0.2, eye);
		rig.frame(pose);

		const Camera      after(*view.win);
		const ccGLMatrixd expectedViewMat = ccGLUtils::GenerateViewMat(ccNavTest::ZAxis, 0.7, -0.2);
		QVERIFY(Near(RotationOf(after.viewMat), expectedViewMat));
		// object-centered, perspective: C = P + viewMat (E - P)
		const CCVector3d expectedCenter = pivot + expectedViewMat * (eye - pivot);
		QVERIFY2(Near(after.center, expectedCenter), qPrintable(Describe(after.center) + " != " + Describe(expectedCenter)));
		QVERIFY(Near(after.pivot, pivot));

		// the round trip: the view gives the same pose back
		QVERIFY(Near(rig.readAffine(), pose, 1e-9));
		QCOMPARE(rig.motionFalseWrites(), 0);
	}

	//! A driver read, then the same values written back: the camera stays (Review Focus: no change from a probe)
	void getThenSetLeavesCameraUnchanged_data()
	{
		AddCameraStateRows();
	}

	void getThenSetLeavesCameraUnchanged()
	{
		QFETCH(CameraState, state);
		SHOW_VIEW(view);
		view.setCamera(state);
		QVERIFY(view.paint());
		Rig rig(view);
		QVERIFY(rig.backEnd);

		const Camera before(*view.win);
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		const ccGLMatrixd affine = rig.readAffine();
		const bool        ortho  = (state == CameraState::ObjectCenteredOrtho || state == CameraState::ViewerCenteredOrtho);
		ccNav::Box        extents{};
		if (ortho)
		{
			ccNav::Value value;
			QCOMPARE(rig.get(Property::ViewExtents, value), Result::Ok);
			QVERIFY(std::holds_alternative<ccNav::Box>(value));
			extents = std::get<ccNav::Box>(value);
		}
		rig.frame(affine, ortho ? &extents : nullptr);

		const Camera after(*view.win);
		QVERIFY(Near(after.viewMat, before.viewMat, 1e-9));
		QVERIFY2(Near(after.center, before.center, 1e-9), qPrintable(Describe(after.center) + " != " + Describe(before.center)));
		QVERIFY(Near(after.pivot, before.pivot, 1e-9));
		QVERIFY2(std::abs(after.focal - before.focal) <= 1e-9, qPrintable(QString("focal %1 != %2").arg(after.focal, 0, 'g', 17).arg(before.focal, 0, 'g', 17)));
		QCOMPARE(after.fov, before.fov);
		QCOMPARE(rig.motionFalseWrites(), 0);
	}

	//! The session's own writes give no epoch change: two frames on one read both apply
	/** The camera signals reach the session in a direct call, inside the own-write mark.
	    A queued connection would arrive after the mark (here, at the processEvents call) and drop the second frame.
	**/
	void ownWriteGivesNoEpochChange_data()
	{
		AddCameraStateRows();
	}

	void ownWriteGivesNoEpochChange()
	{
		QFETCH(CameraState, state);
		SHOW_VIEW(view);
		view.setCamera(state);
		Rig rig(view);
		QVERIFY(rig.backEnd);

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		const ccGLMatrixd first = rig.readAffine();
		QVERIFY(rig.backEnd->connectedViewIDs().count(view.win->getUniqueID()) == 1);

		const bool ortho = (state == CameraState::ObjectCenteredOrtho || state == CameraState::ViewerCenteredOrtho);
		ccNav::Box extents{};
		if (ortho)
		{
			ccNav::Value value;
			QCOMPARE(rig.get(Property::ViewExtents, value), Result::Ok);
			extents = std::get<ccNav::Box>(value);
			extents.min.x *= 1.25;
			extents.max.x *= 1.25;
		}

		const ccGLMatrixd poseA = Pose(ccNavTest::ZAxis, 0.6, 0.1, first.getTranslationAsVec3D() + CCVector3d(1, 0, 0));
		rig.frame(poseA, ortho ? &extents : nullptr);
		const ccGLMatrixd viewMatA = view.win->getViewportParameters().viewMat;
		QVERIFY(Near(RotationOf(viewMatA), ccGLUtils::GenerateViewMat(ccNavTest::ZAxis, 0.6, 0.1)));

		QCoreApplication::processEvents(); // a queued camera signal would arrive here

		const ccGLMatrixd poseB = Pose(ccNavTest::ZAxis, 0.9, 0.2, first.getTranslationAsVec3D() + CCVector3d(2, 0, 0));
		rig.frame(poseB, ortho ? &extents : nullptr);
		QVERIFY2(Near(RotationOf(view.win->getViewportParameters().viewMat), ccGLUtils::GenerateViewMat(ccNavTest::ZAxis, 0.9, 0.2)),
		         "the second frame was dropped");
		QCOMPARE(rig.motionFalseWrites(), 0);
	}

	//! Each of the five camera signals of the view, outside the session's writes, drops the next frame
	void externalCameraSignalDropsFrame_data()
	{
		QTest::addColumn<CameraSignal>("cameraSignal");
		QTest::newRow("baseViewMatChanged") << CameraSignal::BaseViewMat;
		QTest::newRow("cameraPosChanged") << CameraSignal::CameraPos;
		QTest::newRow("pivotPointChanged") << CameraSignal::PivotPoint;
		QTest::newRow("perspectiveStateChanged") << CameraSignal::PerspectiveState;
		QTest::newRow("fovChanged") << CameraSignal::Fov;
	}

	void externalCameraSignalDropsFrame()
	{
		QFETCH(CameraSignal, cameraSignal);
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		Rig rig(view);
		QVERIFY(rig.backEnd);

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		const ccGLMatrixd first  = rig.readAffine();
		const Camera      before(*view.win);

		Emit(*view.win, cameraSignal);

		rig.frame(Pose(ccNavTest::ZAxis, 0.6, 0.1, first.getTranslationAsVec3D() + CCVector3d(1, 0, 0)));
		QVERIFY2(Near(view.win->getViewportParameters().viewMat, before.viewMat), "the frame applied after an external camera signal");
		QCOMPARE(rig.motionFalseWrites(), 1);
	}

	//! aboutToClose ends the motion of the view and removes its ID; the next use connects the view again
	void aboutToCloseEndsMotionAndForgetsView()
	{
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		Rig rig(view);
		QVERIFY(rig.backEnd);
		const int id = view.win->getUniqueID();

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		QCOMPARE(rig.backEnd->connectedViewIDs().count(id), size_t(1));

		Q_EMIT view.win->signalEmitter()->aboutToClose(view.win);
		QCOMPARE(rig.backEnd->connectedViewIDs().count(id), size_t(0));
		QCOMPARE(rig.motionFalseWrites(), 1); // the motion end that the driver did not ask for

		rig.readAffine();
		QCOMPARE(rig.backEnd->connectedViewIDs().count(id), size_t(1));
	}

	//! supervise() is the supervisor tick of the session: a held motion with no frame ends there
	void superviseEndsHeldMotion()
	{
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		Rig rig(view);
		QVERIFY(rig.backEnd);

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		rig.now_ms = cc3DMouse::SupervisorPeriod_ms;
		QCOMPARE(rig.motionFalseWrites(), 0); // no tick: the motion stays

		rig.backEnd->supervise();
		QCOMPARE(rig.motionFalseWrites(), 1);
	}

	//! A close during a motion runs the motion end (the release helper) before the port close
	void closeDuringMotionEndsMotionFirst()
	{
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		Rig rig(view);
		QVERIFY(rig.backEnd);
		FakePort* port = rig.port;

		const CCVector3d saved = view.win->getViewportParameters().getPivotPoint();
		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		QVERIFY(view.win->isLODEnabled()); // the start helper
		rig.readAffine();                  // the read stamp of the one-property frame below
		const CCVector3d driverPivot = saved + CCVector3d(2, -1, 0.5);
		QCOMPARE(rig.set(Property::PivotPosition, ccNav::Point{driverPivot}), Result::Ok);
		QVERIFY2(Near(view.win->getViewportParameters().getPivotPoint(), saved), "the view keeps its pivot during the motion (#234)");

		rig.opened.backEnd->close();
		// the motion end ran, then the port closed; the pivot is still the view's own
		QVERIFY2(Near(view.win->getViewportParameters().getPivotPoint(), saved), qPrintable(Describe(view.win->getViewportParameters().getPivotPoint())));
		QVERIFY(!port->calls.empty());
		QCOMPARE(port->calls.back().what, QStringLiteral("close"));
		ccNav::Value value;
		QCOMPARE(ccNavSessionCore::Get(port->lastCookie, Property::ViewAffine, value), Result::Failed); // not live
	}

	//! A locked axis: the commit sets the locked angles of the window with its own axis (upstream CloudCompare#2486)
	void lockedAxisKeepsWindowAngles()
	{
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		const CCVector3d axis(0, 1, 0); // an axis other than +Z: the default axis would give other angles
		view.win->lockRotationAxis(true, axis);
		QVERIFY(Near(view.win->getDefaultVertDir(), axis));
		Rig rig(view);
		QVERIFY(rig.backEnd);

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		const ccGLMatrixd first = rig.readAffine();
		rig.frame(Pose(axis, 0.5, 0.25, first.getTranslationAsVec3D()));

		double vert  = 0.0;
		double ortho = 0.0;
		view.win->getLockedRotationAngles(vert, ortho);
		QVERIFY2(std::abs(vert - 0.5) <= 1e-9 && std::abs(ortho - 0.25) <= 1e-9, qPrintable(QString("angles %1, %2").arg(vert, 0, 'g', 17).arg(ortho, 0, 'g', 17)));
		QVERIFY(Near(RotationOf(view.win->getViewportParameters().viewMat), ccGLUtils::GenerateViewMat(axis, 0.5, 0.25)));
	}

	//! A focal distance write emits the camera position signal in every camera mode (owner ruling 2026-12-02)
	/** The object-centered rows are the positive control: they emitted before the ruling too.
	    A write of the current value emits nothing: the count is of changes, not of calls.
	**/
	void focalDistanceWriteEmitsCameraSignalInEveryMode_data()
	{
		AddCameraStateRows();
	}

	void focalDistanceWriteEmitsCameraSignalInEveryMode()
	{
		QFETCH(CameraState, state);
		SHOW_VIEW(view);
		view.setCamera(state);

		int        count = 0;
		CCVector3d sent(0, 0, 0);
		QObject    context;
		connect(view.win->signalEmitter(), &ccGLWindowSignalEmitter::cameraPosChanged, &context, [&](const CCVector3d& P)
		        {
			        ++count;
			        sent = P;
		        });

		view.win->setFocalDistance(view.win->getViewportParameters().getFocalDistance());
		QCOMPARE(count, 0);

		view.win->setFocalDistance(view.win->getViewportParameters().getFocalDistance() * 2.0);
		QCOMPARE(count, 1);
		QVERIFY(Near(sent, view.win->getViewportParameters().getCameraCenter()));
	}

	//! An outside focal distance write during a driver motion drops the next frame, in every camera mode
	/** The object-centered rows are the positive control.
	**/
	void externalFocalDistanceWriteDropsFrame_data()
	{
		AddCameraStateRows();
	}

	void externalFocalDistanceWriteDropsFrame()
	{
		QFETCH(CameraState, state);
		SHOW_VIEW(view);
		view.setCamera(state);
		Rig rig(view);
		QVERIFY(rig.backEnd);

		QCOMPARE(rig.set(Property::Motion, true), Result::Ok);
		const ccGLMatrixd first = rig.readAffine();

		view.win->setFocalDistance(view.win->getViewportParameters().getFocalDistance() * 2.0);
		const Camera before(*view.win);

		rig.frame(Pose(ccNavTest::ZAxis, 0.6, 0.1, first.getTranslationAsVec3D() + CCVector3d(1, 0, 0)));
		QVERIFY2(Near(view.win->getViewportParameters().viewMat, before.viewMat), "the frame applied after an outside focal distance write");
		QCOMPARE(rig.motionFalseWrites(), 1);
	}

	//! The selection box holds the display boxes of the selected entities that the view shows, and no other
	void selectionBoxOfShownEntitiesOnly()
	{
		SHOW_VIEW(view);

		ccGLWindowInterface* other       = nullptr;
		QWidget*             otherWidget = nullptr;
		ccGLWindowInterface::Create(other, otherWidget, false, true);
		std::unique_ptr<QWidget> otherOwner(otherWidget);

		auto cloud = [](const CCVector3& a, const CCVector3& b)
		{
			auto pc = std::make_unique<ccPointCloud>();
			pc->reserve(2);
			pc->addPoint(a);
			pc->addPoint(b);
			return pc;
		};
		std::unique_ptr<ccPointCloud> shown      = cloud(CCVector3(0, 0, 0), CCVector3(1, 2, 3));
		std::unique_ptr<ccPointCloud> shownToo   = cloud(CCVector3(-1, 0, 0), CCVector3(0, 1, 1));
		std::unique_ptr<ccPointCloud> otherView  = cloud(CCVector3(50, 50, 50), CCVector3(60, 60, 60));
		std::unique_ptr<ccPointCloud> notShown   = cloud(CCVector3(-70, -70, -70), CCVector3(-60, -60, -60));
		shown->setDisplay(view.win);
		shownToo->setDisplay(view.win);
		otherView->setDisplay(other);
		notShown->setDisplay(nullptr);

		const ccHObject::Container selected{shown.get(), otherView.get(), shownToo.get(), notShown.get()};
		const ccBBox               box = cc3DMouseSelectionBox(selected, view.win);
		QVERIFY(box.isValid());
		QVERIFY(Near(CCVector3d::fromArray(box.minCorner().u), CCVector3d(-1, 0, 0)));
		QVERIFY(Near(CCVector3d::fromArray(box.maxCorner().u), CCVector3d(1, 2, 3)));

		QVERIFY(!cc3DMouseSelectionBox({otherView.get(), notShown.get()}, view.win).isValid());
		QVERIFY(!cc3DMouseSelectionBox(selected, nullptr).isValid());

		// the session reads the same box for its view
		Rig rig(view);
		QVERIFY(rig.backEnd);
		rig.selected = selected;
		ccNav::Value value;
		QCOMPARE(rig.get(Property::SelectionExtents, value), Result::Ok);
		QVERIFY(std::holds_alternative<ccNav::Box>(value));
		QVERIFY(Near(std::get<ccNav::Box>(value).min, CCVector3d(-1, 0, 0)));
		QVERIFY(Near(std::get<ccNav::Box>(value).max, CCVector3d(1, 2, 3)));

		rig.selected = {otherView.get()};
		QCOMPARE(rig.get(Property::SelectionEmpty, value), Result::Ok);
		QCOMPARE(std::get<bool>(value), true);

		shown->setDisplay(nullptr);
		shownToo->setDisplay(nullptr);
		otherView->setDisplay(nullptr);
	}

	//! The view object: the getters of the window (no copy of a rule)
	void viewObjectReadsTheWindow()
	{
		SHOW_VIEW(view);
		view.setCamera(CameraState::ObjectCenteredPerspective);
		cc3DMouseGLView glView(view.win);
		QCOMPARE(glView.uniqueID(), view.win->getUniqueID());
		QVERIFY(glView.usable());
		QCOMPARE(glView.heightOverWidth(), static_cast<double>(view.win->glHeight()) / view.win->glWidth());
		ccViewVolume volume;
		QVERIFY(glView.viewVolume(volume));
		QCOMPARE(glView.bubbleViewMode(), view.win->bubbleViewModeEnabled());
		QVERIFY(Near(glView.lockedRotationAxis(), view.win->getDefaultVertDir()));

		view.widget->setEnabled(false);
		QVERIFY(!glView.usable());
		view.widget->setEnabled(true);
	}
};

QTEST_MAIN(Test3DMouseGLView)
#include "Test3DMouseGLView.moc"
