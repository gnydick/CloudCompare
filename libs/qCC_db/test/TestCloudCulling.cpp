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

// Box table of the cloud GPU cache, the count of the blocks outside the view, and their cull (#69).
// The tests count, and compare the picture with culling off (and with the old path): 0 differing pixels.
// The clouds lie in block order along X, so a view on part of the X range holds few blocks.
// Partial views follow the view rule: the fit view of a render is asserted first (RenderWithViewRule),
// then the view zooms in toward its pivot only (ZoomedTowardPivot).

// qCC_db
#include <ccChunk.h>
#include <ccGLBufferSlot.h>
#include <ccGLDrawSplit.h>
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "ViewFitHelpers.h"

// CCCoreLib
#include <CCConst.h>

// Qt
#include <QImage>
#include <QVector>
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::SetDecimation;
	using CachedDrawTestHelpers::WarningCounter;

	constexpr unsigned Count = 300000; // 4 full blocks and a short one

	//! A cloud of 'count' points in block order along X (0 to 10), spread over Y in [4, 6], Z = 0.5, with RGB colors
	/** The pivot of its fit view is near (5, 5, 0.5). No name: no PNG file. **/
	std::unique_ptr<ccPointCloud> MakeOrderedCloud(unsigned count)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable())
		{
			return nullptr;
		}
		for (unsigned i = 0; i < count; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(10.0 * i / count),
			                          static_cast<PointCoordinateType>(4.0 + 2.0 * (i % 100) / 100.0),
			                          0.5f));
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), static_cast<ColorCompType>(i % 251), static_cast<ColorCompType>(255 - i % 200)));
		}
		cloud->showColors(true);
		return cloud;
	}

	//! What a partial view of a cloud gives
	struct PartialResult
	{
		bool            ok = false; //!< the fit view passed the view rule and the partial view drew
		OrthoViewVolume view;       //!< the partial view
		bool            cachedPath = false; //!< the partial view with the cache on drew from the cache
		ccGLDrawStats   stats;      //!< the counts of the partial view with the cache on
		QImage         cached;     //!< the picture of the partial view with the cache on
		QImage         old;        //!< the picture of the partial view with the cache off
	};

	//! Renders the fit view (asserting the view rule), then a view zoomed in toward its pivot by 'factor'
	/** The partial view is drawn with the cache on (counted), then with the cache off (picture only). **/
	PartialResult RenderPartial(GLTestHarness& h, ccPointCloud& cloud, double factor)
	{
		PartialResult result;
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		h.context().drawStats = nullptr;
		const QImage fit      = RenderWithViewRule(h, cloud); // null when the view rule does not hold
		if (fit.isNull())
		{
			return result;
		}
		result.view                    = ZoomedTowardPivot(h.lastView(), factor);
		const ccGLMatrixd projection = OrthoProjectionOf(result.view);
		const ccGLMatrixd modelView;

		h.context().drawStats = &result.stats;
		result.cached         = h.renderWithView(cloud, projection, modelView);
		result.cachedPath     = (cloud.lastDrawPath() == ccPointCloud::DrawPath::Cached);
		h.context().drawStats = nullptr;

		ccGLCacheTestAccess::SetCloudCacheEnabled(false);
		result.old = h.renderWithView(cloud, projection, modelView);
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);

		result.ok = !result.cached.isNull() && !result.old.isNull();
		return result;
	}

	std::uint64_t BlockCount(unsigned count)
	{
		return (static_cast<std::uint64_t>(count) + ccChunk::SIZE - 1) / ccChunk::SIZE;
	}

	//! A cloud of 'count' points, Y in [4, 6], Z = 0.5, RGB colors; block b spreads its points over the X range xRanges[b]
	/** The last entry is used for the blocks past the end of 'xRanges'. No name: no PNG file. **/
	std::unique_ptr<ccPointCloud> MakeBlockCloud(unsigned count, const std::vector<std::pair<float, float>>& xRanges)
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (xRanges.empty() || !cloud->reserve(count) || !cloud->reserveTheRGBTable())
		{
			return nullptr;
		}
		for (unsigned i = 0; i < count; ++i)
		{
			const std::size_t b     = std::min<std::size_t>(i / ccChunk::SIZE, xRanges.size() - 1);
			const double      along = static_cast<double>(i % ccChunk::SIZE) / ccChunk::SIZE;
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(xRanges[b].first + (xRanges[b].second - xRanges[b].first) * along),
			                          static_cast<PointCoordinateType>(4.0 + 2.0 * (i % 100) / 100.0),
			                          0.5f));
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(64 + i % 192), static_cast<ColorCompType>(i % 251), static_cast<ColorCompType>(255 - i % 200)));
		}
		cloud->showColors(true);
		return cloud;
	}

	//! 5 full blocks: block 0 spread over [-0.2, 0.2] x [-0.2, 0.2], blocks 1 to 4 each at one point on an edge of [-1, 1] x [-1, 1]
	/** Left (-1, 0), right (1, 0), bottom (0, -1), top (0, 1). One color per block. The box is [-1, 1] x [-1, 1], centred on 0. **/
	std::unique_ptr<ccPointCloud> MakeEdgeCloud()
	{
		const unsigned count = 5 * ccChunk::SIZE;
		auto           cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable())
		{
			return nullptr;
		}
		const CCVector3    edges[4]  = {CCVector3(-1, 0, 0), CCVector3(1, 0, 0), CCVector3(0, -1, 0), CCVector3(0, 1, 0)};
		const ccColor::Rgb colors[5] = {ccColor::Rgb(200, 200, 200), ccColor::Rgb(255, 0, 0), ccColor::Rgb(0, 255, 0), ccColor::Rgb(0, 0, 255), ccColor::Rgb(255, 255, 0)};
		for (unsigned i = 0; i < count; ++i)
		{
			const unsigned b = i / ccChunk::SIZE;
			if (b == 0)
			{
				cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(-0.2 + 0.4 * (i % 256) / 255.0),
				                          static_cast<PointCoordinateType>(-0.2 + 0.4 * (i / 256) / 255.0),
				                          0));
			}
			else
			{
				cloud->addPoint(edges[b - 1]);
			}
			cloud->addColor(colors[b]);
		}
		cloud->showColors(true);
		return cloud;
	}

	//! One view drawn with culling on (counted) and with culling off
	struct CullCompare
	{
		bool          cachedPath = false; //!< the draw with culling on drew from the cache
		ccGLDrawStats stats;              //!< the counts of the draw with culling on
		QImage        culled;
		QImage        unculled;
	};

	//! Draws the cloud with the given matrices, with culling on, then off. The cache is on.
	/** The picking table of the context is reset before each draw, so the picking colors are equal. **/
	CullCompare RenderCulledAndNot(GLTestHarness& h, ccPointCloud& cloud, const ccGLMatrixd& projection, const ccGLMatrixd& modelView)
	{
		CullCompare result;
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);

		ccPointCloud::SetBlockCullingEnabled(true);
		h.context().entityPicking.reset();
		h.context().drawStats = &result.stats;
		result.culled         = h.renderWithView(cloud, projection, modelView);
		result.cachedPath     = (cloud.lastDrawPath() == ccPointCloud::DrawPath::Cached);
		h.context().drawStats = nullptr;

		ccPointCloud::SetBlockCullingEnabled(false);
		h.context().entityPicking.reset();
		result.unculled = h.renderWithView(cloud, projection, modelView);
		ccPointCloud::SetBlockCullingEnabled(true);
		return result;
	}

	//! Renders the fit view (asserting the view rule), then the view zoomed in toward its pivot by 'factor', with culling on and off
	/** 'ok' is false when the view rule or GL fails. **/
	CullCompare RenderPartialCulledAndNot(GLTestHarness& h, ccPointCloud& cloud, double factor, bool& ok)
	{
		ok = false;
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		h.context().drawStats = nullptr;
		h.context().entityPicking.reset();
		if (RenderWithViewRule(h, cloud).isNull())
		{
			return {};
		}
		const OrthoViewVolume view   = ZoomedTowardPivot(h.lastView(), factor);
		CullCompare           result = RenderCulledAndNot(h, cloud, OrthoProjectionOf(view), ccGLMatrixd());
		ok                           = !result.culled.isNull() && !result.unculled.isNull();
		return result;
	}

	//! The GL point state that a test row sets, restored by the destructor
	class PointStateScope
	{
	  public:
		PointStateScope(QOpenGLFunctions_2_1* gl, float size, float attenuationA, bool programPointSize)
		    : m_gl(gl)
		{
			m_gl->glPointSize(size);
			const GLfloat attenuation[3] = {attenuationA, 0.0f, 0.0f};
			m_gl->glPointParameterfv(GL_POINT_DISTANCE_ATTENUATION, attenuation);
			if (programPointSize)
			{
				m_gl->glEnable(GL_VERTEX_PROGRAM_POINT_SIZE);
			}
		}
		~PointStateScope()
		{
			m_gl->glPointSize(1.0f);
			const GLfloat attenuation[3] = {1.0f, 0.0f, 0.0f};
			m_gl->glPointParameterfv(GL_POINT_DISTANCE_ATTENUATION, attenuation);
			m_gl->glDisable(GL_VERTEX_PROGRAM_POINT_SIZE);
		}

		PointStateScope(const PointStateScope&)            = delete;
		PointStateScope& operator=(const PointStateScope&) = delete;

	  private:
		QOpenGLFunctions_2_1* m_gl;
	};
} // namespace

