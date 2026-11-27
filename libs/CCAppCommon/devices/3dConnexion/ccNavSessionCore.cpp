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
#include <ccFiniteValues.h>

// qCC_glWindow
#include <ccGLUtils.h>

// CCCoreLib
#include <CCConst.h>
#include <CCMath.h>

// Qt
#include <QCoreApplication>
#include <QElapsedTimer>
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

	//! The thread rule and the exception catch of each entry into the engine (the guard, the slots and close)
	/** \return false when the calling thread is not the GUI thread (call does not run), or when call threw
	**/
	template <class Call>
	bool RunShielded(Call&& call)
	{
		// the thread test comes first: the registry, the depth counter and the views are GUI-thread state
		if (!OnGuiThread())
		{
			return false;
		}
		try
		{
			call();
			return true;
		}
		catch (...)
		{
			return false;
		}
	}

	using ccFinite::IsFinite;

	//! The rule of ccGLWindowInterface::setFov (ccGLWindowInterface.cpp:3223): a frame never plans a value it refuses
	bool SetFovAccepts(float fov_deg)
	{
		return std::isfinite(fov_deg) && !CCCoreLib::LessThanEpsilon(fov_deg) && !(fov_deg > 180.0f);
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

		//! Refuses an angle outside [float epsilon, pi) (setFov refuses a value below the float epsilon)
		[[nodiscard]] bool setFov(double verticalFov_rad)
		{
			if (!std::isfinite(verticalFov_rad) || verticalFov_rad < CCCoreLib::ZERO_TOLERANCE_F || verticalFov_rad >= M_PI)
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

	//! The read-only view of one call: accessor code gets only this, so no view setter is reachable from it
	class ViewReader
	{
	  public:
		explicit ViewReader(cc3DMouseView& view)
		    : m_view(&view)
		{
		}

		bool usable() const
		{
			return m_view->usable();
		}
		const ccViewportParameters& viewportParameters() const
		{
			return m_view->viewportParameters();
		}
		bool viewVolume(ccViewVolume& volume) const
		{
			return m_view->viewVolume(volume);
		}
		double heightOverWidth() const
		{
			return m_view->heightOverWidth();
		}
		double scaleX() const
		{
			return m_view->scaleX();
		}
		double scaleY() const
		{
			return m_view->scaleY();
		}
		bool bubbleViewMode() const
		{
			return m_view->bubbleViewMode();
		}
		bool rotationAxisLocked() const
		{
			return m_view->rotationAxisLocked();
		}
		CCVector3d lockedRotationAxis() const
		{
			return m_view->lockedRotationAxis();
		}
		ccBBox visibleObjectsBox() const
		{
			return m_view->visibleObjectsBox();
		}
		//! A depth read of the last painted frame (it changes no camera)
		bool hitTest(const CCVector3d& origin, const CCVector3d& direction, double aperture, const ccBBox* selectionBox, CCVector3d& hit) const
		{
			return m_view->hitTest(origin, direction, aperture, selectionBox, hit);
		}
		//! A cursor read (it changes no camera)
		bool cursorOnNearPlane(CCVector3d& P) const
		{
			return m_view->cursorOnNearPlane(P);
		}

	  private:
		cc3DMouseView* m_view; // not null
	};

	//! The view state that a commit reads one time
	struct ViewState
	{
		explicit ViewState(const ViewReader& view)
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

	//! The view writes of one frame. Make and ForPivot are its only constructors; only CameraWriter applies it.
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
				const auto fov_deg = static_cast<float>(ccViewVolume::FovDegFromVertical(*record.fov_rad(), state.heightOverWidth, state.scaleY));
				if (!SetFovAccepts(fov_deg))
				{
					return std::nullopt; // setFov would refuse it: the frame would apply without its fov
				}
				plan.m_fov_deg  = fov_deg;
				fovForFocal_deg = fov_deg;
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

		//! The pivot write of the motion start and the motion end: the pivot and the camera center; the eye stays
		/** The same planning as a frame with a pivot only (ccCameraPose::CameraCenterForPivot), with no motion frame mark.
		**/
		static std::optional<FramePlan> ForPivot(const ViewState& state, const CCVector3d& pivot)
		{
			FrameRecord record;
			if (!record.setPivot(pivot))
			{
				return std::nullopt;
			}
			std::optional<FramePlan> plan = Make(state, record);
			if (plan)
			{
				plan->m_markFrame = false;
			}
			return plan;
		}

	  private:
		friend class CameraWriter;

		FramePlan() = default;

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
			if (m_markFrame)
			{
				view.markMotionFrame();
			}
		}

		bool                                     m_markFrame = true;
		std::optional<CCVector3d>                m_pivot;
		std::optional<std::pair<double, double>> m_lockedAngles;
		std::optional<ccGLMatrixd>               m_baseViewMat;
		std::optional<CCVector3d>                m_cameraCenter;
		std::optional<double>                    m_focal;
		std::optional<float>                     m_fov_deg;
	};

	//! One view for one call: readable through reader(), writable only through CameraWriter
	/** Only ViewSource makes one. The engine keeps none: it keeps view IDs.
	**/
	class TargetView
	{
	  public:
		int id() const
		{
			return m_id;
		}
		const ViewReader& reader() const
		{
			return m_reader;
		}

	  private:
		friend class ViewSource;
		friend class CameraWriter;

		explicit TargetView(ccNavSessionCore::ViewHandle view)
		    : m_view(std::move(view))
		    , m_reader(*m_view)
		    , m_id(m_view->uniqueID())
		{
		}

		cc3DMouseView& writable()
		{
			return *m_view;
		}

		ccNavSessionCore::ViewHandle m_view; // not null
		ViewReader                   m_reader;
		int                          m_id;
	};

	//! The view sources of the config, as TargetView objects only: the engine never holds a writable view
	class ViewSource
	{
	  public:
		ViewSource(std::function<ccNavSessionCore::ViewHandle()> activeView, std::function<ccNavSessionCore::ViewHandle(int)> viewFinder)
		    : m_activeView(std::move(activeView))
		    , m_viewFinder(std::move(viewFinder))
		{
		}

		std::optional<TargetView> active() const
		{
			return Wrap(m_activeView ? m_activeView() : ccNavSessionCore::ViewHandle{});
		}

		//! The view finder: the view of an ID, or nothing (a closed view)
		std::optional<TargetView> find(int viewID) const
		{
			return Wrap(m_viewFinder ? m_viewFinder(viewID) : ccNavSessionCore::ViewHandle{});
		}

	  private:
		static std::optional<TargetView> Wrap(ccNavSessionCore::ViewHandle view)
		{
			if (!view)
			{
				return std::nullopt;
			}
			return TargetView(std::move(view));
		}

		const std::function<ccNavSessionCore::ViewHandle()>    m_activeView;
		const std::function<ccNavSessionCore::ViewHandle(int)> m_viewFinder;
	};

	//! The only code that calls a view setter. Each write is an own write: its camera signals are not external.
	class CameraWriter
	{
	  public:
		explicit CameraWriter(bool& ownWriteFlag)
		    : m_ownWrite(ownWriteFlag)
		{
		}

		CameraWriter(const CameraWriter&)            = delete;
		CameraWriter& operator=(const CameraWriter&) = delete;

		void applyFrame(TargetView& view, const FramePlan& plan)
		{
			const OwnWriteScope scope(m_ownWrite);
			plan.apply(view.writable());
		}

		//! The one pivot write routine of the motion start and the motion end (the eye and the rotation stay)
		void writePivot(TargetView& view, const CCVector3d& pivot)
		{
			const std::optional<FramePlan> plan = FramePlan::ForPivot(ViewState(view.reader()), pivot);
			if (plan)
			{
				applyFrame(view, *plan);
			}
		}

		//! The start helper (spec, "Redraw and LOD")
		void beginMotion(TargetView& view)
		{
			const OwnWriteScope scope(m_ownWrite);
			view.writable().beginMotion();
		}

		//! The release helper (spec, "Redraw and LOD")
		void endMotion(TargetView& view)
		{
			const OwnWriteScope scope(m_ownWrite);
			view.writable().endMotion();
		}

		//! showPivotSymbol, then a redraw (spec, "Pivot")
		void showPivotSymbol(TargetView& view, bool state)
		{
			const OwnWriteScope scope(m_ownWrite);
			view.writable().showPivotSymbol(state);
			view.writable().redraw();
		}

	  private:
		//! Marks the time of the session's own view writes (it restores the mark it found: writes can nest)
		class OwnWriteScope
		{
		  public:
			explicit OwnWriteScope(bool& flag)
			    : m_flag(flag)
			    , m_before(flag)
			{
				m_flag = true;
			}
			~OwnWriteScope()
			{
				m_flag = m_before;
			}
			OwnWriteScope(const OwnWriteScope&)            = delete;
			OwnWriteScope& operator=(const OwnWriteScope&) = delete;

		  private:
			bool&      m_flag;
			const bool m_before;
		};

		bool& m_ownWrite;
	};

	//! The ray of the next hit.lookat read: each mutator refuses a value that is not valid
	class HitQuery
	{
	  public:
		//! Refuses a point that is not finite
		[[nodiscard]] bool setOrigin(const CCVector3d& origin)
		{
			if (!IsFinite(origin))
			{
				return false;
			}
			m_origin = origin;
			return true;
		}
		//! Refuses a vector that is not finite, and a null vector
		[[nodiscard]] bool setDirection(const CCVector3d& direction)
		{
			if (!IsFinite(direction) || !(direction.norm2d() > 0.0))
			{
				return false;
			}
			m_direction = direction;
			return true;
		}
		//! Refuses a value that is not finite, and a negative value
		[[nodiscard]] bool setAperture(double aperture)
		{
			if (!std::isfinite(aperture) || aperture < 0.0)
			{
				return false;
			}
			m_aperture = aperture;
			return true;
		}
		void setSelectionOnly(bool selectionOnly)
		{
			m_selectionOnly = selectionOnly;
		}

		const std::optional<CCVector3d>& origin() const
		{
			return m_origin;
		}
		const std::optional<CCVector3d>& direction() const
		{
			return m_direction;
		}
		const std::optional<double>& aperture() const
		{
			return m_aperture;
		}
		bool selectionOnly() const
		{
			return m_selectionOnly;
		}

	  private:
		std::optional<CCVector3d> m_origin;
		std::optional<CCVector3d> m_direction;
		std::optional<double>     m_aperture;
		bool                      m_selectionOnly = false;
	};

	ccNav::Box ToBox(const ccBBox& box)
	{
		const CCVector3& bbMin = box.minCorner();
		const CCVector3& bbMax = box.maxCorner();
		return ccNav::Box{CCVector3d(bbMin.x, bbMin.y, bbMin.z), CCVector3d(bbMax.x, bbMax.y, bbMax.z)};
	}

	//! The value of a variant alternative, or nullptr
	template <class T>
	const T* As(const Value& value)
	{
		return std::get_if<T>(&value);
	}

	//! A stored value, or no data
	template <class Wrapped, class T>
	Result GetStored(const std::optional<T>& stored, Value& value)
	{
		if (!stored)
		{
			return Result::NoDataAvailable;
		}
		value = Wrapped{*stored};
		return Result::Ok;
	}
} // namespace

