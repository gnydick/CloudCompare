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

#include "cc3DMouseLog.h"

// qCC_db
#include <ccLog.h>

// System
#include <mutex>

namespace
{
	using SinkFunction = std::function<void(cc3DMouseLog::Level, const QString&)>;

	std::mutex& SinkMutex()
	{
		static std::mutex s_mutex;
		return s_mutex;
	}

	//! Empty: the default sink
	SinkFunction& Sink()
	{
		static SinkFunction s_sink;
		return s_sink;
	}

	void Write(cc3DMouseLog::Level level, const QString& line)
	{
		SinkFunction sink;
		{
			std::lock_guard<std::mutex> lock(SinkMutex());
			sink = Sink();
		}

		if (sink)
		{
			sink(level, line);
			return;
		}

		switch (level)
		{
		case cc3DMouseLog::Level::Print:
			ccLog::Print(line);
			return;
		case cc3DMouseLog::Level::Warning:
			ccLog::Warning(line);
			return;
		}
	}
} // namespace

namespace cc3DMouseLog
{
	QString Prefix()
	{
		return QStringLiteral("[3D Mouse] ");
	}

	void Print(const QString& line)
	{
		Write(Level::Print, line);
	}

	void Warning(const QString& line)
	{
		Write(Level::Warning, line);
	}

	void SetSink(std::function<void(Level, const QString&)> sink)
	{
		std::lock_guard<std::mutex> lock(SinkMutex());
		Sink() = std::move(sink);
	}
} // namespace cc3DMouseLog