class TestCloudCulling : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void boxesHoldTheirBlocks();
	void boxesChangeOnlyWithPoints();
	void fullViewCountsEveryBlock();
	void partialViewCountsFewerBlocks_data();
	void partialViewCountsFewerBlocks();
	void pointSizeWidensTheView_data();
	void pointSizeWidensTheView();
	void glTransformationIsInTheTest();

	void cullingIsOnByDefault();
	void partialViewEqualsUnculled_data();
	void partialViewEqualsUnculled();
	void emptyViewDrawsNothing();
	void fullViewDrawsAll();
	void wideEdgePoints_data();
	void wideEdgePoints();
	void transformAndPerspective_data();
	void transformAndPerspective();
	void decimatedCulls();
	void pickingOnPartialView();
	void boxTableFailureWarnsOnce();
	void visibilityOnPartialView_data();
	void visibilityOnPartialView();
	void partialViewAboveTheDrawLimit_data();
	void partialViewAboveTheDrawLimit();
};

void TestCloudCulling::cleanup()
{
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	ccPointCloud::SetBlockCullingEnabled(true);
	ccGLBufferTestHooks::failNextBoxTable = false;
}

void TestCloudCulling::boxesHoldTheirBlocks()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QVERIFY(cache.blockBoxes().empty()); // nothing is built before a prepare
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(ccCloudBufferKind::Position), nullptr), ccCloudCachePrepare::Ready);

	const auto& boxes = cache.blockBoxes();
	QCOMPARE(boxes.size(), static_cast<std::size_t>(BlockCount(Count)));
	for (unsigned i = 0; i < Count; ++i)
	{
		const CCVector3* p = cloud->getPoint(i);
		const auto&      b = boxes[i / ccChunk::SIZE];
		for (int d = 0; d < 3; ++d)
		{
			QVERIFY(p->u[d] >= b.min[d] && p->u[d] <= b.max[d]);
		}
	}

	// release: the table goes with the buffers
	cache.releaseBuffers();
	QVERIFY(cache.blockBoxes().empty());
}

