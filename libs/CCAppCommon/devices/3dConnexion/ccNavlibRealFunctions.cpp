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

#include "ccNavlibFunctions.h"

// Windows
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace
{
	//! TDxNavLib.dll loads (Review Focus 1: the driver runs, but its navlib does not load)
	/** The driver installs the library (measured: C:\Windows\System32). The stub of TDxNavLib.lib loads it by name;
	    this test loads it the same way, then gives it back: the stub holds its own reference.
	**/
	bool LibraryPresent()
	{
		// no error dialog box for a library that does not load; the mode of this thread only, restored after the load
		DWORD      previousMode = 0;
		const BOOL modeSet      = SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &previousMode);
		const HMODULE library   = LoadLibraryW(L"TDxNavLib.dll");
		if (modeSet)
		{
			SetThreadErrorMode(previousMode, nullptr);
		}
		if (!library)
		{
			return false;
		}
		FreeLibrary(library);
		return true;
	}
} // namespace

const ccNavlibFunctions& ccNavlibRealFunctions()
{
	static const ccNavlibFunctions Functions{&navlib::NlCreate,
	                                         &navlib::NlClose,
	                                         &navlib::NlReadValue,
	                                         &navlib::NlWriteValue,
	                                         &navlib::NlGetType,
	                                         &LibraryPresent};
	return Functions;
}
