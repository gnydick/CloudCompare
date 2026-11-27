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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

#include "ccNavSessionCore.h"

// qCC_db
#include <ccCameraPose.h>

// qCC_glWindow
#include <ccGLUtils.h>

// Qt
#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

// System
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

using ccNav::Property;
using ccNav::Result;
using ccNav::Value;

const ccGLMatrixd& ccNav::CoordinateSystem()
{
	static const ccGLMatrixd s_matrix = []()
	{
		const double values[16] = {1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0, 0, 0, 0, 1};
		return ccGLMatrixd(values);
	}();
	return s_matrix;
}

const ccGLMatrixd& ccNav::ViewsFront()
{
	// a rotation: the inverse is the transpose
	static const ccGLMatrixd s_matrix = CoordinateSystem().transposed();
	return s_matrix;
}

namespace
{
	//! The live sessions, by cookie (GUI thread only: the guard tests the thread before it reads this)
	std::vector<std::pair<quint64, ccNavSessionCore*>>& Registry()
	{
		static std::vector<std::pair<quint64, ccNavSessionCore*>> s_registry;
		return s_registry;
	}

	void Unregister(quint64 cookie)
	{
		auto& registry = Registry();
		registry.erase(std::remove_if(registry.begin(), registry.end(), [cookie](const auto& entry)
		                              { return entry.first == cookie; }),
		               registry.end());
	}

	//! The last cookie given (a session has a new one for each open; 0 is never given)
	quint64 s_lastCookie = 0;

	//! The Get and Set calls on the stack of the GUI thread (only the guard changes it)
	int s_callbackDepth = 0;

	bool OnGuiThread()
	{
		const QCoreApplication* app = QCoreApplication::instance();
		return app != nullptr && QThread::currentThread() == app->thread();
	}

	//! Plus one at entry, minus one at exit, on each path out of the guard (exceptions included)
	class DepthScope
	{
	  public:
		DepthScope()
		{
			++s_callbackDepth;
		}
		~DepthScope()
		{
			--s_callbackDepth;
		}
		DepthScope(const DepthScope&)            = delete;
		DepthScope& operator=(const DepthScope&) = delete;
	};

	bool IsFinite(const CCVector3d& P)
	{
		return std::isfinite(P.x) && std::isfinite(P.y) && std::isfinite(P.z);
	}

	bool IsFinite(const ccGLMatrixd& mat)
	{
		const double* m = mat.data();
		return std::all_of(m, m + 16, [](double v)
		                   { return std::isfinite(v); });
	}

	//! The pending frame record: each mutator refuses a value that is not finite or not valid
	/** So the record holds valid values only, and a refused value leaves it as it was.
	**/
	class FrameRecord
	{
	  public:
		//! Refuses a matrix that ccCameraPose::IsRigid refuses (not finite, scale, shear, reflection)
		[[nodiscard]] bool setAffine(const ccGLMatrixd& cameraToWorld)
		{
			if (!ccCameraPose::IsRigid(cameraToWorld))
			{
				return false;
			}
			m_affine = cameraToWorld;
			return true;
		}

		//! Refuses a value that is not finite, and max.x <= min.x
		[[nodiscard]] bool setExtents(const ccNav::Box& extents)
		{
			if (!IsFinite(extents.min) || !IsFinite(extents.max) || !(extents.max.x > extents.min.x))
			{
				return false;
			}
			m_extents = extents;
			return true;
		}

		//! Refuses an angle outside (0, pi)
		[[nodiscard]] bool setFov(double verticalFov_rad)
		{
			if (!std::isfinite(verticalFov_rad) || verticalFov_rad <= 0.0 || verticalFov_rad >= M_PI)
			{
				return false;
			}
			m_fov_rad = verticalFov_rad;
			return true;
		}

		//! Refuses a point that is not finite
		[[nodiscard]] bool setPivot(const CCVector3d& pivot)
		{
			if (!IsFinite(pivot))
			{
				return false;
			}
			m_pivot = pivot;
			return true;
		}

