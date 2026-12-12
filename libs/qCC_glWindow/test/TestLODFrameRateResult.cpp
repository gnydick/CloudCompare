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

// Measures and console line of the LOD frame-rate test (#65). No GL.

// qCC_glWindow
#include <ccLODFrameRateTest.h>

// Local
#include "SteppedClock.h"

// qCC_db tests
#include <TestControl.h>

// Qt
#include <QTest>

// System
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace
{
	using End     = ccLODFrameRateTestResult::End;
	using Outcome = ccLODFrameRateTestResult::Outcome;
	using Phase   = ccLODFrameRateTest::Phase;
	using Step    = ccLODFrameRateTest::Step;
	using Stop    = ccLODFrameRateTest::Stop;
	using Facts   = ccLODFrameRateTestSceneFacts;
	using LOD     = ccLODFrameRateTestSceneFacts::LOD;

	//! Moving frames of 1, 2, 3 and 4 ms: median 2 ms, p90 4 ms
	ccLODFrameRateTestResult SampleResult(End end, bool reachedStill)
	{
		ccLODFrameRateTestResult r;
		r.end          = end;
		r.reachedStill = reachedStill;
		r.moving       = ccDurationSummary::Of({1000000, 2000000, 3000000, 4000000});
		r.stillNs      = 1500000;
		r.stillPasses  = 3;
		return r;
	}

	//! The facts of a view that can start the test: one displayed cloud above the LOD minimum, its structure ready
	Facts GoodFacts()
	{
		Facts facts;
		facts.decimateCloudOnMove = true;
		facts.viewDrawsLOD        = true;
		facts.cloudsAboveLODMinimum.push_back({"good", true, LOD::Ready});
		return facts;
	}

	//! The refusal of the check ("" when the scene passes)
	QString Refusal(const Facts& facts)
	{
		const auto           checked = ccLODFrameRateTestScene::Check(facts);
		const QString* const refusal = std::get_if<QString>(&checked);
		return refusal ? *refusal : QString();
	}

	//! The scene of the view of the tests (no value: the tests of the scene add theirs)
	const ccStateSnapshot Scene;

	//! Another scene
	ccStateSnapshot OtherScene()
	{
		ccStateSnapshot scene;
		scene.add(1);
		return scene;
	}

	//! The scene that a test gives as "another scene than the one of the start"
	/** Control (TestLODFrameRateResultSameSceneControl): a scene with the values of the scene of the start, as the
	    copy of a view that does not hold the state that changed. **/
	ccStateSnapshot ChangedScene()
	{
		return TestControl::Is("scene-with-the-same-values") ? Scene : OtherScene();
	}

	//! Whether the view is shown, as a test object gets it at a turn of its timer
	/** Control (TestLODFrameRateResultHiddenViewControl): the look-alike of a test object with no exit for a hidden
	    view: such an object does not read the state, so each turn is the turn of a shown view. **/
	bool ViewShownAtTheTurn(bool shown)
	{
		return TestControl::Is("no-hidden-view-exit") ? true : shown;
	}

	//! A scene that passed the check
	ccLODFrameRateTestScene GoodScene()
	{
		return std::get<ccLODFrameRateTestScene>(ccLODFrameRateTestScene::Check(GoodFacts()));
	}
} // namespace

