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

// The paint of a move that stops, with the auto-pick of the pivot on (#235, owner 2026-12-04):
// one 3D pass with no LOD draws the whole cloud, the pick of that pass sets the pivot, and the pass draws the
// pivot at its new place. No LOD cycle follows. The next move uses LOD again.
// The cloud of the tests is not in GPU memory ("use VBOs" off), so a still paint with LOD needs an LOD cycle.
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	constexpr int ViewWidth  = 320;
	constexpr int ViewHeight = 240;
	//! Longest wait for a paint, for an LOD structure, or for a still view (ms)
	constexpr int WaitMs = 30000;
	//! A view with no paint for this time, no LOD cycle in progress and no pending pick is still (ms)
	/** An LOD cycle paints its next level 50 ms or less after a level; the poll of a pick comes after 16 ms.
	 **/
	constexpr int QuietMs = 400;
	//! Clouds above this size take the LOD path (the application default is 50 million)
	constexpr unsigned MinLODCloudSize = 1000;
	//! The near layer of the cloud: LayerPoints x LayerPoints points at z = NearZ, 10 units wide
	/** The cloud has 2 million points: above MAX_POINT_COUNT_PER_LOD_RENDER_PASS (1,048,576), so one LOD pass
	    cannot draw it all, and the full picture with LOD needs several passes.
	**/
	constexpr unsigned LayerPoints = 1400;
	//! The far layer: FarLayerPoints x FarLayerPoints points at z = FarZ, 10 units wide
	constexpr unsigned FarLayerPoints = 200;
	constexpr double   NearZ          = 0.0;
	constexpr double   FarZ           = -10.0;

	//! Two layers, centred on the Z axis. The camera looks down -Z: the centre pixel shows the near layer.
	/** Box centre: z = (NearZ + FarZ) / 2. The pick of the centre pixel is on the near layer (z = NearZ).
	    The near layer has a point each 10 / 1400 unit; a pixel of the view covers 10 / 240 unit or more.
	**/
	std::unique_ptr<ccPointCloud> TwoLayerCloud()
	{
		std::unique_ptr<ccPointCloud> cloud(new ccPointCloud("stopPaintCloud"));
		if (!cloud->reserve(LayerPoints * LayerPoints + FarLayerPoints * FarLayerPoints))
		{
			return {};
		}
		auto addLayer = [&cloud](unsigned n, double z)
		{
			const PointCoordinateType step = static_cast<PointCoordinateType>(10) / n;
			for (unsigned j = 0; j < n; ++j)
				for (unsigned i = 0; i < n; ++i)
				{
					cloud->addPoint(CCVector3(i * step - 5, j * step - 5, static_cast<PointCoordinateType>(z)));
				}
		};
		addLayer(LayerPoints, NearZ);
		addLayer(FarLayerPoints, FarZ);
		return cloud;
	}

	//! A 3D view that records each of its paints
	class TestWindow : public ccGLWindow
	{
	  public:
		//! One paint
		struct Frame
		{
			bool                      mouseMoved;        //!< 'mouse moved' state at the start of the paint
			ccGLDrawStats             stats;             //!< draw statistics of the paint
			bool                      lodInProgress;     //!< an LOD cycle is in progress after the paint
			std::optional<CCVector3d> pivotOfFirstLevel; //!< the pivot when the 3D pass of LOD level 0 has drawn the pivot symbol (none: no such pass)

			//! Whether the paint has a 3D pass that draws the cloud
			bool has3DPass() const
			{
				return pivotOfFirstLevel.has_value() || stats.lodPasses > 0 || stats.pointsSent > 0;
			}
		};

		explicit TestWindow(QSurfaceFormat* format)
		    : ccGLWindow(format, nullptr, true)
		{
			// the signal comes in the 3D pass of LOD level 0, after the pivot symbol
			QObject::connect(signalEmitter(), &ccGLWindowSignalEmitter::drawing3D, signalEmitter(), [this]()
			                 { m_pivotOfPass = getViewportParameters().getPivotPoint(); });
			QObject::connect(signalEmitter(), &ccGLWindowSignalEmitter::pivotPointChanged, signalEmitter(), [this](const CCVector3d& P)
			                 { pivotChanges.push_back(P); });
		}

		static TestWindow* Create()
		{
			QSurfaceFormat format = TestWindowFormat();
			return new TestWindow(&format);
		}

		std::vector<Frame> frames;
		//! Each pivot that the view got (setPivotPoint), in the order of the calls
		std::vector<CCVector3d> pivotChanges;

		//! LOD for small clouds, "decimate clouds on move", and no cloud in GPU memory, for this view only
		void setLODParameters()
		{
			ccGui::ParamStruct params  = ccGui::Parameters();
			params.minLoDCloudSize     = MinLODCloudSize;
			params.decimateCloudOnMove = true;
			params.useVBOs             = false;
			setDisplayParameters(params, true);
		}

		bool lodInProgress() const
		{
			return m_currentLODState.inProgress;
		}

		bool requestPending() const
		{
			return autoPickRequestPending();
		}

		CCVector3d pivot() const
		{
			return getViewportParameters().getPivotPoint();
		}

	  protected:
		void paintGL() override
		{
			const bool mouseMoved = m_mouseMoved;
			m_pivotOfPass.reset();
			ccGLWindow::paintGL();
			frames.push_back({mouseMoved, lastDrawStats(), m_currentLODState.inProgress, m_pivotOfPass});
		}

	  private:
		std::optional<CCVector3d> m_pivotOfPass;
	};

	//! What moves the view
	enum class Mover
	{
		Mouse3D,  //!< a 3D mouse: as cc3DMouseBeginMotion with a frame of motion, then cc3DMouseEndMotion
		MouseDrag //!< a drag with the left button, then its release
	};

	QString VectorText(const CCVector3d& v)
	{
		return QString("(%1, %2, %3)").arg(v.x, 0, 'g', 12).arg(v.y, 0, 'g', 12).arg(v.z, 0, 'g', 12);
	}
} // namespace