		const std::optional<ccGLMatrixd>& affine() const
		{
			return m_affine;
		}
		const std::optional<ccNav::Box>& extents() const
		{
			return m_extents;
		}
		const std::optional<double>& fov_rad() const
		{
			return m_fov_rad;
		}
		const std::optional<CCVector3d>& pivot() const
		{
			return m_pivot;
		}

		bool empty() const
		{
			return !m_affine && !m_extents && !m_fov_rad && !m_pivot;
		}

	  private:
		std::optional<ccGLMatrixd> m_affine;
		std::optional<ccNav::Box>  m_extents;
		std::optional<double>      m_fov_rad;
		std::optional<CCVector3d>  m_pivot;
	};

	//! The view state that a commit reads one time
	struct ViewState
	{
		explicit ViewState(const cc3DMouseView& view)
		    : params(view.viewportParameters())
		    , heightOverWidth(view.heightOverWidth())
		    , scaleX(view.scaleX())
		    , scaleY(view.scaleY())
		    , bubble(view.bubbleViewMode())
		    , locked(view.rotationAxisLocked())
		    , axis(view.lockedRotationAxis())
		{
		}

		const ccViewportParameters params;
		const double               heightOverWidth;
		const double               scaleX;
		const double               scaleY;
		const bool                 bubble;
		const bool                 locked;
		const CCVector3d           axis;
	};

	//! The view writes of one frame. Make is its only constructor; apply is the only code that writes them.
	/** Make computes each value from the view state and the record with pure functions, and checks each one.
	    So a plan exists only when all its values are finite: a frame applies whole, or not at all.
	**/
	class FramePlan
	{
	  public:
		//! \return no plan when a computed value is not finite or not valid (e.g. a zero-size view)
		static std::optional<FramePlan> Make(const ViewState& state, const FrameRecord& record)
		{
			const ccViewportParameters& params = state.params;

			FramePlan plan;

			// 1. pivot
			plan.m_pivot           = record.pivot();
			const CCVector3d pivot = record.pivot() ? *record.pivot() : params.getPivotPoint();

			// 5. fov (computed first: the orthographic focal distance of this frame depends on it)
			float fovForFocal_deg = params.fov_deg;
			if (record.fov_rad())
			{
				const double fov_deg = ccViewVolume::FovDegFromVertical(*record.fov_rad(), state.heightOverWidth, state.scaleY);
				// the range of ccGLWindowInterface::setFov
				if (!std::isfinite(fov_deg) || fov_deg <= 0.0 || fov_deg > 180.0)
				{
					return std::nullopt;
				}
				plan.m_fov_deg  = static_cast<float>(fov_deg);
				fovForFocal_deg = *plan.m_fov_deg;
			}

			// 4. focal distance: from view.extents of this frame (orthographic), or the one that the commit read
			double focal = params.getFocalDistance();
			if (!params.perspectiveView && record.extents())
			{
				const double halfWidth = (record.extents()->max.x - record.extents()->min.x) / 2.0;
				const double absFocal  = ccViewVolume::FocalFromOrthoHalfWidth(halfWidth, fovForFocal_deg, state.scaleX);
				if (!std::isfinite(absFocal) || absFocal <= 0.0)
				{
					return std::nullopt;
				}
				focal = std::copysign(absFocal, focal); // the sign stays
			}

			// 2. rotation and 3. camera center
			std::optional<CCVector3d> cameraCenter;
			if (record.affine())
			{
				ccGLMatrixd cameraToWorld = *record.affine();
				if (state.locked)
				{
					ccGLMatrixd rotation = cameraToWorld;
					rotation.clearTranslation();
					double vertAngle_rad  = 0.0;
					double orthoAngle_rad = 0.0;
					// the axis that setLockedRotationAngles rebuilds the view with
					ccGLUtils::ViewMatToLockedAngles(rotation.transposed(), state.axis, vertAngle_rad, orthoAngle_rad);
					if (!std::isfinite(vertAngle_rad) || !std::isfinite(orthoAngle_rad))
					{
						return std::nullopt;
					}
					plan.m_lockedAngles = std::make_pair(vertAngle_rad, orthoAngle_rad);

					// the view rebuilds its rotation from the angles (the roll is dropped):
					// the camera center follows that rotation, so the eye stays where the driver put it
					const CCVector3d eye = cameraToWorld.getTranslationAsVec3D();
					cameraToWorld        = ccGLUtils::GenerateViewMat(state.axis, vertAngle_rad, orthoAngle_rad).transposed();
					cameraToWorld.setTranslation(eye);
				}

				ccCameraPose::CameraWrite write;
				if (!ccCameraPose::FromCameraToWorld(cameraToWorld, params, pivot, focal, write))
				{
					return std::nullopt;
				}
				if (!state.locked)
				{
					plan.m_baseViewMat = write.viewMat;
				}
				cameraCenter = write.cameraCenter;
			}
			else if (record.pivot())
			{
				// a pivot write keeps the eye and the rotation
				cameraCenter = ccCameraPose::CameraCenterForPivot(params, pivot, focal);
			}

			// bubble view: the rotation only (steps 3 and 4 do not run)
			if (!state.bubble)
			{
				plan.m_cameraCenter = cameraCenter;
				if (!params.perspectiveView)
				{
					plan.m_focal = focal;
				}
			}

			if ((plan.m_cameraCenter && !IsFinite(*plan.m_cameraCenter))
			    || (plan.m_focal && !std::isfinite(*plan.m_focal))
			    || (plan.m_baseViewMat && !IsFinite(*plan.m_baseViewMat)))
			{
				return std::nullopt;
			}
			return plan;
		}

