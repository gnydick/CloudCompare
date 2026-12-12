// ##########################################################################
// #                                                                        #
// #                            CLOUDCOMPARE                                #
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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

#include "ccLODFrameRateTest.h"

// Qt
#include <QElapsedTimer>

// System
#include <cmath>

namespace
{
	//! A duration in ns, written in ms with 3 decimals
	QString Ms(std::int64_t ns)
	{
		return QString::number(ns / 1.0e6, 'f', 3);
	}

	//! Whether two values are the same; two 'not a number' are the same (a clipping depth that is not set)
	bool SameValue(double a, double b)
	{
		return a == b || (std::isnan(a) && std::isnan(b));
	}

	bool SameMatrix(const ccGLMatrixd& a, const ccGLMatrixd& b)
	{
		for (int i = 0; i < 16; ++i)
		{
			if (!SameValue(a.data()[i], b.data()[i]))
			{
				return false;
			}
		}
		return true;
	}

	bool SamePoint(const CCVector3d& a, const CCVector3d& b)
	{
		return SameValue(a.x, b.x) && SameValue(a.y, b.y) && SameValue(a.z, b.z);
	}

	//! The clock of the system
	ccLODFrameRateTest::Clock SystemClock()
	{
		QElapsedTimer timer;
		timer.start();
		return [timer]()
		{ return static_cast<std::int64_t>(timer.nsecsElapsed()); };
	}
} // namespace

ccLODFrameRateTestScene::ccLODFrameRateTestScene()
{
}

std::variant<ccLODFrameRateTestScene, QString> ccLODFrameRateTestScene::Check(const ccLODFrameRateTestSceneFacts& facts)
{
	if (facts.frameRateTestInProgress)
	{
		return QString("a frame-rate test is in progress");
	}
	if (!facts.decimateCloudOnMove)
	{
		return QString("\"decimate clouds on move\" is off (Display settings)");
	}
	if (!facts.viewDrawsLOD)
	{
		return QString("this view draws no LOD (it needs a frame buffer object, and no stereo mode)");
	}

	// the clouds that draw LOD: above the minimum, with the box "Use LOD Rendering" on
	unsigned lodClouds = 0;
	for (const ccLODFrameRateTestSceneFacts::Cloud& cloud : facts.cloudsAboveLODMinimum)
	{
		if (!cloud.useLODRendering)
		{
			continue;
		}
		++lodClouds;
		switch (cloud.lod)
		{
		case ccLODFrameRateTestSceneFacts::LOD::Ready:
			break;
		case ccLODFrameRateTestSceneFacts::LOD::NotReady:
			return QString("cloud '%1' has no ready LOD structure (wait for the console line \"[LoD] Acceleration structure ready\")").arg(cloud.name);
		case ccLODFrameRateTestSceneFacts::LOD::Broken:
			return QString("the LOD structure of cloud '%1' is broken (its build failed); turn off \"Use LOD Rendering\" for this cloud to test the others").arg(cloud.name);
		}
	}
	// no cloud draws LOD: the result would not be an LOD result
	if (facts.cloudsAboveLODMinimum.empty())
	{
		return QString("no displayed cloud has more points than the LOD minimum");
	}
	if (lodClouds == 0)
	{
		return QString("no displayed cloud above the LOD minimum has \"Use LOD Rendering\" on");
	}

	return ccLODFrameRateTestScene();
}

ccLODFrameRateTestResult::Outcome ccLODFrameRateTestResult::outcome() const
{
	switch (end)
	{
	case End::FullPicture:
		return Outcome::FullPicture;
	case End::StillTimeLimit:
	case End::MovingTimeLimit:
		return Outcome::Incomplete;
	case End::UserInput:
	case End::ViewChange:
	case End::SceneChange:
	case End::ViewHidden:
		return Outcome::Cancelled;
	}
	return Outcome::Cancelled;
}

