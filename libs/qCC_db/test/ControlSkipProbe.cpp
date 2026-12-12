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

// A QTest program for the tests of CheckTestFailsAt.cmake (#274): one function that is skipped, as a GL test on a
// machine with no GL context, and one function of a program whose initTestCase is skipped (argument of the run:
// the environment variable CC_SKIP_PROBE_INIT=1). No other test reads it.

// Qt
#include <QObject>
#include <QTest>

class ControlSkipProbe : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void initTestCase()
	{
		if (qgetenv("CC_SKIP_PROBE_INIT") == "1")
		{
			QSKIP("the probe skips its whole run");
		}
	}

	void skipped()
	{
		QSKIP("the probe skips this function");
	}

	void passes()
	{
		QVERIFY(true);
	}
};

QTEST_APPLESS_MAIN(ControlSkipProbe)
#include "ControlSkipProbe.moc"
