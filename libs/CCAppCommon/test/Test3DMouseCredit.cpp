// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// The 3D mouse SDK credit of the About boxes (spec, "SDK license and the public contribution", section 2 of the SDK license).
// CC_TEST_3DMOUSE_NAVLIB: the test build has OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB on.

// CCAppCommon
#include <cc3DMouseCredit.h>

// Qt
#include <QObject>
#include <QString>
#include <QTest>

class Test3DMouseCredit : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void creditTextWithOption()
	{
#ifdef CC_TEST_3DMOUSE_NAVLIB
		// the text of the SDK license, as the plan gives it ("Global Constraints")
		const QString expected = QString::fromUtf8(u8"3D input device development tools and related technology are provided under license from 3Dconnexion. "
		                                           u8"\u00A9 3Dconnexion 1992 - 2025. All rights reserved.");
		QCOMPARE(cc3DMouseSdkCredit(), expected);
#else
		QVERIFY(cc3DMouseSdkCredit().isEmpty());
#endif
	}
};

QTEST_GUILESS_MAIN(Test3DMouseCredit)
#include "Test3DMouseCredit.moc"
