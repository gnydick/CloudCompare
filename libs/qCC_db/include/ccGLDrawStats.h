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
#include <QString>

// System
#include <cstdint>

//! Per-paint counters of the point cloud draw path
/** One record per paint. Every counter is zero until the draw path counts into it.
    The draw path counts only when the display context points at a record
    (ccGLDrawContext::drawStats), which the window sets only when IsEnabled().
**/
struct QCC_DB_LIB_API ccGLDrawStats
{
	std::uint64_t cloudDrawCalls       = 0;
	std::uint64_t pointsSent           = 0;
	std::uint64_t blocksDrawn          = 0;
	std::uint64_t blocksTotal          = 0;
	std::uint64_t bytesBufferBuilds    = 0; //!< bytes built in this paint, not bytes held (a failed prepare frees the buffers built before it)
	std::uint64_t bytesStreamUploads   = 0;
	std::uint64_t bytesIndexLists      = 0;
	std::uint32_t buildsPosition       = 0;
	std::uint32_t buildsColor          = 0;
	std::uint32_t buildsSF             = 0;
	std::uint32_t buildsNormal         = 0;
	std::uint32_t pickRequestsStarted  = 0;
	std::uint32_t pickReadsNotReady    = 0;
	std::uint32_t pickReadsSynchronous = 0;
	std::int64_t  pickPollNs           = 0; //!< time of the auto-pick poll at the start of the paint (0: no request was pending)
	std::int64_t  lodResetNs           = 0;
	std::int64_t  lodVisibilityNs      = 0;
	std::int64_t  lodIndexMapNs        = 0;
	std::int64_t  lodCopyNs            = 0;
	std::int64_t  lodUploadNs          = 0;
	std::int64_t  lodDrawNs            = 0;

	//! One log line: prefix "[DrawStats]", then every field as name=value (zeros included)
	QString toLogLine() const;

	//! Turns the statistics on or off for the whole process (default: off)
	static void SetEnabled(bool enabled);
	//! Whether the statistics are on
	static bool IsEnabled();
};
