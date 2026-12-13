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

namespace
{
	//! A duration in ns, written in ms with 3 decimals
	QString Ms(std::int64_t ns)
	{
		return QString::number(ns / 1.0e6, 'f', 3);
	}
} // namespace

QString ccLODFrameRateTestResult::toLogLine() const
{
	const QString movingPart = QString("moving median %1 p90 %2 frames %3").arg(Ms(moving.median()), Ms(moving.p90())).arg(moving.count());
	const QString passes     = QString("%1, %2 passes").arg(Ms(stillNs)).arg(stillPasses);
	switch (outcome)
	{
	case Outcome::FullPicture:
		return "LOD test: " + movingPart + "; still: full picture in " + passes;
	case Outcome::Incomplete:
		return "LOD test: " + movingPart + "; still: incomplete after " + passes;
	case Outcome::Cancelled:
		return "LOD test: cancelled (user input); " + movingPart + (reachedStill ? "; still: cancelled after " + passes : QString());
	}
	return {};
}

ccLODFrameRateTest::ccLODFrameRateTest(std::int64_t movingMs, std::int64_t stillTimeoutMs, const ccGLMatrixd& viewMat, bool mouseMoved)
    : m_movingMs(movingMs)
    , m_stillTimeoutMs(stillTimeoutMs)
    , m_viewMat(viewMat)
    , m_mouseMoved(mouseMoved)
{
	m_clock.start();
}

bool ccLODFrameRateTest::addMovingFrame()
{
	if (m_phase != Phase::Moving)
	{
		return false;
	}
	const std::int64_t nowNs = m_clock.nsecsElapsed();
	m_movingFrameNs.push_back(nowNs - m_lastFrameEndNs);
	m_lastFrameEndNs = nowNs;
	return nowNs >= m_movingMs * 1000000;
}

void ccLODFrameRateTest::startStill()
{
	if (m_phase != Phase::Moving)
	{
		return;
	}
	m_phase        = Phase::Still;
	m_stillStartNs = m_clock.nsecsElapsed();
}

void ccLODFrameRateTest::addStillPass(bool fullPicture)
{
	if (m_phase != Phase::Still)
	{
		return;
	}
	++m_stillPasses;
	if (fullPicture)
	{
		m_phase      = Phase::Finished;
		m_stillEndNs = m_clock.nsecsElapsed();
	}
}

ccLODFrameRateTestResult ccLODFrameRateTest::result() const
{
	ccLODFrameRateTestResult r = cancelledResult();
	r.outcome                  = (m_phase == Phase::Finished ? ccLODFrameRateTestResult::Outcome::FullPicture : ccLODFrameRateTestResult::Outcome::Incomplete);
	return r;
}

ccLODFrameRateTestResult ccLODFrameRateTest::cancelledResult() const
{
	ccLODFrameRateTestResult r;
	r.outcome      = ccLODFrameRateTestResult::Outcome::Cancelled;
	r.reachedStill = (m_phase != Phase::Moving);
	r.moving       = ccDurationSummary::Of(m_movingFrameNs);
	if (r.reachedStill)
	{
		const std::int64_t endNs = (m_phase == Phase::Finished ? m_stillEndNs : m_clock.nsecsElapsed());
		r.stillNs                = endNs - m_stillStartNs;
		r.stillPasses            = m_stillPasses;
	}
	return r;
}