void TestCloudCulling::boxesChangeOnlyWithPoints()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	QVERIFY(cloud->reserveTheNormsTable());
	for (unsigned i = 0; i < Count; ++i)
	{
		cloud->addNorm(CCVector3(0, 0, 1));
	}
	const int sfIndex = cloud->addScalarField("sf");
	QVERIFY(sfIndex >= 0);
	cloud->getCCScalarField(sfIndex)->fill(0);
	cloud->getCCScalarField(sfIndex)->computeMinAndMax();
	cloud->setCurrentDisplayedScalarField(sfIndex);

	ccPointCloudGLCache& cache = cloud->glCache();
	const unsigned       all   = ccCloudBufferBit(ccCloudBufferKind::Position) | ccCloudBufferBit(ccCloudBufferKind::Color)
	                     | ccCloudBufferBit(ccCloudBufferKind::SF) | ccCloudBufferBit(ccCloudBufferKind::NormalIndex);
	QCOMPARE(cache.prepare(h.gl(), all, nullptr), ccCloudCachePrepare::Ready);
	QCOMPARE(cache.boxRebuildCount(), 1u);

	// a prepare with nothing changed
	QCOMPARE(cache.prepare(h.gl(), all, nullptr), ccCloudCachePrepare::Ready);
	QCOMPARE(cache.boxRebuildCount(), 1u);

	// colors, normals and the SF do not rebuild the table
	cloud->colorsHaveChanged();
	QCOMPARE(cache.prepare(h.gl(), all, nullptr), ccCloudCachePrepare::Ready);
	cloud->normalsHaveChanged();
	QCOMPARE(cache.prepare(h.gl(), all, nullptr), ccCloudCachePrepare::Ready);
	cloud->getCurrentDisplayedScalarField()->computeMinAndMax();
	QCOMPARE(cache.prepare(h.gl(), all, nullptr), ccCloudCachePrepare::Ready);
	QCOMPARE(cache.rebuildCount(ccCloudBufferKind::Color), 2u); // positive control: those prepares did rebuild their buffers
	QCOMPARE(cache.boxRebuildCount(), 1u);

	// a points change rebuilds it, with the new points
	QCOMPARE(cache.blockBoxes()[0].min[0], 0.0f);
	cloud->translate(CCVector3(100, 0, 0));
	QCOMPARE(cache.prepare(h.gl(), all, nullptr), ccCloudCachePrepare::Ready);
	QCOMPARE(cache.boxRebuildCount(), 2u);
	QCOMPARE(cache.blockBoxes()[0].min[0], 100.0f);
}

