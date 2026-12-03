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

// Qt
#include <QElapsedTimer>
#include <QString>

// System
#include <cstdint>
#include <vector>

//! Result of one LOD frame-rate test (#65)
struct CCGLWINDOW_LIB_API ccLODFrameRateTestResult
{
	//! How the test ended
	enum class Outcome
	{
		FullPicture, //!< the LOD cycle of the still view reported the full picture
		Incomplete,  //!< the still phase reached its time limit first
		Cancelled    //!< user input stopped the test
	};

	Outcome outcome = Outcome::Cancelled;
	//! Whether the test reached the still phase
	bool reachedStill = false;
	//! Frame times of the moving phase (ns)
	ccDurationSummary moving = ccDurationSummary::Of({});
	//! Time from the stop of the view to the end of the still phase (ns)
	std::int64_t stillNs = 0;
	//! LOD passes painted in the still phase (the level-0 pass included)
	unsigned stillPasses = 0;

	//! The console line
	/** Full picture: "LOD test: moving median <ms> p90 <ms> frames <n>; still: full picture in <ms>, <k> passes".
	    Incomplete: the same, with "still: incomplete after <ms>, <k> passes".
	    Cancelled: "LOD test: cancelled (user input)", then the same measures as far as the test went.
	**/
	QString toLogLine() const;
};

//! Measures of one LOD frame-rate test: phase 1 'moving', then phase 2 'still'
/** No GL and no timer: the window calls it after each paint. One object is one test.
    The phases only go forward: Moving, then Still, then Finished.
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

	//! Starts the moving phase now
	/** \param movingMs duration of the moving phase
	    \param stillTimeoutMs time limit of the still phase
	    \param viewMat the view matrix to restore at the end
	    \param mouseMoved the 'mouse moved' state to restore at the end
	**/
	ccLODFrameRateTest(std::int64_t movingMs, std::int64_t stillTimeoutMs, const ccGLMatrixd& viewMat, bool mouseMoved);

	Phase phase() const
	{
		return m_phase;
	}

	std::int64_t stillTimeoutMs() const
	{
		return m_stillTimeoutMs;
	}

	const ccGLMatrixd& viewMatToRestore() const
	{
		return m_viewMat;
	}

	bool mouseMovedToRestore() const
	{
		return m_mouseMoved;
	}

	//! A frame of the moving phase ended now
	/** \return true when the moving phase has lasted its duration (the caller then calls startStill)
	 **/
	bool addMovingFrame();

	//! The view stops now: the still phase starts
	void startStill();

	//! An LOD pass of the still phase ended now
	/** \param fullPicture whether the LOD cycle reported the full picture in this pass (the still phase then ends)
	 **/
	void addStillPass(bool fullPicture);

	//! The result of a test that ended by itself, now: full picture when the still phase finished, else incomplete
	/** Full picture: the measures of the end of the still phase. Incomplete: the measures up to now.
	 **/
	ccLODFrameRateTestResult result() const;

	//! The result of a test that user input stopped now (the measures up to now)
	ccLODFrameRateTestResult cancelledResult() const;

  private:
	std::int64_t              m_movingMs;
	std::int64_t              m_stillTimeoutMs;
	ccGLMatrixd               m_viewMat;
	bool                      m_mouseMoved;
	Phase                     m_phase = Phase::Moving;
	QElapsedTimer             m_clock;
	std::int64_t              m_lastFrameEndNs = 0;
	std::vector<std::int64_t> m_movingFrameNs;
	std::int64_t              m_stillStartNs = 0;
	std::int64_t              m_stillEndNs   = 0;
	unsigned                  m_stillPasses  = 0;
};
