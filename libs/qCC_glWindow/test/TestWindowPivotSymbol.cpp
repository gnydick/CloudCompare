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

// The sphere of the pivot symbol draws from GPU buffers, with the look of the mesh shader; the display list is its backup,
// with the look of before (#210)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccGenericMesh.h>
#include <ccHObject.h>
#include <ccPointCloud.h>
#include <ccSphere.h>

// qCC_db tests
#include <GLCacheTestAccess.h>
#include <GLTestHarness.h>

#include "WindowTestHelpers.h"

// Qt
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint (ms)
	constexpr int WaitMs = 10000;

	//! Bytes of the GPU buffers that the process holds in its GPU memory budget
	std::uint64_t BytesInUse()
	{
		return ccGLProcessMemoryResidency().budget().inUse();
	}

	//! Half size of the box of the sphere at the picture centre (pixels): the radius of the sphere is 10 pixels, plus a margin
	constexpr int SphereBoxHalfSize = 12;

	//! Whether a pixel is in the box of the sphere of a picture
	bool InSphereBox(const QImage& image, int x, int y)
	{
		return std::abs(x - image.width() / 2) <= SphereBoxHalfSize && std::abs(y - image.height() / 2) <= SphereBoxHalfSize;
	}

	//! Which pixels a comparison reads
	enum class Region
	{
		All,
		SphereBox,       //!< the box of the sphere only
		OutsideSphereBox //!< the rest: the circles, the scene, the texts
	};

	//! Number of pixels of a region that differ between two pictures (-1: not the same size or format)
	int DifferingPixels(const QImage& a, const QImage& b, Region region = Region::All)
	{
		if (a.size() != b.size() || a.format() != b.format())
		{
			return -1;
		}
		int count = 0;
		for (int y = 0; y < a.height(); ++y)
			for (int x = 0; x < a.width(); ++x)
			{
				if (region != Region::All && InSphereBox(a, x, y) != (region == Region::SphereBox))
				{
					continue;
				}
				if (a.pixel(x, y) != b.pixel(x, y))
				{
					++count;
				}
			}
		return count;
	}

	//! The yellow pixels of the box of the sphere (the lit sphere, not the axis lines that cross it)
	struct YellowPixels
	{
		int count    = 0; //!< all of them
		int zeroBlue = 0; //!< of them: blue channel at 0
	};

	YellowPixels YellowOfSphere(const QImage& image)
	{
		YellowPixels yellow;
		for (int y = image.height() / 2 - SphereBoxHalfSize; y <= image.height() / 2 + SphereBoxHalfSize; ++y)
			for (int x = image.width() / 2 - SphereBoxHalfSize; x <= image.width() / 2 + SphereBoxHalfSize; ++x)
			{
				const QColor c = image.pixelColor(x, y);
				if (c.red() > 150 && c.green() > 150 && c.blue() < 100)
				{
					++yellow.count;
					if (c.blue() == 0)
					{
						++yellow.zeroBlue;
					}
				}
			}
		return yellow;
	}

	//! REGRESSION PIN (#210, copied from the run of 2026-12-03, NVIDIA GeForce RTX 4090, device pixel ratio 1.5):
	//! the pixels of the box of the sphere that differ between the GPU cache picture and the display list picture.
	/** It is not an expectation from the design, and it is not coverage: another driver or pixel ratio can give another count.
	    The looks themselves have independent checks (CheckLooks).
	 **/
	constexpr int PinnedSpherePixelsThatDiffer = 316;

	//! The two looks of the sphere, and what the two paths share (owner ruling of 2026-12-03 on #210: "A. accept shader look")
	/** - GPU cache: the look of every lit mesh on the shader path. The program multiplies the color of the sphere by the light,
	      so the yellow sphere (blue = 0) has no blue.
	    - display list: the fixed-function look of the glBegin path, as before #210. The ambient and specular terms are added
	      to the color, so each sphere pixel has some blue.
	    - outside the box of the sphere, the two pictures are the same: the circles and the axis lines draw the same on both paths.
	    \return an empty text, or the first check that fails
	 **/
	QString CheckLooks(const QImage& fromBuffers, const QImage& fromList)
	{
		if (DifferingPixels(fromBuffers, fromList, Region::OutsideSphereBox) != 0)
		{
			return QString("%1 pixels differ outside the box of the sphere").arg(DifferingPixels(fromBuffers, fromList, Region::OutsideSphereBox));
		}
		const YellowPixels buffers = YellowOfSphere(fromBuffers);
		const YellowPixels list    = YellowOfSphere(fromList);
		if (buffers.count <= 100 || buffers.zeroBlue != buffers.count)
		{
			return QString("GPU cache picture: %1 yellow pixels, %2 with no blue (the shader look has no blue)").arg(buffers.count).arg(buffers.zeroBlue);
		}
		if (list.count <= 100 || list.zeroBlue != 0)
		{
			return QString("display list picture: %1 yellow pixels, %2 with no blue (the fixed-function look has some blue)").arg(list.count).arg(list.zeroBlue);
		}
		return {};
	}

	//! The view of the tests: a ccGLWindow, plus access to a protected state that no public function gives
	class TestWindow : public ccGLWindow
	{
	  public:
		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
		}

		//! The path of the last draw of the sphere of the pivot symbol (None: the view holds no sphere, its display list draws)
		ccGenericMesh::DrawPath pivotSpherePath() const
		{
			return m_pivotSphere ? m_pivotSphere->lastDrawPath() : ccGenericMesh::DrawPath::None;
		}
	};

	//! One 3D view (not on the screen) with a scene tree that holds one cloud (the 8 corners of a box), and the pivot at the view centre
	/** The view draws the pivot symbol only with a scene tree. The box of the cloud gives the depth of the view volume:
	    it holds the whole symbol.
	 **/
	class View
	{
	  public:
		TestWindow* win = nullptr;
		//! The shown view, with the check of the keyboard focus rule
		std::optional<ShownTestWindow> shown;

		View()
		{
			QSurfaceFormat format = TestWindowFormat();
			win                   = new TestWindow(&format);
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
			releaseScene();
			delete win;
		}

		//! Takes the scene out of the view and deletes its cloud: the GPU buffers of the cloud go back
		void releaseScene()
		{
			if (!m_cloud)
			{
				return;
			}
			if (win->getOpenGLContext())
			{
				win->doMakeCurrent(); // the cloud owns GL objects
			}
			win->setSceneDB(nullptr);
			m_sceneRoot.removeChild(m_cloud.get());
			m_cloud.reset();
		}

		View(const View&)            = delete;
		View& operator=(const View&) = delete;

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

		bool showAndPaint()
		{
			setCamera();
			shown = ShownTestWindow::OffScreen(*win);
			if (!shown)
			{
				return false;
			}
			return QTest::qWaitFor([this]()
			                       { return m_spy->count() > 0; },
			                       WaitMs);
		}

		//! "Use VBOs" of this view
		void setUseVBOs(bool state)
		{
			ccGui::ParamStruct params = win->getDisplayParameters();
			params.useVBOs            = state;
			win->setDisplayParameters(params, true);
		}

		//! One 3D paint now (QOpenGLWidget::grabFramebuffer paints at once). \return the picture (null: no 3D paint)
		QImage paintNow()
		{
			const qsizetype count = m_spy->count();
			win->deprecate3DLayer();
			QImage image = win->grabFramebuffer();
			return m_spy->count() > count ? image : QImage();
		}

		//! The picture of one 3D paint, in a buffer of its own (the size of the view, no text)
		/** Not QOpenGLWidget::grabFramebuffer: the blended lines of the symbol leave an alpha below 1 in the buffer of the view,
		    and the buffer of the widget keeps a part of its last picture there (before #210 too). Two paints then differ.
		 **/
		QImage picture()
		{
			return win->renderToImage(1.0f, false, true, true);
		}

	  private:
		ccHObject                     m_sceneRoot;
		std::unique_ptr<ccPointCloud> m_cloud;
		std::unique_ptr<QSignalSpy>   m_spy;
	};
} // namespace