void TestCloudCulling::fullViewCountsEveryBlock()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	ccGLDrawStats stats;
	h.context().drawStats = &stats;
	const QImage image    = RenderWithViewRule(h, *cloud);
	h.context().drawStats = nullptr;
	QVERIFY2(!image.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(stats.blocksTotal, BlockCount(Count));
	QCOMPARE(stats.blocksDrawn, stats.blocksTotal);
	QCOMPARE(cloud->glCache().boxRebuildCount(), 1u);
}

void TestCloudCulling::partialViewCountsFewerBlocks_data()
{
	QTest::addColumn<unsigned>("decimStep");
	QTest::newRow("full draw") << 1u;
	QTest::newRow("decimated draw") << 4u;
}

void TestCloudCulling::partialViewCountsFewerBlocks()
{
	QFETCH(unsigned, decimStep);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	if (decimStep > 1)
	{
		SetDecimation(h.context(), Count, decimStep);
	}

	// a quarter of the X range, around the pivot: blocks 1 and 2 of 5
	const PartialResult r = RenderPartial(h, *cloud, 0.25);
	QVERIFY2(r.ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksTotal, BlockCount(Count));
	QVERIFY(r.stats.blocksDrawn < r.stats.blocksTotal);
	QCOMPARE(r.stats.blocksDrawn, std::uint64_t(2));

	// the culled draw gives the picture of the old path, and it shows points
	QVERIFY(GLTestHarness::DrawnFraction(r.old) > 0.0);
	QCOMPARE(DifferingPixels(r.cached, r.old), 0);
}

void TestCloudCulling::pointSizeWidensTheView_data()
{
	QTest::addColumn<unsigned>("pointSize");
	QTest::addColumn<unsigned>("blocksDrawn");
	// the view [3.5, 6.5] holds blocks 1 and 2; block 3 starts at x = 6.5536, 0.05 beyond the right edge
	QTest::newRow("size 1: block 3 stays out") << 1u << 2u;
	QTest::newRow("size 20: block 3 is in the margin") << 20u << 3u;
}

void TestCloudCulling::pointSizeWidensTheView()
{
	QFETCH(unsigned, pointSize);
	QFETCH(unsigned, blocksDrawn);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	cloud->setPointSize(pointSize);

	const PartialResult r = RenderPartial(h, *cloud, 3.0 / 11.0); // half width 5.5 -> 1.5
	QVERIFY2(r.ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksDrawn, static_cast<std::uint64_t>(blocksDrawn));
}

void TestCloudCulling::glTransformationIsInTheTest()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);

	// positive control: this view, with no transformation, holds blocks
	const PartialResult before = RenderPartial(h, *cloud, 0.5);
	QVERIFY2(before.ok, "view rule or GL failed");
	QVERIFY(before.stats.blocksDrawn > 0);

	// the entity moves 100 units along X: the matrices of the draw hold the move, so no block is in this view
	ccGLMatrix move;
	move.setTranslation(CCVector3(100, 0, 0));
	cloud->setGLTransformation(move);

	ccGLDrawStats stats;
	h.context().drawStats = &stats;
	const QImage image    = h.renderWithView(*cloud, OrthoProjectionOf(before.view), ccGLMatrixd());
	h.context().drawStats = nullptr;
	QVERIFY(!image.isNull());
	QCOMPARE(stats.blocksTotal, BlockCount(Count));
	QCOMPARE(stats.blocksDrawn, std::uint64_t(0));
}

void TestCloudCulling::cullingIsOnByDefault()
{
	// every test that turns it off is followed by 'cleanup', which turns it on again
	QVERIFY(ccPointCloud::IsBlockCullingEnabled());
	ccPointCloud::SetBlockCullingEnabled(false);
	QVERIFY(!ccPointCloud::IsBlockCullingEnabled());
}

void TestCloudCulling::partialViewEqualsUnculled_data()
{
	QTest::addColumn<int>("layout");
	QTest::addColumn<double>("factor");
	QTest::addColumn<quint64>("blocksDrawn");
	QTest::addColumn<quint64>("pointsSent");
	// blocks in X order: a quarter of the X range holds blocks 1 and 2 of 5 (one range)
	QTest::newRow("one range") << 0 << 0.25 << quint64(2) << quint64(2 * ccChunk::SIZE);
	// blocks 0, 2 and 4 in [4, 6], block 1 in [0, 1], block 3 in [9, 10]: three ranges, one multi-draw
	QTest::newRow("three ranges") << 1 << 0.4 << quint64(3) << quint64(2 * ccChunk::SIZE + (Count - 4 * ccChunk::SIZE));
}

