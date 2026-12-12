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

// The GL names that the fork added to a 3D view, after the end of the OpenGL context of the view (#276)
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
// The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
//
// Qt ends the context of a QOpenGLWidget and creates a new one when the widget goes to another top-level window,
// unless the application attribute Qt::AA_ShareOpenGLContexts is set. The application sets it (ccApplicationBase);
// this test program does not, so the view of the test gets a second context (TestWindowLeavesParent has the case
// of the application).
// The name of a display list of the first context means nothing in the second one, or it is the name of a list of
// another owner there. The test gives the name to a list of its own in the second context, before the view makes
// any call in it. The view must leave that list alone.
//
// What the test can reach in the second context is the release of the GL state of the view (uninitializeGL, the
// first step of the end of a view). A view cannot paint there (upstream code, measured in #81 and again here):
// - the texts of a view are textures of the first context: the first text of a second context stops the program
//   in ccGLWindowInterface::renderText;
// - the view holds the GL functions of the first context (m_glExtFunc), and each frame buffer object of the view
//   holds them too: the first paint of a second context stops the program at their first use.
// So the view of the test makes no paint in its second context, and the test deletes the frame buffer objects of
// the view before the first context ends (the end of the view would use them). The draw of the list in a second
// context has its tests on the type of the list: TestGLContextDisplayList.

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>

// qCC_db
#include <ccHObject.h>
#include <ccPointCloud.h>

// qCC_db tests
#include "WindowTestHelpers.h"

#include <DisplayListNames.h>
#include <GLTestHarness.h>
#include <TestControl.h>

// Qt
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions_2_1>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QVBoxLayout>