		//! The view writes, in the fixed order of the spec ("Frame pipeline"), then the motion frame mark
		void apply(cc3DMouseView& view) const
		{
			if (m_pivot)
			{
				view.setPivotPoint(*m_pivot);
			}
			if (m_lockedAngles)
			{
				view.setLockedRotationAngles(m_lockedAngles->first, m_lockedAngles->second);
			}
			else if (m_baseViewMat)
			{
				view.setBaseViewMat(*m_baseViewMat);
			}
			if (m_cameraCenter)
			{
				view.setCameraPos(*m_cameraCenter);
			}
			if (m_focal)
			{
				view.setFocalDistance(*m_focal);
			}
			if (m_fov_deg)
			{
				view.setFov(*m_fov_deg);
			}
			view.markMotionFrame();
		}

	  private:
		FramePlan() = default;

		std::optional<CCVector3d>                m_pivot;
		std::optional<std::pair<double, double>> m_lockedAngles;
		std::optional<ccGLMatrixd>               m_baseViewMat;
		std::optional<CCVector3d>                m_cameraCenter;
		std::optional<double>                    m_focal;
		std::optional<float>                     m_fov_deg;
	};

	//! The value of a variant alternative, or nullptr
	template <class T>
	const T* As(const Value& value)
	{
		return std::get_if<T>(&value);
	}
} // namespace

//! The waiting writes. The engine can only push; the session takes and clears.
class ccNavSessionCore::WriteQueue
{
  public:
	explicit WriteQueue(std::function<void()> onPush)
	    : m_onPush(std::move(onPush))
	{
	}

	void push(Property property, const Value& value)
	{
		m_items.emplace_back(property, value);
		m_onPush();
	}

  private:
	friend class ccNavSessionCore;

	std::vector<std::pair<Property, Value>> take()
	{
		return std::exchange(m_items, {});
	}
	void clear()
	{
		m_items.clear();
	}

	const std::function<void()>             m_onPush;
	std::vector<std::pair<Property, Value>> m_items;
};

//! The accessor code. It holds no port and no view pointer.
/** withTarget is the only way for an accessor to get a view: a camera accessor with no valid target
    cannot reach a view. The commit is the only code that applies a frame plan.
**/
class ccNavSessionCore::Engine
{
  public:
	Engine(const Config& config, WriteQueue& writes)
	    : m_activeView(config.activeView)
	    , m_viewFinder(config.viewFinder)
	    , m_applicationActive(config.applicationActive)
	    , m_modalWidgetActive(config.modalWidgetActive)
	    , m_selectionBox(config.selectionBox)
	    , m_writes(writes)
	{
	}

