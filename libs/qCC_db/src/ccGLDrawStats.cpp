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

// System
#include <atomic>

static std::atomic<bool> s_enabled{false};

void ccGLDrawStats::SetEnabled(bool enabled)
{
	s_enabled.store(enabled);
}

bool ccGLDrawStats::IsEnabled()
{
	return s_enabled.load();
}

QString ccGLDrawStats::toLogLine() const
{
	// the printed name is the field name (stringized)
#define CC_STAT(field) QStringLiteral(" " #field "=%1").arg(field)
	return QStringLiteral("[DrawStats]")
	       + CC_STAT(cloudDrawCalls) + CC_STAT(pointsSent) + CC_STAT(blocksDrawn) + CC_STAT(blocksTotal)
	       + CC_STAT(bytesBufferBuilds) + CC_STAT(bytesStreamUploads) + CC_STAT(bytesIndexLists)
	       + CC_STAT(buildsPosition) + CC_STAT(buildsColor) + CC_STAT(buildsSF) + CC_STAT(buildsNormal)
	       + CC_STAT(pickRequestsStarted) + CC_STAT(pickReadsNotReady) + CC_STAT(pickReadsSynchronous)
	       + CC_STAT(pickPollNs)
	       + CC_STAT(lodResetNs) + CC_STAT(lodVisibilityNs) + CC_STAT(lodIndexMapNs)
	       + CC_STAT(lodCopyNs) + CC_STAT(lodUploadNs) + CC_STAT(lodDrawNs);
#undef CC_STAT
}
