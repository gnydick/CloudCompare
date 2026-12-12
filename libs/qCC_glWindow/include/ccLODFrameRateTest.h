#pragma once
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

#include "qCC_glWindow.h"

// qCC_db
#include <ccDurationSummary.h>
#include <ccGLMatrix.h>
#include <ccStateSnapshot.h>
#include <ccViewportParameters.h>

// Qt
#include <QString>

// System
#include <cstdint>
#include <functional>
#include <optional>
#include <variant>
#include <vector>

//! The facts of a view that decide whether its LOD frame-rate test can start (#94)
/** Plain data: the view fills it (one place), ccLODFrameRateTestScene::Check reads it.
 **/
struct CCGLWINDOW_LIB_API ccLODFrameRateTestSceneFacts
{
	//! The state of the LOD structure of a cloud
	enum class LOD
	{
		NotReady, //!< none yet, or its build runs
		Ready,
		Broken //!< its build failed: it never becomes ready
	};

	//! A displayed cloud above the LOD minimum of the view
	struct Cloud
	{
		QString name;
		//! Its box "Use LOD Rendering" (off: the cloud draws no LOD, and its structure is never built)
		bool useLODRendering = false;
		LOD  lod             = LOD::NotReady;
	};

	//! A frame-rate test (of any view) runs
	bool frameRateTestInProgress = false;
	//! The display setting "decimate clouds on move"
	bool decimateCloudOnMove = false;
	//! The view draws LOD (a frame buffer object, no stereo mode)
	bool viewDrawsLOD = false;
	//! The displayed clouds above the LOD minimum
	std::vector<Cloud> cloudsAboveLODMinimum;
};

//! A scene that passed the check of the LOD frame-rate test (#94)
/** Check is the only way to an object, and a test takes one object (ccLODFrameRateTest): no test starts without the check.
    An object is the answer for the facts at the time of the check. It cannot be copied; the test uses it up.
**/
class CCGLWINDOW_LIB_API ccLODFrameRateTestScene
{
  public:
	//! The check: the scene, or why the test cannot start
	static std::variant<ccLODFrameRateTestScene, QString> Check(const ccLODFrameRateTestSceneFacts& facts);

	ccLODFrameRateTestScene(ccLODFrameRateTestScene&&)                 = default;
	ccLODFrameRateTestScene& operator=(ccLODFrameRateTestScene&&)      = default;
	ccLODFrameRateTestScene(const ccLODFrameRateTestScene&)            = delete;
	ccLODFrameRateTestScene& operator=(const ccLODFrameRateTestScene&) = delete;

  private:
	//! Not defaulted: a class with a defaulted constructor only is an aggregate in C++17, and 'Type{}' would build it
	ccLODFrameRateTestScene();
};

//! Result of one LOD frame-rate test (#65)
struct CCGLWINDOW_LIB_API ccLODFrameRateTestResult
{
	//! How the test ended: each test ends in exactly one of these ways
	enum class End
	{
		FullPicture,     //!< the LOD cycle of the still view reported the full picture
		StillTimeLimit,  //!< the still phase reached its time limit first
		MovingTimeLimit, //!< no paint ended the moving phase before its time limit (the view paints no frame)
		UserInput,       //!< user input stopped the test
		ViewChange,      //!< the view parameters changed, and not by the test (a command from outside the 3D view)
		SceneChange,     //!< the scene of the view changed (an object, a display setting, a shader, a light, the size)
		ViewHidden       //!< the view was not visible in the moving phase
	};

	//! The kind of the end
	enum class Outcome
	{
		FullPicture, //!< the test measured both phases
		Incomplete,  //!< a time limit ended the test
		Cancelled    //!< something stopped the test
	};

	End end = End::UserInput;
	//! Whether the test reached the still phase
	bool reachedStill = false;
	//! Frame times of the moving phase (ns)
	ccDurationSummary moving = ccDurationSummary::Of({});
	//! Time from the stop of the view to the end of the still phase (ns)
	std::int64_t stillNs = 0;
	//! LOD passes painted in the still phase (the level-0 pass included)
	unsigned stillPasses = 0;

	//! The kind of the end (from 'end': one fact, one place)
	Outcome outcome() const;

	//! The console line
	/** Full picture: "LOD test: moving median <ms> p90 <ms> frames <n>; still: full picture in <ms>, <k> passes".
	    Time limit of the still phase: the same, with "still: incomplete after <ms>, <k> passes".
	    Time limit of the moving phase: "LOD test: incomplete (the view painted no frame to end the moving phase)", then the moving measures.
	    Cancelled: "LOD test: cancelled (<cause>)", then the same measures as far as the test went.
	**/
	QString toLogLine() const;
};

//! One LOD frame-rate test: phase 1 'moving', then phase 2 'still'
/** No GL and no timer: the view tells it each event (a turn of the timer, a paint), and does the step that it answers.
    One object is one test. The phases only go forward: Moving, then Still, then Finished.
**/
class CCGLWINDOW_LIB_API ccLODFrameRateTest
{
  public:
	enum class Phase
	{
		Moving,  //!< the view turns; every frame is a moving frame
		Still,   //!< the view stopped; the LOD cycle refines the picture
		Finished //!< the LOD cycle reported the full picture; the measures do not change any more
	};

	//! Why the view stops the test
	enum class Stop
	{
		TestEnd,     //!< the test asked for its end (the step EndOfTest)
		UserInput,   //!< user input
		ViewChange,  //!< the test saw view parameters that it did not leave (the step EndViewChange)
		SceneChange, //!< the test saw another scene than the one of its start (the step EndSceneChange)
		ViewHidden   //!< the test saw that the view is not visible (the step EndViewHidden)
	};