void TestCloudCulling::partialViewEqualsUnculled()
{
	QFETCH(int, layout);
	QFETCH(double, factor);
	QFETCH(quint64, blocksDrawn);
	QFETCH(quint64, pointsSent);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = (layout == 0 ? MakeOrderedCloud(Count) : MakeBlockCloud(Count, {{4, 6}, {0, 1}, {4, 6}, {9, 10}, {4, 6}}));
	QVERIFY(cloud);

	bool              ok = false;
	const CullCompare r  = RenderPartialCulledAndNot(h, *cloud, factor, ok);
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksTotal, BlockCount(Count));
	QVERIFY(r.stats.blocksDrawn < r.stats.blocksTotal);
	QCOMPARE(r.stats.blocksDrawn, blocksDrawn);
	QCOMPARE(r.stats.cloudDrawCalls, std::uint64_t(1));
	QCOMPARE(r.stats.pointsSent, pointsSent);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestCloudCulling::emptyViewDrawsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// blocks 0 and 1 in [0, 1], blocks 2 to 4 in [9, 10]: half the X range around the pivot (5) holds none
	std::unique_ptr<ccPointCloud> cloud = MakeBlockCloud(Count, {{0, 1}, {0, 1}, {9, 10}});
	QVERIFY(cloud);

	bool              ok = false;
	const CullCompare r  = RenderPartialCulledAndNot(h, *cloud, 0.5, ok);
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksTotal, BlockCount(Count));
	QCOMPARE(r.stats.blocksDrawn, std::uint64_t(0));
	QCOMPARE(r.stats.cloudDrawCalls, std::uint64_t(0));
	QCOMPARE(r.stats.pointsSent, std::uint64_t(0));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	QCOMPARE(GLTestHarness::DrawnFraction(r.unculled), 0.0);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
}

void TestCloudCulling::fullViewDrawsAll()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);

	ccGLDrawStats stats;
	h.context().drawStats = &stats;
	const QImage culled   = RenderWithViewRule(h, *cloud);
	h.context().drawStats = nullptr;
	QVERIFY2(!culled.isNull(), "view rule or GL failed");
	QCOMPARE(cloud->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	QCOMPARE(stats.blocksTotal, BlockCount(Count));
	QCOMPARE(stats.blocksDrawn, stats.blocksTotal);
	QCOMPARE(stats.cloudDrawCalls, std::uint64_t(1));
	QCOMPARE(stats.pointsSent, std::uint64_t(Count));

	ccPointCloud::SetBlockCullingEnabled(false);
	const QImage unculled = RenderWithViewRule(h, *cloud);
	QVERIFY(!unculled.isNull());
	QCOMPARE(DifferingPixels(culled, unculled), 0);
}

void TestCloudCulling::wideEdgePoints_data()
{
	QTest::addColumn<unsigned>("pointSizeSetting"); // of the cloud (0: the size that GL holds)
	QTest::addColumn<float>("glPointSize");         // GL_POINT_SIZE before the draw (-1: the largest of GL_ALIASED_POINT_SIZE_RANGE)
	QTest::addColumn<float>("attenuationA");        // first term of GL_POINT_DISTANCE_ATTENUATION
	QTest::addColumn<bool>("programPointSize");     // GL_VERTEX_PROGRAM_POINT_SIZE enabled
	QTest::addColumn<quint64>("blocksDrawn");
	// the 4 edge blocks are 2.5 pixels beyond the edges of the view
	QTest::newRow("setting 10: the edge blocks are in the margin") << 10u << 1.0f << 1.0f << false << quint64(5);
	QTest::newRow("setting 1: the edge blocks are out") << 1u << 1.0f << 1.0f << false << quint64(1);
	QTest::newRow("setting 0, GL size 10") << 0u << 10.0f << 1.0f << false << quint64(5);
	QTest::newRow("setting 0, GL size 1") << 0u << 1.0f << 1.0f << false << quint64(1);
	QTest::newRow("setting 0, the largest GL size") << 0u << -1.0f << 1.0f << false << quint64(5);
	QTest::newRow("setting 0, GL size 1, attenuation") << 0u << 1.0f << 0.01f << false << quint64(5);
	QTest::newRow("setting 0, GL size 1, program point size") << 0u << 1.0f << 1.0f << true << quint64(5);
}

