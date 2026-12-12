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


// Compile probes of the rule of #267: the GPU memory residency finds its objects by a key of its own type
// (ccGLResidencyKey), never by a number. Only the residency makes a key (ccGLMemoryResidency::NewKey), each key is
// new, and a key has no copy. So a unique ID (ccObject::getUniqueID, which several objects can share: the helpers of
// the clip box all have 0) cannot name an object of the residency.
// CC_PROBE_CASE chooses one piece of code. No build makes the targets of this file: each test builds its own
// (CheckCompileRefused.cmake). Case 0 must compile, so a refusal of another case comes from its fault only.

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccHObject.h>

// Local
#include "ResidencyKeyLookAlike.h"

// System
#include <cstdint>

#if CC_PROBE_CASE == 0

//! The uses of a key that the rule allows
std::uint64_t Probe(ccGLMemoryResidency& residency, ccHObject& object)
{
	// a holder with no object of the DB tree: the residency gives it a new key
	ccGLMemoryReservation alone(residency);
	// a holder of an object: it joins the key of the object, on purpose
	ccGLMemoryReservation ofObject(residency, object.glResidencyKey());
	// a key of its own, from the residency
	const ccGLResidencyKey key = ccGLMemoryResidency::NewKey();
	ccGLMemoryReservation  ofKey(residency, key);
	// the name of a key (ccGLResidencyKey::Id) reads and acts on the object of the key; it makes no holder
	const ccGLResidencyKey::Id name = alone.key();
	residency.evictOwnerNow(name);
	residency.setRankOf(object.glResidencyKey(), 1);
	return residency.bytesOf(name) + residency.bytesOf(key) + residency.bytesOf(object.glResidencyKey());
}

#elif CC_PROBE_CASE == 1

//! The fault of before #267: a number is the key of a holder
void Probe(ccGLMemoryResidency& residency)
{
	ccGLMemoryReservation holder(residency, 7);
}

#elif CC_PROBE_CASE == 2

//! The fault of before #267: the unique ID of an object is the key of its holder
void Probe(ccGLMemoryResidency& residency, const ccHObject& object)
{
	ccGLMemoryReservation holder(residency, object.getUniqueID());
}

#elif CC_PROBE_CASE == 3

//! A read of the residency by a number
std::uint64_t Probe(const ccGLMemoryResidency& residency)
{
	return residency.bytesOf(7);
}

#elif CC_PROBE_CASE == 4

//! A release of an object of the residency by a unique ID: it would release every object with that unique ID
void Probe(ccGLMemoryResidency& residency, const ccHObject& object)
{
	residency.evictOwnerNow(object.getUniqueID());
}

#elif CC_PROBE_CASE == 5

//! A rank given by a unique ID
void Probe(ccGLMemoryResidency& residency, const ccHObject& object)
{
	residency.setRankOf(object.getUniqueID(), 1);
}

#elif CC_PROBE_CASE == 6

//! A key made by hand: only the residency makes one
void Probe()
{
	ccGLResidencyKey key;
}

#elif CC_PROBE_CASE == 7

//! A key made from a number
void Probe()
{
	ccGLResidencyKey key(7);
}

#elif CC_PROBE_CASE == 8

//! The name of a key made from a number
void Probe()
{
	ccGLResidencyKey::Id name(7);
}

#elif CC_PROBE_CASE == 9

//! A copy of a key: two owners of one key
void Probe()
{
	const ccGLResidencyKey key = ccGLMemoryResidency::NewKey();
	ccGLResidencyKey       copy(key);
}

#elif CC_PROBE_CASE == 10

//! A holder made from the name of a key: only a key itself lets a holder join its object
void Probe(ccGLMemoryResidency& residency)
{
	ccGLMemoryReservation first(residency);
	ccGLMemoryReservation second(residency, first.key());
}

#elif CC_PROBE_CASE == 11

//! The control: case 1 with the look-alike of the holder of before #267, which takes a number. The compiler accepts it
void Probe(ResidencyOfBefore267& residency)
{
	ReservationOfBefore267 holder(residency, 7);
}

#else
#error "CC_PROBE_CASE is 0 to 11"
#endif
