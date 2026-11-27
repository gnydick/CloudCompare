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
// #                    COPYRIGHT: CloudCompare project                     #
// #                                                                        #
// ##########################################################################

// Qt
#include <QString>

// System
#include <functional>

//! The one log helper of the 3D mouse code: print level and warning level only
/** 3D mouse code writes no error-level line (an error line opens a dialog in CloudCompare).
    Check3DMouseSources fails when a file of this folder calls the error level of ccLog.
**/
namespace cc3DMouseLog
{
	enum class Level
	{
		Print,
		Warning
	};

	//! The prefix of each 3D mouse line: "[3D Mouse] " (the one place of this text)
	QString Prefix();

	//! Writes a print-level line
	void Print(const QString& line);

	//! Writes a warning-level line
	void Warning(const QString& line);

	//! Tests replace the sink. An empty function puts back the default (ccLog::Print, ccLog::Warning).
	/** The sink is one for the process. A test that sets it puts back the default before it ends.
	    The sink runs on the thread that writes the line.
	**/
	void SetSink(std::function<void(Level, const QString&)> sink);
} // namespace cc3DMouseLog