	Result get(Property property, Value& value)
	{
		switch (property)
		{
		case Property::CoordinateSystem:
			value = ccNav::CoordinateSystem();
			return Result::Ok;
		case Property::ViewsFront:
			value = ccNav::ViewsFront();
			return Result::Ok;
		case Property::Motion: // no target test (spec, "Motion state")
			value = m_motion;
			return Result::Ok;
		case Property::Transaction: // no target test
			value = m_transaction;
			return Result::Ok;
		case Property::ViewAffine:
			return withTarget([&](cc3DMouseView& view)
			                  { return getAffine(view, value); });
		case Property::ViewExtents:
			return withTarget([&](cc3DMouseView& view)
			                  { return getExtents(view, value); });
		case Property::ViewFov:
			return withTarget([&](cc3DMouseView& view)
			                  { return getFov(view, value); });
		case Property::ViewFrustum:
			return withTarget([&](cc3DMouseView& view)
			                  { return getFrustum(view, value); });
		case Property::ViewPerspective:
			return withTarget([&](cc3DMouseView& view)
			                  {
				                  value = view.viewportParameters().perspectiveView;
				                  return Result::Ok; });
		case Property::ViewRotatable:
			return withTarget([&](cc3DMouseView&)
			                  {
				                  value = true;
				                  return Result::Ok; });
		case Property::ViewFocusDistance:
			return withTarget([&](cc3DMouseView& view)
			                  { return getFocusDistance(view, value); });
		case Property::PivotPosition:
			return withTarget([&](cc3DMouseView& view)
			                  {
				                  value = ccNav::Point{m_record.pivot() ? *m_record.pivot() : view.viewportParameters().getPivotPoint()};
				                  return Result::Ok; });
		case Property::ModelExtents:
		case Property::SelectionExtents:
		case Property::SelectionEmpty:
		case Property::PivotVisible:
		case Property::HitLookFrom:
		case Property::HitDirection:
		case Property::HitAperture:
		case Property::HitLookAt:
		case Property::HitSelectionOnly:
		case Property::PointerPosition:
			// not answered yet: Task 8 of the #53 plan adds these accessors
			return Result::InvalidOperation;
		}
		return Result::InvalidOperation;
	}

	Result set(Property property, const Value& value)
	{
		switch (property)
		{
		case Property::Motion: // no target test (spec, "Motion state"); Task 8 adds the motion record
			if (const bool* motion = As<bool>(value))
			{
				m_motion = *motion;
				return Result::Ok;
			}
			return Result::InvalidArgument;
		case Property::Transaction: // no target test
			if (const long* transaction = As<long>(value))
			{
				setTransaction(*transaction);
				return Result::Ok;
			}
			return Result::InvalidArgument;
		case Property::ViewAffine:
			return withTarget([&](cc3DMouseView&)
			                  {
				                  const ccGLMatrixd* affine = As<ccGLMatrixd>(value);
				                  return (affine && m_record.setAffine(*affine)) ? afterMutation() : Result::InvalidArgument; });
		case Property::ViewExtents:
			return withTarget([&](cc3DMouseView&)
			                  {
				                  const ccNav::Box* extents = As<ccNav::Box>(value);
				                  return (extents && m_record.setExtents(*extents)) ? afterMutation() : Result::InvalidArgument; });
		case Property::ViewFov:
			return withTarget([&](cc3DMouseView&)
			                  {
				                  const double* fov = As<double>(value);
				                  return (fov && m_record.setFov(*fov)) ? afterMutation() : Result::InvalidArgument; });
		case Property::PivotPosition: // Task 8 adds the pivot rules (kept driver pivot, motion only)
			return withTarget([&](cc3DMouseView&)
			                  {
				                  const ccNav::Point* pivot = As<ccNav::Point>(value);
				                  return (pivot && m_record.setPivot(pivot->p)) ? afterMutation() : Result::InvalidArgument; });
		case Property::CoordinateSystem:
		case Property::ViewsFront:
		case Property::ViewFrustum:
		case Property::ViewPerspective:
		case Property::ViewRotatable:
		case Property::ViewFocusDistance:
		case Property::ModelExtents:
		case Property::SelectionExtents:
		case Property::SelectionEmpty:
		case Property::HitLookAt:
		case Property::PointerPosition:
			// read-only properties
			return Result::InvalidOperation;
		case Property::PivotVisible:
		case Property::HitLookFrom:
		case Property::HitDirection:
		case Property::HitAperture:
		case Property::HitSelectionOnly:
			// not answered yet: Task 8 of the #53 plan adds these accessors
			return Result::InvalidOperation;
		}
		return Result::InvalidOperation;
	}

