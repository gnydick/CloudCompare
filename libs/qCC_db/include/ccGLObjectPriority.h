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

// Local
#include "ccGLMemoryResidency.h"
#include "qCC_db.h"

// System
#include <cstdint>
#include <vector>

class ccHObject;

//! The place of an object in the GPU priority list (#112): its metadata 'gpuRank' (smaller = more important)
/** A missing key, a value that is not an integer type (a string, a double), a rank outside +-2^62, or a rank that a holder of another
    object with an earlier key already has (rankTakenByOther; ccHObject::glResidencyKey): the object goes to the bottom of the list.
    That rank (bottomRank()) is written to the metadata and noted in the residency. So no two objects tie.
**/
QCC_DB_LIB_API std::int64_t ccGLRankOf(ccHObject& object, ccGLMemoryResidency& residency);

//! Puts the object above every rank seen (topRank()) and writes it
QCC_DB_LIB_API void ccGLMoveToTop(ccHObject& object, ccGLMemoryResidency& residency);

//! Puts the object below every rank seen (bottomRank()) and writes it
QCC_DB_LIB_API void ccGLMoveToBottom(ccHObject& object, ccGLMemoryResidency& residency);

//! Writes the ranks 1..n in the order of 'ordered' (a null entry is skipped and takes no rank)
/** The holders of each object take the rank at once (ccGLMemoryResidency::setRankOf). **/
QCC_DB_LIB_API void ccGLSetRankOrder(const std::vector<ccHObject*>& ordered, ccGLMemoryResidency& residency);
