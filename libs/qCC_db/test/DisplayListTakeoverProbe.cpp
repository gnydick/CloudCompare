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

// Compile probes of a rule of #272: a draw of the GPU buffers of an octree (ccOctreeGLCache) takes the display list
// of the old path that it takes the place of, and the name of a display list is reachable by no caller. So a draw
// of the cached path cannot leave the list out, and no code can delete the list or drop its name on its own.
// CC_PROBE_CASE chooses one piece of code. No build makes the targets of this file: each test builds its own
// (CheckCompileRefused.cmake). Case 0 must compile, so the refusal of the other cases comes from their fault only.

// qCC_db
#include <ccGLDisplayList.h>
#include <ccOctreeGLCache.h>

//! A draw of a later change
bool DrawOfALaterChange(ccOctreeGLCache& cache, QOpenGLFunctions_2_1* gl, ccGLDisplayList<int>& list)
{
#if CC_PROBE_CASE == 0
	// the draw names the list that it takes the place of
	return cache.drawPoints(gl, 1, ccOctreeCellColor::None, false, nullptr, ccGLDisplayListTakeover::Of(list));
#elif CC_PROBE_CASE == 1
	// the draw names no list: the list of the old path would stay in GL
	return cache.drawPoints(gl, 1, ccOctreeCellColor::None, false, nullptr);
#elif CC_PROBE_CASE == 2
	// the name of the list, taken by hand: the list could be deleted with its name kept
	GLuint name = list.m_name;
	gl->glDeleteLists(name, 1);
	return cache.drawPoints(gl, 1, ccOctreeCellColor::None, false, nullptr, ccGLDisplayListTakeover::OfNoList());
#endif
}
