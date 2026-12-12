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

// The process residency outlives the file-scope statics of qCC_db that own meshes (#112 final review I1).
// The normal symbol of a plane is such a static (ccPlanarEntityInterface.cpp): it is built before the first call of
// ccGLProcessMemoryResidency(), so it is destroyed after it, when the program exits. Its reservations must still
// find a live residency then. A destroyed residency has no symptom in a release build (MSVC clears the vector);
// a debug build asserts in the erase of the destroyed list. So this program fails at exit in a debug build only.
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccPlane.h>

// Local
#include "GLTestHarness.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <memory>

class TestGLResidencyExit : public QObject
{
	Q_OBJECT

  private slots:
	//! A plane drawn with its normal: the normal symbol (a static mesh of qCC_db) holds reservations until the exit
	void planeNormalSymbolHoldsReservationsAtExit()
	{
		auto h = std::make_unique<GLTestHarness>();
		if (!h->create())
		{
			CC_GL_SKIP();
		}
		{
			ccPlane plane(2.0f, 2.0f);
			plane.showNormalVector(true);
			plane.setVisible(true);
			plane.setEnabled(true);
			const QImage image = RenderWithViewRule(*h, plane);
			QVERIFY(!image.isNull());
			QVERIFY(GLTestHarness::DrawnFraction(image) > 0.0);
			// the normal symbol drew: its holders are in the process residency
			QVERIFY(!ccGLProcessMemoryResidency().snapshot().empty());
			h->makeCurrent();
		}

		// the end of the context releases the buffers of the normal symbol (#262): the harness ends with its checks
		// on. The symbol itself, with its reservations, stays until the exit: the subject of this program
		h.reset();
		QVERIFY(!QTest::currentTestFailed());
	}
};

QTEST_MAIN(TestGLResidencyExit)
#include "TestGLResidencyExit.moc"
