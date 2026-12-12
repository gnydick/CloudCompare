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
// The proof of a set material state, ccMeshMaterialState::Applied, comes from ccMeshMaterialState::apply only (#154).
// CC_PROBE_ROUTE:
// 0: the proof comes from 'apply'. The compiler must accept it (the control: each other name of the file is one that
//    a draw can use).
// 1: a draw makes a proof of its own, with no argument.
// 2: a draw makes a proof of its own, with braces (an aggregate has no constructor to refuse it).
// 3: a draw copies a proof (a proof of one run, kept for another).
// CC_PROBE_LOOKALIKE (a control, #274): the routes use a look-alike of the type with one fault
// (MeshMaterialStateLookAlike.h), not the real type. The answer of the compiler is then the other one.

#include <ccMeshMaterialState.h>

#if defined(CC_PROBE_LOOKALIKE)
#include "MeshMaterialStateLookAlike.h"
using ProbeState = LookAlike::ccMeshMaterialState;
#else
using ProbeState = ccMeshMaterialState;
#endif

//! A draw call that takes the proof, as the counted calls of ccGenericMesh.cpp do
static void ProbeDraw(const ProbeState::Applied&)
{
}

void MeshMaterialStateProbeDraw(ProbeState& state)
{
#if CC_PROBE_ROUTE == 0
	const ProbeState::Applied applied = state.apply(0);
	ProbeDraw(applied);
#elif CC_PROBE_ROUTE == 1
	static_cast<void>(state);
	const ProbeState::Applied applied;
	ProbeDraw(applied);
#elif CC_PROBE_ROUTE == 2
	static_cast<void>(state);
	ProbeDraw(ProbeState::Applied{});
#elif CC_PROBE_ROUTE == 3
	const ProbeState::Applied applied = state.apply(0);
	const ProbeState::Applied kept(applied);
	ProbeDraw(kept);
#endif
}
