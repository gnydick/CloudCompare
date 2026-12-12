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
#include <QByteArray>
#include <QtGlobal>

//! The control of a test (#274): a run of the test against a look-alike that has the fault that the test names
/** A test asks whether its run is a control, by name. In a control, the test puts a look-alike of its own (test
    code) in the place of the subject, and its check must fail. cc_add_control_test (ControlTests.cmake) adds the
    run: it sets CC_TEST_CONTROL to the name, and it fails when the test does not fail with the message of the check.
    With no CC_TEST_CONTROL, no control runs: the test has its subject.
**/
namespace TestControl
{
	//! Whether this run is the control 'name'
	inline bool Is(const char* name)
	{
		return qgetenv("CC_TEST_CONTROL") == QByteArray(name);
	}
} // namespace TestControl