//! The one write that the session sends to the navlib: motion = false. The engine can only post it; the session takes and clears.
/** It holds a flag, not a value: no other property and no other value can wait (owner ruling "Driver picks":
    the session never writes pivot.position or pivot.user). Two posts before a send give one write.
**/
class ccNavSessionCore::MotionFalsePost
{
  public:
	explicit MotionFalsePost(std::function<void()> onPost)
	    : m_onPost(std::move(onPost))
	{
	}

	void post()
	{
		m_waiting = true;
		m_onPost();
	}

  private:
	friend class ccNavSessionCore;

	//! \return true when a motion = false write waits (and no more after it)
	bool take()
	{
		return std::exchange(m_waiting, false);
	}
	void clear()
	{
		m_waiting = false;
	}

	const std::function<void()> m_onPost;
	bool                        m_waiting = false;
};

//! The accessor code. It holds no port and no view pointer.
/** withTarget is the only way for an accessor to get a view, and it gives a ViewReader only:
    a camera accessor with no valid target cannot reach a view, and no accessor can call a view setter.
    CameraWriter is the only code that calls a view setter: the commit, the motion start, the motion end
    and pivot.visible in a motion use it.
**/
class ccNavSessionCore::Engine
{
  public:
	Engine(const Config& config, MotionFalsePost& motionFalse)
	    : m_views(config.activeView, config.viewFinder)
	    , m_applicationActive(config.applicationActive)
	    , m_modalWidgetActive(config.modalWidgetActive)
	    , m_selectionBox(config.selectionBox)
	    , m_clock_ms(config.clock_ms ? config.clock_ms : MonotonicClock_ms)
	    , m_motionIdleLimit_ms(config.motionIdleLimit_ms)
	    , m_motionFalse(motionFalse)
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
			return withTarget([&](const TargetView& view)
			                  { return getAffine(view, value); });
		case Property::ViewExtents:
			return withTarget([&](const TargetView& view)
			                  { return getExtents(view.reader(), value); });
		case Property::ViewFov:
			return withTarget([&](const TargetView& view)
			                  { return getFov(view.reader(), value); });
		case Property::ViewFrustum:
			return withTarget([&](const TargetView& view)
			                  { return getFrustum(view.reader(), value); });
		case Property::ViewPerspective:
			return withTarget([&](const TargetView& view)
			                  {
				                  value = view.reader().viewportParameters().perspectiveView;
				                  return Result::Ok; });
		case Property::ViewRotatable:
			return withTarget([&](const TargetView&)
			                  {
				                  value = true;
				                  return Result::Ok; });
		case Property::ViewFocusDistance:
			return withTarget([&](const TargetView& view)
			                  { return getFocusDistance(view.reader(), value); });
		case Property::PivotPosition:
			// the kept driver pivot (a pending one included), or the view's pivot when none is kept
			return withTarget([&](const TargetView& view)
			                  {
				                  const std::optional<CCVector3d> kept = keptPivotOf(view.id());
				                  value                                = ccNav::Point{kept ? *kept : view.reader().viewportParameters().getPivotPoint()};
				                  return Result::Ok; });
		case Property::PivotVisible: // the kept flag: no view
			value = m_pivotVisible;
			return Result::Ok;
		case Property::ModelExtents:
			return withTarget([&](const TargetView& view)
			                  { return getModelExtents(view.reader(), value); });
		case Property::SelectionExtents:
			return withTarget([&](const TargetView& view)
			                  {
				                  const ccBBox box = selectionBox(view.id());
				                  if (!box.isValid())
				                  {
					                  return Result::NoDataAvailable;
				                  }
				                  value = ToBox(box);
				                  return Result::Ok; });
		case Property::SelectionEmpty:
			return withTarget([&](const TargetView& view)
			                  {
				                  value = !selectionBox(view.id()).isValid();
				                  return Result::Ok; });
		case Property::HitLookFrom: // the stored ray: no view
			return GetStored<ccNav::Point>(m_hit.origin(), value);
		case Property::HitDirection:
			return GetStored<ccNav::Vector>(m_hit.direction(), value);
		case Property::HitAperture:
			return GetStored<double>(m_hit.aperture(), value);
		case Property::HitSelectionOnly:
			value = m_hit.selectionOnly();
			return Result::Ok;
		case Property::HitLookAt:
			return withTarget([&](const TargetView& view)
			                  { return getHitLookAt(view, value); });
		case Property::PointerPosition:
			return withTarget([&](const TargetView& view)
			                  {
				                  CCVector3d P;
				                  if (!view.reader().cursorOnNearPlane(P) || !IsFinite(P))
				                  {
					                  return Result::NoDataAvailable; // a cursor outside the view
				                  }
				                  value = ccNav::Point{P};
				                  return Result::Ok; });
		}
		return Result::InvalidOperation;
	}

	Result set(Property property, const Value& value)
	{
		switch (property)
		{
		case Property::Motion: // no target test (spec, "Motion state")
			if (const bool* motion = As<bool>(value))
			{
				setMotion(*motion);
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
			return withTarget([&](const TargetView&)
			                  {
				                  const ccGLMatrixd* affine = As<ccGLMatrixd>(value);
				                  return (affine && m_record.setAffine(*affine)) ? afterMutation() : Result::InvalidArgument; });
		case Property::ViewExtents:
			return withTarget([&](const TargetView&)
			                  {
				                  const ccNav::Box* extents = As<ccNav::Box>(value);
				                  return (extents && m_record.setExtents(*extents)) ? afterMutation() : Result::InvalidArgument; });
		case Property::ViewFov:
			return withTarget([&](const TargetView&)
			                  {
				                  const double* fov = As<double>(value);
				                  return (fov && m_record.setFov(*fov)) ? afterMutation() : Result::InvalidArgument; });
		case Property::PivotPosition:
			return withTarget([&](const TargetView& view)
			                  {
				                  const ccNav::Point* pivot = As<ccNav::Point>(value);
				                  return pivot ? setPivot(view, pivot->p) : Result::InvalidArgument; });
		case Property::PivotVisible: // no target test: it acts only on the view of the motion record
			if (const bool* visible = As<bool>(value))
			{
				setPivotVisible(*visible);
				return Result::Ok;
			}
			return Result::InvalidArgument;
		case Property::HitLookFrom: // the hit ray is stored only: no target test
		{
			const ccNav::Point* origin = As<ccNav::Point>(value);
			return (origin && m_hit.setOrigin(origin->p)) ? Result::Ok : Result::InvalidArgument;
		}
		case Property::HitDirection:
		{
			const ccNav::Vector* direction = As<ccNav::Vector>(value);
			return (direction && m_hit.setDirection(direction->v)) ? Result::Ok : Result::InvalidArgument;
		}
		case Property::HitAperture:
		{
			const double* aperture = As<double>(value);
			return (aperture && m_hit.setAperture(*aperture)) ? Result::Ok : Result::InvalidArgument;
		}
		case Property::HitSelectionOnly:
			if (const bool* selectionOnly = As<bool>(value))
			{
				m_hit.setSelectionOnly(*selectionOnly);
				return Result::Ok;
			}
			return Result::InvalidArgument;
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
		if (m_motionRecord.viewID() == viewID)
		{
			endMotion(EndCause::Forced);
		}
		if (m_targetID == viewID)
		{
			changeTarget(std::nullopt);
		}
	}

	//! One resolver run; then a held motion with no driver frame for the idle limit ends (controller ruling, Task 8 review)
	void checkTarget()
	{
		resolve();
		if (m_motionRecord.viewID() && m_clock_ms() - m_lastMotionFrame_ms >= m_motionIdleLimit_ms)
		{
			endMotion(EndCause::Forced);
		}
	}

	//! A session close or a failed create: a motion end that the driver did not ask for
	void endMotionForClose()
	{
		endMotion(EndCause::Forced);
	}

	//! The state of a new session (open, failed create, close); the motion record is ended before (endMotionForClose)
	void reset()
	{
		m_record      = {};
		m_hit         = {};
		m_transaction = 0;
		m_motion      = false;
		m_keptPivot.reset();
		m_pivotVisible = false;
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

	enum class EndCause
	{
		Driver, // motion = false from the driver
		Forced  // any other cause: one queued motion = false write tells the driver
	};

	//! The motion record: nothing, or one view ID with the saved pivot of that view (spec, "Motion state")
	/** start and end are its only mutators. The engine calls each from one function (startMotion, endMotion).
	**/
	class MotionRecord
	{
	  public:
		std::optional<int> viewID() const
		{
			return m_entry ? std::optional<int>(m_entry->viewID) : std::nullopt;
		}

		//! The record takes the view ID and its pivot; the start helper runs; the kept driver pivot, then the kept symbol flag go to the view
		void start(TargetView& view, CameraWriter& writer, const std::optional<CCVector3d>& keptPivot, bool keptVisible)
		{
			m_entry = Entry{view.id(), view.reader().viewportParameters().getPivotPoint()};
			writer.beginMotion(view);
			if (keptPivot)
			{
				writer.writePivot(view, *keptPivot);
			}
			if (keptVisible)
			{
				writer.showPivotSymbol(view, true);
			}
		}

		//! On the view of the record, through the view finder: the saved pivot goes back, then the release helper runs
		/** The record is empty after it on each path (a closed view and an exception included).
		    \return true when the record held a view
		**/
		[[nodiscard]] bool end(const ViewSource& views, CameraWriter& writer)
		{
			const std::optional<Entry> entry = std::exchange(m_entry, std::nullopt);
			if (!entry)
			{
				return false;
			}
			if (std::optional<TargetView> view = views.find(entry->viewID))
			{
				// the release helper runs on every path out of this block, a throw of the pivot write included
				const ReleaseScope release(*view, writer);
				try
				{
					writer.writePivot(*view, entry->savedPivot);
				}
				catch (...)
				{
					// the end goes on: the release helper, then the caller's motion = false write
				}
			}
			return true;
		}

	  private:
		struct Entry
		{
			int        viewID;
			CCVector3d savedPivot;
		};

		//! Runs the release helper at scope exit; a throw of the helper itself is caught (a destructor throws nothing)
		class ReleaseScope
		{
		  public:
			ReleaseScope(TargetView& view, CameraWriter& writer)
			    : m_view(view)
			    , m_writer(writer)
			{
			}
			~ReleaseScope()
			{
				try
				{
					m_writer.endMotion(m_view);
				}
				catch (...)
				{
				}
			}
			ReleaseScope(const ReleaseScope&)            = delete;
			ReleaseScope& operator=(const ReleaseScope&) = delete;

		  private:
			TargetView&   m_view;
			CameraWriter& m_writer;
		};

		std::optional<Entry> m_entry;
	};

	//! The kept driver pivot and the view it was set for (spec, "Pivot")
	struct KeptPivot
	{
		int        viewID;
		CCVector3d point;
	};

	//! The target when it is valid: active application, no modal widget, a view, and the view usable
	std::optional<TargetView> validTarget() const
	{
		if (m_applicationActive && !m_applicationActive())
		{
			return std::nullopt;
		}
		if (m_modalWidgetActive && m_modalWidgetActive())
		{
			return std::nullopt;
		}
		std::optional<TargetView> view = m_views.active();
		if (!view || !view->reader().usable())
		{
			return std::nullopt;
		}
		return view;
	}

	//! The one resolver: a new target ID (no valid target included) is a target change
	std::optional<TargetView> resolve()
	{
		std::optional<TargetView> view     = validTarget();
		const std::optional<int>  targetID = view ? std::optional<int>(view->id()) : std::nullopt;
		if (targetID != m_targetID)
		{
			changeTarget(targetID);
		}
		return view;
	}

	//! A target change: a camera epoch change, a motion end for the old view,
	//! then no kept driver pivot when the target is a different view ("no valid target" keeps it: a dialog, an application switch)
	void changeTarget(std::optional<int> targetID)
	{
		m_targetID = targetID;
		++m_epoch;
		if (m_motionRecord.viewID() && m_motionRecord.viewID() != targetID)
		{
			endMotion(EndCause::Forced);
		}
		if (targetID && m_keptPivot && m_keptPivot->viewID != *targetID)
		{
			m_keptPivot.reset();
		}
	}

	//! The kept driver pivot of a view, or nothing
	std::optional<CCVector3d> keptPivotOf(int viewID) const
	{
		return (m_keptPivot && m_keptPivot->viewID == viewID) ? std::optional<CCVector3d>(m_keptPivot->point) : std::nullopt;
	}

	//! The only caller of MotionRecord::start
	void startMotion(TargetView& view)
	{
		m_lastMotionFrame_ms = m_clock_ms();
		m_motionRecord.start(view, m_writer, keptPivotOf(view.id()), m_pivotVisible);
	}

	//! The only caller of MotionRecord::end. An end that the driver did not ask for posts one motion = false write.
	void endMotion(EndCause cause)
	{
		if (m_motionRecord.end(m_views, m_writer) && cause == EndCause::Forced)
		{
			m_motion = false;
			m_motionFalse.post();
		}
	}

	void setMotion(bool motion)
	{
		m_motion = motion;
		if (!motion)
		{
			endMotion(EndCause::Driver);
			return;
		}
		// the resolver ends a motion of another view first; with no valid target the record stays empty
		std::optional<TargetView> view = resolve();
		if (view && !m_motionRecord.viewID())
		{
			startMotion(*view);
		}
	}

	//! The session keeps the driver pivot; it goes to the view only in a motion of that view, through the commit
	Result setPivot(const TargetView& view, const CCVector3d& pivot)
	{
		if (!IsFinite(pivot))
		{
			return Result::InvalidArgument;
		}
		m_keptPivot = KeptPivot{view.id(), pivot};
		if (m_motionRecord.viewID() != view.id())
		{
			return Result::Ok; // outside a motion: the session only keeps the value
		}
		return m_record.setPivot(pivot) ? afterMutation() : Result::InvalidArgument;
	}

	//! The session keeps the flag; in a motion, the view of the record shows or hides the symbol
	void setPivotVisible(bool visible)
	{
		m_pivotVisible = visible;
		if (const std::optional<int> viewID = m_motionRecord.viewID())
		{
			if (std::optional<TargetView> view = m_views.find(*viewID))
			{
				m_writer.showPivotSymbol(*view, visible);
			}
		}
	}

	ccBBox selectionBox(int viewID) const
	{
		return m_selectionBox ? m_selectionBox(viewID) : ccBBox();
	}

	template <class Work>
	Result withTarget(Work&& work)
	{
		const std::optional<TargetView> view = resolve();
		if (!view)
		{
			return Result::InvalidOperation;
		}
		return work(*view); // a const TargetView: its reader only
	}

	Result getAffine(const TargetView& target, Value& value)
	{
		if (m_record.affine())
		{
			value = *m_record.affine();
			return Result::Ok;
		}
		const ViewReader&           view          = target.reader();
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
		m_readStamp = Stamp{m_epoch, target.id()};
		return Result::Ok;
	}

	Result getExtents(const ViewReader& view, Value& value)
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

	Result getFov(const ViewReader& view, Value& value)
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

	Result getFrustum(const ViewReader& view, Value& value)
	{
		ccViewVolume volume;
		if (!view.viewVolume(volume) || !volume.perspective)
		{
			return Result::NoDataAvailable;
		}
		value = ccNav::Frustum{volume.left, volume.right, volume.bottom, volume.top, volume.zNear, volume.zFar};
		return Result::Ok;
	}

	Result getFocusDistance(const ViewReader& view, Value& value)
	{
		const ccViewportParameters& params = view.viewportParameters();
		if (!params.objectCenteredView)
		{
			return Result::NoDataAvailable;
		}
		value = std::abs(params.getFocalDistance());
		return Result::Ok;
	}

	//! The visible box; an empty scene (ccCameraPose::IsEmptyScene) has no data (Review Focus 5)
	Result getModelExtents(const ViewReader& view, Value& value)
	{
		const ccBBox box = view.visibleObjectsBox();
		if (ccCameraPose::IsEmptyScene(box))
		{
			return Result::NoDataAvailable;
		}
		value = ToBox(box);
		return Result::Ok;
	}

	//! The world point of the stored ray in the last painted frame of the target, or no data
	Result getHitLookAt(const TargetView& target, Value& value)
	{
		if (!m_hit.origin() || !m_hit.direction() || !m_hit.aperture())
		{
			return Result::NoDataAvailable;
		}
		const ViewReader& view = target.reader();
		if (ccCameraPose::IsEmptyScene(view.visibleObjectsBox()))
		{
			return Result::NoDataAvailable; // Review Focus 5: an empty scene has no hit
		}
		ccBBox        selection;
		const ccBBox* selectionOnly = nullptr;
		if (m_hit.selectionOnly())
		{
			selection = selectionBox(target.id());
			if (!selection.isValid())
			{
				return Result::NoDataAvailable; // no point lies inside an empty selection
			}
			selectionOnly = &selection;
		}
		CCVector3d hit;
		if (!view.hitTest(*m_hit.origin(), *m_hit.direction(), *m_hit.aperture(), selectionOnly, hit) || !IsFinite(hit))
		{
			return Result::NoDataAvailable;
		}
		value = ccNav::Point{hit};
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

	//! The only code that applies a frame to a view. It clears the record on each path.
	/** A frame applies only when the read stamp equals the current epoch and target ID.
	    Otherwise it is dropped, and one queued motion = false write makes the navlib read the camera again.
	    A frame to a target that the motion record does not name runs the start function first.
	    \return NoDataAvailable when the plan refuses the frame (the view keeps its camera, no motion starts), else Ok
	**/
	Result commit()
	{
		const FrameRecord frame = std::exchange(m_record, {});
		if (frame.empty())
		{
			return Result::Ok;
		}

		std::optional<TargetView> view = resolve();
		if (!view || !m_readStamp || m_readStamp->epoch != m_epoch || m_readStamp->targetID != view->id())
		{
			// the motion = false write of a dropped frame also ends a held motion (controller ruling, Task 8 review);
			// the end posts the same one write, so the driver gets one motion = false
			endMotion(EndCause::Forced);
			m_motion = false;
			m_motionFalse.post();
			return Result::Ok;
		}

		// a frame that passes the stamp test shows that the driver calls, even when its plan is refused
		m_lastMotionFrame_ms = m_clock_ms();

		std::optional<FramePlan> plan = FramePlan::Make(ViewState(view->reader()), frame);
		if (!plan)
		{
			return Result::NoDataAvailable;
		}
		if (m_motionRecord.viewID() != view->id())
		{
			startMotion(*view);
			// the start keeps the eye and the rotation, but it can change the pivot: plan from the state it left
			plan = FramePlan::Make(ViewState(view->reader()), frame);
			if (!plan)
			{
				return Result::NoDataAvailable;
			}
		}

		m_writer.applyFrame(*view, *plan);
		return Result::Ok;
	}

	static qint64 MonotonicClock_ms()
	{
		static const QElapsedTimer s_timer = []()
		{
			QElapsedTimer timer;
			timer.start();
			return timer;
		}();
		return s_timer.elapsed();
	}

	const ViewSource                 m_views;
	const std::function<bool()>      m_applicationActive;
	const std::function<bool()>      m_modalWidgetActive;
	const std::function<ccBBox(int)> m_selectionBox;
	const std::function<qint64()>    m_clock_ms;
	const qint64                     m_motionIdleLimit_ms;
	MotionFalsePost&                 m_motionFalse;

	bool         m_ownWrite = false;
	CameraWriter m_writer{m_ownWrite};
	MotionRecord m_motionRecord;

	FrameRecord               m_record;
	HitQuery                  m_hit;
	long                      m_transaction  = 0;
	bool                      m_motion       = false; // the last motion value of the driver (false after a forced end)
	std::optional<KeptPivot>  m_keptPivot;            // the driver pivot (spec, "Pivot")
	bool                      m_pivotVisible = false; // the kept pivot.visible flag
	qint64                    m_lastMotionFrame_ms = 0; // the motion start or the last frame that passed the stamp test
	quint64                   m_epoch        = 0;
	std::optional<int>        m_targetID;
	std::optional<Stamp>      m_readStamp;
};

ccNavSessionCore::ccNavSessionCore(const Config& config, QObject* parent)
    : QObject(parent)
    , m_port(config.port)
    , m_applicationName(config.applicationName)
    , m_motionFalse(std::make_unique<MotionFalsePost>([this]()
                                                      { postSendWrites(); }))
    , m_engine(std::make_unique<Engine>(config, *m_motionFalse))
{
}

ccNavSessionCore::~ccNavSessionCore()
{
	// a QObject is destroyed on its own thread (the GUI thread): the close runs here, with its motion end
	closeNow();
}

long ccNavSessionCore::open()
{
	// a session open runs only at callback depth 0 (spec, "Threading and the callback guard")
	if (!OnGuiThread() || m_port == nullptr || s_callbackDepth > 0)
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
		endLife();
	}
	return result;
}

void ccNavSessionCore::close()
{
	if (!OnGuiThread())
	{
		// the close touches GUI-thread state (registry, views): it runs there, queued (it cannot refuse)
		QMetaObject::invokeMethod(this, [this]()
		                          { closeNow(); }, Qt::QueuedConnection);
		return;
	}
	closeNow();
}

void ccNavSessionCore::closeNow()
{
	const bool wasOpen = isOpen();
	endLife();
	if (wasOpen)
	{
		m_port->close();
	}
}

void ccNavSessionCore::endLife()
{
	// the motion end runs first, one time (spec, "Redraw and LOD")
	RunShielded([this]()
	            { m_engine->endMotionForClose(); });
	Unregister(m_cookie);
	m_motionFalse->clear(); // the write of a dead session is dropped (the motion end's write included)
	m_engine->reset();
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
	Result result = Result::Failed; // stays Failed off the GUI thread, for a dead cookie, and for an exception
	RunShielded([&]()
	            {
		            DepthScope depth;
		            if (ccNavSessionCore* session = Live(cookie))
		            {
			            result = call(*session->m_engine);
		            } });
	return result;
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
	RunShielded([&]()
	            { m_engine->onExternalCameraChange(viewID); });
}

void ccNavSessionCore::onViewAboutToClose(int viewID)
{
	RunShielded([&]()
	            { m_engine->onViewAboutToClose(viewID); });
}

void ccNavSessionCore::checkTarget()
{
	RunShielded([&]()
	            { m_engine->checkTarget(); });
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
		// reached by a send that was posted before a close (test closeDropsQueuedWrites, row "close"):
		// endLife already cleared the post, so this clear drops nothing today; it is a second drop for a post while not live
		m_motionFalse->clear();
		return;
	}
	if (m_motionFalse->take())
	{
		m_port->write(Property::Motion, false); // the only port write of the session core
	}
}
