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
#include <QtGlobal>

//! Progress of a byte count on a fixed range, for files of any size (#184)
/** A QProgressDialog range is an int: a byte count above 2^31 - 1 does not fit.
    Set the range to [0, Range] and the value to Value(bytesDone, bytesTotal).
**/
namespace ccByteProgress
{
	//! Upper end of the progress range (per mille)
	constexpr int Range = 1000;

	//! Progress of 'done' bytes out of 'total', in [0, Range]
	/** Clamped: total <= 0 or done <= 0 gives 0; done >= total gives Range.
	 **/
	inline int Value(qint64 done, qint64 total)
	{
		if (total <= 0 || done <= 0)
		{
			return 0;
		}
		if (done >= total)
		{
			return Range;
		}
		// long double: done * Range does not overflow for any qint64
		return static_cast<int>(static_cast<long double>(done) * Range / static_cast<long double>(total));
	}
} // namespace ccByteProgress