Q_DECLARE_METATYPE(Mover)

class TestWindowStopPaint : public QObject
{
	Q_OBJECT

  private:
	QTemporaryDir                 m_settingsDir;
	TestWindow*                   m_win = nullptr;
	std::unique_ptr<ccPointCloud> m_cloud;
	//! Where the drag of the mouse is (Mover::MouseDrag)
	QPoint m_dragPos;

	//! Waits for a paint after the first 'from' frames; true if one came
	bool waitForFrame(size_t from)
	{
		return QTest::qWaitFor([this, from]()
		                       { return m_win->frames.size() > from; },
		                       WaitMs);
	}

	//! Waits until the view is still: no paint for QuietMs, no LOD cycle in progress, no pending pick
	bool waitStill()
	{
		QElapsedTimer timer;
		timer.start();
		while (timer.elapsed() < WaitMs)
		{
			const size_t count = m_win->frames.size();
			QTest::qWait(QuietMs);
			if (m_win->frames.size() == count && !m_win->lodInProgress() && !m_win->requestPending())
			{
				return true;
			}
		}
		return false;
	}

	//! A still view that fits the cloud, camera on +Z looking down -Z, pivot at the box centre, auto-pick off
	/** \return an empty text, or what failed
	 **/
	QString prepareStillView()
	{
		m_win->setAutoPickPivotAtCenter(false);
		ccViewportParameters params = m_win->getViewportParameters();
		params.perspectiveView      = true;
		params.objectCenteredView   = true;
		params.viewMat.toIdentity();
		m_win->setViewportParameters(params);
		const QString why = FitViewToObjects(*m_win);
		if (!why.isEmpty())
		{
			return "View rule: " + why;
		}
		m_win->redraw();
		if (!waitStill())
		{
			return "the fit view is not still";
		}
		// from the fixture: the box centre is between the two layers
		if (std::abs(m_win->pivot().z - (NearZ + FarZ) / 2) > 1.0e-6)
		{
			return "the pivot of the fit view is not the box centre: " + VectorText(m_win->pivot());
		}
		return {};
	}

