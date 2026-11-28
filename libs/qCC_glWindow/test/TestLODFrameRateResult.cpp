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

// Qt
#include <QTest>

namespace
{
	using Outcome = ccLODFrameRateTestResult::Outcome;
	using Phase   = ccLODFrameRateTest::Phase;

	//! Moving frames of 1, 2, 3 and 4 ms: median 2 ms, p90 4 ms
	ccLODFrameRateTestResult SampleResult(Outcome outcome, bool reachedStill)
	{
		ccLODFrameRateTestResult r;
		r.outcome      = outcome;
		r.reachedStill = reachedStill;
		r.moving       = ccDurationSummary::Of({1000000, 2000000, 3000000, 4000000});
		r.stillNs      = 1500000;
		r.stillPasses  = 3;
		return r;
	}
} // namespace

class TestLODFrameRateResult : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The format of the brief, verbatim
	void fullPictureLine()
	{
		QCOMPARE(SampleResult(Outcome::FullPicture, true).toLogLine(),
		         QString("LOD test: moving median 2.000 p90 4.000 frames 4; still: full picture in 1.500, 3 passes"));
	}

	void incompleteLine()
	{
		QCOMPARE(SampleResult(Outcome::Incomplete, true).toLogLine(),
		         QString("LOD test: moving median 2.000 p90 4.000 frames 4; still: incomplete after 1.500, 3 passes"));
	}

	void cancelledLines()
	{
		QCOMPARE(SampleResult(Outcome::Cancelled, false).toLogLine(),
		         QString("LOD test: cancelled (user input); moving median 2.000 p90 4.000 frames 4"));
		QCOMPARE(SampleResult(Outcome::Cancelled, true).toLogLine(),
		         QString("LOD test: cancelled (user input); moving median 2.000 p90 4.000 frames 4; still: cancelled after 1.500, 3 passes"));
	}

	//! Moving, then still, then finished at the full picture; nothing counts after it
	void phasesGoForward()
	{
		ccLODFrameRateTest test(0, 60000, ccGLMatrixd(), false);
		QCOMPARE(test.phase(), Phase::Moving);
		QVERIFY(test.addMovingFrame()); // a 0 ms moving phase is over at its first frame
		test.startStill();
		QCOMPARE(test.phase(), Phase::Still);
		test.addStillPass(false);
		test.addStillPass(false);
		QCOMPARE(test.result().outcome, Outcome::Incomplete);
		test.addStillPass(true);
		QCOMPARE(test.phase(), Phase::Finished);
		test.addStillPass(false);
		test.addMovingFrame();

		const ccLODFrameRateTestResult r = test.result();
		QCOMPARE(r.outcome, Outcome::FullPicture);
		QVERIFY(r.reachedStill);
		QCOMPARE(r.stillPasses, 3u);
		QCOMPARE(r.moving.count(), std::size_t(1));
		QVERIFY(r.stillNs >= 0);
	}

	//! Positive control of phasesGoForward: a long moving phase is not over at its first frames
	void movingPhaseLastsItsDuration()
	{
		ccLODFrameRateTest test(60000, 60000, ccGLMatrixd(), true);
		QVERIFY(!test.addMovingFrame());
		QVERIFY(!test.addMovingFrame());
		QCOMPARE(test.phase(), Phase::Moving);
		QVERIFY(test.mouseMovedToRestore());

		const ccLODFrameRateTestResult r = test.cancelledResult();
		QCOMPARE(r.outcome, Outcome::Cancelled);
		QVERIFY(!r.reachedStill);
		QCOMPARE(r.moving.count(), std::size_t(2));
		QCOMPARE(r.stillPasses, 0u);
	}

	//! A still pass before the still phase does not count
	void stillPassNeedsStillPhase()
	{
		ccLODFrameRateTest test(60000, 60000, ccGLMatrixd(), false);
		test.addStillPass(true);
		QCOMPARE(test.phase(), Phase::Moving);
		QCOMPARE(test.result().stillPasses, 0u);
	}
};

QTEST_MAIN(TestLODFrameRateResult)
#include "TestLODFrameRateResult.moc"
