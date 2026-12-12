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

// Auto-pick of the pivot after a 3D view leaves its parent window, as the exclusive full screen does (#81)
// (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
// text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
// The view is shown on the screen: the test needs real paints.
//
// The exclusive full screen of the view (ccGLWindowInterface::toggleExclusiveFullScreen) takes the view out of its
// parent with QWidget::setParent(nullptr), then shows it with another size. The test does the same two steps, and
// shows the view through ShownTestWindow: the real full screen would cover the screen and take the keyboard focus.
//
// Qt creates the context of a QOpenGLWidget again when the widget goes to another top-level window, unless the
// application attribute Qt::AA_ShareOpenGLContexts is set. The application sets it (ccApplicationBase), and this
// test program sets it too: the view keeps its context, and the GL objects of the auto-pick stay valid.
// Without the attribute (measured, #81): the first paint of the view in its new context stops the program in
// ccGLWindowInterface::renderText (the textures of its texts are of the former context). So no test of a view
// can paint after its context is created again. The GL objects of the auto-pick after the end of their context:
// TestGLAsyncDepthRead and TestGLContextBound.
//
// This test is a pin (#274): it holds a state that has no defect. With the attribute set, the view keeps its context,
// and the auto-pick works after the view left its parent. No fault of the product is known that makes it fail, and
// it has no control. It fails when that state changes (the attribute goes, or Qt creates the context again anyway).

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccLog.h>
#include <ccPlane.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QApplication>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLFunctions_2_1>
#include <QOpenGLVersionFunctionsFactory>
#include <QPointer>
#include <QSignalSpy>
#include <QStringList>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>
#include <QVBoxLayout>
#include <QWidget>