class TestLODFrameRateResult : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The format of the brief, verbatim
	void fullPictureLine()
	{
		QCOMPARE(SampleResult(End::FullPicture, true).toLogLine(),
		         QString("LOD test: moving median 2.000 p90 4.000 frames 4; still: full picture in 1.500, 3 passes"));
		QCOMPARE(SampleResult(End::FullPicture, true).outcome(), Outcome::FullPicture);
	}

	void incompleteLine()
	{
		QCOMPARE(SampleResult(End::StillTimeLimit, true).toLogLine(),
		         QString("LOD test: moving median 2.000 p90 4.000 frames 4; still: incomplete after 1.500, 3 passes"));
		QCOMPARE(SampleResult(End::StillTimeLimit, true).outcome(), Outcome::Incomplete);
	}

	void cancelledLines()
	{
		QCOMPARE(SampleResult(End::UserInput, false).toLogLine(),
		         QString("LOD test: cancelled (user input); moving median 2.000 p90 4.000 frames 4"));
		QCOMPARE(SampleResult(End::UserInput, true).toLogLine(),
		         QString("LOD test: cancelled (user input); moving median 2.000 p90 4.000 frames 4; still: cancelled after 1.500, 3 passes"));
		QCOMPARE(SampleResult(End::UserInput, true).outcome(), Outcome::Cancelled);
	}

	//! Moving, then still, then finished at the full picture; nothing counts after it
	void phasesGoForward()
	{
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 0, 60000, view, Scene, false);
		QCOMPARE(test.phase(), Phase::Moving);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill); // a 0 ms moving phase is over at its first frame
		QCOMPARE(test.phase(), Phase::Still);
		QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);
		QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);
		// a paint with no LOD pass does not count
		QCOMPARE(test.onPaint(view, Scene, false, true), Step::Nothing);
		QCOMPARE(test.stopped(Stop::TestEnd).end, End::StillTimeLimit);
		QCOMPARE(test.onPaint(view, Scene, true, true), Step::EndOfTest);
		QCOMPARE(test.phase(), Phase::Finished);
		QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);

		const ccLODFrameRateTestResult r = test.stopped(Stop::TestEnd);
		QCOMPARE(r.end, End::FullPicture);
		QVERIFY(r.reachedStill);
		QCOMPARE(r.stillPasses, 3u);
		QCOMPARE(r.moving.count(), std::size_t(1));
		QVERIFY(r.stillNs >= 0);
	}

	//! Positive control of phasesGoForward: a long moving phase is not over at its first frames
	void movingPhaseLastsItsDuration()
	{
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 60000, 60000, view, Scene, true);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::TurnView);
		QCOMPARE(test.onPaint(view, Scene, true, true), Step::TurnView); // an LOD pass of the moving phase is a moving frame
		QCOMPARE(test.phase(), Phase::Moving);
		QVERIFY(test.mouseMovedToRestore());

		const ccLODFrameRateTestResult r = test.stopped(Stop::UserInput);
		QCOMPARE(r.end, End::UserInput);
		QVERIFY(!r.reachedStill);
		QCOMPARE(r.moving.count(), std::size_t(2));
		QCOMPARE(r.stillPasses, 0u);
	}

	//! The moving phase lasts its duration on the clock of the test: the frame times are the steps of the clock
	void movingPhaseFollowsTheClock()
	{
		SteppedClock               time;
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 10, 60000, view, Scene, false, time.clock());
		time.stepMs(4);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::TurnView);
		time.stepMs(5);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::TurnView); // 9 ms
		time.stepMs(1);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill); // 10 ms
		time.stepMs(7);
		QCOMPARE(test.onPaint(view, Scene, true, true), Step::EndOfTest);

		const ccLODFrameRateTestResult r = test.stopped(Stop::TestEnd);
		QCOMPARE(r.moving.count(), std::size_t(3));
		QCOMPARE(r.moving.median(), std::int64_t(4000000)); // frames of 4, 5 and 1 ms
		QCOMPARE(r.stillNs, std::int64_t(7000000));
	}

	//! A turn of the timer asks for a frame in the moving phase only (#94)
	/** The timer of the moving phase queues its turns: one of them can come after the phase ended.
	    A redraw in the still phase would start the LOD cycle again at level 0.
	**/
	void timerTurnAfterMovingPhaseDoesNothing()
	{
		SteppedClock               time;
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 10, 60000, view, Scene, false, time.clock());
		// positive control: the moving phase
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::RequestMovingFrame);

		time.stepMs(10);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill);
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::Nothing);

		QCOMPARE(test.onPaint(view, Scene, true, true), Step::EndOfTest);
		QCOMPARE(test.phase(), Phase::Finished);
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::Nothing);
	}

	//! No paint ends the moving phase: a turn of the timer ends it at its time limit, twice its duration (#94)
	void movingPhaseEndsAtItsTimeLimit()
	{
		SteppedClock               time;
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 10, 60000, view, Scene, false, time.clock());
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::RequestMovingFrame);
		time.stepMs(10); // the duration: a paint ends the phase here, a turn of the timer does not
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::RequestMovingFrame);
		time.stepMs(9);
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::RequestMovingFrame);
		time.stepMs(1); // 20 ms
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::EndOfTest);

		const ccLODFrameRateTestResult r = test.stopped(Stop::TestEnd);
		QCOMPARE(r.outcome(), Outcome::Incomplete);
		QVERIFY(!r.reachedStill);
		QCOMPARE(r.toLogLine(), QString("LOD test: incomplete (the view painted no frame to end the moving phase); moving median 0.000 p90 0.000 frames 0"));
	}

	//! Positive control of movingPhaseEndsAtItsTimeLimit: a paint at the duration ends the phase, and no time limit comes after it
	void movingPhaseThatAPaintEndsHasNoTimeLimit()
	{
		SteppedClock               time;
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 10, 60000, view, Scene, false, time.clock());
		time.stepMs(10);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill);
		time.stepMs(1000);
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::Nothing);
		QCOMPARE(test.stopped(Stop::TestEnd).outcome(), Outcome::Incomplete);
		QVERIFY(test.stopped(Stop::TestEnd).toLogLine().contains("; still: incomplete after "));
	}

	//! The still phase ends at its time limit on the clock of the test, at a turn of the timer (#264)
	/** No timer of the view holds the limit: a test steps the clock over it. **/
	void stillPhaseEndsAtItsTimeLimitOnTheClock()
	{
		SteppedClock               time;
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 10, 30, view, Scene, false, time.clock());
		time.stepMs(10);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill);
		QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);
		time.stepMs(29);
		// positive control: one ms before the limit, the phase runs on
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::Nothing);
		time.stepMs(1); // 30 ms of the still phase
		QVERIFY2(test.onTimerTurn(true, view, Scene) == Step::EndOfTest, "the time limit of the still phase on the clock of the test did not end the test at a turn of the timer");
		// the end is asked once
		QCOMPARE(test.onTimerTurn(true, view, Scene), Step::Nothing);
		QCOMPARE(test.onPaint(view, Scene, true, true), Step::Nothing);

		time.stepMs(5); // the view stops the test later: the measure goes on to the stop, as for every end before the full picture
		const ccLODFrameRateTestResult r = test.stopped(Stop::TestEnd);
		QCOMPARE(r.end, End::StillTimeLimit);
		QCOMPARE(r.stillNs, std::int64_t(35000000));
		QCOMPARE(r.stillPasses, 1u);
	}

	//! A paint at the time limit of the still phase, or after it, ends the test: it is no pass of the test (#264)
	/** The limit came first, also when this paint reports the full picture. **/
	void paintAfterTheStillTimeLimitEndsTheTest()
	{
		SteppedClock               time;
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 10, 30, view, Scene, false, time.clock());
		time.stepMs(10);
		QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill);
		time.stepMs(29);
		// positive control: a paint before the limit is a pass
		QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);
		time.stepMs(1);
		QVERIFY2(test.onPaint(view, Scene, true, true) == Step::EndOfTest, "a paint at the time limit of the still phase did not end the test");
		QCOMPARE(test.phase(), Phase::Still);

		const ccLODFrameRateTestResult r = test.stopped(Stop::TestEnd);
		QCOMPARE(r.end, End::StillTimeLimit);
		QCOMPARE(r.stillNs, std::int64_t(30000000));
		QCOMPARE(r.stillPasses, 1u);
		QCOMPARE(r.toLogLine(), QString("LOD test: moving median 10.000 p90 10.000 frames 1; still: incomplete after 30.000, 1 passes"));
	}

	//! A hidden view ends the moving phase at a turn of the timer (#94)
	void hiddenViewEndsTheMovingPhase()
	{
		const ccViewportParameters view;
		ccLODFrameRateTest         test(GoodScene(), 60000, 60000, view, Scene, false);
		// positive control: a shown view
		QCOMPARE(test.onTimerTurn(ViewShownAtTheTurn(true), view, Scene), Step::RequestMovingFrame);
		QVERIFY2(test.onTimerTurn(ViewShownAtTheTurn(false), view, Scene) == Step::EndViewHidden, "a hidden view did not end the moving phase");
		QCOMPARE(test.stopped(Stop::ViewHidden).toLogLine(), QString("LOD test: cancelled (the view is not visible); moving median 0.000 p90 0.000 frames 0"));
		QCOMPARE(test.stopped(Stop::ViewHidden).outcome(), Outcome::Cancelled);
	}

	//! View parameters that the test did not set end the test, in each phase, at a paint or at a turn of the timer (#94)
	void viewChangeFromOutsideEndsTheTest()
	{
		const ccViewportParameters view;
		ccViewportParameters       zoomed = view;
		zoomed.setCameraCenter(CCVector3d(0, 0, 5), true);

		// the moving phase, at a turn of the timer
		{
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, Scene, false);
			QCOMPARE(test.onTimerTurn(true, view, Scene), Step::RequestMovingFrame);
			QCOMPARE(test.onTimerTurn(true, zoomed, Scene), Step::EndViewChange);
			// the end is asked once
			QCOMPARE(test.onTimerTurn(true, zoomed, Scene), Step::Nothing);
			QCOMPARE(test.onPaint(zoomed, Scene, false, false), Step::Nothing);
			QCOMPARE(test.stopped(Stop::ViewChange).toLogLine(), QString("LOD test: cancelled (view change from outside the 3D view); moving median 0.000 p90 0.000 frames 0"));
			QCOMPARE(test.stopped(Stop::ViewChange).outcome(), Outcome::Cancelled);
		}
		// the moving phase, at a paint
		{
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, Scene, false);
			QCOMPARE(test.onPaint(view, Scene, false, false), Step::TurnView);
			QCOMPARE(test.onPaint(zoomed, Scene, false, false), Step::EndViewChange);
			// the paint of a changed view is no moving frame
			QCOMPARE(test.stopped(Stop::ViewChange).moving.count(), std::size_t(1));
		}
		// the still phase, at a paint
		{
			ccLODFrameRateTest test(GoodScene(), 0, 60000, view, Scene, false);
			QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill);
			QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);
			QCOMPARE(test.onPaint(zoomed, Scene, true, true), Step::EndViewChange);
			QCOMPARE(test.phase(), Phase::Still);
			QCOMPARE(test.stopped(Stop::ViewChange).stillPasses, 1u);
		}
	}

	//! Another scene than the one of the start ends the test, in each phase, at a paint or at a turn of the timer (#94)
	void sceneChangeFromOutsideEndsTheTest()
	{
		const ccViewportParameters view;
		const ccStateSnapshot      other = ChangedScene();

		// the moving phase, at a turn of the timer
		{
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, Scene, false);
			QCOMPARE(test.onTimerTurn(true, view, Scene), Step::RequestMovingFrame);
			QVERIFY2(test.onTimerTurn(true, view, other) == Step::EndSceneChange, "another scene did not end the test at a turn of the timer");
			// the end is asked once
			QCOMPARE(test.onTimerTurn(true, view, other), Step::Nothing);
			QCOMPARE(test.onPaint(view, other, false, false), Step::Nothing);
			QCOMPARE(test.stopped(Stop::SceneChange).toLogLine(), QString("LOD test: cancelled (scene change from outside the 3D view); moving median 0.000 p90 0.000 frames 0"));
			QCOMPARE(test.stopped(Stop::SceneChange).outcome(), Outcome::Cancelled);
		}
		// the moving phase, at a paint
		{
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, Scene, false);
			QCOMPARE(test.onPaint(view, Scene, false, false), Step::TurnView);
			QVERIFY2(test.onPaint(view, other, false, false) == Step::EndSceneChange, "another scene did not end the test at a paint of the moving phase");
			// the paint of a changed scene is no moving frame
			QCOMPARE(test.stopped(Stop::SceneChange).moving.count(), std::size_t(1));
		}
		// the still phase, at a paint
		{
			ccLODFrameRateTest test(GoodScene(), 0, 60000, view, Scene, false);
			QCOMPARE(test.onPaint(view, Scene, false, false), Step::StartStill);
			QCOMPARE(test.onPaint(view, Scene, true, false), Step::Nothing);
			QVERIFY2(test.onPaint(view, other, true, true) == Step::EndSceneChange, "another scene did not end the test at a paint of the still phase");
			QCOMPARE(test.phase(), Phase::Still);
			QCOMPARE(test.stopped(Stop::SceneChange).stillPasses, 1u);
		}
		// the scene of the start is the one to keep, also when it has values
		{
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, other, false);
			QCOMPARE(test.onTimerTurn(true, view, OtherScene()), Step::RequestMovingFrame);
			QCOMPARE(test.onTimerTurn(true, view, Scene), Step::EndSceneChange);
		}
		// both changed: the view parameters give the cause
		{
			ccViewportParameters zoomed = view;
			zoomed.setCameraCenter(CCVector3d(0, 0, 5), true);
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, Scene, false);
			QCOMPARE(test.onTimerTurn(true, zoomed, other), Step::EndViewChange);
		}
	}

	//! Each view parameter that a command sets counts as a change (#94)
	void eachViewParameterCounts()
	{
		const ccViewportParameters        view;
		std::vector<ccViewportParameters> changed(12, view);
		changed[0].viewMat.setTranslation(CCVector3d(1, 0, 0));
		changed[1].defaultPointSize   = 3;
		changed[2].defaultLineWidth   = 3;
		changed[3].perspectiveView    = !view.perspectiveView;
		changed[4].objectCenteredView = !view.objectCenteredView;
		changed[5].zNearCoef          = 0.5;
		changed[6].nearClippingDepth  = 1.0;
		changed[7].farClippingDepth   = 100.0;
		changed[8].fov_deg            = 20.0f;
		changed[9].cameraAspectRatio  = 2.0f;
		changed[10].setPivotPoint(CCVector3d(1, 2, 3), false);
		changed[11].setFocalDistance(7.0);
		for (std::size_t i = 0; i < changed.size(); ++i)
		{
			ccLODFrameRateTest test(GoodScene(), 60000, 60000, view, Scene, false);
			QVERIFY2(test.onTimerTurn(true, changed[i], Scene) == Step::EndViewChange, qPrintable(QString("parameter %1").arg(i)));
		}
	}

	//! The changes of the view itself are no change from outside: its turn, and the values that each paint computes (#94)
	void changesOfTheViewItselfDoNotEndTheTest()
	{
		const ccViewportParameters view; // its clipping depths are 'not a number': no depth set
		ccLODFrameRateTest         test(GoodScene(), 60000, 60000, view, Scene, false);

		// the near and far planes: the paint computes them from the scene
		ccViewportParameters painted = view;
		painted.zNear                = 0.25;
		painted.zFar                 = 400.0;
		QCOMPARE(test.onPaint(painted, Scene, false, false), Step::TurnView);

		// the turn of the view, told to the test
		ccViewportParameters turned = painted;
		turned.viewMat.setTranslation(CCVector3d(0, 3, 0));
		test.viewSetByView(turned);
		QCOMPARE(test.onTimerTurn(true, turned, Scene), Step::RequestMovingFrame);
		QCOMPARE(test.onPaint(turned, Scene, false, false), Step::TurnView);

		// positive control: the same turn, not told
		ccViewportParameters turnedAgain = turned;
		turnedAgain.viewMat.setTranslation(CCVector3d(0, 6, 0));
		QCOMPARE(test.onPaint(turnedAgain, Scene, false, false), Step::EndViewChange);
	}

	//! The end gives the start matrix back only when the matrix of the view is the one that the test left (#94)
	void startMatrixComesBackUnlessACommandSetAnother()
	{
		ccViewportParameters start;
		start.viewMat.setTranslation(CCVector3d(1, 1, 1));
		ccLODFrameRateTest test(GoodScene(), 60000, 60000, start, Scene, false);

		ccViewportParameters turned = start;
		turned.viewMat.setTranslation(CCVector3d(0, 3, 0));
		test.viewSetByView(turned);

		// the matrix of the test, another parameter changed: the start matrix
		ccViewportParameters zoomed = turned;
		zoomed.setCameraCenter(CCVector3d(0, 0, 5), true);
		const std::optional<ccGLMatrixd> back = test.viewMatToRestore(zoomed);
		QVERIFY(back.has_value());
		QCOMPARE((back->getTranslationAsVec3D() - CCVector3d(1, 1, 1)).norm(), 0.0);

		// a matrix that a command set: it stays
		ccViewportParameters commanded = turned;
		commanded.viewMat.setTranslation(CCVector3d(9, 9, 9));
		QVERIFY(!test.viewMatToRestore(commanded).has_value());
	}

	//! The check of the scene: the reasons of a refusal, and the scene that passes
	void sceneCheck()
	{
		QVERIFY2(Refusal(GoodFacts()).isEmpty(), qPrintable(Refusal(GoodFacts())));
		{
			Facts facts                   = GoodFacts();
			facts.frameRateTestInProgress = true;
			QCOMPARE(Refusal(facts), QString("a frame-rate test is in progress"));
		}
		{
			Facts facts               = GoodFacts();
			facts.decimateCloudOnMove = false;
			QVERIFY2(Refusal(facts).contains("decimate"), qPrintable(Refusal(facts)));
		}
		{
			Facts facts        = GoodFacts();
			facts.viewDrawsLOD = false;
			QVERIFY2(Refusal(facts).contains("draws no LOD"), qPrintable(Refusal(facts)));
		}
		{
			Facts facts = GoodFacts();
			facts.cloudsAboveLODMinimum.push_back({"late", true, LOD::NotReady});
			QVERIFY2(Refusal(facts).contains("'late' has no ready LOD structure"), qPrintable(Refusal(facts)));
		}
	}

	//! A cloud with "Use LOD Rendering" off is no LOD cloud: the state of its structure stops no test (#94)
	void sceneCheckSkipsCloudsWithLODRenderingOff()
	{
		for (const LOD lod : {LOD::NotReady, LOD::Broken, LOD::Ready})
		{
			Facts facts = GoodFacts();
			facts.cloudsAboveLODMinimum.push_back({"off", false, lod});
			QVERIFY2(Refusal(facts).isEmpty(), qPrintable(Refusal(facts)));
		}
	}

	//! Clouds above the LOD minimum, and none has "Use LOD Rendering" on: the result would not be an LOD result (#94)
	void sceneCheckNeedsACloudThatUsesLOD()
	{
		Facts facts;
		facts.decimateCloudOnMove = true;
		facts.viewDrawsLOD        = true;
		facts.cloudsAboveLODMinimum.push_back({"off1", false, LOD::Ready});
		facts.cloudsAboveLODMinimum.push_back({"off2", false, LOD::NotReady});
		QVERIFY2(Refusal(facts).contains("Use LOD Rendering"), qPrintable(Refusal(facts)));

		// positive control: one of them with the box on
		facts.cloudsAboveLODMinimum[0].useLODRendering = true;
		QVERIFY2(Refusal(facts).isEmpty(), qPrintable(Refusal(facts)));
	}

	//! No displayed cloud above the LOD minimum: no cloud draws LOD, so no start, with its own message (#94, owner 2026-12-10)
	void sceneCheckWithNoCloudAboveTheMinimum()
	{
		Facts facts = GoodFacts();
		facts.cloudsAboveLODMinimum.clear();
		QCOMPARE(Refusal(facts), QString("no displayed cloud has more points than the LOD minimum"));

		// positive control: GoodFacts has one
		QVERIFY2(Refusal(GoodFacts()).isEmpty(), qPrintable(Refusal(GoodFacts())));
	}

	//! A broken structure never becomes ready: its own message, with no wait (#94)
	void sceneCheckBrokenLOD()
	{
		Facts facts = GoodFacts();
		facts.cloudsAboveLODMinimum.push_back({"bad", true, LOD::Broken});
		const QString refusal = Refusal(facts);
		QVERIFY2(refusal.contains("'bad'") && refusal.contains("broken"), qPrintable(refusal));
		QVERIFY2(!refusal.contains("wait"), qPrintable(refusal));

		// positive control: the same cloud with a ready structure
		facts.cloudsAboveLODMinimum.back().lod = LOD::Ready;
		QVERIFY2(Refusal(facts).isEmpty(), qPrintable(Refusal(facts)));
	}
};

QTEST_MAIN(TestLODFrameRateResult)
#include "TestLODFrameRateResult.moc"