	//! The size of one pixel of the view on the near layer, at the view centre (world units; -1: no projection)
	/** The tolerance of a picked point. The pick takes the depth of a pixel and the centre of that pixel: the point
	    that gave the depth is one pixel away at most. In a view that the drag turned (by less than 45 degrees),
	    one pixel to the side is less than one pixel size in z. From the camera only: no pick runs here.
	**/
	double nearLayerPixelSize() const
	{
		ccGLCameraParameters camera;
		m_win->getGLCameraParameters(camera);
		CCVector3d a;
		CCVector3d b;
		if (!camera.project(CCVector3d(0, 0, NearZ), a) || !camera.project(CCVector3d(1, 0, NearZ), b))
		{
			return -1.0;
		}
		const double pixelsPerUnit = std::hypot(b.x - a.x, b.y - a.y);
		return pixelsPerUnit > 0.0 ? 1.0 / pixelsPerUnit : -1.0;
	}

	//! Checks a paint of a moving view: an LOD pass that does not draw the whole cloud
	/** From the fixture: the cloud is above the LOD size and not in GPU memory, so each moving paint is an LOD pass.
	 **/
	QString checkMovingFrame(const TestWindow::Frame& frame) const
	{
		if (!frame.mouseMoved)
		{
			return "the paint is not a paint of a moving view";
		}
		if (frame.stats.lodPasses == 0)
		{
			return "the moving paint has no LOD pass";
		}
		if (!(frame.stats.pointsSent > 0 && frame.stats.pointsSent < m_cloud->size()))
		{
			return QString("the moving paint drew %1 points of %2").arg(frame.stats.pointsSent).arg(m_cloud->size());
		}
		return {};
	}

	//! Starts a move of the still view, then sets the auto-pick. The view moves when it returns, with no paint to come.
	/** \return an empty text, or what failed
	 **/
	QString beginMove(Mover mover, bool autoPick)
	{
		const CCVector3d start   = m_win->pivot();
		const size_t     changes = m_win->pivotChanges.size();
		const size_t     first   = m_win->frames.size();
		switch (mover)
		{
		case Mover::Mouse3D:
			m_win->setLODEnabled(true);
			m_win->set3DMouseActive(true);
			m_win->redraw(false, true);
			if (!waitForFrame(first))
			{
				return "no paint with the 3D mouse active";
			}
			break;
		case Mover::MouseDrag:
		{
			const QPoint center(ViewWidth / 2, ViewHeight / 2);
			QTest::mousePress(m_win, Qt::LeftButton, Qt::NoModifier, center);
			for (int i = 1; i <= 5; ++i)
			{
				const size_t before = m_win->frames.size();
				m_dragPos           = center + QPoint(4 * i, 2 * i);
				QTest::mouseMove(m_win, m_dragPos);
				if (!waitForFrame(before))
				{
					return "no paint after a mouse move";
				}
			}
			break;
		}
		}
		m_win->setAutoPickPivotAtCenter(autoPick);
		QTest::qWait(QuietMs);

		// positive control of the LOD: the last moving paint is an LOD pass
		{
			const QString why = checkMovingFrame(m_win->frames.back());
			if (!why.isEmpty())
			{
				return why;
			}
		}
		// a moving view picks nothing
		if (m_win->pivotChanges.size() != changes || (m_win->pivot() - start).norm() != 0.0)
		{
			return "the pivot changed during the move";
		}
		return {};
	}

