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
#include <ccGLMemoryResidency.h>

// Qt
#include <QtGlobal>

// System
#include <cstddef>
#include <memory>
#include <vector>

//! Keys of the residency for the tests that name their objects by a small number (1, 2, 3...)
/** A test of the residency with no entity writes 'Key(1)' for its first object, 'Key(2)' for its second one... The
    keys are real keys (ccGLMemoryResidency::NewKey): Key(n) is one key for the whole test program, and Key(n) is made
    before Key(n + 1), so the name of Key(n) is smaller than the name of Key(n + 1) (the order that
    ccGLMemoryResidency::rankTakenByOther reads). A test asserts no number of a key.
    Key(n) makes every key up to n: n is a small number (at most Limit; a larger one stops the program).
    GUI thread only (the thread of the test functions).
**/
namespace ResidencyTestKeys
{
	//! The largest number of a key of the test program
	constexpr std::size_t Limit = 100000;

	//! The key number 'n' of the test program (n from 1 to Limit)
	inline const ccGLResidencyKey& Key(std::size_t n)
	{
		if (n == 0 || n > Limit)
		{
			qFatal("ResidencyTestKeys::Key: the number %llu is not from 1 to %llu", static_cast<unsigned long long>(n), static_cast<unsigned long long>(Limit));
		}
		struct Slot
		{
			const ccGLResidencyKey key = ccGLMemoryResidency::NewKey();
		};
		static std::vector<std::unique_ptr<Slot>> s_keys;
		while (s_keys.size() < n)
		{
			s_keys.push_back(std::make_unique<Slot>());
		}
		return s_keys[n - 1]->key;
	}
} // namespace ResidencyTestKeys