	//! What the view does after an event
	enum class Step
	{
		Nothing,
		RequestMovingFrame, //!< a redraw: the next moving frame
		TurnView,           //!< turn the view by one step (then viewSetByView)
		StartStill,         //!< the view stops now: the still phase started
		EndOfTest,          //!< stop the test (Stop::TestEnd): the full picture, or the time limit of a phase
		EndViewHidden,      //!< stop the test (Stop::ViewHidden)
		EndViewChange,      //!< stop the test (Stop::ViewChange)
		EndSceneChange      //!< stop the test (Stop::SceneChange)
	};

	//! A clock: a time in ns that never goes back
	using Clock = std::function<std::int64_t()>;

	//! Starts the moving phase now
	/** \param scene the scene that passed the check (used up)
	    \param movingMs duration of the moving phase
	    \param stillTimeoutMs time limit of the still phase, on the clock of the test (the test object ends the phase:
	                          the view has no timer for the limit, and no access to its value after this call)
	    \param view the view parameters at the start (its matrix comes back at the end)
	    \param sceneAtStart the scene of the view at the start: what the view shows, and how (not the view parameters)
	    \param mouseMoved the 'mouse moved' state to restore at the end
	    \param clock the clock of the test (none: the clock of the system)
	**/
	ccLODFrameRateTest(ccLODFrameRateTestScene&& scene, std::int64_t movingMs, std::int64_t stillTimeoutMs, const ccViewportParameters& view, const ccStateSnapshot& sceneAtStart, bool mouseMoved, Clock clock = {});

	Phase phase() const
	{
		return m_phase;
	}

	//! The view changed its parameters by itself (the turn of the test, the pivot of the auto-pick): no change from outside
	/** The view calls it after each change of its own. A change that it does not tell ends the test (the safe side).
	 **/
	void viewSetByView(const ccViewportParameters& view)
	{
		m_view = view;
	}

	//! Whether the view parameters are the ones that the test left (the values that each paint computes do not count)
	bool viewIsAsLeft(const ccViewportParameters& view) const;

	//! The start matrix, for the end of the test; none when the matrix of the view is not the one that the test left
	/** A command from outside set that matrix: it stays.
	 **/
	std::optional<ccGLMatrixd> viewMatToRestore(const ccViewportParameters& view) const;

	bool mouseMovedToRestore() const
	{
		return m_mouseMoved;
	}

	//! The time limit of the moving phase, in durations of the phase
	/** A paint ends the moving phase at its duration. A view that paints no frame (a minimized window) never ends it:
	    a turn of the timer ends the test at this limit.
	**/
	static constexpr std::int64_t MovingTimeLimitFactor = 2;

	//! A turn of the timer of the view
	/** The moving phase: it ends the test when the view is not visible, when its parameters or its scene changed
	    from outside, or at the time limit of the moving phase.
	    The still phase: it ends the test at the time limit of the phase (#264), and asks for no frame.
	    \param viewShown whether the view is visible
	    \param view the view parameters now
	    \param scene the scene of the view now
	**/
	Step onTimerTurn(bool viewShown, const ccViewportParameters& view, const ccStateSnapshot& scene);

	//! A paint ended now
	/** It ends the test when the view parameters or the scene changed from outside, and at the time limit of the
	    still phase (a paint at the limit or after it is no pass of the test).
	    \param view the view parameters now
	    \param scene the scene of the view now
	    \param lodPassPainted whether the paint drew an LOD pass
	    \param fullPicture whether the LOD cycle reported the full picture in this paint
	**/
	Step onPaint(const ccViewportParameters& view, const ccStateSnapshot& scene, bool lodPassPainted, bool fullPicture);

	//! The result of the test that the view stops now
	/** Stop::TestEnd: full picture when the still phase finished (the measures of its end), else the time limit
	    of the phase of the test (the measures up to now). Another cause: the measures up to now.
	**/
	ccLODFrameRateTestResult stopped(Stop cause) const;

  private:
	std::int64_t m_movingMs;
	std::int64_t m_stillTimeoutMs;
	ccGLMatrixd  m_startViewMat;
	//! The view parameters as the test left them
	ccViewportParameters m_view;
	//! The scene of the view at the start of the test
	ccStateSnapshot m_scene;
	bool            m_mouseMoved;
	Clock           m_clock;
	std::int64_t    m_startNs;
	Phase           m_phase = Phase::Moving;
	//! The test asked for its end with a cause (a later event asks for nothing)
	bool                      m_endAsked       = false;
	std::int64_t              m_lastFrameEndNs = 0;
	std::vector<std::int64_t> m_movingFrameNs;
	std::int64_t              m_stillStartNs = 0;
	std::int64_t              m_stillEndNs   = 0;
	unsigned                  m_stillPasses  = 0;

	//! Time since the start of the test (ns)
	std::int64_t nowNs() const;

	//! Whether the still phase runs and its time limit came, on the clock of the test
	/** The one place that reads the limit: a turn of the timer and a paint ask it. **/
	bool stillTimeLimitCame() const;

	//! The check of each event: the view parameters are the ones that the test left, and the scene is the one of the start
	/** \return the step that ends the test when they are not (Step::Nothing: no change)
	 **/
	Step changeFromOutside(const ccViewportParameters& view, const ccStateSnapshot& scene);
};