	//! Ends the move, with no wait
	void endMove(Mover mover)
	{
		switch (mover)
		{
		case Mover::Mouse3D:
			// as cc3DMouseEndMotion with LOD on
			m_win->set3DMouseActive(false);
			m_win->redraw();
			break;
		case Mover::MouseDrag:
			QTest::mouseRelease(m_win, Qt::LeftButton, Qt::NoModifier, m_dragPos);
			break;
		}
	}

	//! Ends the move of a view with the auto-pick on, and checks the rule of the stop paint (owner, 2026-12-04)
	/** Exactly one 3D pass after the stop. It draws every point with no LOD pass, and no LOD cycle is in progress
	    after it. The pivot of that pass is the picked point, on the near layer. Then the view is still.
	    'pivotAtBoxCentre': the pivot before the stop is the box centre (prepareStillView), so the pick moves it.
	    \return an empty text, or what failed
	**/
	QString stopGivesOneFullPass(Mover mover, bool pivotAtBoxCentre = true)
	{
		const CCVector3d start   = m_win->pivot();
		const size_t     changes = m_win->pivotChanges.size();
		const size_t     first   = m_win->frames.size();
		endMove(mover);
		if (!waitForFrame(first))
		{
			return "no paint after the stop";
		}
		if (!waitStill())
		{
			return "the view is not still after the stop";
		}

		// the 3D passes after the stop
		std::vector<const TestWindow::Frame*> passes;
		for (size_t i = first; i < m_win->frames.size(); ++i)
		{
			if (m_win->frames[i].has3DPass())
			{
				passes.push_back(&m_win->frames[i]);
			}
		}
		if (passes.size() != 1)
		{
			std::uint64_t lodPasses = 0;
			for (const TestWindow::Frame* frame : passes)
			{
				lodPasses += frame->stats.lodPasses;
			}
			return QString("%1 paints with a 3D pass after the stop (%2 LOD passes), 1 expected").arg(passes.size()).arg(lodPasses);
		}
		const TestWindow::Frame& stop = *passes.front();
		if (stop.mouseMoved)
		{
			return "the paint of the stop is a paint of a moving view";
		}
		if (stop.stats.lodPasses != 0 || stop.stats.lodLevel != 0)
		{
			return QString("the paint of the stop has %1 LOD passes (level %2)").arg(stop.stats.lodPasses).arg(stop.stats.lodLevel);
		}
		if (stop.stats.pointsSent != m_cloud->size())
		{
			return QString("the paint of the stop drew %1 points of %2").arg(stop.stats.pointsSent).arg(m_cloud->size());
		}
		if (stop.lodInProgress)
		{
			return "an LOD cycle is in progress after the paint of the stop";
		}
		// the pick: one read, in that paint; its point is the pivot that the pass drew
		if (stop.stats.pickReadsSynchronous != 1 || stop.stats.pickRequestsStarted != 0)
		{
			return QString("the paint of the stop has %1 synchronous reads and %2 requests, 1 and 0 expected")
			    .arg(stop.stats.pickReadsSynchronous)
			    .arg(stop.stats.pickRequestsStarted);
		}
		if (m_win->pivotChanges.size() != changes + 1)
		{
			return QString("%1 changes of the pivot after the stop, 1 expected").arg(m_win->pivotChanges.size() - changes);
		}
		const CCVector3d picked = m_win->pivotChanges[changes];
		// from the fixture: the centre pixel shows the near layer; the former pivot is the box centre.
		// The two layers are 10 units apart, and a pixel is far smaller (checked: the tolerance must tell them apart)
		const double tolerance = nearLayerPixelSize();
		if (!(tolerance > 0.0 && tolerance < 0.5))
		{
			return QString("the pixel size on the near layer is %1 units").arg(tolerance);
		}
		if (std::abs(picked.z - NearZ) > tolerance)
		{
			return QString("the picked point is not on the near layer (tolerance %1): ").arg(tolerance) + VectorText(picked);
		}
		if (pivotAtBoxCentre && (picked - start).norm() < 1.0)
		{
			return "the pick did not move the pivot: " + VectorText(picked);
		}
		if (!stop.pivotOfFirstLevel || (*stop.pivotOfFirstLevel - picked).norm() != 0.0)
		{
			return "the pivot of the pass is not the picked point: " + (stop.pivotOfFirstLevel ? VectorText(*stop.pivotOfFirstLevel) : QString("no pass of level 0")) + " / picked " + VectorText(picked);
		}
		if ((m_win->pivot() - picked).norm() != 0.0)
		{
			return "the pivot of the still view is not the picked point";
		}
		if (!m_win->isLODEnabled())
		{
			return "LOD is not enabled after the paint of the stop";
		}
		return {};
	}

