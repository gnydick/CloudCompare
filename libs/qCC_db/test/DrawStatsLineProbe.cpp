// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################


// No test program has this file: the tests build it, and the compiler must refuse it (CheckCompileRefused.cmake).
// A record of draw statistics has no text form, and the statistics have no switch apart from the sink (#275):
// a paint can give its record to ccGLDrawStatsSink only, so no paint can give a statistics line to the log.
// CC_PROBE_ROUTE:
// 0: the record goes to the sink. The compiler must accept it (the control: each other name of the file is one that
//    a paint can use).
// 1: a paint asks the record for the text of its line, as it did before #275 (the text went to ccLog::Print).
// 2: a caller turns the statistics on with no sink for the lines.

#include <ccGLDrawStats.h>

void DrawStatsLineProbePaint(const ccGLDrawStats& record)
{
#if CC_PROBE_ROUTE == 0
	ccGLDrawStatsSink::Write(record);
#elif CC_PROBE_ROUTE == 1
	const QString line = record.toLogLine();
	static_cast<void>(line);
#elif CC_PROBE_ROUTE == 2
	static_cast<void>(record);
	ccGLDrawStats::SetEnabled(true);
#endif
}