void TestCloudCulling::wideEdgePoints()
{
	QFETCH(unsigned, pointSizeSetting);
	QFETCH(float, glPointSize);
	QFETCH(float, attenuationA);
	QFETCH(bool, programPointSize);
	QFETCH(quint64, blocksDrawn);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeEdgeCloud();
	QVERIFY(cloud);
	cloud->setPointSize(pointSizeSetting);

	if (glPointSize < 0)
	{
		GLfloat range[2] = {0, 0};
		h.gl()->glGetFloatv(GL_ALIASED_POINT_SIZE_RANGE, range);
		glPointSize = range[1];
		qInfo("largest aliased point size: %g", static_cast<double>(glPointSize));
		QVERIFY(glPointSize >= 10.0f);
	}
	const PointStateScope pointState(h.gl(), glPointSize, attenuationA, programPointSize);

	// the fit view, then a zoom that puts the edges of the view 2.5 pixels inside the edge points (at +-1)
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	QVERIFY2(!RenderWithViewRule(h, *cloud).isNull(), "view rule or GL failed");
	const double fitHalf = (h.lastView().maxCorner.x - h.lastView().minCorner.x) / 2.0;
	QCOMPARE((h.lastView().maxCorner.y - h.lastView().minCorner.y) / 2.0, fitHalf); // a square view: one factor for X and Y
	const double          half = 1.0 / (1.0 + 2.5 / (GLTestHarness::ImageSize / 2.0)); // 1 - half is 2.5 pixels of the zoomed view
	const OrthoViewVolume view = ZoomedTowardPivot(h.lastView(), half / fitHalf);

	const CullCompare r = RenderCulledAndNot(h, *cloud, OrthoProjectionOf(view), ccGLMatrixd());
	QVERIFY(!r.culled.isNull() && !r.unculled.isNull());
	QVERIFY(r.cachedPath);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
	QCOMPARE(r.stats.blocksTotal, std::uint64_t(5));
	QCOMPARE(r.stats.blocksDrawn, blocksDrawn);

	// measured, not asserted: the pixels of the edge colors (wide points with their centre outside the view)
	int edgePixels = 0;
	for (int y = 0; y < r.unculled.height(); ++y)
	{
		for (int x = 0; x < r.unculled.width(); ++x)
		{
			const QRgb p = r.unculled.pixel(x, y);
			if (p == qRgb(255, 0, 0) || p == qRgb(0, 255, 0) || p == qRgb(0, 0, 255) || p == qRgb(255, 255, 0))
			{
				++edgePixels;
			}
		}
	}
	qInfo("edge pixels with culling off: %d", edgePixels);
}

void TestCloudCulling::transformAndPerspective_data()
{
	QTest::addColumn<bool>("perspective");
	QTest::newRow("GL transformation") << false;
	QTest::newRow("perspective view") << true;
}

void TestCloudCulling::transformAndPerspective()
{
	QFETCH(bool, perspective);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);

	ccGLMatrixd projection;
	ccGLMatrixd modelView;
	if (!perspective)
	{
		// 90 degrees about Z, then 100 units along X: the blocks lie along Y, far from the boxes of the table
		ccGLMatrix transform;
		transform.initFromParameters(static_cast<PointCoordinateType>(M_PI / 2.0), CCVector3(0, 0, 1), CCVector3(100, 0, 0));
		cloud->setGLTransformation(transform);

		// the view rule on the box that is shown: the box of the points, moved
		ccBBox                shown = cloud->getOwnBB() * transform;
		const OrthoViewVolume fit   = OrthoFitVolume(shown);
		const QString         why   = CheckOrthoViewHoldsBox(fit, shown);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		projection = OrthoProjectionOf(ZoomedTowardPivot(fit, 0.25));
	}
	else
	{
		const ccBBox          box = cloud->getOwnBB();
		const PerspectiveView fit = PerspectiveFitView(box);
		const QString         why = CheckCameraHoldsBox(fit.camera(GLTestHarness::ImageSize), fit.pivot, box);
		QVERIFY2(why.isEmpty(), qPrintable(why));
		const PerspectiveView zoomed = ZoomedTowardPivot(fit, 0.25);
		projection                   = zoomed.projection();
		modelView                    = zoomed.modelView();
	}

	const CullCompare r = RenderCulledAndNot(h, *cloud, projection, modelView);
	QVERIFY(!r.culled.isNull() && !r.unculled.isNull());
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksTotal, BlockCount(Count));
	QVERIFY(r.stats.blocksDrawn > 0); // a cull that missed the transformation would keep none here
	QVERIFY(r.stats.blocksDrawn < r.stats.blocksTotal);
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
}