  private Q_SLOTS:
	void initTestCase()
	{
		QVERIFY(IsolateSettings(m_settingsDir, "TestWindowStopPaint"));
		qRegisterMetaType<Mover>();

		// same rule as the other GL tests: no context, or a software renderer with CC_TEST_REQUIRE_GL=1
		QString harnessRenderer;
		{
			GLTestHarness harness;
			if (!harness.create())
			{
				CC_GL_SKIP();
			}
			harnessRenderer = GLString(GL_RENDERER);
		}

		ccGLDrawStats::SetEnabled(true);

		m_win = TestWindow::Create();
		m_win->setWindowFlag(Qt::FramelessWindowHint, true);
		m_win->resize(ViewWidth, ViewHeight);
		m_win->move(0, 0);
		m_win->setAutoPickPivotAtCenter(false);
		m_win->setLODParameters();

		m_cloud = TwoLayerCloud();
		QVERIFY(m_cloud);
		QCOMPARE(m_cloud->size(), LayerPoints * LayerPoints + FarLayerPoints * FarLayerPoints);
		QVERIFY(m_cloud->size() > MinLODCloudSize);
		m_win->addToOwnDB(m_cloud.get());

		m_win->show();
		QVERIFY(QTest::qWaitForWindowExposed(m_win, WaitMs));
		m_win->doMakeCurrent();
		QCOMPARE(GLString(GL_RENDERER), harnessRenderer);

		QVERIFY2(WaitForLOD(*m_win, *m_cloud, WaitMs), "the LOD structure is not ready");
	}

	void cleanupTestCase()
	{
		if (m_win)
		{
			m_win->doMakeCurrent();
			m_win->removeFromOwnDB(m_cloud.get());
			m_cloud.reset();
			delete m_win;
			m_win = nullptr;
		}
		ccGLDrawStats::SetEnabled(false);
	}

	void movers_data()
	{
		QTest::addColumn<Mover>("mover");
		QTest::newRow("3D mouse stop") << Mover::Mouse3D;
		QTest::newRow("mouse release") << Mover::MouseDrag;
	}

	void stopPaintDrawsTheWholeCloudOnce_data()
	{
		movers_data();
	}

