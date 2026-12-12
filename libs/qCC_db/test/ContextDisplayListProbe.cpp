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

// Compile probes of a rule of #276: the name of the display list of a ccGLContextDisplayList is reachable by no
// caller. So no code can replay or delete the list by its number, in a context that does not own it.
// CC_PROBE_CASE chooses one piece of code. No build makes the targets of this file: each test builds its own
// (CheckCompileRefused.cmake). Case 0 must compile, so the refusal of the other case comes from its fault only.

// qCC_db
#include <ccGLContextDisplayList.h>

//! A draw of a later change
void DrawOfALaterChange(ccGLContextDisplayList& list, QOpenGLFunctions_2_1* gl)
{
#if CC_PROBE_CASE == 0
	// the one way to the picture of the list
	static_cast<void>(list.call([gl]()
	                            { gl->glLineWidth(2.0f); }));
	list.free();
#elif CC_PROBE_CASE == 1
	// the name of the list, taken by hand: it could be replayed or deleted in a context that does not own it
	auto* name = list.m_list.current();
	gl->glCallList(name->id);
#endif
}