// System
#include <functional>
#include <memory>
#include <optional>
#include <set>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint (ms)
	constexpr int WaitMs = 10000;
	//! Half size of the box of the sphere of the pivot symbol at the picture centre (pixels): its radius is 10 pixels
	constexpr int SphereBoxHalfSize = 12;

	//! Number of yellow pixels in the box of the sphere of the pivot symbol (the lit sphere, not the axis lines)
	int YellowOfSphere(const QImage& image)
	{
		int count = 0;
		for (int y = image.height() / 2 - SphereBoxHalfSize; y <= image.height() / 2 + SphereBoxHalfSize; ++y)
			for (int x = image.width() / 2 - SphereBoxHalfSize; x <= image.width() / 2 + SphereBoxHalfSize; ++x)
			{
				const QColor c = image.pixelColor(x, y);
				if (c.red() > 150 && c.green() > 150 && c.blue() < 100)
				{
					++count;
				}
			}
		return count;
	}

	//! The view of the test: a ccGLWindow that counts its contexts, gives the test the first turn in each one,
	//! and paints in its first context only
	class TestWindow : public ccGLWindow
	{
	  public:
		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		//! Calls of QOpenGLWidget::initializeGL: Qt makes one for each context of the widget
		int contextStarts() const
		{
			return m_contextStarts;
		}

		//! Deletes the frame buffer objects of the view, with its context current (see the head of the file)
		void removeFrameBuffers()
		{
			doMakeCurrent();
			removeFBO();
		}

		//! Releases the GL state of the view in its current context, as the end of a view does first (ccGLWindow::~ccGLWindow)
		void releaseGLState()
		{
			uninitializeGL();
			if (bareListName != 0)
			{
				// the look-alike of a control: the release of a bare list name, as the view code of before #276
				if (QOpenGLFunctions_2_1* gl = DisplayListNames::CurrentGL())
				{
					gl->glDeleteLists(bareListName, 1);
				}
				bareListName = 0;
			}
		}

		//! Control only (#274): a list name that this view holds as a bare number, and deletes at the release of its GL state
		GLuint bareListName = 0;

		//! Called at the start of each context of the widget, with that context current, before any other call of the view in it
		std::function<void()> atContextStart;

	  protected:
		void initializeGL() override
		{
			++m_contextStarts;
			if (atContextStart)
			{
				atContextStart();
			}
			ccGLWindow::initializeGL();
		}

		void paintGL() override
		{
			// no paint in a second context: see the head of the file
			if (m_contextStarts == 1)
			{
				ccGLWindow::paintGL();
			}
		}

	  private:
		int m_contextStarts = 0;
	};

	//! A 3D view inside a parent window, with a scene tree that holds one cloud, and the pivot symbol at the view centre
	/** The view draws the pivot symbol only with a scene tree. The box of the cloud gives the depth of the view volume. **/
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

		HostedView()
		{
			host.reset(new QWidget);
			host->resize(ViewWidth, ViewHeight);
			auto* layout = new QVBoxLayout(host.get());
			layout->setContentsMargins(0, 0, 0, 0);
			QSurfaceFormat format = TestWindowFormat();
			win                   = new TestWindow(&format);
			layout->addWidget(win);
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

		~HostedView()
		{
			m_spy.reset();
			if (win)
			{
				if (win->getOpenGLContext())
				{
					win->doMakeCurrent(); // the cloud owns GL objects
				}
				win->setSceneDB(nullptr);
			}
			m_sceneRoot.removeChild(m_cloud.get());
			m_cloud.reset();
			delete win.data();
		}

		HostedView(const HostedView&)            = delete;
		HostedView& operator=(const HostedView&) = delete;

		//! The camera on +Z, 40 units from the pivot at the origin (setSceneDB changes the camera: call it after)
		void setCamera()
		{
			ccViewportParameters params = win->getViewportParameters();
			params.perspectiveView      = false;
			params.objectCenteredView   = true;
			params.viewMat.toIdentity();
			params.setPivotPoint(CCVector3d(0, 0, 0), false);
			params.setCameraCenter(CCVector3d(0, 0, 40), true);
			win->setViewportParameters(params);
		}

		//! "Use VBOs" of this view: off, the display list of the sphere of the pivot symbol draws
		void setUseVBOs(bool state)
		{
			ccGui::ParamStruct params = win->getDisplayParameters();
			params.useVBOs            = state;
			win->setDisplayParameters(params, true);
		}

		//! Shows the parent window and waits for the first 3D paint of the view
		bool showHostAndPaint()
		{
			setCamera();
			shownHost = ShownTestWindow::OffScreen(*host);
			return shownHost && waitPaintAfter(0);
		}

		//! The view leaves its parent and is shown as a window of its own: Qt ends its context and gives it a new one
		/** \return false when the view has no new context after its show **/
		bool takeViewOutOfHost()
		{
			const int starts = win->contextStarts();
			win->removeFrameBuffers();
			host->layout()->removeWidget(win);
			win->setParent(nullptr);
			win->resize(ViewWidth, ViewHeight);
			shownView = ShownTestWindow::OffScreen(*win);
			return shownView && QTest::qWaitFor([this, starts]()
			                                    { return win->contextStarts() > starts; },
			                                    WaitMs);
		}

		//! One 3D paint now (QOpenGLWidget::grabFramebuffer paints at once)
		bool paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			win->grabFramebuffer();
			return m_spy->count() > count;
		}

		//! The picture of one 3D paint, in a buffer of its own (the size of the view, no text)
		QImage picture()
		{
			return win->renderToImage(1.0f, false, true, true);
		}

	  private:
		bool waitPaintAfter(qsizetype count)
		{
			return QTest::qWaitFor([this, count]()
			                       { return m_spy->count() > count; },
			                       WaitMs);
		}

		ccHObject                     m_sceneRoot;
		std::unique_ptr<ccPointCloud> m_cloud;
		std::unique_ptr<QSignalSpy>   m_spy;
	};
} // namespace