void TestCloudCulling::decimatedCulls()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	SetDecimation(h.context(), Count, 3);

	bool              ok = false;
	const CullCompare r  = RenderPartialCulledAndNot(h, *cloud, 0.25, ok);
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksTotal, BlockCount(Count));
	QCOMPARE(r.stats.blocksDrawn, std::uint64_t(2));
	QCOMPARE(r.stats.cloudDrawCalls, std::uint64_t(2)); // one per kept block
	QCOMPARE(r.stats.pointsSent, std::uint64_t(2 * (ccChunk::SIZE / 3)));
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
	QCOMPARE(h.arrayBufferBinding(), 0);
}

void TestCloudCulling::pickingOnPartialView()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	h.context().drawingFlags |= CC_ENTITY_PICKING;

	// the picking draw holds the matrices of the picking view: the cull reads them as any draw does
	bool              ok = false;
	const CullCompare r  = RenderPartialCulledAndNot(h, *cloud, 0.25, ok);
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksDrawn, std::uint64_t(2));
	QVERIFY(GLTestHarness::DrawnFraction(r.unculled) > 0.0);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
}

void TestCloudCulling::boxTableFailureWarnsOnce()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	WarningCounter       warnings(QStringLiteral("[Cloud GPU cache]"));
	ccPointCloudGLCache& cache = cloud->glCache();
	const unsigned       pos   = ccCloudBufferBit(ccCloudBufferKind::Position);

	ccGLBufferTestHooks::failNextBoxTable = true;
	QCOMPARE(cache.prepare(h.gl(), pos, nullptr), ccCloudCachePrepare::Ready);
	QVERIFY(!ccGLBufferTestHooks::failNextBoxTable); // the hook was used
	QVERIFY(cache.blockBoxes().empty());
	QCOMPARE(warnings.count, 1);

	// the cloud draws every block (no table: no cull), and the picture is the unculled one
	bool              ok = false;
	const CullCompare r  = RenderPartialCulledAndNot(h, *cloud, 0.25, ok);
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksDrawn, r.stats.blocksTotal);
	QCOMPARE(DifferingPixels(r.culled, r.unculled), 0);
	QCOMPARE(warnings.count, 1);

	// the same points fail again: no second warning
	cache.releaseBuffers();
	ccGLBufferTestHooks::failNextBoxTable = true;
	QCOMPARE(cache.prepare(h.gl(), pos, nullptr), ccCloudCachePrepare::Ready);
	QVERIFY(cache.blockBoxes().empty());
	QCOMPARE(warnings.count, 1);

	// new points: the table is built, and culling is back
	cloud->translate(CCVector3(0, 0, 0.25f));
	QCOMPARE(cache.prepare(h.gl(), pos, nullptr), ccCloudCachePrepare::Ready);
	QCOMPARE(cache.blockBoxes().size(), static_cast<std::size_t>(BlockCount(Count)));
	QCOMPARE(warnings.count, 1);

	// positive control of the count: a failure for other points warns again
	cache.releaseBuffers();
	ccGLBufferTestHooks::failNextBoxTable = true;
	cloud->translate(CCVector3(0, 0, 0.25f));
	QCOMPARE(cache.prepare(h.gl(), pos, nullptr), ccCloudCachePrepare::Ready);
	QCOMPARE(warnings.count, 2);
}

void TestCloudCulling::visibilityOnPartialView_data()
{
	QTest::addColumn<int>("layout");
	QTest::addColumn<double>("factor");
	QTest::addColumn<unsigned>("decimStep");
	QTest::addColumn<QVector<unsigned>>("blocks");
	// the blocks of the view, as in partialViewEqualsUnculled and decimatedCulls
	QTest::newRow("three ranges") << 1 << 0.4 << 1u << QVector<unsigned>{0, 2, 4};
	QTest::newRow("one range, step 2") << 0 << 0.25 << 2u << QVector<unsigned>{1, 2};
}