	void onExternalCameraChange(int viewID)
	{
		if (!m_ownWrite && m_targetID && *m_targetID == viewID)
		{
			++m_epoch;
		}
	}

	void onViewAboutToClose(int viewID)
	{
		if (m_targetID && *m_targetID == viewID)
		{
			m_targetID.reset();
			++m_epoch;
		}
	}

	void checkTarget()
	{
		resolve();
	}

	//! The state of a new session (open, failed create, close)
	void reset()
	{
		m_record      = {};
		m_transaction = 0;
		m_motion      = false;
		m_targetID.reset();
		m_readStamp.reset();
		++m_epoch;
	}

  private:
	//! The epoch and the target ID of the last view.affine read of the camera
	struct Stamp
	{
		quint64 epoch    = 0;
		int     targetID = 0;
	};

	//! Marks the time of the session's own view writes: their camera signals are not external
	class OwnWriteScope
	{
	  public:
		explicit OwnWriteScope(bool& flag)
		    : m_flag(flag)
		{
			m_flag = true;
		}
		~OwnWriteScope()
		{
			m_flag = false;
		}
		OwnWriteScope(const OwnWriteScope&)            = delete;
		OwnWriteScope& operator=(const OwnWriteScope&) = delete;

	  private:
		bool& m_flag;
	};

	//! The target when it is valid: active application, no modal widget, a view, and the view usable
	ViewHandle validTarget() const
	{
		if (m_applicationActive && !m_applicationActive())
		{
			return {};
		}
		if (m_modalWidgetActive && m_modalWidgetActive())
		{
			return {};
		}
		ViewHandle view = m_activeView ? m_activeView() : ViewHandle{};
		if (!view || !view->usable())
		{
			return {};
		}
		return view;
	}

	//! The one resolver: a new target ID (no valid target included) is a camera epoch change
	ViewHandle resolve()
	{
		ViewHandle               view = validTarget();
		const std::optional<int> targetID = view ? std::optional<int>(view->uniqueID()) : std::nullopt;
		if (targetID != m_targetID)
		{
			m_targetID = targetID;
			++m_epoch;
		}
		return view;
	}

	template <class Work>
	Result withTarget(Work&& work)
	{
		ViewHandle view = resolve();
		if (!view)
		{
			return Result::InvalidOperation;
		}
		return work(*view);
	}

	Result getAffine(cc3DMouseView& view, Value& value)
	{
		if (m_record.affine())
		{
			value = *m_record.affine();
			return Result::Ok;
		}
		const ccViewportParameters& params        = view.viewportParameters();
		ccGLMatrixd                 cameraToWorld = ccCameraPose::CameraToWorld(params);
		if (!params.perspectiveView)
		{
			cameraToWorld.setTranslation(ccCameraPose::ReportedOrthoEye(params, view.visibleObjectsBox()).eye);
		}
		if (!IsFinite(cameraToWorld))
		{
			return Result::NoDataAvailable;
		}
		value       = cameraToWorld;
		m_readStamp = Stamp{m_epoch, view.uniqueID()};
		return Result::Ok;
	}

