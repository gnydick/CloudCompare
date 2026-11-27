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

//! The driver probe: "driver runs", and the identity of the driver process (spec, "Back-end selection")
/** Windows: a process named "3DxService.exe" exists (a Toolhelp snapshot).
    macOS: the 3DConnexionHelper test (it starts pgrep and waits for it); the process ID stays 0.
    Linux: the driver does not run (the design knows no driver there).
**/
cc3DMouse::DriverState cc3DMouseDriverProbe();

#ifdef Q_OS_WIN
//! The process test of the probe: the first process whose executable name is executableName
/** The compare ignores letter case. No such process: runs is false and processId is 0.
**/
cc3DMouse::DriverState cc3DMouseFindProcess(const QString& executableName);
#endif