//! The sphere of the pivot symbol: GPU buffers in the normal case, the display list as the backup (needs an OpenGL context)
class TestWindowPivotSymbol : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir         m_settingsDir;
	std::unique_ptr<View> m_view;

  private Q_SLOTS:
	void initTestCase()
	{
		// the view writes some settings (QSettings): they go to a temporary folder, not to the store of the user
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowPivotSymbol"));

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
		}

		m_view.reset(new View);
		m_view->win->setPivotVisibility(ccGLWindowInterface::PIVOT_HIDE);
		m_view->setUseVBOs(true);
		QVERIFY2(m_view->showAndPaint(), "No 3D paint of a view with Qt::WA_DontShowOnScreen");
	}

	void cleanupTestCase()
	{
		m_view.reset();
	}

	//! The view never has the keyboard focus of the desktop: a key that the person at the computer types never reaches it (#255)
	void viewTakesNoKeyboardFocus()
	{
		QVERIFY(m_view && m_view->shown);
		const QString why = m_view->shown->keyboardFocusFault();
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! With "Use VBOs" on, the sphere holds GPU buffers; with it off, the display list draws and no buffer is held
	void sphereDrawsFromGPUBuffers()
	{
		QVERIFY(m_view);
		View& view = *m_view;
		view.setUseVBOs(true);

		// the bytes of the scene alone, on both settings (the symbol is hidden)
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_HIDE);
		QVERIFY(!view.paintNow().isNull());
		const std::uint64_t sceneBytes = BytesInUse();
		view.setUseVBOs(false);
		QVERIFY(!view.paintNow().isNull());
		const std::uint64_t sceneBytesNoVBO = BytesInUse();
		view.setUseVBOs(true);
		QVERIFY(!view.paintNow().isNull());
		QCOMPARE(BytesInUse(), sceneBytes);

		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		QVERIFY(!view.paintNow().isNull());
		QVERIFY2(BytesInUse() > sceneBytes, "The pivot sphere holds no GPU buffer: it did not draw from the mesh GPU cache");

		// the backup: the display list draws, and the buffers of the sphere go back
		view.setUseVBOs(false);
		QVERIFY(!view.paintNow().isNull());
		QCOMPARE(BytesInUse(), sceneBytesNoVBO);

		// and back to the buffers
		view.setUseVBOs(true);
		QVERIFY(!view.paintNow().isNull());
		QVERIFY(BytesInUse() > sceneBytes);

		// a hidden symbol keeps its buffers for its next draw; the view gives them back when it closes (last test)
	}

	//! Each path keeps its own look: the shader look from the GPU cache, the look of before #210 from the display list
	void eachPathKeepsItsLook()
	{
		QVERIFY(m_view);
		View& view = *m_view;

		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_HIDE);
		view.setUseVBOs(true);
		const QImage hidden = view.picture();
		QVERIFY(!hidden.isNull());

		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		const QImage fromBuffers  = view.picture();
		const QImage fromBuffers2 = view.picture();
		QVERIFY(!fromBuffers.isNull());
		QCOMPARE(view.win->pivotSpherePath(), ccGenericMesh::DrawPath::Cached);

		// the backup, with no change of the draw of the scene: the mesh GPU caches are off (the cloud has its own switch)
		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
		const QImage fromList  = view.picture();
		const QImage fromList2 = view.picture();
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		QVERIFY(!fromList.isNull());
		QCOMPARE(view.win->pivotSpherePath(), ccGenericMesh::DrawPath::None);

		// positive control: the comparison sees the symbol
		QVERIFY2(DifferingPixels(hidden, fromList) > 100, "The picture does not show the pivot symbol");

		// each path gives one picture: two pictures of one state are the same
		QCOMPARE(DifferingPixels(fromBuffers, fromBuffers2), 0);
		QCOMPARE(DifferingPixels(fromList, fromList2), 0);

		const QString failure = CheckLooks(fromBuffers, fromList);
		QVERIFY2(failure.isEmpty(), qPrintable(failure));

		// regression pin, not coverage (see PinnedSpherePixelsThatDiffer)
		QCOMPARE(DifferingPixels(fromBuffers, fromList, Region::SphereBox), PinnedSpherePixelsThatDiffer);
	}

	//! A resize builds the sphere again (its radius in the symbol depends on the size of the view): each path keeps its look
	void eachPathKeepsItsLookAfterAResize()
	{
		QVERIFY(m_view);
		View& view = *m_view;
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		view.setUseVBOs(true);
		QVERIFY(!view.paintNow().isNull());

		view.win->resize(ViewWidth + 160, ViewHeight + 120);
		QCoreApplication::processEvents();
		view.setCamera();
		const QImage fromBuffers = view.picture();
		QVERIFY(!fromBuffers.isNull());

		ccGLCacheTestAccess::SetMeshCacheEnabled(false);
		const QImage        fromList  = view.picture();
		const std::uint64_t listBytes = BytesInUse();
		ccGLCacheTestAccess::SetMeshCacheEnabled(true);
		QVERIFY(!view.paintNow().isNull());
		const std::uint64_t bufferBytes = BytesInUse();
		view.win->resize(ViewWidth, ViewHeight);
		QCoreApplication::processEvents();
		QVERIFY(!fromList.isNull());

		QCOMPARE(fromBuffers.size(), fromList.size());
		QVERIFY(fromBuffers.width() > ViewWidth);
		// the sphere of the new size draws from GPU buffers too
		QVERIFY(bufferBytes > listBytes);

		const QString failure = CheckLooks(fromBuffers, fromList);
		QVERIFY2(failure.isEmpty(), qPrintable(failure));

		// regression pin, not coverage: the sphere has 10 pixels of radius at every size of the view
		QCOMPARE(DifferingPixels(fromBuffers, fromList, Region::SphereBox), PinnedSpherePixelsThatDiffer);
	}

	//! Last test: the release of the GL state of the view gives the buffers of the sphere back
	void zzClosedViewHoldsNoBuffer()
	{
		QVERIFY(m_view);
		View& view = *m_view;
		view.win->setPivotVisibility(ccGLWindowInterface::PIVOT_ALWAYS_SHOW);
		view.setUseVBOs(true);
		QVERIFY(!view.paintNow().isNull());

		// the bytes that stay without the scene are the bytes of the sphere
		view.releaseScene();
		QVERIFY(BytesInUse() > 0);

		m_view.reset();
		QCOMPARE(BytesInUse(), std::uint64_t(0));
	}
};

QTEST_MAIN(TestWindowPivotSymbol)
#include "TestWindowPivotSymbol.moc"
