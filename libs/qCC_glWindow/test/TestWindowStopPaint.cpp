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
// When the new pivot changes the depth range of the view (the range holds the pivot symbol), one more paint with
// no LOD follows, with the new range (owner 2026-12-04, "I-1: A"). It does not pick.
// The cloud is in the scene DB of the view, so the pivot symbol is drawn when it is "always visible".
// Rows with "use VBOs" off: the cloud is not in GPU memory, so a still paint with LOD needs an LOD cycle.
// Rows with "use VBOs" on: the cloud draws from its GPU cache (the normal setting).
// (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)

// qCC_glWindow
#include <ccGLWindow.h>
#include <ccGLWindowInterface.h>
#include <ccGLWindowSignalEmitter.h>
#include <ccGuiParameters.h>

// qCC_db
#include <ccGLDrawStats.h>
#include <ccHObject.h>
#include <ccPointCloud.h>

// qCC_db tests
#include <GLTestHarness.h>
#include <ViewFitHelpers.h>

// Local
#include "WindowTestHelpers.h"

// Qt
#include <QElapsedTimer>
#include <QImage>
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

		//! LOD for small clouds, "decimate clouds on move", and the cloud in GPU memory or not, for this view only
		void setLODParameters(bool useVBOs)
		{
			ccGui::ParamStruct params  = ccGui::Parameters();
			params.minLoDCloudSize     = MinLODCloudSize;
			params.decimateCloudOnMove = true;
			params.useVBOs             = useVBOs;
			setDisplayParameters(params, true);
		}

		//! The pivot symbol "always visible" (each 3D pass draws it), or "show on move"
		void setSymbolAlwaysVisible(bool state)
		{
			setPivotVisibility(state ? PIVOT_ALWAYS_SHOW : PIVOT_SHOW_ON_MOVE);
			showPivotSymbol(state);
		}

		//! The 3D point of a pixel, from the depth of the last 3D pass and the camera of the view (none: no point)
		std::optional<CCVector3d> clickPoint(int x, int y)
		{
			doMakeCurrent();
			CCVector3d P;
			if (!getClick3DPos(x, y, P))
			{
				return {};
			}
			return P;
		}

		//! Whether a 3D pass draws the pivot symbol now
		bool symbolIsDrawn() const
		{
			return pivotSymbolIsDrawn();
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
	//! The scene DB of the view: it holds the cloud (the view draws the pivot symbol only with a scene DB)
	ccHObject m_sceneRoot{"scene"};
	//! "use VBOs" of the current test
	bool m_useVBOs = false;
	//! The field of view of a new view (degrees)
	float m_defaultFov_deg = 0.0f;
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
	/** "use VBOs" is as the global row says. 'symbolAlwaysVisible': each 3D pass draws the pivot symbol.
	    'fov_deg': the field of view (0: the one of a new view).
	    \return an empty text, or what failed
	 **/
	QString prepareStillView(bool symbolAlwaysVisible, float fov_deg = 0.0f)
	{
		QFETCH_GLOBAL(bool, vbos);
		m_useVBOs = vbos;
		m_win->setLODParameters(vbos);
		m_win->setSymbolAlwaysVisible(symbolAlwaysVisible);
		m_win->setAutoPickPivotAtCenter(false);
		ccViewportParameters params = m_win->getViewportParameters();
		params.perspectiveView      = true;
		params.objectCenteredView   = true;
		params.viewMat.toIdentity();
		params.fov_deg = (fov_deg > 0.0f ? fov_deg : m_defaultFov_deg);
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
		if (m_win->symbolIsDrawn() != symbolAlwaysVisible)
		{
			return symbolAlwaysVisible ? "the view does not draw the pivot symbol" : "the still view draws the pivot symbol";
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

	//! The middle of a picture of the view: half its width, two thirds of its height
	/** It holds the middle of the pivot symbol (the symbol is as wide as 80 % of the view height).
	    It does not hold the texts and the icons of the view (they are at the corners and the borders).
	**/
	QImage grabMiddle()
	{
		const QImage image = m_win->grabFramebuffer();
		return image.copy(image.width() / 4, image.height() / 6, image.width() / 2, image.height() * 2 / 3);
	}

	//! Pixels of the two upright circles of the pivot symbol in a picture
	/** The circle in the YZ plane is red and the one in the XZ plane is green; the cloud is white and the ball of
	    the symbol is yellow. A pixel counts when its red part, or its green part, is above its two other parts by
	    'ColourMargin' or more.
	    The third circle (XY plane) does not count: with the pivot on the near layer it is in the plane of that
	    layer, so the depth test between the two is not stable from one paint to the next.
	**/
	struct SymbolPixels
	{
		int red   = 0;
		int green = 0;
	};
	static SymbolPixels CountSymbolPixels(const QImage& image)
	{
		constexpr int ColourMargin = 40;
		SymbolPixels  count;
		for (int y = 0; y < image.height(); ++y)
			for (int x = 0; x < image.width(); ++x)
			{
				const QRgb pixel = image.pixel(x, y);
				const int  r     = qRed(pixel);
				const int  g     = qGreen(pixel);
				const int  b     = qBlue(pixel);
				if (r >= g + ColourMargin && r >= b + ColourMargin)
				{
					++count.red;
				}
				else if (g >= r + ColourMargin && g >= b + ColourMargin)
				{
					++count.green;
				}
			}
		return count;
	}

	//! The 3D point of the centre pixel, read from the depth of the last 3D pass with the camera of the view
	/** As a double click that sets the pivot, and as the coordinates under the cursor.
	 **/
	std::optional<CCVector3d> centrePoint()
	{
		return m_win->clickPoint(m_win->glWidth() / 2, m_win->glHeight() / 2);
	}

	//! Checks a paint of a moving view: it does not draw the whole cloud
	/** From the fixture: the cloud is above the LOD size. Not in GPU memory: each moving paint is an LOD pass.
	    In GPU memory: each moving paint is a stride draw of the cache, with no LOD pass.
	**/
	QString checkMovingFrame(const TestWindow::Frame& frame) const
	{
		if (!frame.mouseMoved)
		{
			return "the paint is not a paint of a moving view";
		}
		if (!m_useVBOs && frame.stats.lodPasses == 0)
		{
			return "the moving paint has no LOD pass";
		}
		if (m_useVBOs && frame.stats.lodPasses != 0)
		{
			return "the moving paint of a cloud in GPU memory has an LOD pass";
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

	//! What a stop does to the depth range of the view
	enum class Range
	{
		//! The pick moves the pivot from the box centre to the near layer, and the pivot symbol is always visible:
		//! the depth range holds the symbol, so it changes. One more paint with no LOD follows the paint of the stop
		Changes,
		//! The pivot symbol is not shown in a still view, or the pick gives the pivot again: the range stays.
		//! No paint follows the paint of the stop
		Stays
	};

	//! Ends the move of a view with the auto-pick on, and checks the rule of the stop paint (owner, 2026-12-04)
	/** One 3D pass after the stop (Range::Stays), or two (Range::Changes). Each draws every point with no LOD pass,
	    and no LOD cycle is in progress after it. The first one picks: its pivot is the picked point, on the near
	    layer. The second one does not pick. Then the view is still, and the depth of the centre pixel, read with
	    the camera of the view, is a point of the near layer.
	    'pivotAtBoxCentre': the pivot before the stop is the box centre (prepareStillView), so the pick moves it.
	    \return an empty text, or what failed
	**/
	QString stopGivesFullPasses(Mover mover, Range range, bool pivotAtBoxCentre = true)
	{
		const CCVector3d start    = m_win->pivot();
		const size_t     changes  = m_win->pivotChanges.size();
		const size_t     first    = m_win->frames.size();
		const size_t     expected = (range == Range::Changes ? 2 : 1);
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
		const std::vector<const TestWindow::Frame*> passes = passesFrom(first);
		if (passes.size() != expected)
		{
			std::uint64_t lodPasses = 0;
			for (const TestWindow::Frame* frame : passes)
			{
				lodPasses += frame->stats.lodPasses;
			}
			return QString("%1 paints with a 3D pass after the stop (%2 LOD passes), %3 expected").arg(passes.size()).arg(lodPasses).arg(expected);
		}
		for (const TestWindow::Frame* pass : passes)
		{
			if (pass->mouseMoved)
			{
				return "a paint after the stop is a paint of a moving view";
			}
			if (pass->stats.lodPasses != 0 || pass->stats.lodLevel != 0)
			{
				return QString("a paint after the stop has %1 LOD passes (level %2)").arg(pass->stats.lodPasses).arg(pass->stats.lodLevel);
			}
			if (pass->stats.pointsSent != m_cloud->size())
			{
				return QString("a paint after the stop drew %1 points of %2").arg(pass->stats.pointsSent).arg(m_cloud->size());
			}
			if (pass->lodInProgress)
			{
				return "an LOD cycle is in progress after a paint of the stop";
			}
		}
		// the pick: one read, in the first paint; its point is the pivot that the pass drew
		const TestWindow::Frame& stop = *passes.front();
		if (stop.stats.pickReadsSynchronous != 1 || stop.stats.pickRequestsStarted != 0)
		{
			return QString("the paint of the stop has %1 synchronous reads and %2 requests, 1 and 0 expected")
			    .arg(stop.stats.pickReadsSynchronous)
			    .arg(stop.stats.pickRequestsStarted);
		}
		if (passes.size() == 2 && (passes.back()->stats.pickReadsSynchronous != 0 || passes.back()->stats.pickRequestsStarted != 0))
		{
			return "the paint of the new depth range picks";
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
		for (const TestWindow::Frame* pass : passes)
		{
			if (!pass->pivotOfFirstLevel || (*pass->pivotOfFirstLevel - picked).norm() != 0.0)
			{
				return "the pivot of a pass is not the picked point: " + (pass->pivotOfFirstLevel ? VectorText(*pass->pivotOfFirstLevel) : QString("no pass of level 0")) + " / picked " + VectorText(picked);
			}
		}
		if ((m_win->pivot() - picked).norm() != 0.0)
		{
			return "the pivot of the still view is not the picked point";
		}
		if (!m_win->isLODEnabled())
		{
			return "LOD is not enabled after the paint of the stop";
		}
		// the depth of the last 3D pass and the camera of the view agree: the centre pixel reads as the near layer
		const std::optional<CCVector3d> centre = centrePoint();
		if (!centre)
		{
			return "no point at the centre pixel of the still view";
		}
		if (std::abs(centre->z - NearZ) > tolerance)
		{
			return QString("the centre pixel of the still view does not read as the near layer (tolerance %1): ").arg(tolerance) + VectorText(*centre);
		}
		return {};
	}

	//! The 3D passes of the frames from 'first' on
	std::vector<const TestWindow::Frame*> passesFrom(size_t first) const
	{
		std::vector<const TestWindow::Frame*> passes;
		for (size_t i = first; i < m_win->frames.size(); ++i)
		{
			if (m_win->frames[i].has3DPass())
			{
				passes.push_back(&m_win->frames[i]);
			}
		}
		return passes;
	}

	//! Checks the paints of a still view with LOD, from frame 'first' on: what a redraw of a still view gives
	/** "use VBOs" off: one LOD cycle. Its first paint is an LOD pass of level 0 that does not draw the whole cloud,
	    a paint of a higher level follows, and no second cycle starts.
	    "use VBOs" on: one paint, the whole cloud from its GPU cache, with no LOD pass (#112).
	    \return an empty text, or what failed
	**/
	QString checkStillLODPaints(size_t first) const
	{
		const std::vector<const TestWindow::Frame*> passes = passesFrom(first);
		if (passes.empty())
		{
			return "no 3D pass";
		}
		for (const TestWindow::Frame* pass : passes)
		{
			if (pass->mouseMoved)
			{
				return "a paint of a moving view";
			}
		}
		if (passes.back()->lodInProgress)
		{
			return "an LOD cycle is in progress after the last paint";
		}
		if (m_useVBOs)
		{
			if (passes.size() != 1)
			{
				return QString("%1 paints with a 3D pass, 1 expected").arg(passes.size());
			}
			if (passes.front()->stats.lodPasses != 0 || passes.front()->stats.pointsSent != m_cloud->size())
			{
				return QString("the paint drew %1 points of %2 with %3 LOD passes").arg(passes.front()->stats.pointsSent).arg(m_cloud->size()).arg(passes.front()->stats.lodPasses);
			}
			return {};
		}
		const TestWindow::Frame& level0 = *passes.front();
		if (level0.stats.lodPasses == 0 || level0.stats.lodLevel != 0 || !(level0.stats.pointsSent < m_cloud->size()) || !level0.lodInProgress)
		{
			return "the first paint is not the first level of an LOD cycle";
		}
		size_t firstLevels  = 0;
		bool   higherLevels = false;
		for (const TestWindow::Frame* pass : passes)
		{
			if (pass->stats.lodPasses > 0 && pass->stats.lodLevel == 0)
			{
				++firstLevels;
			}
			higherLevels = higherLevels || (pass->stats.lodPasses > 0 && pass->stats.lodLevel > 0);
		}
		if (!higherLevels)
		{
			return "no paint of an LOD level above 0";
		}
		if (firstLevels != 1)
		{
			return QString("%1 LOD cycles, 1 expected").arg(firstLevels);
		}
		return {};
	}

  private Q_SLOTS:
	void initTestCase_data()
	{
		QTest::addColumn<bool>("vbos");
		QTest::newRow("use VBOs off") << false;
		QTest::newRow("use VBOs on") << true;
	}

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
		m_win->setLODParameters(false);
		m_defaultFov_deg = m_win->getFov();
		QVERIFY(m_defaultFov_deg > 0.0f);

		m_cloud = TwoLayerCloud();
		QVERIFY(m_cloud);
		QCOMPARE(m_cloud->size(), LayerPoints * LayerPoints + FarLayerPoints * FarLayerPoints);
		QVERIFY(m_cloud->size() > MinLODCloudSize);
		// the cloud is in the scene DB of the view (the root does not own it)
		m_cloud->setDisplay(m_win);
		m_sceneRoot.addChild(m_cloud.get(), ccHObject::DP_NONE);
		m_win->setSceneDB(&m_sceneRoot);

		m_win->show();
		QVERIFY(QTest::qWaitForWindowExposed(m_win, WaitMs));
		m_win->doMakeCurrent();
		QCOMPARE(GLString(GL_RENDERER), harnessRenderer);

		// with "use VBOs" off: the draw with LOD builds the LOD structure
		QVERIFY2(WaitForLOD(*m_win, *m_cloud, WaitMs), "the LOD structure is not ready");
	}

	void cleanupTestCase()
	{
		if (m_win)
		{
			m_win->doMakeCurrent();
			m_win->setSceneDB(nullptr);
			m_sceneRoot.detachChild(m_cloud.get());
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

	//! Auto-pick on, no pivot symbol in the still view: the stop gives one 3D pass with no LOD, with the picked pivot,
	//! and nothing after it (the depth range does not change: zero paint more)
	void stopPaintDrawsTheWholeCloudOnce()
	{
		QFETCH(Mover, mover);
		QVERIFY(m_win);
		QString why = prepareStillView(false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesFullPasses(mover, Range::Stays);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	void newDepthRangeGetsOnePaint_data()
	{
		movers_data();
	}

	//! The pivot symbol is always visible, and the pick moves the pivot to the front of the box: the depth range
	//! changes, so exactly one paint with no LOD follows the paint of the stop (owner, 2026-12-04: "I-1: A")
	void newDepthRangeGetsOnePaint()
	{
		QFETCH(Mover, mover);
		QVERIFY(m_win);
		QString why = prepareStillView(true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesFullPasses(mover, Range::Changes);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! The stop of a view that did not change, with the pivot symbol always visible: the pick gives the pivot again,
	//! the depth range stays, so no paint follows the paint of the stop
	void sameDepthRangeGetsNoPaint()
	{
		QVERIFY(m_win);
		QString why = prepareStillView(true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(Mover::Mouse3D, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		// positive control: here, a change of the depth range gets its paint
		why = stopGivesFullPasses(Mover::Mouse3D, Range::Changes);
		QVERIFY2(why.isEmpty(), qPrintable("positive control: " + why));

		// the 3D mouse again, with no change of the camera
		why = beginMove(Mover::Mouse3D, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesFullPasses(Mover::Mouse3D, Range::Stays, false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
	}

	//! The pivot symbol at the new pivot is not cut by the near plane (review 3, I-1)
	/** A view of the box-like cloud from near (field of view of 90 degrees), the pivot at the box centre, a small
	    drag, the release: the pick puts the pivot on the front of the box. The front half of the symbol is then
	    before the front of the box; the cloud hides its back half. So the two upright circles show their front
	    halves only, and a depth range made for the former pivot cuts them.
	    Reference: the picture that a redraw of the still view gives (a paint with the camera of the view).
	**/
	void stillPictureHasTheWholeSymbol()
	{
		//! Field of view of this test (degrees)
		constexpr float WideFov_deg = 90.0f;
		//! The least count of pixels of a half circle in the reference. From the view: the symbol is 0.8 times
		//! the view height wide, so a half circle is longer than its radius, 0.4 times the height of the picture
		//! (the middle of the picture, two thirds of the view height, holds 0.4 / (2 / 3) = 0.6 of its own height)
		constexpr double MinHalfCircle = 0.4;
		//! The still picture must have this part of the pixels of the reference, at least
		/** Not derived: the two pictures differ by some pixels where a circle goes through the layer.
		    A cut circle has no front half at all, or a small part of it.
		**/
		constexpr double MinPart = 0.9;

		QVERIFY(m_win);
		QString why = prepareStillView(true, WideFov_deg);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		{
			// the view of this test: a depth range that the view does not widen by itself.
			// A range shorter than half the far distance is widened (computeProjectionMatrix), and then holds the symbol
			const ccViewportParameters& params = m_win->getViewportParameters();
			QVERIFY2(params.zFar - params.zNear >= params.zFar / 2,
			         qPrintable(QString("depth range %1 to %2").arg(params.zNear).arg(params.zFar)));
		}
		why = beginMove(Mover::MouseDrag, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		endMove(Mover::MouseDrag);
		QVERIFY2(waitStill(), "the view is not still after the stop");
		const CCVector3d pivot = m_win->pivot();
		QVERIFY2(std::abs(pivot.z - NearZ) <= nearLayerPixelSize(), qPrintable(VectorText(pivot)));
		const QImage       afterStop = grabMiddle();
		const SymbolPixels stopCount = CountSymbolPixels(afterStop);

		// the reference: a redraw of the still view
		m_win->setAutoPickPivotAtCenter(false);
		m_win->redraw();
		QVERIFY2(waitStill(), "the view is not still after the redraw");
		QVERIFY2((m_win->pivot() - pivot).norm() == 0.0, qPrintable(VectorText(m_win->pivot())));
		const SymbolPixels reference = CountSymbolPixels(grabMiddle());

		// positive control: the counts are of the symbol (the same view with no symbol has none)
		m_win->setPivotVisibility(ccGLWindowInterface::PIVOT_HIDE);
		m_win->redraw();
		QVERIFY2(waitStill(), "the view is not still after the redraw with no symbol");
		const SymbolPixels noSymbol = CountSymbolPixels(grabMiddle());
		QCOMPARE(noSymbol.red, 0);
		QCOMPARE(noSymbol.green, 0);
		const int minHalfCircle = static_cast<int>(MinHalfCircle * afterStop.height() / (2.0 / 3.0));
		QVERIFY2(reference.red >= minHalfCircle && reference.green >= minHalfCircle,
		         qPrintable(QString("reference: %1 red and %2 green pixels, %3 expected at least").arg(reference.red).arg(reference.green).arg(minHalfCircle)));

		const QString counts = QString("still picture: %1 red, %2 green; reference: %3 red, %4 green").arg(stopCount.red).arg(stopCount.green).arg(reference.red).arg(reference.green);
		QVERIFY2(stopCount.red >= MinPart * reference.red, qPrintable(counts));
		QVERIFY2(stopCount.green >= MinPart * reference.green, qPrintable(counts));
	}

	void autoPickOffStopKeepsTheLODCycle_data()
	{
		movers_data();
	}

	//! Auto-pick off: the stop is as before. Positive control: the fixture has LOD cycles, and the tests see them
	/** "use VBOs" off: an LOD cycle. "use VBOs" on: one paint of the whole cloud from its GPU cache (#112).
	 **/
	void autoPickOffStopKeepsTheLODCycle()
	{
		QFETCH(Mover, mover);
		QVERIFY(m_win);
		QString why = prepareStillView(false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		const CCVector3d start = m_win->pivot();
		why                    = beginMove(mover, false);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		const size_t changes = m_win->pivotChanges.size();
		const size_t first   = m_win->frames.size();
		endMove(mover);
		QVERIFY2(waitForFrame(first), "no paint after the stop");
		QVERIFY2(waitStill(), "the view is not still after the stop");

		why = checkStillLODPaints(first);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		// no pick
		QCOMPARE(m_win->pivotChanges.size(), changes);
		QVERIFY2((m_win->pivot() - start).norm() == 0.0, qPrintable(VectorText(m_win->pivot())));
	}

	//! A redraw() that comes after the paint of the stop (a late call of the 3D mouse driver, a settle paint):
	//! it is a paint with LOD, as before. It gives one LOD cycle, and no second one
	void redrawAfterTheStopPaintGivesOneLODCycle()
	{
		QVERIFY(m_win);
		QString why = prepareStillView(false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(Mover::Mouse3D, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesFullPasses(Mover::Mouse3D, Range::Stays);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		const CCVector3d picked = m_win->pivot();

		const size_t first = m_win->frames.size();
		m_win->redraw();
		QVERIFY2(waitForFrame(first), "no paint after the redraw");
		QVERIFY2(waitStill(), "the view is not still after the redraw");
		why = checkStillLODPaints(first);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		// the pick of that paint reads the same pixel of the same picture
		QVERIFY2((m_win->pivot() - picked).norm() <= nearLayerPixelSize(), qPrintable(VectorText(m_win->pivot())));
	}

	//! A move that starts before the paint of the stop: no pick is applied, and the paint is a paint of a moving view
	void moveBeforeTheStopPaintAppliesNoPick()
	{
		QVERIFY(m_win);
		// positive control: here, a stop that nothing follows gives its paint and its pick
		QString why = prepareStillView(false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(Mover::Mouse3D, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesFullPasses(Mover::Mouse3D, Range::Stays);
		QVERIFY2(why.isEmpty(), qPrintable("positive control: " + why));

		why = prepareStillView(false);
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
		why = stopGivesFullPasses(Mover::Mouse3D, Range::Stays);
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
		QString why = prepareStillView(false);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		why = stopGivesFullPasses(mover, Range::Stays);
		QVERIFY2(why.isEmpty(), qPrintable(why));

		// the next move: its paints do not draw the whole cloud (beginMove checks the last one)
		QVERIFY(m_win->isLODEnabled());
		why = beginMove(mover, true);
		QVERIFY2(why.isEmpty(), qPrintable("next move: " + why));
		why = stopGivesFullPasses(mover, Range::Stays, false);
		QVERIFY2(why.isEmpty(), qPrintable("next stop: " + why));
	}
};

QTEST_MAIN(TestWindowStopPaint)
#include "TestWindowStopPaint.moc"
