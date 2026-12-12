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
#include <QStringList>

// System
#include <cstddef>
#include <cstdint>

//! The counters of ccGLDrawStats, as X(type, name), in the order of the statistics line
/** The one list of the fields: the members and the line of ccGLDrawStatsSink are generated from it.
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
    The record has no text form: only ccGLDrawStatsSink::Write makes the line of a record (#275).
**/
struct QCC_DB_LIB_API ccGLDrawStats
{
#define CC_GL_DRAW_STATS_MEMBER(type, name) type name = 0;
	CC_GL_DRAW_STATS_FIELDS(CC_GL_DRAW_STATS_MEMBER)
#undef CC_GL_DRAW_STATS_MEMBER

	//! Whether the statistics are on: whether the sink of the lines is open (ccGLDrawStatsSink::IsOpen)
	static bool IsEnabled();
};

//! The sink of the per-paint statistics lines of the process (#275)
/** The one route of a statistics line out of a paint. A line never goes through the log of the application: the
    console lays out each line of the log again at each refresh, so one line per paint slows a long run.
    The statistics are on exactly while a sink is open (default: none). A file sink is the one of the application;
    its writes are buffered: a paint formats one line into the buffer of the process, with no widget work, and the
    buffer goes to the disk at most one time per second, at Flush, at Close and at the end of the process.
    One line: the mark "[DrawStats]", paint=<number of the line since the sink opened>, ms=<time since the sink
    opened>, then every field of the record as name=value (zeros included).
    The functions can be called from any thread.
**/
class QCC_DB_LIB_API ccGLDrawStatsSink
{
  public:
	ccGLDrawStatsSink() = delete;

	//! What the start-up switch did
	struct StartUp
	{
		bool    asked = false; //!< the switch asks for the statistics
		bool    open  = false; //!< the file is open: the statistics are on
		QString path;          //!< the file that the switch asked for ("" when not asked)
	};

	//! The start-up switch CC_DIAG_CLOUD_DRAW_STATS: the value "1" opens the file sink; any other value does nothing
	/** \param switchValue the value of CC_DIAG_CLOUD_DRAW_STATS
	    \param fileValue the value of CC_DIAG_CLOUD_DRAW_STATS_FILE: the file ("": DefaultFilePath())
	 **/
	static StartUp OpenFromSwitch(const QString& switchValue, const QString& fileValue);

	//! The default file: CloudCompare_DrawStats_<process id>.log in the temporary folder of the user
	static QString DefaultFilePath();

	//! Opens a file sink (a new, empty file; its folder must exist), in the place of the former sink
	/** \return whether the file is open. If not, no sink is open: the statistics are off.
	 **/
	static bool OpenFile(const QString& path);

	//! Ends the sink (a file sink writes its buffer first): the statistics are off
	static void Close();

	//! Whether a sink is open
	static bool IsOpen();

	//! Gives the line of one paint to the sink (nothing with no sink)
	static void Write(const ccGLDrawStats& record);

	//! Writes the buffer of a file sink to the disk now
	static void Flush();

	//! Lines given to the sink since it opened, with those that a memory sink dropped (0 with no sink)
	static std::uint64_t LinesWritten();

	//! For tests: opens a memory sink that keeps its last 'capacity' lines, in the place of the former sink
	static void OpenMemory(std::size_t capacity);

	//! For tests: the lines that a memory sink keeps, oldest first (none for a file sink)
	static QStringList MemoryLines();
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

	//! Test seam (#229): for its life, the timers that start, and ccGLDrawStatsSink, read 'clock' and not the real clock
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

// A member declared outside CC_GL_DRAW_STATS_FIELDS would be missing from the statistics line: the size of the struct
// is the sum of the sizes in the list (the list has no padding), so such a member fails the build here.
#define CC_GL_DRAW_STATS_SIZE(type, name) +sizeof(type)
static_assert(sizeof(ccGLDrawStats) == 0 CC_GL_DRAW_STATS_FIELDS(CC_GL_DRAW_STATS_SIZE),
              "ccGLDrawStats has a member outside CC_GL_DRAW_STATS_FIELDS, or the list has padding (reorder it)");
#undef CC_GL_DRAW_STATS_SIZE