//! #202: a cloud with a visibility table on a partial view: the cache sends the visible points of the blocks in the view
//! only (one multi-draw), and the picture is the picture of the old path
void TestCloudCulling::visibilityOnPartialView()
{
	QFETCH(int, layout);
	QFETCH(double, factor);
	QFETCH(unsigned, decimStep);
	QFETCH(QVector<unsigned>, blocks);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = (layout == 0 ? MakeOrderedCloud(Count) : MakeBlockCloud(Count, {{4, 6}, {0, 1}, {4, 6}, {9, 10}, {4, 6}}));
	QVERIFY(cloud);
	// the points i % 3 == 0 hidden (a write through the non-const getter, as the segment tool)
	QVERIFY(cloud->resetVisibilityArray());
	ccGenericPointCloud::VisibilityTableType& visibility = cloud->getTheVisibilityArray();
	for (unsigned i = 0; i < Count; ++i)
	{
		visibility[i] = (i % 3 == 0) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
	}
	if (decimStep > 1)
	{
		SetDecimation(h.context(), Count, decimStep);
	}

	// the visible points among those that the draw sends in the blocks of the view: per block, the first
	// floor(size / step) points of step 'decimStep' (counted from the rule above, not from the code under test)
	std::uint64_t visible = 0;
	std::uint64_t sent    = 0;
	for (unsigned b : blocks)
	{
		const unsigned start = b * static_cast<unsigned>(ccChunk::SIZE);
		const unsigned size  = std::min<unsigned>(ccChunk::SIZE, Count - start);
		for (unsigned k = 0; k < size / decimStep; ++k)
		{
			++sent;
			visible += ((start + k * decimStep) % 3 != 0) ? 1 : 0;
		}
	}
	QVERIFY(visible < sent); // positive control of the rule: the blocks of the view hold hidden points

	const PartialResult r = RenderPartial(h, *cloud, factor);
	QVERIFY2(r.ok, "view rule or GL failed");
	QVERIFY(r.cachedPath);
	QCOMPARE(r.stats.blocksTotal, BlockCount(Count));
	QCOMPARE(r.stats.blocksDrawn, std::uint64_t(blocks.size()));
	QCOMPARE(r.stats.cloudDrawCalls, std::uint64_t(1));
	QCOMPARE(r.stats.pointsSent, visible);
	QVERIFY(GLTestHarness::DrawnFraction(r.old) > 0.0);
	QCOMPARE(DifferingPixels(r.cached, r.old), 0);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestCloudCulling::partialViewAboveTheDrawLimit_data()
{
	QTest::addColumn<unsigned>("decimStep");
	QTest::newRow("full draw") << 1u;
	QTest::newRow("decimated draw") << 3u;
}

//! #212: a partial view of a cloud with more points than one draw call takes (a small injected limit)
/** Full draw: a multi-draw names its ranges from entry 0, so it cannot name the points above the limit: every block is
    sent, in ceil(count / limit) calls. Decimated draw: one run per block, so the view test still drops blocks; each kept
    block of 65536 sends floor(65536 / 3) = 21845 points in ceil(21845 / 1000) = 22 calls.
    The picture is the picture of the same view with the limit of GL.
**/
void TestCloudCulling::partialViewAboveTheDrawLimit()
{
	QFETCH(unsigned, decimStep);
	constexpr std::size_t Limit = 1000;

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeOrderedCloud(Count);
	QVERIFY(cloud);
	if (decimStep > 1)
	{
		SetDecimation(h.context(), Count, decimStep);
	}

	// the limit of GL: a quarter of the X range holds blocks 1 and 2 of 5
	bool              ok    = false;
	const CullCompare whole = RenderPartialCulledAndNot(h, *cloud, 0.25, ok);
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(whole.cachedPath);
	QCOMPARE(whole.stats.blocksDrawn, std::uint64_t(2));
	QVERIFY(GLTestHarness::DrawnFraction(whole.culled) > 0.0);

	CullCompare   split;
	std::size_t   largestCount = 0;
	std::size_t   largestFirst = 0;
	{
		const ccGLDrawLimit::TestOverride override(Limit);
		split = RenderPartialCulledAndNot(h, *cloud, 0.25, ok);
		for (const ccGLDrawLimit::Piece& piece : override.pieces())
		{
			largestCount = std::max(largestCount, piece.count);
			largestFirst = std::max(largestFirst, piece.first);
		}
	}
	QVERIFY2(ok, "view rule or GL failed");
	QVERIFY(split.cachedPath);
	QCOMPARE(split.stats.blocksTotal, BlockCount(Count));
	QCOMPARE(largestCount, Limit); // no range above the limit, and a full one exists
	QVERIFY(largestFirst <= Limit);
	if (decimStep == 1)
	{
		QCOMPARE(split.stats.blocksDrawn, BlockCount(Count));
		QCOMPARE(split.stats.pointsSent, std::uint64_t(Count));
		QCOMPARE(split.stats.cloudDrawCalls, std::uint64_t(Count / Limit)); // 300000 / 1000, no rest
	}
	else
	{
		const std::uint64_t blockPoints = ccChunk::SIZE / decimStep;
		QCOMPARE(split.stats.blocksDrawn, std::uint64_t(2));
		QCOMPARE(split.stats.pointsSent, 2 * blockPoints);
		QCOMPARE(split.stats.cloudDrawCalls, 2 * ((blockPoints + Limit - 1) / Limit));
	}
	QCOMPARE(DifferingPixels(split.culled, whole.culled), 0);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), GLenum(GL_NO_ERROR));
}

QTEST_MAIN(TestCloudCulling)
#include "TestCloudCulling.moc"