QString ccLODFrameRateTestResult::toLogLine() const
{
	const QString movingPart = QString("moving median %1 p90 %2 frames %3").arg(Ms(moving.median()), Ms(moving.p90())).arg(moving.count());
	const QString passes     = QString("%1, %2 passes").arg(Ms(stillNs)).arg(stillPasses);
	const QString cancelled  = "LOD test: cancelled (%1); " + movingPart + (reachedStill ? "; still: cancelled after " + passes : QString());
	switch (end)
	{
	case End::FullPicture:
		return "LOD test: " + movingPart + "; still: full picture in " + passes;
	case End::StillTimeLimit:
		return "LOD test: " + movingPart + "; still: incomplete after " + passes;
	case End::MovingTimeLimit:
		return "LOD test: incomplete (the view painted no frame to end the moving phase); " + movingPart;
	case End::UserInput:
		return cancelled.arg("user input");
	case End::ViewChange:
		return cancelled.arg("view change from outside the 3D view");
	case End::SceneChange:
		return cancelled.arg("scene change from outside the 3D view");
	case End::ViewHidden:
		return cancelled.arg("the view is not visible");
	}
	return {};
}

ccLODFrameRateTest::ccLODFrameRateTest(ccLODFrameRateTestScene&&, std::int64_t movingMs, std::int64_t stillTimeoutMs, const ccViewportParameters& view, const ccStateSnapshot& scene, bool mouseMoved, Clock clock)
    : m_movingMs(movingMs)
    , m_stillTimeoutMs(stillTimeoutMs)
    , m_startViewMat(view.viewMat)
    , m_view(view)
    , m_scene(scene)
    , m_mouseMoved(mouseMoved)
    , m_clock(clock ? std::move(clock) : SystemClock())
    , m_startNs(m_clock())
{
}

std::int64_t ccLODFrameRateTest::nowNs() const
{
	return m_clock() - m_startNs;
}

bool ccLODFrameRateTest::stillTimeLimitCame() const
{
	return m_phase == Phase::Still && nowNs() - m_stillStartNs >= m_stillTimeoutMs * 1000000;
}

bool ccLODFrameRateTest::viewIsAsLeft(const ccViewportParameters& view) const
{
	// not zNear and zFar: each paint computes them
	return SameMatrix(view.viewMat, m_view.viewMat)
	       && SameValue(view.defaultPointSize, m_view.defaultPointSize)
	       && SameValue(view.defaultLineWidth, m_view.defaultLineWidth)
	       && view.perspectiveView == m_view.perspectiveView
	       && view.objectCenteredView == m_view.objectCenteredView
	       && SameValue(view.zNearCoef, m_view.zNearCoef)
	       && SameValue(view.nearClippingDepth, m_view.nearClippingDepth)
	       && SameValue(view.farClippingDepth, m_view.farClippingDepth)
	       && SameValue(view.fov_deg, m_view.fov_deg)
	       && SameValue(view.cameraAspectRatio, m_view.cameraAspectRatio)
	       && SameValue(view.getFocalDistance(), m_view.getFocalDistance())
	       && SamePoint(view.getPivotPoint(), m_view.getPivotPoint())
	       && SamePoint(view.getCameraCenter(), m_view.getCameraCenter());
}

std::optional<ccGLMatrixd> ccLODFrameRateTest::viewMatToRestore(const ccViewportParameters& view) const
{
	if (!SameMatrix(view.viewMat, m_view.viewMat))
	{
		return std::nullopt;
	}
	return m_startViewMat;
}

ccLODFrameRateTest::Step ccLODFrameRateTest::changeFromOutside(const ccViewportParameters& view, const ccStateSnapshot& scene)
{
	if (!viewIsAsLeft(view))
	{
		m_endAsked = true;
		return Step::EndViewChange;
	}
	if (scene != m_scene)
	{
		m_endAsked = true;
		return Step::EndSceneChange;
	}
	return Step::Nothing;
}