	//! Auto-pick on: the stop gives one 3D pass with no LOD, with the picked pivot, and nothing after it
	void stopPaintDrawsTheWholeCloudOnce()
	{
		QFETCH(Mover, mover);
		QVERIFY(m_win);
		QString why = prepareStillView();
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesOneFullPass(mover);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	void autoPickOffStopKeepsTheLODCycle_data()
	{
		movers_data();
	}

	//! Auto-pick off: the stop keeps the LOD cycle. Positive control: the fixture has LOD cycles, and the tests see them
	void autoPickOffStopKeepsTheLODCycle()
	{
		QFETCH(Mover, mover);
		QVERIFY(m_win);
		QString why = prepareStillView();
		QVERIFY2(why.isEmpty(), qPrintable(why));
		const CCVector3d start = m_win->pivot();
		why                    = beginMove(mover, false);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const size_t changes = m_win->pivotChanges.size();
		const size_t first   = m_win->frames.size();
		endMove(mover);
		QVERIFY2(waitForFrame(first), "no paint after the stop");
		QVERIFY2(waitStill(), "the view is not still after the stop");

		// the cycle: its first paint is an LOD pass of level 0, and a paint of a higher level follows
		const TestWindow::Frame& next = m_win->frames[first];
		QVERIFY(!next.mouseMoved);
		QVERIFY(next.stats.lodPasses > 0);
		QCOMPARE(next.stats.lodLevel, std::uint32_t(0));
		QVERIFY(next.stats.pointsSent < m_cloud->size());
		QVERIFY(next.lodInProgress);
		bool higherLevel = false;
		for (size_t i = first + 1; i < m_win->frames.size(); ++i)
		{
			QVERIFY(!m_win->frames[i].mouseMoved);
			higherLevel = higherLevel || (m_win->frames[i].stats.lodPasses > 0 && m_win->frames[i].stats.lodLevel > 0);
		}
		QVERIFY2(higherLevel, "no paint of an LOD level above 0 after the stop");
		QVERIFY(!m_win->frames.back().lodInProgress);
		// no pick
		QCOMPARE(m_win->pivotChanges.size(), changes);
		QVERIFY2((m_win->pivot() - start).norm() == 0.0, qPrintable(VectorText(m_win->pivot())));
	}

	//! A move that starts before the paint of the stop: no pick is applied, and the paint is a paint of a moving view
	void moveBeforeTheStopPaintAppliesNoPick()
	{
		QVERIFY(m_win);
		// positive control: here, a stop that nothing follows gives its paint and its pick
		QString why = prepareStillView();
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(Mover::Mouse3D, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesOneFullPass(Mover::Mouse3D);
		QVERIFY2(why.isEmpty(), qPrintable("positive control: " + why));

		why = prepareStillView();
		QVERIFY2(why.isEmpty(), qPrintable(why));
		const CCVector3d start = m_win->pivot();
		why                    = beginMove(Mover::Mouse3D, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		// the stop, then a frame of motion (as cc3DMouseGLView::markMotionFrame) before any paint
		const size_t changes = m_win->pivotChanges.size();
		const size_t first   = m_win->frames.size();
		endMove(Mover::Mouse3D);
		m_win->set3DMouseActive(true);
		m_win->redraw(false, true);
		QVERIFY2(waitForFrame(first), "no paint after the new move");
		QTest::qWait(QuietMs);
		for (size_t i = first; i < m_win->frames.size(); ++i)
		{
			const QString whyFrame = checkMovingFrame(m_win->frames[i]);
			QVERIFY2(whyFrame.isEmpty(), qPrintable(whyFrame));
			QCOMPARE(m_win->frames[i].stats.pickReadsSynchronous, std::uint32_t(0));
			QCOMPARE(m_win->frames[i].stats.pickRequestsStarted, std::uint32_t(0));
		}
		QCOMPARE(m_win->pivotChanges.size(), changes);
		QVERIFY2((m_win->pivot() - start).norm() == 0.0, qPrintable(VectorText(m_win->pivot())));

		// the stop of the new move gets its paint and its pick
		why = stopGivesOneFullPass(Mover::Mouse3D);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	void nextMoveAfterTheStopUsesLOD_data()
	{
		movers_data();
	}

	//! After the paint of the stop, LOD is on for the next move, and the stop of that move gets its paint too
	void nextMoveAfterTheStopUsesLOD()
	{
		QFETCH(Mover, mover);
		QVERIFY(m_win);
		QString why = prepareStillView();
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesOneFullPass(mover);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		// the next move: its paints are LOD passes (beginMove checks the last one)
		QVERIFY(m_win->isLODEnabled());
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable("next move: " + why));
		why = stopGivesOneFullPass(mover, false);
		QVERIFY2(why.isEmpty(), qPrintable("next stop: " + why));
	}
};

QTEST_MAIN(TestWindowStopPaint)
#include "TestWindowStopPaint.moc"
