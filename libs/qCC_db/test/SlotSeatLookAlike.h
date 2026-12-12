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

// Qt
#include <QOpenGLBuffer>

//! Look-alike of ccGLBufferSlot with the fault of before #273: any code can build one (the control of the seat probes)
/** The slot of before #273 had a public default constructor. A class could hold one with no entry of the list of
    the GPU stores, and the "Refresh GPU cache" command did not reach its buffer. The control builds a class with
    this slot and no seat: the compiler accepts it, so the check "the compiler refuses a slot with no seat" fails.
**/
class SlotOfBefore273
{
  public:
	// the fault: no seat is asked for
	SlotOfBefore273() = default;

	SlotOfBefore273(const SlotOfBefore273&)            = delete;
	SlotOfBefore273& operator=(const SlotOfBefore273&) = delete;

  private:
	QOpenGLBuffer m_buffer;
};
