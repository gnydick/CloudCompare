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

#include "ccGLDrawStats.h"

// Qt
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>

// System
#include <atomic>
#include <deque>
#include <memory>

// This file gives a statistics line to the sink only (#275). It has no route to the log of the application, and
// a source check holds that (TestDrawStatsLineHasNoRouteToTheLog).

// the clock of the live ccGLScopedNsTimer::TestClock (null: the real clock); only TestClock writes it
static std::atomic<ccGLScopedNsTimer::Clock> s_testClock{nullptr};

ccGLScopedNsTimer::TestClock::TestClock(Clock clock)
    : m_previous(s_testClock.exchange(clock))
{
}

ccGLScopedNsTimer::TestClock::~TestClock()
{
	s_testClock.store(m_previous);
}

ccGLScopedNsTimer::Clock ccGLScopedNsTimer::TestClock::Current()
{
	return s_testClock.load();
}

namespace
{
	//! Longest time that a line of a file sink waits in the buffer of the process while paints come (ns)
	constexpr std::int64_t FlushPeriodNs = 1000000000;

	//! The time now (ns): the clock of the live TestClock, or the monotonic clock of the process
	std::int64_t NowNs()
	{
		if (const ccGLScopedNsTimer::Clock clock = s_testClock.load())
		{
			return clock();
		}
		static const QElapsedTimer s_timer = []()
		{
			QElapsedTimer timer;
			timer.start();
			return timer;
		}();
		return s_timer.nsecsElapsed();
	}

	//! The text of one statistics line, with no end of line
	/** The only maker of the text. Every field of the list, in its order; the printed name is the field name.
	 **/
	QByteArray LineOf(const ccGLDrawStats& record, std::uint64_t paint, std::int64_t ms)
	{
		QByteArray line;
		line.reserve(1024);
		line += "[DrawStats] paint=";
		line += QByteArray::number(static_cast<qulonglong>(paint));
		line += " ms=";
		line += QByteArray::number(static_cast<qlonglong>(ms));
#define CC_STAT(type, field) \
	line += " " #field "="; \
	line += QByteArray::number(record.field);
		CC_GL_DRAW_STATS_FIELDS(CC_STAT)
#undef CC_STAT
		return line;
	}

	//! The open sink: a file, or a memory ring (no file)
	struct OpenSink
	{
		std::unique_ptr<QFile> file;
		std::deque<QByteArray> ring;
		std::size_t            ringCapacity = 0;
		std::uint64_t          lines        = 0;
		std::int64_t           openNs       = 0;
		std::int64_t           lastFlushNs  = 0;
	};

	//! The sink of the process, and its lock
	/** The end of the process destroys the sink: the file writes its buffer and closes.
	 **/
	struct SinkState
	{
		QMutex                    mutex;
		std::unique_ptr<OpenSink> sink;
	};

	SinkState& State()
	{
		static SinkState s_state;
		return s_state;
	}

	//! Whether State().sink is set; written under the lock, read with no lock by the paints
	std::atomic<bool> s_sinkOpen{false};

	//! Puts 'sink' (or none) in the place of the sink of the process
	void Install(std::unique_ptr<OpenSink> sink)
	{
		SinkState&   state = State();
		QMutexLocker locker(&state.mutex);
		state.sink = std::move(sink); // the former file writes its buffer and closes
		s_sinkOpen.store(state.sink != nullptr);
	}
} // namespace

bool ccGLDrawStats::IsEnabled()
{
	return ccGLDrawStatsSink::IsOpen();
}

ccGLDrawStatsSink::StartUp ccGLDrawStatsSink::OpenFromSwitch(const QString& switchValue, const QString& fileValue)
{
	StartUp startUp;
	if (switchValue != QLatin1String("1"))
	{
		return startUp;
	}
	startUp.asked = true;
	startUp.path  = fileValue.isEmpty() ? DefaultFilePath() : fileValue;
	startUp.open  = OpenFile(startUp.path);
	return startUp;
}

QString ccGLDrawStatsSink::DefaultFilePath()
{
	return QDir(QDir::tempPath()).filePath(QStringLiteral("CloudCompare_DrawStats_%1.log").arg(QCoreApplication::applicationPid()));
}

bool ccGLDrawStatsSink::OpenFile(const QString& path)
{
	auto sink  = std::make_unique<OpenSink>();
	sink->file = std::make_unique<QFile>(path);
	// buffered (no QIODevice::Unbuffered): a write of a line is a copy into the buffer of the file object
	if (!sink->file->open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		Install(nullptr);
		return false;
	}
	sink->openNs      = NowNs();
	sink->lastFlushNs = sink->openNs;
	Install(std::move(sink));
	return true;
}

void ccGLDrawStatsSink::OpenMemory(std::size_t capacity)
{
	auto sink          = std::make_unique<OpenSink>();
	sink->ringCapacity = capacity;
	sink->openNs       = NowNs();
	sink->lastFlushNs  = sink->openNs;
	Install(std::move(sink));
}

void ccGLDrawStatsSink::Close()
{
	Install(nullptr);
}

bool ccGLDrawStatsSink::IsOpen()
{
	return s_sinkOpen.load();
}

void ccGLDrawStatsSink::Write(const ccGLDrawStats& record)
{
	if (!s_sinkOpen.load())
	{
		// the switch is off: no lock, no clock, no text
		return;
	}
	SinkState&   state = State();
	QMutexLocker locker(&state.mutex);
	OpenSink*    sink = state.sink.get();
	if (!sink)
	{
		return;
	}
	const std::int64_t nowNs = NowNs();
	++sink->lines;
	QByteArray line = LineOf(record, sink->lines, (nowNs - sink->openNs) / 1000000);
	if (sink->file)
	{
		line += '\n';
		sink->file->write(line);
		if (nowNs - sink->lastFlushNs >= FlushPeriodNs)
		{
			sink->file->flush();
			sink->lastFlushNs = nowNs;
		}
	}
	else if (sink->ringCapacity != 0)
	{
		if (sink->ring.size() == sink->ringCapacity)
		{
			sink->ring.pop_front();
		}
		sink->ring.push_back(std::move(line));
	}
}

void ccGLDrawStatsSink::Flush()
{
	SinkState&   state = State();
	QMutexLocker locker(&state.mutex);
	if (state.sink && state.sink->file)
	{
		state.sink->file->flush();
		state.sink->lastFlushNs = NowNs();
	}
}

std::uint64_t ccGLDrawStatsSink::LinesWritten()
{
	SinkState&   state = State();
	QMutexLocker locker(&state.mutex);
	return state.sink ? state.sink->lines : 0;
}

QStringList ccGLDrawStatsSink::MemoryLines()
{
	SinkState&   state = State();
	QMutexLocker locker(&state.mutex);
	QStringList  lines;
	if (state.sink)
	{
		for (const QByteArray& line : state.sink->ring)
		{
			lines << QString::fromLatin1(line);
		}
	}
	return lines;
}
