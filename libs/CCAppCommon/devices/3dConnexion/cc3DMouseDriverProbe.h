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

#include "cc3DMouseBackEnd.h"

// Qt
#include <QString>
#include <QtGlobal>

// System
#include <vector>

//! The driver probe: "driver runs", and the identity of the driver process (spec, "Back-end selection")
/** Windows: a process named "3DxService.exe" exists (a Toolhelp snapshot).
    macOS: a process named cc3DMouse::MacHelperProcessName exists (it starts pgrep and waits for it); the process ID stays 0.
    Linux: the driver does not run (the design knows no driver there).
**/
cc3DMouse::DriverState cc3DMouseDriverProbe();

#ifdef Q_OS_WIN
//! The IDs of all processes whose executable name is executableName, in snapshot order (the compare ignores letter case)
std::vector<quint64> cc3DMouseFindProcesses(const QString& executableName);

//! The process test of the probe: the first match of cc3DMouseFindProcesses
/** No such process: runs is false and processId is 0.
**/
cc3DMouse::DriverState cc3DMouseFindProcess(const QString& executableName);
#endif
