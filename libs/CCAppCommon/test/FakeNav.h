#pragma once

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

// The fakes of the Navlib session core tests: port, view and the view sources (no SDK, no GL, no window).
// Each test owns its fakes (no global state).

// CCAppCommon (3D mouse core)
#include <cc3DMouseView.h>
#include <ccNavPort.h>
#include <ccNavSessionCore.h>
#include <ccNavTypes.h>

// qCC_glWindow
#include <ccGLUtils.h>

// Qt
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QtGlobal>

// System
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ccNav
{
	//! QTest prints a Result by name
	inline char* toString(const Result& result)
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

namespace ccNavTest
{
	//! One call of the fake port, with the callback depth at the time of the call
	struct PortCall
	{
		QString         what; // "create", "close", "write"
		int             depth = 0;
		ccNav::Property property{};
		ccNav::Value    value;
	};

	//! The fake port: records each call; create follows a script
	class FakePort : public ccNavPort
	{
	  public:
		long create(const QString& applicationName, quint64 cookie) override
		{
			calls.push_back({QStringLiteral("create"), ccNavSessionCore::CallbackDepth(), {}, {}});
			lastApplicationName = applicationName;
			lastCookie          = cookie;
			if (insideCreate)
			{
				insideCreate(cookie);
			}
			return createResult;
		}

		void close() override
		{
			calls.push_back({QStringLiteral("close"), ccNavSessionCore::CallbackDepth(), {}, {}});
		}

		long write(ccNav::Property property, const ccNav::Value& value) override
		{
			calls.push_back({QStringLiteral("write"), ccNavSessionCore::CallbackDepth(), property, value});
			return 0;
		}

		//! The writes, in order
		std::vector<PortCall> writes() const
		{
			std::vector<PortCall> result;
			for (const PortCall& call : calls)
			{
				if (call.what == QStringLiteral("write"))
				{
					result.push_back(call);
				}
			}
			return result;
		}

		std::vector<PortCall>         calls;
		long                          createResult = 0;
		std::function<void(quint64)>  insideCreate; // runs inside create, before it returns (e.g. a Get)
		QString                       lastApplicationName;
		quint64                       lastCookie = 0;
	};

	//! The state of one fake view; it outlives the per-call view objects
	/** The setters follow ccGLWindowInterface (setPivotPoint, setCameraPos, setFocalDistance, setBaseViewMat,
	    setLockedRotationAngles, setFov) for the viewport parameters and the focal distance.
	**/
	struct FakeViewState
	{
		int                  id     = 1;
		bool                 usable = true;
		ccViewportParameters params;
		bool                 volumeValid = true;
		ccViewVolume         volume;
		double               heightOverWidth = 1.0;
		double               scaleX          = 1.0;
		double               scaleY          = 1.0;
		bool                 bubble          = false;
		bool                 locked          = false;
		CCVector3d           axis            = CCVector3d(0, 0, 1);
		ccBBox               visibleBox;
		bool                 throwOnRead = false;
		std::function<void()> onRead; // runs inside each viewportParameters read (e.g. an event loop)

		//! The hit test and the cursor answers; nullopt: no data
		std::optional<CCVector3d> hitPoint;
		std::optional<CCVector3d> cursorPoint;
		//! The last hit test arguments
		CCVector3d            lastHitOrigin;
		CCVector3d            lastHitDirection;
		double                lastHitAperture = 0.0;
		std::optional<ccBBox> lastHitSelectionBox;

		//! The auto-pick of the release helper (ccGLWindowInterface.cpp:4934-4951): with a candidate, it sets the pivot
		bool                      autoPick = false;
		std::optional<CCVector3d> autoPickCandidate;

		//! The camera signals of the view (a direct connection to the session, when a test sets it)
		std::function<void(int viewID)> cameraSignal;

		//! Each read and each write, in order
		QStringList reads;
		QStringList writes;

		//! The last arguments
		float  lastFov_deg     = 0.0f;
		double lastVertAngle   = 0.0;
		double lastOrthoAngle  = 0.0;
		bool   mouseActiveFlag = false;

		void emitCamera()
		{
			if (cameraSignal)
			{
				cameraSignal(id);
			}
		}
	};

	//! The per-call view object of a fake view state
	class FakeView : public cc3DMouseView
	{
	  public:
		explicit FakeView(std::shared_ptr<FakeViewState> state)
		    : m_state(std::move(state))
		{
		}

		int uniqueID() const override
		{
			m_state->reads << QStringLiteral("uniqueID");
			return m_state->id;
		}
		bool usable() const override
		{
			m_state->reads << QStringLiteral("usable");
			return m_state->usable;
		}
		const ccViewportParameters& viewportParameters() const override
		{
			m_state->reads << QStringLiteral("viewportParameters");
			if (m_state->onRead)
			{
				m_state->onRead();
			}
			if (m_state->throwOnRead)
			{
				throw std::runtime_error("fake view: read failed");
			}
			return m_state->params;
		}
		bool viewVolume(ccViewVolume& volume) override
		{
			m_state->reads << QStringLiteral("viewVolume");
			if (!m_state->volumeValid)
			{
				return false;
			}
			volume = m_state->volume;
			return true;
		}
		double heightOverWidth() const override
		{
			return m_state->heightOverWidth;
		}
		double scaleX() const override
		{
			return m_state->scaleX;
		}
		double scaleY() const override
		{
			return m_state->scaleY;
		}
		bool bubbleViewMode() const override
		{
			return m_state->bubble;
		}
		bool rotationAxisLocked() const override
		{
			return m_state->locked;
		}
		CCVector3d lockedRotationAxis() const override
		{
			return m_state->axis;
		}
		ccBBox visibleObjectsBox() const override
		{
			m_state->reads << QStringLiteral("visibleObjectsBox");
			return m_state->visibleBox;
		}
		bool hitTest(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit) override
		{
			m_state->reads << QStringLiteral("hitTest");
			m_state->lastHitOrigin       = origin;
			m_state->lastHitDirection    = direction;
			m_state->lastHitAperture     = aperture;
			m_state->lastHitSelectionBox = selectionBox ? std::optional<ccBBox>(*selectionBox) : std::nullopt;
			if (!m_state->hitPoint)
			{
				return false;
			}
			hit = *m_state->hitPoint;
			return true;
		}
		bool cursorOnNearPlane(CCVector3d& P) override
		{
			m_state->reads << QStringLiteral("cursorOnNearPlane");
			if (!m_state->cursorPoint)
			{
				return false;
			}
			P = *m_state->cursorPoint;
			return true;
		}

		// ccGLWindowInterface::setPivotPoint(P, false, false)
		void setPivotPoint(const CCVector3d& P) override
		{
			m_state->writes << QStringLiteral("pivot");
			m_state->params.setPivotPoint(P, true);
			m_state->emitCamera();
		}
		// ccGLWindowInterface::setBaseViewMat
		void setBaseViewMat(const ccGLMatrixd& mat) override
		{
			m_state->writes << QStringLiteral("rotation");
			m_state->params.viewMat = mat;
			m_state->emitCamera();
		}
		// ccGLWindowInterface::setLockedRotationAngles: rebuilds with getDefaultVertDir (the locked axis)
		void setLockedRotationAngles(double vertAngle_rad, double orthoAngle_rad) override
		{
			m_state->writes << QStringLiteral("lockedRotation");
			m_state->lastVertAngle  = vertAngle_rad;
			m_state->lastOrthoAngle = orthoAngle_rad;
			if (m_state->locked)
			{
				m_state->params.viewMat = ccGLUtils::GenerateViewMat(m_state->axis, vertAngle_rad, orthoAngle_rad);
				m_state->emitCamera();
			}
		}
		// ccGLWindowInterface::setCameraPos
		void setCameraPos(const CCVector3d& C) override
		{
			m_state->writes << QStringLiteral("camera");
			if ((m_state->params.getCameraCenter() - C).norm2d() != 0.0)
			{
				m_state->params.setCameraCenter(C, true);
				m_state->emitCamera();
			}
		}
		// ccGLWindowInterface::setFocalDistance
		void setFocalDistance(double f) override
		{
			m_state->writes << QStringLiteral("focal");
			if (f != m_state->params.getFocalDistance())
			{
				m_state->params.setFocalDistance(f);
				if (m_state->params.objectCenteredView)
				{
					m_state->emitCamera();
				}
			}
		}
		// ccGLWindowInterface::setFov
		void setFov(float fov_deg) override
		{
			m_state->writes << QStringLiteral("fov");
			m_state->lastFov_deg = fov_deg;
			if (m_state->params.fov_deg != fov_deg)
			{
				m_state->params.fov_deg = fov_deg;
				m_state->emitCamera();
			}
		}
		void beginMotion() override
		{
			m_state->writes << QStringLiteral("beginMotion");
		}
		void markMotionFrame() override
		{
			m_state->writes << QStringLiteral("mark");
			m_state->mouseActiveFlag = true;
		}
		void endMotion() override
		{
			m_state->writes << QStringLiteral("endMotion");
			if (m_state->autoPick && m_state->autoPickCandidate)
			{
				m_state->params.setPivotPoint(*m_state->autoPickCandidate, true);
			}
		}
		void showPivotSymbol(bool state) override
		{
			m_state->writes << (state ? QStringLiteral("showPivot") : QStringLiteral("hidePivot"));
		}
		void redraw() override
		{
			m_state->writes << QStringLiteral("redraw");
		}

	  private:
		std::shared_ptr<FakeViewState> m_state;
	};

	//! The view sources of a session: views by ID, the active view, the application state and the modal state
	class FakeViews
	{
	  public:
		//! Adds a view and makes it the active view
		std::shared_ptr<FakeViewState> add(int id)
		{
			auto state = std::make_shared<FakeViewState>();
			state->id  = id;
			m_views[id] = state;
			activeID    = id;
			return state;
		}

		//! The session config that reads these sources
		ccNavSessionCore::Config config(ccNavPort* port)
		{
			ccNavSessionCore::Config config;
			config.applicationName = QStringLiteral("TestApp3DAccel");
			config.port            = port;
			config.activeView      = [this]()
			{ return activeID ? find(*activeID) : ccNavSessionCore::ViewHandle{}; };
			config.viewFinder = [this](int viewID)
			{ return find(viewID); };
			config.applicationActive = [this]()
			{ return applicationActive; };
			config.modalWidgetActive = [this]()
			{ return modalWidgetActive; };
			config.selectionBox = [this](int viewID)
			{
				auto it = selectionBoxes.find(viewID);
				return it == selectionBoxes.end() ? ccBBox() : it->second;
			};
			config.clock_ms = [this]()
			{ return now_ms; };
			return config;
		}

		ccNavSessionCore::ViewHandle find(int viewID)
		{
			auto it = m_views.find(viewID);
			if (it == m_views.end())
			{
				return {};
			}
			return std::make_unique<FakeView>(it->second);
		}

		void remove(int viewID)
		{
			m_views.erase(viewID);
			if (activeID && *activeID == viewID)
			{
				activeID.reset();
			}
		}

		std::optional<int>    activeID;
		bool                  applicationActive = true;
		bool                  modalWidgetActive = false;
		std::map<int, ccBBox> selectionBoxes; // the selection box of each view (none: invalid box)
		qint64                now_ms = 0;     // the session's clock

	  private:
		std::map<int, std::shared_ptr<FakeViewState>> m_views;
	};
	constexpr double Tolerance = 1.0e-9;

	inline const CCVector3d ZAxis(0, 0, 1);

	//! A camera-to-world matrix: the inverse rotation of GenerateViewMat(axis, vert, ortho), at the eye
	inline ccGLMatrixd Pose(const CCVector3d& axis, double vertAngle_rad, double orthoAngle_rad, const CCVector3d& eye)
	{
		ccGLMatrixd pose = ccGLUtils::GenerateViewMat(axis, vertAngle_rad, orthoAngle_rad).transposed();
		pose.setTranslation(eye);
		return pose;
	}

	inline bool Near(const ccGLMatrixd& a, const ccGLMatrixd& b, double tolerance = Tolerance)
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

	inline bool Near(const CCVector3d& a, const CCVector3d& b, double tolerance = Tolerance)
	{
		return (a - b).normd() <= tolerance;
	}

	inline ccGLMatrixd RotationOf(const ccGLMatrixd& mat)
	{
		ccGLMatrixd rotation = mat;
		rotation.clearTranslation();
		return rotation;
	}

	//! Perspective, object-centered, a turned camera; a perspective volume
	inline void SetPerspective(FakeViewState& view)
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
	inline void SetOrtho(FakeViewState& view, bool objectCentered)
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

	//! The port calls of each rig that the test function ended (the test class checks them in cleanup)
	inline std::vector<PortCall>& FinishedPortCalls()
	{
		static std::vector<PortCall> s_calls;
		return s_calls;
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

		~Rig()
		{
			session.reset();
			FinishedPortCalls().insert(FinishedPortCalls().end(), port.calls.begin(), port.calls.end());
		}

		Rig(const Rig&)            = delete;
		Rig& operator=(const Rig&) = delete;

		ccNav::Result get(ccNav::Property property, ccNav::Value& value) const
		{
			return ccNavSessionCore::Get(session->cookie(), property, value);
		}

		ccNav::Result set(ccNav::Property property, const ccNav::Value& value) const
		{
			return ccNavSessionCore::Set(session->cookie(), property, value);
		}

		//! A view.affine read (it sets the read stamp)
		ccGLMatrixd readAffine() const
		{
			ccNav::Value        value;
			const ccNav::Result result = get(ccNav::Property::ViewAffine, value);
			if (result != ccNav::Result::Ok || !std::holds_alternative<ccGLMatrixd>(value))
			{
				qFatal("view.affine read failed");
			}
			return std::get<ccGLMatrixd>(value);
		}

		//! One frame: transaction 1, the writes, transaction 0
		void frame(const ccGLMatrixd& affine) const
		{
			set(ccNav::Property::Transaction, 1L);
			set(ccNav::Property::ViewAffine, affine);
			set(ccNav::Property::Transaction, 0L);
		}

		//! The motion = false writes that the port received
		int motionFalseWrites() const
		{
			int count = 0;
			for (const PortCall& call : port.writes())
			{
				if (call.property == ccNav::Property::Motion && std::holds_alternative<bool>(call.value) && !std::get<bool>(call.value))
				{
					++count;
				}
			}
			return count;
		}
	};
} // namespace ccNavTest