// System
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	//! Size of the view in its parent (Qt pixels)
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Size of the view as a window of its own (another size, as a full screen has)
	constexpr int AloneWidth  = 400;
	constexpr int AloneHeight = 300;
	//! Longest wait for a request to end, or for a paint (ms)
	constexpr int WaitMs = 5000;
	//! Largest name of a GL query object that LiveQueryObjectCount reads
	constexpr GLuint QueryNameScanLimit = 1024;

	//! Size of the plane at the view centre, and its Z
	constexpr PointCoordinateType CentrePlaneSize = 10;
	constexpr double              CentrePlaneZ    = 0.0;
	//! Size and place of the second plane (off the centre ray): the box centre of the scene is then not on the first plane
	constexpr PointCoordinateType FarPlaneSize = 2;
	constexpr double              FarPlaneXY   = 3.0;
	constexpr double              FarPlaneZ    = -10.0;
	//! Z of the box centre of the scene: the pivot of the view rule (FitViewToObjects)
	constexpr double BoxCentreZ = (CentrePlaneZ + FarPlaneZ) / 2;

	//! Takes every pending GL error of the current context. \return the first one, or GL_NO_ERROR
	GLenum TakeGLError()
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		if (!context)
		{
			return GL_INVALID_OPERATION;
		}
		GLenum first = GL_NO_ERROR;
		for (int i = 0; i < 32; ++i)
		{
			const GLenum error = context->functions()->glGetError();
			if (error == GL_NO_ERROR)
			{
				break;
			}
			if (first == GL_NO_ERROR)
			{
				first = error;
			}
		}
		return first;
	}

	//! Number of query objects of the current context, as GL itself reports them (glIsQuery); -1 with no 2.1 functions
	/** Query objects are never shared: a count above 0 proves that this context made one.
	    Unchecked here: a query object with a name above QueryNameScanLimit is not counted.
	**/
	int LiveQueryObjectCount()
	{
		QOpenGLContext* context = QOpenGLContext::currentContext();
		auto*           gl      = context ? QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_2_1>(context) : nullptr;
		if (!gl)
		{
			return -1;
		}
		int count = 0;
		for (GLuint name = 1; name <= QueryNameScanLimit; ++name)
		{
			if (gl->glIsQuery(name) == GL_TRUE)
			{
				++count;
			}
		}
		return count;
	}

	//! Keeps the texts of the GL errors that the view writes to the log, while it lives (it is the ccLog instance then)
	/** The view reads the GL error of its context at the end of its steps (ccGLWindowInterface::logGLError) and
	    writes a message with the text "OpenGL error": a glGetError of the test after the paint does not see that error.
	**/
	class GLErrorLog : public ccLog
	{
	  public:
		GLErrorLog()
		{
			ccLog::RegisterInstance(this);
		}
		~GLErrorLog() override
		{
			ccLog::RegisterInstance(nullptr);
		}

		void logMessage(const Message& message) override
		{
			if (message.text.contains("OpenGL error"))
			{
				errors << message.text;
			}
		}

		QStringList errors;
	};

	//! The view of the test: a ccGLWindow, built as ccGLWindow::Create builds its window (same surface format)
	class TestWindow : public ccGLWindow
	{
	  public:
		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		static TestWindow* Create()
		{
			QSurfaceFormat format = TestWindowFormat();
			return new TestWindow(&format);
		}

		bool requestPending() const
		{
			return autoPickRequestPending();
		}

		//! Calls of QOpenGLWidget::initializeGL: Qt makes one for each context of the widget
		int contextStarts() const
		{
			return m_contextStarts;
		}

	  protected:
		void initializeGL() override
		{
			++m_contextStarts;
			ccGLWindow::initializeGL();
		}

	  private:
		int m_contextStarts = 0;
	};

	QString VectorText(const CCVector3d& v)
	{
		return QString("(%1, %2, %3)").arg(v.x, 0, 'g', 12).arg(v.y, 0, 'g', 12).arg(v.z, 0, 'g', 12);
	}

	//! A 3D view inside a parent window, on the screen, with a plane at the view centre
	class HostedView
	{
	  public:
		//! The parent window (the place of the view before the test takes it out)
		std::unique_ptr<QWidget> host;
		//! The view. The test owns it: it has no parent after takeViewOutOfHost.
		QPointer<TestWindow> win;
		//! The shown windows, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shownHost;
		std::optional<ShownTestWindow> shownView;

		//! \param desktop the proof of a desktop: the parent window and the view are shown on the screen (#79)
		explicit HostedView(const TestDesktop& desktop)
		    : m_desktop(desktop)
		{
			host.reset(new QWidget);
			host->setWindowFlag(Qt::FramelessWindowHint, true);
			host->resize(ViewWidth, ViewHeight);
			host->move(0, 0);
			auto* layout = new QVBoxLayout(host.get());
			layout->setContentsMargins(0, 0, 0, 0);
			win = TestWindow::Create();
			layout->addWidget(win);
			win->setAutoPickPivotAtCenter(true);
			m_spy.reset(new QSignalSpy(win->signalEmitter(), &ccGLWindowSignalEmitter::drawing3D));
		}

		~HostedView()
		{
			m_spy.reset();
			clearScene();
			delete win.data();
		}

		HostedView(const HostedView&)            = delete;
		HostedView& operator=(const HostedView&) = delete;

		//! Puts the two planes in the view (the former ones go)
		void setScene()
		{
			clearScene();
			auto add = [this](PointCoordinateType size, double x, double y, double z)
			{
				ccGLMatrix trans;
				trans.setTranslation(CCVector3(static_cast<PointCoordinateType>(x), static_cast<PointCoordinateType>(y), static_cast<PointCoordinateType>(z)));
				m_planes.emplace_back(new ccPlane(size, size, &trans));
				win->addToOwnDB(m_planes.back().get());
			};
			add(CentrePlaneSize, 0, 0, CentrePlaneZ);
			add(FarPlaneSize, FarPlaneXY, FarPlaneXY, FarPlaneZ);
		}

		//! Removes the planes, with the context of the view current (they own GL objects of it)
		void clearScene()
		{
			if (!win)
			{
				return;
			}
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent();
			}
			for (auto& plane : m_planes)
			{
				win->removeFromOwnDB(plane.get());
			}
			m_planes.clear();
		}

		//! Shows the parent window on the screen and waits for the first 3D paint of the view
		bool showHostAndPaint()
		{
			shownHost = ShownTestWindow::OnScreen(m_desktop, *host, WaitMs);
			return shownHost && waitPaintAfter(0);
		}

		//! The two steps of the exclusive full screen: the view leaves its parent, then is shown with another size
		/** \return false when the view is not on the screen, or made no 3D paint after its show
		 **/
		bool takeViewOutOfHostAndPaint()
		{
			const qsizetype count = m_spy->count();
			host->layout()->removeWidget(win);
			win->setParent(nullptr);
			win->setWindowFlag(Qt::FramelessWindowHint, true);
			win->resize(AloneWidth, AloneHeight);
			win->move(0, 0);
			shownView = ShownTestWindow::OnScreen(m_desktop, *win, WaitMs);
			return shownView && waitPaintAfter(count);
		}

		//! Mono, perspective, camera on +Z looking down -Z; then the view rule (FitViewToObjects)
		QString fitView()
		{
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = true;
			params.objectCenteredView   = true;
			params.viewMat              = ccGLMatrixd();
			win->setViewportParameters(params);
			return FitViewToObjects(*win);
		}

		//! One 3D paint now, with no buffer swap and no event loop (QOpenGLWidget::grabFramebuffer paints at once)
		bool paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() > count;
		}

		//! Runs the event loop until no request is pending (the poll timer or a paint ends it)
		bool waitRequestEnds()
		{
			return QTest::qWaitFor([this]()
			                       { return !win->requestPending(); },
			                       WaitMs);
		}

		CCVector3d pivot() const
		{
			return win->getViewportParameters().getPivotPoint();
		}

	  private:
		bool waitPaintAfter(qsizetype count)
		{
			return QTest::qWaitFor([this, count]()
			                       { return m_spy->count() > count; },
			                       WaitMs);
		}

		std::vector<std::unique_ptr<ccPlane>> m_planes;
		//! The proof of a desktop
		TestDesktop m_desktop;
		std::unique_ptr<QSignalSpy>           m_spy;
	};

	//! One auto-pick of the view in its current context: the view rule, one paint, the end of the request
	/** The checks, in order:
	    - the view rule puts the pivot at the box centre of the scene (z = BoxCentreZ), off the plane of the centre;
	    - the paint starts one asynchronous request, and makes no synchronous read;
	    - the request ends;
	    - the view wrote no GL error to the log, and its context holds none;
	    - the context of the view holds one query object: the one of the request (ccGLAsyncDepthRead makes one, the
	      view makes no other, and a query object is of one context only: the request ran on a GL object of this context);
	    - the pivot is on the plane of the centre (z = CentrePlaneZ), on the centre ray.
	    \return empty when each check holds; else the first one that fails
	**/
	QString AutoPickFault(HostedView& view)
	{
		GLErrorLog log;
		view.win->doMakeCurrent();
		TakeGLError();

		const QString viewRule = view.fitView();
		if (!viewRule.isEmpty())
		{
			return "view rule: " + viewRule;
		}
		const CCVector3d start = view.pivot();
		if (std::abs(start.z - BoxCentreZ) > 1.0e-6)
		{
			return "the pivot of the view rule is not at the box centre: " + VectorText(start);
		}

		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
		if (!view.paintNow())
		{
			return "no 3D paint";
		}
		const ccGLDrawStats& stats = view.win->lastDrawStats();
		if (stats.pickRequestsStarted != 1 || stats.pickReadsSynchronous != 0)
		{
			return QString("the paint started %1 request(s) and made %2 synchronous read(s)").arg(stats.pickRequestsStarted).arg(stats.pickReadsSynchronous);
		}
		const bool ended = view.waitRequestEnds();

		view.win->doMakeCurrent();
		const GLenum error = TakeGLError();
		if (!log.errors.isEmpty())
		{
			return QString("%1 GL error(s) in the log; the first: %2").arg(log.errors.size()).arg(log.errors.first());
		}
		if (error != GL_NO_ERROR)
		{
			return QString("GL error 0x%1").arg(error, 0, 16);
		}
		if (!ended)
		{
			return "the request did not end";
		}
		const int queries = LiveQueryObjectCount();
		if (queries != 1)
		{
			return QString("%1 query object(s) in the context of the view, not the one of the request").arg(queries);
		}

		// the centre pixel is at most 1 pixel from the axis; a pixel is 2 * distance / height wide at most (field of view <= 90 degrees)
		const CCVector3d picked    = view.pivot();
		const double     distance  = (view.win->getViewportParameters().getCameraCenter() - CCVector3d(0, 0, CentrePlaneZ)).norm();
		const double     tolerance = 4.0 * distance / view.win->glHeight();
		if (std::abs(picked.z - CentrePlaneZ) > 1.0e-3 || std::hypot(picked.x, picked.y) > tolerance)
		{
			return "the pivot is not on the plane of the centre, on the centre ray: " + VectorText(picked);
		}
		return {};
	}
} // namespace

