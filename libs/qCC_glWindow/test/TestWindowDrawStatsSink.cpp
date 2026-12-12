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

// The per-paint draw statistics line of a 3D view goes to the statistics sink, never to the log (#275):
// the console of the application is the list of the lines of the log, and it lays out each of its lines again
// at each refresh, so one line per paint slows the application during a long run

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccHObject.h>
#include <ccLog.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <TestControl.h>

#include "WindowTestHelpers.h"

// Qt
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// System
#include <memory>
#include <optional>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint (ms)
	constexpr int WaitMs = 10000;
	//! Paints of a test
	constexpr int Paints = 25;

	//! The log of the test: it counts the lines that the log gets, as the console of the application gets them
	class CountingLog : public ccLog
	{
	  public:
		//! Lines of any text
		int lines = 0;
		//! Of 'lines': the lines with the mark of a statistics line
		int statisticsLines = 0;

	  protected:
		void logMessage(const Message& message) override
		{
			++lines;
			if (message.text.contains(QStringLiteral("[DrawStats]")))
			{
				++statisticsLines;
			}
		}
	};

	//! One 3D view (not on the screen) with a scene tree that holds one cloud (the 8 corners of a box)
	class View
	{
	  public:
		ccGLWindow* win = nullptr;
		//! The shown view, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		View()
		{
			QSurfaceFormat format = TestWindowFormat();
			win                   = new ccGLWindow(&format, nullptr, true);
			win->resize(ViewWidth, ViewHeight);
			// no camera write from the paint
			win->setAutoPickPivotAtCenter(false);
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));

			m_cloud.reset(new ccPointCloud("corners"));
			if (m_cloud->reserve(8))
			{
				for (int i = 0; i < 8; ++i)
				{
					m_cloud->addPoint(CCVector3((i & 1) ? 5 : -5, (i & 2) ? 5 : -5, (i & 4) ? 5 : -5));
				}
			}
			m_cloud->setDisplay(win);
			m_sceneRoot.addChild(m_cloud.get(), ccHObject::DP_NONE);
			win->setSceneDB(&m_sceneRoot);
		}

		~View()
		{
			m_spy.reset();
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent(); // the cloud owns GL objects
			}
			win->setSceneDB(nullptr);
			m_sceneRoot.removeChild(m_cloud.get());
			m_cloud.reset();
			delete win;
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

		bool showAndPaint()
		{
			shown = ShownTestWindow::OffScreen(*win);
			if (!shown)
			{
				return false;
			}
			return QTest::qWaitFor([this]()
			                       { return m_spy->count() > 0; },
			                       WaitMs);
		}

		//! One 3D paint now (QOpenGLWidget::grabFramebuffer paints at once). \return whether the view made a 3D paint
		bool paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() == count + 1;
		}

	  private:
		ccHObject                     m_sceneRoot;
		std::unique_ptr<ccPointCloud> m_cloud;
		std::unique_ptr<QSignalSpy>   m_spy;
	};
} // namespace

//! The route of the per-paint statistics line of a 3D view (needs an OpenGL context)
class TestWindowDrawStatsSink : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir         m_settingsDir;
	CountingLog           m_log;
	std::unique_ptr<View> m_view;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowDrawStatsSink"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
		}

		ccLog::RegisterInstance(&m_log);

		m_view.reset(new View);
		QVERIFY2(m_view->showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		// the first paints can give lines of their own to the log (the start of the GL state)
		QVERIFY(m_view->paintNow());
	}

	void cleanupTestCase()
	{
		ccGLDrawStatsSink::Close();
		m_view.reset();
		ccLog::RegisterInstance(nullptr);
	}

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		QVERIFY(m_view && m_view->shown);
		const QString why = m_view->shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! Positive control of the log of the test: an ordinary line reaches the log, and a line with the mark is counted
	void ordinaryLineReachesTheLog()
	{
		const int linesBefore           = m_log.lines;
		const int statisticsLinesBefore = m_log.statisticsLines;
		ccLog::Print(QStringLiteral("an ordinary line"));
		QCOMPARE(m_log.lines - linesBefore, 1);
		QCOMPARE(m_log.statisticsLines - statisticsLinesBefore, 0);
		ccLog::Print(QStringLiteral("[DrawStats] a line with the mark, from the test"));
		QCOMPARE(m_log.lines - linesBefore, 2);
		QCOMPARE(m_log.statisticsLines - statisticsLinesBefore, 1);
	}

	//! With the statistics on, each paint gives one line to the sink, and the paints give no line to the log
	/** Controls (#274):
	    - statistics-line-through-the-log: after each paint, the test gives a line with the mark to the log, as the
	      paint did before #275;
	    - paint-with-no-sink: the sink is closed before the paints, so no paint has a sink to write to.
	 **/
	void statisticsLinesGoToTheSinkOnly()
	{
		QVERIFY(m_view);
		// the ring keeps every line of the test
		ccGLDrawStatsSink::OpenMemory(Paints);
		if (TestControl::Is("paint-with-no-sink"))
		{
			ccGLDrawStatsSink::Close();
		}
		const int linesBefore           = m_log.lines;
		const int statisticsLinesBefore = m_log.statisticsLines;
		for (int i = 0; i < Paints; ++i)
		{
			QVERIFY(m_view->paintNow());
			if (TestControl::Is("statistics-line-through-the-log"))
			{
				ccLog::Print(QStringLiteral("[DrawStats] the line of a paint, through the log"));
			}
		}
		const std::uint64_t sinkLines   = ccGLDrawStatsSink::LinesWritten();
		const QStringList   memoryLines = ccGLDrawStatsSink::MemoryLines();
		// the record of the last paint: the paint counted its draw of the cloud
		const std::uint64_t lastDrawCalls = m_view->win->lastDrawStats().cloudDrawCalls;
		ccGLDrawStatsSink::Close();

		QVERIFY2(sinkLines == std::uint64_t(Paints), qPrintable(QString("the sink got %1 lines from %2 paints").arg(sinkLines).arg(Paints)));
		QCOMPARE(lastDrawCalls, std::uint64_t(1));
		QCOMPARE(memoryLines.size(), qsizetype(Paints));
		for (int i = 0; i < Paints; ++i)
		{
			// the line of each paint, in the order of the paints, with the count of its draw
			QVERIFY2(memoryLines[i].startsWith(QStringLiteral("[DrawStats] paint=%1 ms=").arg(i + 1)), qPrintable(memoryLines[i]));
			QVERIFY2(memoryLines[i].contains(QStringLiteral(" cloudDrawCalls=1 ")), qPrintable(memoryLines[i]));
		}

		const int statisticsLines = m_log.statisticsLines - statisticsLinesBefore;
		QVERIFY2(statisticsLines == 0, qPrintable(QString("the log got %1 statistics lines from %2 paints").arg(statisticsLines).arg(Paints)));
		// and no line of another text: the log does not grow with the paints
		QCOMPARE(m_log.lines - linesBefore, 0);
	}

	//! With the statistics off (the default), a paint writes no line and fills no record
	void statisticsOffWritesNothing()
	{
		QVERIFY(m_view);
		QVERIFY(!ccGLDrawStats::IsEnabled());
		const int linesBefore = m_log.lines;
		for (int i = 0; i < Paints; ++i)
		{
			QVERIFY(m_view->paintNow());
			QCOMPARE(m_view->win->lastDrawStats().cloudDrawCalls, std::uint64_t(0));
		}
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(0));
		QCOMPARE(m_log.lines - linesBefore, 0);
	}
};

QTEST_MAIN(TestWindowDrawStatsSink)
#include "TestWindowDrawStatsSink.moc"