//! The GL names that the fork added to a 3D view, after the end of the context of the view (needs an OpenGL context)
class TestWindowContextEnd : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir m_settingsDir;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowContextEnd"));
	}

	//! The display list of the sphere of the pivot symbol (#210) is of the context that made it:
	//! in the next context of the view, the release of the GL state of the view does not delete a list with that name
	void sphereListOfAnEndedContextIsNotUsedAgain()
	{
		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
		}
		// the subject is a view that gets a second context
		QVERIFY2(!QCoreApplication::testAttribute(Qt::AA_ShareOpenGLContexts), "With Qt::AA_ShareOpenGLContexts the view keeps its context");

		HostedView view;
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);

		// first context: the sphere draws from GPU buffers, so the view has no display list of the sphere
		view.setUseVBOs(true);
		QVERIFY2(view.showHostAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		QCOMPARE(view.win->contextStarts(), 1);
		const QPointer<QOpenGLContext> firstContext = view.win->getOpenGLContext();
		QVERIFY(firstContext);
		view.win->doMakeCurrent();
		const std::set<GLuint> listsWithoutSphere = DisplayListNames::Live();

		// the backup: the display list of the sphere draws
		view.setUseVBOs(false);
		QVERIFY(view.paintNow());
		view.win->doMakeCurrent();
		const std::set<GLuint> listsWithSphere = DisplayListNames::Live();
		const std::set<GLuint> sphereLists     = DisplayListNames::Added(listsWithoutSphere, listsWithSphere);
		// positive control: the test reads the name of the display list of the sphere from GL, and the list draws the sphere
		QCOMPARE(sphereLists.size(), size_t(1));
		const GLuint sphereListName = *sphereLists.begin();
		QVERIFY2(YellowOfSphere(view.picture()) > 100, "The display list of the first context does not draw the sphere");
		// in one context, the list stays: a second paint makes no list and deletes none, and the sphere is in the picture
		QVERIFY(view.paintNow());
		view.win->doMakeCurrent();
		QVERIFY(DisplayListNames::Live() == listsWithSphere);
		QVERIFY(YellowOfSphere(view.picture()) > 100);

		// second context: the name of the sphere list of the first context is the name of a list of the test
		// (an empty list), made before any call of the view in the context
		std::set<GLuint> listsOfTheTest;
		view.win->atContextStart = [&listsOfTheTest, sphereListName]()
		{
			listsOfTheTest = DisplayListNames::MakeUpTo(sphereListName, [](QOpenGLFunctions_2_1*) {});
		};
		QVERIFY2(view.takeViewOutOfHost(), "The view has no second context after it left its parent");
		view.win->atContextStart = nullptr;
		// positive controls: the first context ended, the view has a second one, and the name is a list of the test in it
		QVERIFY2(firstContext.isNull(), "The first context of the view did not end");
		QCOMPARE(view.win->contextStarts(), 2);
		QVERIFY2(listsOfTheTest.count(sphereListName) == 1, "The test could not make a list with the name of the sphere list of the first context");
		view.win->doMakeCurrent();
		QVERIFY(DisplayListNames::Live().count(sphereListName) == 1);

		// Control (TestWindowContextEndBareNameControl): a look-alike view that holds the name of its sphere list
		// as a bare number, as the view code of before #276
		if (TestControl::Is("view-with-a-bare-list-name"))
		{
			view.win->bareListName = sphereListName;
		}

		// the release of the GL state of the view, in the second context
		view.win->releaseGLState();
		view.win->doMakeCurrent();
		QVERIFY2(DisplayListNames::Live().count(sphereListName) == 1, "The view deleted a display list that it did not make: the list of its second context with the name of the sphere list of its first context");

		// the lists of the test go with the test
		DisplayListNames::Delete(listsOfTheTest);
	}

	//! In its own context, the view deletes the display list of the sphere: at a resize (the next paint makes a new
	//! one), and at the release of its GL state
	/** Control (TestWindowContextEndListLeftControl): one more list in the context of the view at the release. **/
	void sphereListIsDeletedInItsContext()
	{
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
		}

		HostedView view;
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		view.setUseVBOs(true);
		QVERIFY2(view.showHostAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
		view.win->doMakeCurrent();
		const std::set<GLuint> listsWithoutSphere = DisplayListNames::Live();

		view.setUseVBOs(false);
		QVERIFY(view.paintNow());
		view.win->doMakeCurrent();
		// positive control: the list of the sphere is in GL
		QCOMPARE(DisplayListNames::Added(listsWithoutSphere, DisplayListNames::Live()).size(), size_t(1));

		// a resize releases the pivot symbol: no list of the sphere until the next paint, one after it
		view.host->resize(ViewWidth + 40, ViewHeight + 30);
		QVERIFY(QTest::qWaitFor([&view]()
		                        { return static_cast<const QWidget*>(view.win.data())->width() == ViewWidth + 40; },
		                        WaitMs));
		view.setCamera();
		QVERIFY(view.paintNow());
		view.win->doMakeCurrent();
		QVERIFY2(DisplayListNames::Live().size() == listsWithoutSphere.size() + 1, "A resize left the display list of the sphere of the former size in GL");
		QVERIFY2(YellowOfSphere(view.picture()) > 100, "The view does not draw the sphere after a resize");

		// the release of the GL state: no list of the view is left
		std::set<GLuint> oneMore;
		if (TestControl::Is("list-left-in-the-context"))
		{
			view.win->doMakeCurrent();
			const std::set<GLuint> live = DisplayListNames::Live();
			oneMore                     = DisplayListNames::MakeUpTo(live.empty() ? 1 : *live.rbegin() + 1, [](QOpenGLFunctions_2_1*) {});
		}
		view.win->releaseGLState();
		view.win->doMakeCurrent();
		const std::set<GLuint> left = DisplayListNames::Live();
		DisplayListNames::Delete(oneMore);
		QVERIFY2(left.empty(), qPrintable(QString("%1 display list(s) left in the context of the view after the release of its GL state").arg(left.size())));
	}
};

QTEST_MAIN(TestWindowContextEnd)
#include "TestWindowContextEnd.moc"
