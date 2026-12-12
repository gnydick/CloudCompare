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


// Compile probes of the rule of #168 (B5 of #118): a buffer of an optional kind (a Moving kind of the mesh index
// cache) takes the room only. Its ask never makes another object give way. The ask that can evict
// (ccMeshIndexCache::prepare and peakBytes with ccMeshRequiredKinds) cannot name an optional kind: no number is a
// set of required kinds, and no optional kind makes one. The optional kinds are built only from a hold
// (ccMeshOptionalHold), which only ccMeshIndexCache::reserveOptional makes, when the kinds fit the room.
// CC_PROBE_CASE chooses one piece of code. No build makes the targets of this file: each test builds its own
// (CheckCompileRefused.cmake). Case 0 must compile, so a refusal of another case comes from its fault only.

// qCC_db
#include <ccMeshGLCache.h>

// Local
#include "OptionalKindLookAlike.h"

// Qt
#include <QString>

// System
#include <optional>
#include <utility>

using Kind   = ccMeshBufferKind;
using Layout = ccMeshBufferFill::Layout;

#if CC_PROBE_CASE == 0

//! The uses that the rule allows: a draw asks for its still kinds (that ask can evict), then for its optional kinds
ccMeshCachePrepare Probe(ccMeshIndexCache& cache, QOpenGLFunctions_2_1* gl, const ccMeshSequenceInputs& inputs, QString& warning)
{
	// the still kinds: by name, or from the still sequence of the draw
	const ccMeshRequiredKinds byName = ccMeshRequiredKinds::Of<Kind::TrianglesIndexed, Kind::WireIndexedKept>();
	const ccMeshRequiredKinds still  = ccMeshRequiredKinds::OfSequence(inputs.stillSequence(), false, Layout::Indexed);
	std::uint64_t             peak   = 0;
	if (cache.peakBytes(still | byName, inputs, peak, warning) != ccMeshCachePrepare::Ready)
	{
		return ccMeshCachePrepare::SourceCheckFailed;
	}
	// the optional kinds: only with the hold of reserveOptional, which a 'prepare' takes as an rvalue
	std::optional<ccMeshOptionalHold> hold = cache.reserveOptional(still, ccMeshOptionalKinds::OfMoving(false, Layout::Indexed), inputs);
	if (hold)
	{
		return cache.prepare(gl, std::move(*hold), warning);
	}
	return cache.prepare(gl, still, inputs, warning);
}

#elif CC_PROBE_CASE == 1

//! The fault of before #168: a mask with a Moving kind goes to the 'prepare' that can evict
ccMeshCachePrepare Probe(ccMeshIndexCache& cache, QOpenGLFunctions_2_1* gl, const ccMeshSequenceInputs& inputs, QString& warning)
{
	return cache.prepare(gl, ccMeshBufferBit(Kind::TrianglesIndexedMoving), inputs, warning);
}

#elif CC_PROBE_CASE == 2

//! A set of required kinds with a Moving kind, by name
ccMeshRequiredKinds Probe()
{
	return ccMeshRequiredKinds::Of<Kind::TrianglesIndexed, Kind::TrianglesIndexedMoving>();
}

#elif CC_PROBE_CASE == 3

//! A set of required kinds made from a number: the number can hold the bit of a Moving kind
ccMeshRequiredKinds Probe()
{
	return ccMeshRequiredKinds(ccMeshBufferBit(Kind::TrianglesIndexedMoving));
}

#elif CC_PROBE_CASE == 4

//! The peak of a mask with a Moving kind: a draw gives that peak to the reserve of the family, which can evict
ccMeshCachePrepare Probe(ccMeshIndexCache& cache, const ccMeshSequenceInputs& inputs, std::uint64_t& peak, QString& warning)
{
	return cache.peakBytes(ccMeshBufferBit(Kind::TrianglesIndexedMoving), inputs, peak, warning);
}

#elif CC_PROBE_CASE == 5

//! The optional kinds go to the 'prepare' that can evict
ccMeshCachePrepare Probe(ccMeshIndexCache& cache, QOpenGLFunctions_2_1* gl, const ccMeshSequenceInputs& inputs, QString& warning)
{
	return cache.prepare(gl, ccMeshOptionalKinds::OfMoving(false, Layout::Indexed), inputs, warning);
}

#elif CC_PROBE_CASE == 6

//! The optional kinds join a set of required kinds
ccMeshRequiredKinds Probe()
{
	return ccMeshRequiredKinds::Of<Kind::TrianglesIndexed>() | ccMeshOptionalKinds::OfMoving(false, Layout::Indexed);
}

#elif CC_PROBE_CASE == 7

//! The required kind of the Moving sequence
ccMeshRequiredKinds Probe()
{
	return ccMeshRequiredKinds::OfSequence(ccMeshSequence::Moving, false, Layout::Indexed);
}

#elif CC_PROBE_CASE == 8

//! A still sequence made by hand from the Moving sequence
ccMeshStillSequence Probe()
{
	return ccMeshStillSequence(ccMeshSequence::Moving);
}

#elif CC_PROBE_CASE == 9

//! A hold made by hand: no reserveOptional gave the room
ccMeshCachePrepare Probe(ccMeshIndexCache& cache, QOpenGLFunctions_2_1* gl, const ccMeshSequenceInputs& inputs, QString& warning)
{
	ccMeshOptionalHold hold(ccMeshBufferBit(Kind::TrianglesIndexedMoving), inputs);
	return cache.prepare(gl, std::move(hold), warning);
}

#elif CC_PROBE_CASE == 10

//! A copy of a hold: a hold is made for one build
void Probe(const ccMeshOptionalHold& hold)
{
	ccMeshOptionalHold copy(hold);
}

#elif CC_PROBE_CASE == 11

//! A 'prepare' of a hold that its caller keeps (no rvalue): a hold is made for one build
ccMeshCachePrepare Probe(ccMeshIndexCache& cache, QOpenGLFunctions_2_1* gl, ccMeshOptionalHold& hold, QString& warning)
{
	return cache.prepare(gl, hold, warning);
}

#elif CC_PROBE_CASE == 12

//! The control: case 1 with the look-alike of the index cache of before #168, which takes a mask. The compiler accepts it
ccMeshCachePrepare Probe(IndexCacheOfBefore168& cache, QOpenGLFunctions_2_1* gl, const ccMeshSequenceInputs& inputs, QString& warning)
{
	return cache.prepare(gl, ccMeshBufferBit(Kind::TrianglesIndexedMoving), inputs, warning);
}

#else
#error "CC_PROBE_CASE is 0 to 12"
#endif
