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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

// Local
#include "qCC_db.h"

// Qt
#include <QElapsedTimer>
#include <QString>

// System
#include <cstdint>

//! The counters of ccGLDrawStats, as X(type, name), in the order of the log line
/** The one list of the fields: the members and toLogLine() are generated from it.
    Keep the list without padding (the 8-byte fields, then the 4-byte fields in pairs, then the 8-byte fields):
    then the size check below the struct sees every member that is not in the list.
**/
#define CC_GL_DRAW_STATS_FIELDS(X) \
	X(std::uint64_t, cloudDrawCalls) \
	X(std::uint64_t, pointsSent) \
	X(std::uint64_t, blocksDrawn) \
	X(std::uint64_t, blocksTotal) \
	X(std::uint64_t, bytesBufferBuilds) /* bytes built in this paint, not bytes held (a failed prepare frees the buffers built before it) */ \
	X(std::uint64_t, bytesStreamUploads) \
	X(std::uint64_t, bytesIndexLists) \
	X(std::uint64_t, lodPasses) /* LOD passes of the clouds: draws through an LOD index map */ \
	X(std::uint64_t, meshDrawCalls) /* GL draw calls of the meshes (a glBegin path call: one glBegin/glEnd pair with a triangle) */ \
	X(std::uint64_t, trianglesSent) /* triangles of those calls */ \
	X(std::uint64_t, meshBlocksDrawn) /* cached draws only: blocks of ccMeshBlockTriangles triangles sent (the view may show them, #19) */ \
	X(std::uint64_t, meshBlocksTotal) /* cached draws only: blocks of the drawn sequences (none for a sequence of no triangle) */ \
	X(std::uint64_t, meshRuns) /* cached draws only: runs sent (one per material run that holds a sent block; one run when no material is shown) */ \
	X(std::uint64_t, normalLinesSent) /* normals drawn as lines by the clouds (one line per point), every branch */ \
	X(std::uint64_t, normalLinesFromCache) /* of normalLinesSent: drawn by the DrawNormals program from the GPU cache of the cloud (#63) */ \
	X(std::uint64_t, normalLinesCpuLoop) /* of normalLinesSent: built on the CPU, with no DrawNormals program (the rest: the program, from RAM) */ \
	X(std::uint64_t, octreeDrawCalls) /* GL draw calls of the octree displays: a glDraw* call; on the old path each glBegin/glEnd pair, also those that a display list replays (#176) */ \
	X(std::uint64_t, octreeInstancedCalls) /* of octreeDrawCalls: instanced calls (one call draws every cube of MEAN_CUBES) */ \
	X(std::uint64_t, octreeCellsSent) /* cells that the octree displays draw */ \
	X(std::uint32_t, buildsPosition) \
	X(std::uint32_t, buildsColor) \
	X(std::uint32_t, buildsSF) \
	X(std::uint32_t, buildsNormal) \
	X(std::uint32_t, pickRequestsStarted) \
	X(std::uint32_t, pickReadsNotReady) \
	X(std::uint32_t, pickReadsSynchronous) \
	X(std::uint32_t, lodLevel) /* LOD level of the LOD passes (0 when lodPasses is 0) */ \
	X(std::int64_t, pickPollNs) /* time of the auto-pick poll at the start of the paint (0: no request was pending) */ \
	X(std::int64_t, lodResetNs) \
	X(std::int64_t, lodVisibilityNs) \
	X(std::int64_t, lodIndexMapNs) \
	X(std::int64_t, lodCopyNs) \
	X(std::int64_t, lodUploadNs) \
	X(std::int64_t, lodDrawNs)

//! Per-paint counters of the point cloud and mesh draw paths
/** One record per paint. Every counter is zero until the draw path counts into it.
    The draw path counts only when the display context points at a record
    (ccGLDrawContext::drawStats), which the window sets only when IsEnabled().
    The fields come from CC_GL_DRAW_STATS_FIELDS; add a field there, never here.
**/
struct QCC_DB_LIB_API ccGLDrawStats
{
#define CC_GL_DRAW_STATS_MEMBER(type, name) type name = 0;
	CC_GL_DRAW_STATS_FIELDS(CC_GL_DRAW_STATS_MEMBER)
#undef CC_GL_DRAW_STATS_MEMBER

	//! One log line: prefix "[DrawStats]", then every field as name=value (zeros included)
	QString toLogLine() const;

	//! Turns the statistics on or off for the whole process (default: off)
	static void SetEnabled(bool enabled);
	//! Whether the statistics are on
	static bool IsEnabled();
};

//! Adds the time of its scope to a time field of a record (ns)
/** Without a record (null) it reads no clock: the draw path pays nothing when the statistics are off.
    Wrap the work only, never the test that decides whether the work runs.
    The clock is the monotonic clock of QElapsedTimer, but for the life of a TestClock (tests only).
**/
class ccGLScopedNsTimer
{
  public:
	//! A clock: the time now (ns), from any fixed origin
	using Clock = std::int64_t (*)();

	//! Test seam (#229): for its life, the timers that start read 'clock' and not the real clock
	/** The only way to set a clock: no setter exists, and the destructor puts back the clock it replaced.
	    So a timer reads a test clock only inside the scope of one of these objects.
	    Process-wide: a test keeps it on the stack, and no timer runs on another thread during its life.
	**/
	class QCC_DB_LIB_API TestClock
	{
	  public:
		explicit TestClock(Clock clock);
		~TestClock();

		TestClock(const TestClock&)            = delete;
		TestClock& operator=(const TestClock&) = delete;

	  private:
		friend class ccGLScopedNsTimer;

		//! The clock of the live TestClock (null: none, the timers read the real clock)
		static Clock Current();

		Clock m_previous;
	};

	ccGLScopedNsTimer(ccGLDrawStats* stats, std::int64_t ccGLDrawStats::*field)
	    : m_total(stats ? &(stats->*field) : nullptr)
	{
		if (m_total)
		{
			m_testClock = TestClock::Current();
			if (m_testClock)
			{
				m_testStart = m_testClock();
			}
			else
			{
				m_timer.start();
			}
		}
	}

	~ccGLScopedNsTimer()
	{
		if (m_total)
		{
			// the clock that the start read, also when the TestClock ended in between
			*m_total += m_testClock ? m_testClock() - m_testStart : m_timer.nsecsElapsed();
		}
	}

	ccGLScopedNsTimer(const ccGLScopedNsTimer&)            = delete;
	ccGLScopedNsTimer& operator=(const ccGLScopedNsTimer&) = delete;

  private:
	std::int64_t* m_total;
	QElapsedTimer m_timer;
	Clock         m_testClock = nullptr;
	std::int64_t  m_testStart = 0;
};

// A member declared outside CC_GL_DRAW_STATS_FIELDS would be missing from the log line: the size of the struct
// is the sum of the sizes in the list (the list has no padding), so such a member fails the build here.
#define CC_GL_DRAW_STATS_SIZE(type, name) +sizeof(type)
static_assert(sizeof(ccGLDrawStats) == 0 CC_GL_DRAW_STATS_FIELDS(CC_GL_DRAW_STATS_SIZE),
              "ccGLDrawStats has a member outside CC_GL_DRAW_STATS_FIELDS, or the list has padding (reorder it)");
#undef CC_GL_DRAW_STATS_SIZE
