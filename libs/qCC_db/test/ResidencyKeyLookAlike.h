#pragma once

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


// System
#include <cstdint>

//! Look-alike of ccGLMemoryResidency for the control of the key probes (ResidencyKeyProbe.cpp): it has no part here
class ResidencyOfBefore267
{
};

//! Look-alike of ccGLMemoryReservation with the fault of before #267: a number names the object of the holder
/** The holder of before #267 took 'std::uint64_t ownerId', and the caches gave it ccObject::getUniqueID(). Two objects
    with one unique ID (the helpers of the clip box: 0) were then one object of the residency. The control builds this
    holder from a number: the compiler accepts it, so the check "the compiler refuses a number as a key" fails.
**/
class ReservationOfBefore267
{
  public:
	// the fault: any number is a key
	explicit ReservationOfBefore267(ResidencyOfBefore267& residency, std::uint64_t ownerId)
	    : m_residency(residency)
	    , m_ownerId(ownerId)
	{
	}

	ReservationOfBefore267(const ReservationOfBefore267&)            = delete;
	ReservationOfBefore267& operator=(const ReservationOfBefore267&) = delete;

  private:
	ResidencyOfBefore267& m_residency;
	std::uint64_t         m_ownerId;
};