	Result getExtents(cc3DMouseView& view, Value& value)
	{
		if (m_record.extents())
		{
			value = *m_record.extents();
			return Result::Ok;
		}
		const ccViewportParameters& params = view.viewportParameters();
		ccViewVolume                volume;
		if (params.perspectiveView || !view.viewVolume(volume))
		{
			return Result::NoDataAvailable;
		}
		const double     farDepth = ccCameraPose::ReportedOrthoEye(params, view.visibleObjectsBox()).farDepth;
		const ccNav::Box extents{CCVector3d(volume.left, volume.bottom, -farDepth), CCVector3d(volume.right, volume.top, farDepth)};
		if (!IsFinite(extents.min) || !IsFinite(extents.max))
		{
			return Result::NoDataAvailable;
		}
		value = extents;
		return Result::Ok;
	}

	Result getFov(cc3DMouseView& view, Value& value)
	{
		if (m_record.fov_rad())
		{
			value = *m_record.fov_rad();
			return Result::Ok;
		}
		ccViewVolume volume;
		if (!view.viewVolume(volume))
		{
			return Result::NoDataAvailable;
		}
		const double fov_rad = volume.verticalFov_rad(); // NaN for an orthographic volume
		if (!std::isfinite(fov_rad))
		{
			return Result::NoDataAvailable;
		}
		value = fov_rad;
		return Result::Ok;
	}

	Result getFrustum(cc3DMouseView& view, Value& value)
	{
		ccViewVolume volume;
		if (!view.viewVolume(volume) || !volume.perspective)
		{
			return Result::NoDataAvailable;
		}
		value = ccNav::Frustum{volume.left, volume.right, volume.bottom, volume.top, volume.zNear, volume.zFar};
		return Result::Ok;
	}

	Result getFocusDistance(cc3DMouseView& view, Value& value)
	{
		const ccViewportParameters& params = view.viewportParameters();
		if (!params.objectCenteredView)
		{
			return Result::NoDataAvailable;
		}
		value = std::abs(params.getFocalDistance());
		return Result::Ok;
	}

	//! transaction > 0 clears the record; transaction == 0 commits it
	void setTransaction(long transaction)
	{
		if (transaction > 0)
		{
			m_record      = {};
			m_transaction = transaction;
			return;
		}
		m_transaction = 0;
		commit(); // the result of a transaction end is always Ok (spec, "Motion state")
	}

	//! Inside a transaction a mutation waits for the end; outside, it commits at once as a one-property frame
	Result afterMutation()
	{
		return m_transaction > 0 ? Result::Ok : commit();
	}

	//! The only code that writes the camera of a view. It clears the record on each path.
	/** A frame applies only when the read stamp equals the current epoch and target ID.
	    Otherwise it is dropped, and one queued motion = false write makes the navlib read the camera again.
	    \return NoDataAvailable when the plan refuses the frame (the view keeps its camera), else Ok
	**/
	Result commit()
	{
		const FrameRecord frame = std::exchange(m_record, {});
		if (frame.empty())
		{
			return Result::Ok;
		}

		ViewHandle view = resolve();
		if (!view || !m_readStamp || m_readStamp->epoch != m_epoch || m_readStamp->targetID != view->uniqueID())
		{
			m_motion = false;
			m_writes.push(Property::Motion, false);
			return Result::Ok;
		}

		const std::optional<FramePlan> plan = FramePlan::Make(ViewState(*view), frame);
		if (!plan)
		{
			return Result::NoDataAvailable;
		}

		OwnWriteScope ownWrite(m_ownWrite);
		plan->apply(*view);
		return Result::Ok;
	}

	const std::function<ViewHandle()>    m_activeView;
	const std::function<ViewHandle(int)> m_viewFinder; // not read yet: Task 8 (motion end) reads it
	const std::function<bool()>          m_applicationActive;
	const std::function<bool()>          m_modalWidgetActive;
	const std::function<ccBBox(int)>     m_selectionBox; // not read yet: Task 8 (selection accessors) reads it
	WriteQueue&                          m_writes;

