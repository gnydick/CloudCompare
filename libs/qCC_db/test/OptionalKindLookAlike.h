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


// qCC_db
#include <ccMeshGLCache.h>

class QString;

//! Look-alike of ccMeshIndexCache with the fault of before #168: 'prepare' takes a mask of any index kinds
/** The 'prepare' of before #168 took 'unsigned kindBits', and its build asked the budget through
    ccGLMemoryReservation::reserveFor, which can name eviction targets. A mask with a Moving kind was then an ask for
    an optional buffer that can evict. The control gives this 'prepare' such a mask: the compiler accepts it, so the
    check "the compiler refuses a Moving kind in the prepare that can evict" fails.
**/
class IndexCacheOfBefore168
{
  public:
	// the fault: any mask, with a Moving kind too
	ccMeshCachePrepare prepare(QOpenGLFunctions_2_1* gl, unsigned kindBits, const ccMeshSequenceInputs& inputs, QString& warning);
};