//! Auto-pick of the pivot after the view leaves its parent window (needs an OpenGL context)
class TestWindowLeavesParent : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir               m_settingsDir;
	std::unique_ptr<HostedView> m_view;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowLeavesParent"));

		// as the application: see the head of the file
		QVERIFY(QCoreApplication::testAttribute(Qt::AA_ShareOpenGLContexts));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
		}
		CC_NEED_DESKTOP(desktop);

		ccGLDrawStatsSink::OpenMemory(0); // the statistics on; the tests read the record of the view, not the lines
		m_view.reset(new HostedView(desktop));
		m_view->setScene();
		QVERIFY2(m_view->showHostAndPaint(), "No 3D paint of the view");
	}

	void cleanupTestCase()
	{
		m_view.reset();
		ccGLDrawStatsSink::Close();
		ccGLWindowInterface::SetAsyncAutoPickEnabled(true);
	}

	//! The parent window never has the keyboard focus of the desktop (#255)
	void hostTakesNoKeyboardFocus()
	{
		QVERIFY(m_view && m_view->shownHost);
		const QString why = m_view->shownHost->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! The view leaves its parent window (as the exclusive full screen does): it keeps its context,
	//! and the auto-pick still runs with no GL error and gives the pivot of the pick
	/** A pin of the state that keeps #81 out of the application, not a test of the fix of #81: the view has no
	    new context here. It fails when the view gets one (the attribute is gone, or Qt changes its rule).
	**/
	void autoPickAfterTheViewLeavesItsParent()
	{
		QVERIFY2(m_view && m_view->win, "No view");
		HostedView& view = *m_view;

		// positive control: in the parent window, the checks of AutoPickFault pass (twice: the second pick uses the objects again)
		QCOMPARE(AutoPickFault(view), QString());
		QCOMPARE(AutoPickFault(view), QString());

		// a request is pending when the view leaves its parent
		QVERIFY(view.paintNow());
		QVERIFY(view.win->requestPending());

		const QPointer<QOpenGLContext> firstContext = view.win->getOpenGLContext();
		QVERIFY(firstContext);
		QCOMPARE(view.win->contextStarts(), 1);

		QVERIFY2(view.takeViewOutOfHostAndPaint(), "No 3D paint of the view after it left its parent");
		QVERIFY(!view.win->parentWidget());
		QCOMPARE(view.win->asWidget()->size(), QSize(AloneWidth, AloneHeight));

		// the view keeps its context: Qt made no other one
		QVERIFY2(!firstContext.isNull(), "Qt destroyed the context of the view");
		QCOMPARE(view.win->getOpenGLContext(), firstContext.data());
		QCOMPARE(view.win->contextStarts(), 1);

		QCOMPARE(AutoPickFault(view), QString());
		QCOMPARE(AutoPickFault(view), QString());
	}

	//! The view as a window of its own never has the keyboard focus of the desktop either (#255)
	void viewAloneTakesNoKeyboardFocus()
	{
		QVERIFY(m_view && m_view->shownView);
		const QString why = m_view->shownView->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}
};

int main(int argc, char** argv)
{
	// as the application (ccApplicationBase): every GL context of the process shares its objects
	QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
	QApplication           app(argc, argv);
	TestWindowLeavesParent test;
	QTEST_SET_MAIN_SOURCE_PATH
	return QTest::qExec(&test, argc, argv);
}

#include "TestWindowLeavesParent.moc"
