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

// A program whose callback of the list of the GPU stores touches the list (#273, #33). It is no test:
// TestGLCacheList runs it as a child process (callbackThatTouchesTheListStopsTheProgram).
// use: GLCacheListReentryProbe <mode>
// builds-an-entry:  the release callback of an entry builds an entry
// ends-an-entry:    the release callback of an entry ends another entry
// calls-the-list:   the release callback of an entry calls ccGLCacheList::ReleaseAll
// counts-the-list:  the byte callback of an entry calls ccGLCacheList::Count
// leaves-the-list-alone: the callbacks touch no part of the list
// A callback runs with the mutex of the list held: each of the first four would wait for itself. The list stops the
// program (qFatal) before that, and the last line below is not printed. The last mode prints it and returns 0.
// 2: bad argument.

// qCC_db
#include <ccGLCacheList.h>

// System
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>

#ifdef _WIN32
#include <windows.h>
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
	// the stop of the program is the subject: no dialog of the system for it
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
	const char* mode   = (argc == 2 ? argv[1] : "");
	const bool  builds = std::strcmp(mode, "builds-an-entry") == 0;
	const bool  ends   = std::strcmp(mode, "ends-an-entry") == 0;
	const bool  calls  = std::strcmp(mode, "calls-the-list") == 0;
	const bool  counts = std::strcmp(mode, "counts-the-list") == 0;
	if (!builds && !ends && !calls && !counts && std::strcmp(mode, "leaves-the-list-alone") != 0)
	{
		std::fprintf(stderr, "use: GLCacheListReentryProbe builds-an-entry | ends-an-entry | calls-the-list | counts-the-list | leaves-the-list-alone\n");
		return 2;
	}

	int                                   releases = 0;
	std::unique_ptr<ccGLCacheList::Entry> other(new ccGLCacheList::Entry([]() {}));
	std::unique_ptr<ccGLCacheList::Entry> built;
	ccGLCacheList::Entry                  entry(
	    ccGLCacheList::Owner(),
	    [&]()
	    {
		    ++releases;
		    if (builds)
		    {
			    built.reset(new ccGLCacheList::Entry([]() {}));
		    }
		    if (ends)
		    {
			    other.reset();
		    }
		    if (calls)
		    {
			    ccGLCacheList::ReleaseAll();
		    }
	    },
	    [&]() -> std::size_t
	    {
		    return counts ? ccGLCacheList::Count() : 0;
	    });

	ccGLCacheList::ReleaseAll();
	const std::size_t bytes = ccGLCacheList::BytesHeld();

	std::printf("GLCacheListReentryProbe: the list ended its calls (%d release, %d bytes)\n", releases, static_cast<int>(bytes));
	std::fflush(stdout);
	return 0;
}