ccLODFrameRateTest::Step ccLODFrameRateTest::onTimerTurn(bool viewShown, const ccViewportParameters& view, const ccStateSnapshot& scene)
{
	if (m_endAsked)
	{
		return Step::Nothing;
	}
	if (m_phase != Phase::Moving)
	{
		if (stillTimeLimitCame())
		{
			m_endAsked = true;
			return Step::EndOfTest;
		}
		// no frame: a redraw now would restart the LOD cycle at level 0
		return Step::Nothing;
	}
	if (!viewShown)
	{
		// a hidden view paints no frame: no paint ends the phase
		return Step::EndViewHidden;
	}
	if (const Step end = changeFromOutside(view, scene); end != Step::Nothing)
	{
		return end;
	}
	if (nowNs() >= MovingTimeLimitFactor * m_movingMs * 1000000)
	{
		// the view is shown and paints no frame
		return Step::EndOfTest;
	}
	return Step::RequestMovingFrame;
}

ccLODFrameRateTest::Step ccLODFrameRateTest::onPaint(const ccViewportParameters& view, const ccStateSnapshot& scene, bool lodPassPainted, bool fullPicture)
{
	if (m_endAsked || m_phase == Phase::Finished)
	{
		return Step::Nothing;
	}
	if (const Step end = changeFromOutside(view, scene); end != Step::Nothing)
	{
		// the paint of a view that changed is no measure of the test
		return end;
	}

	switch (m_phase)
	{
	case Phase::Moving:
	{
		const std::int64_t now = nowNs();
		m_movingFrameNs.push_back(now - m_lastFrameEndNs);
		m_lastFrameEndNs = now;
		if (now < m_movingMs * 1000000)
		{
			return Step::TurnView;
		}
		m_phase        = Phase::Still;
		m_stillStartNs = now;
		return Step::StartStill;
	}

	case Phase::Still:
		if (stillTimeLimitCame())
		{
			// the limit came first: this paint is no pass of the test, also when it reports the full picture
			m_endAsked = true;
			return Step::EndOfTest;
		}
		if (lodPassPainted)
		{
			++m_stillPasses;
			if (fullPicture)
			{
				m_phase      = Phase::Finished;
				m_stillEndNs = nowNs();
				return Step::EndOfTest;
			}
		}
		return Step::Nothing;

	case Phase::Finished:
		return Step::Nothing;
	}
	return Step::Nothing;
}

ccLODFrameRateTestResult ccLODFrameRateTest::stopped(Stop cause) const
{
	ccLODFrameRateTestResult r;
	switch (cause)
	{
	case Stop::TestEnd:
		switch (m_phase)
		{
		case Phase::Moving:
			r.end = ccLODFrameRateTestResult::End::MovingTimeLimit;
			break;
		case Phase::Still:
			r.end = ccLODFrameRateTestResult::End::StillTimeLimit;
			break;
		case Phase::Finished:
			r.end = ccLODFrameRateTestResult::End::FullPicture;
			break;
		}
		break;
	case Stop::UserInput:
		r.end = ccLODFrameRateTestResult::End::UserInput;
		break;
	case Stop::ViewChange:
		r.end = ccLODFrameRateTestResult::End::ViewChange;
		break;
	case Stop::SceneChange:
		r.end = ccLODFrameRateTestResult::End::SceneChange;
		break;
	case Stop::ViewHidden:
		r.end = ccLODFrameRateTestResult::End::ViewHidden;
		break;
	}
	r.reachedStill = (m_phase != Phase::Moving);
	r.moving       = ccDurationSummary::Of(m_movingFrameNs);
	if (r.reachedStill)
	{
		const std::int64_t endNs = (m_phase == Phase::Finished ? m_stillEndNs : nowNs());
		r.stillNs                = endNs - m_stillStartNs;
		r.stillPasses            = m_stillPasses;
	}
	return r;
}