	FrameRecord          m_record;
	long                 m_transaction = 0;
	bool                 m_motion      = false;
	bool                 m_ownWrite    = false;
	quint64              m_epoch       = 0;
	std::optional<int>   m_targetID;
	std::optional<Stamp> m_readStamp;
};

ccNavSessionCore::ccNavSessionCore(const Config& config, QObject* parent)
    : QObject(parent)
    , m_port(config.port)
    , m_applicationName(config.applicationName)
    , m_writes(std::make_unique<WriteQueue>([this]()
                                            { postSendWrites(); }))
    , m_engine(std::make_unique<Engine>(config, *m_writes))
{
}

ccNavSessionCore::~ccNavSessionCore()
{
	close();
}

long ccNavSessionCore::open()
{
	if (!OnGuiThread() || m_port == nullptr)
	{
		return OpenRefused;
	}
	close();

	// live before create: a callback inside create gets an answer (spec, "Session life")
	m_cookie = ++s_lastCookie;
	Registry().emplace_back(m_cookie, this);
	m_engine->reset();

	const long result = m_port->create(m_applicationName, m_cookie);
	if (result != 0)
	{
		Unregister(m_cookie);
		m_writes->clear();
		m_engine->reset();
	}
	return result;
}

void ccNavSessionCore::close()
{
	const bool wasOpen = isOpen();
	Unregister(m_cookie);
	m_writes->clear();
	m_engine->reset();
	if (wasOpen)
	{
		m_port->close();
	}
}

bool ccNavSessionCore::isOpen() const
{
	return Live(m_cookie) == this;
}

quint64 ccNavSessionCore::cookie() const
{
	return m_cookie;
}

ccNavSessionCore* ccNavSessionCore::Live(quint64 cookie)
{
	if (cookie == 0)
	{
		return nullptr;
	}
	for (const auto& entry : Registry())
	{
		if (entry.first == cookie)
		{
			return entry.second;
		}
	}
	return nullptr;
}

template <class Call>
Result ccNavSessionCore::Guard(quint64 cookie, Call&& call)
{
	// the thread test comes first: the registry and the depth counter are GUI-thread state
	if (!OnGuiThread())
	{
		return Result::Failed;
	}
	DepthScope depth;
	try
	{
		ccNavSessionCore* session = Live(cookie);
		if (session == nullptr)
		{
			return Result::Failed;
		}
		return call(*session->m_engine);
	}
	catch (...)
	{
		return Result::Failed;
	}
}

Result ccNavSessionCore::Get(quint64 cookie, Property property, Value& value)
{
	return Guard(cookie, [&](Engine& engine)
	             { return engine.get(property, value); });
}

Result ccNavSessionCore::Set(quint64 cookie, Property property, const Value& value)
{
	return Guard(cookie, [&](Engine& engine)
	             { return engine.set(property, value); });
}

int ccNavSessionCore::CallbackDepth()
{
	return s_callbackDepth;
}

void ccNavSessionCore::onExternalCameraChange(int viewID)
{
	m_engine->onExternalCameraChange(viewID);
}

void ccNavSessionCore::onViewAboutToClose(int viewID)
{
	m_engine->onViewAboutToClose(viewID);
}

void ccNavSessionCore::checkTarget()
{
	m_engine->checkTarget();
}

void ccNavSessionCore::postSendWrites()
{
	if (m_sendPosted)
	{
		return;
	}
	m_sendPosted = true;
	QMetaObject::invokeMethod(this, [this]()
	                          { sendWrites(); }, Qt::QueuedConnection);
}

void ccNavSessionCore::sendWrites()
{
	m_sendPosted = false;
	if (s_callbackDepth > 0)
	{
		// no navlib call inside a callback: wait for depth 0 (an accessor runs no event loop, so this is not expected)
		postSendWrites();
		return;
	}
	if (!isOpen())
	{
		m_writes->clear(); // the writes of a dead session are dropped
		return;
	}
	for (const auto& [property, value] : m_writes->take())
	{
		m_port->write(property, value);
	}
}
