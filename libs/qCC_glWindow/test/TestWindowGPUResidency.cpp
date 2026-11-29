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

// The frame of the GPU memory residency is one paint of one view (#112 final review I2, Ruling 16):
// two views that paint in turn do not let the draw order pick the winner, and a stereo paint is one frame.
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// The views are shown on the screen: the test needs real paints.

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// System
#include <memory>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint (ms)
	constexpr int WaitMs = 5000;
	//! Paints of each view in the two-view test
	constexpr int Rounds = 10;

	//! One 3D view on the screen, with its own objects
	class View
	{
	  public:
		ccGLWindow* win = nullptr;

		explicit View(int x)
		{
			QSurfaceFormat format = TestWindowFormat();
			win                   = new ccGLWindow(&format, nullptr, true);
			win->setWindowFlag(Qt::FramelessWindowHint, true);
			win->resize(ViewWidth, ViewHeight);
			win->move(x, 0);
			win->setAutoPickPivotAtCenter(false); // the pivot stays at the box centre (view rule)
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
		}

		~View()
		{
			m_spy.reset();
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent(); // the clouds own GL objects
			}
			for (ccHObject* object : m_objects)
			{
				win->removeFromOwnDB(object);
			}
			delete win;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		//! Adds an object to the view (the caller keeps it); the objects draw in the order of their addition
		void add(ccHObject* object)
		{
			win->addToOwnDB(object);
			m_objects.push_back(object);
		}

		bool show()
		{
			win->show();
			if (!QTest::qWaitForWindowExposed(win, WaitMs))
			{
				return false;
			}
			return QTest::qWaitFor([this]()
			                       { return m_spy->count() > 0; },
			                       WaitMs);
		}

		//! One 3D paint now (QOpenGLWidget::grabFramebuffer paints at once). \return the draw3D calls of the paint
		qsizetype paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() - count;
		}

	  private:
		std::vector<ccHObject*>     m_objects;
		std::unique_ptr<QSignalSpy> m_spy;
	};

	//! Mono or stereo, perspective, camera on +Z looking down -Z; then the view rule (FitViewToObjects)
	QString FitPerspective(ccGLWindow& win)
	{
		ccViewportParameters params = win.getViewportParameters();
		params.perspectiveView      = true;
		params.objectCenteredView   = true;
		params.viewMat.toIdentity();
		win.setViewportParameters(params);
		return FitViewToObjects(win);
	}
} // namespace

class TestWindowGPUResidency : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir      m_settingsDir;
	ccGui::ParamStruct m_savedParams;

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowGPUResidency"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		GLTestHarness harness;
		if (!harness.create())
		{
			CC_GL_SKIP();
		}
		ccGLDrawStats::SetEnabled(true);
		m_savedParams = ccGui::Parameters();
	}

	void cleanup()
	{
		ccGui::Set(m_savedParams);
		ccGLProcessMemoryResidency().budget().setLimit(ccGLMemoryBudget::FallbackLimit);
	}

	void cleanupTestCase()
	{
		ccGLDrawStats::SetEnabled(false);
	}

	//! Two views paint in turn (A, B, A, B: a camera link). In A, H is placed above L; they do not fit together, and L
	//! draws first. H becomes resident and stays; L does not upload its buffers again at each paint of A.
	void twoViewsInTurnKeepHigherResident()
	{
		std::unique_ptr<ccPointCloud> low  = GridCloud("L", 100, 2); // 20,000 points
		std::unique_ptr<ccPointCloud> high = GridCloud("H", 100, 2);
		QVERIFY(low && high);
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		ccGLSetRankOrder({high.get(), low.get()}, residency); // H above L

		View a(0);
		View b(ViewWidth + 10); // no object: its paints only count as frames
		a.add(low.get());       // drawn first
		QVERIFY2(a.show(), "No 3D paint of view A");
		QVERIFY2(b.show(), "No 3D paint of view B");
		{
			const QString why = FitPerspective(*a.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		// L alone, with the fallback budget: the bytes of one cloud
		QVERIFY(a.paintNow() > 0);
		const std::uint64_t cloudBytes = residency.bytesOf(low->getUniqueID());
		QVERIFY2(cloudBytes > 0, "positive control: L is not on the cached path");
		const std::uint64_t others = residency.budget().inUse() - cloudBytes;

		// room for one cloud and a half: H and L do not fit together
		ccGui::ParamStruct params  = ccGui::Parameters();
		params.cloudGPUBudgetBytes = others + cloudBytes + cloudBytes / 2;
		ccGui::Set(params);
		a.add(high.get()); // drawn after L
		{
			const QString why = FitPerspective(*a.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		for (int round = 0; round < Rounds; ++round)
		{
			QVERIFY(a.paintNow() > 0);
			const std::uint64_t builds   = a.win->lastDrawStats().bytesBufferBuilds;
			const std::uint64_t highHeld = residency.bytesOf(high->getUniqueID());
			const std::uint64_t lowHeld  = residency.bytesOf(low->getUniqueID());
			const QString       state    = QString("paint %1 of A: H holds %2, L holds %3, built %4 (one cloud: %5)").arg(round + 1).arg(highHeld).arg(lowHeld).arg(builds).arg(cloudBytes);
			qInfo("%s", qPrintable(state));
			QVERIFY2(residency.budget().inUse() <= residency.budget().limit(), qPrintable(state));
			if (round >= 2)
			{
				// from the second paint of A on, H holds its bytes and L holds none; from the third on, nothing is built
				QVERIFY2(highHeld == cloudBytes, qPrintable(state));
				QVERIFY2(lowHeld == 0, qPrintable(state));
				QVERIFY2(builds == 0, qPrintable(state));
			}
			QVERIFY(b.paintNow() > 0);
		}
	}

	//! A stereo paint draws the 3D scene twice (one per eye), and is one frame of the residency
	void stereoPaintIsOneFrame()
	{
		std::unique_ptr<ccPointCloud> cloud = GridCloud("stereo", 50, 2);
		QVERIFY(cloud);
		View view(0);
		view.add(cloud.get());
		QVERIFY2(view.show(), "No 3D paint of the view");
		{
			const QString why = FitPerspective(*view.win);
			QVERIFY2(why.isEmpty(), qPrintable("View rule: " + why));
		}

		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		std::uint64_t        before    = residency.frame();
		QCOMPARE(view.paintNow(), qsizetype(1)); // positive control: a mono paint
		QCOMPARE(residency.frame(), before + 1);

		ccGLWindowInterface::StereoParams stereo;
		stereo.glassType = ccGLWindowInterface::StereoParams::RED_BLUE;
		QVERIFY(view.win->enableStereoMode(stereo));
		before = residency.frame();
		QCOMPARE(view.paintNow(), qsizetype(2)); // positive control: one draw of the scene per eye
		QCOMPARE(residency.frame(), before + 1);
		view.win->disableStereoMode();
	}
};

int main(int argc, char** argv)
{
	// as the application (ccApplicationBase): every GL context of the process shares its objects
	QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
	QApplication           app(argc, argv);
	TestWindowGPUResidency test;
	QTEST_SET_MAIN_SOURCE_PATH
	return QTest::qExec(&test, argc, argv);
}

#include "TestWindowGPUResidency.moc"
