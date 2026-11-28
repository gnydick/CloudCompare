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

// Box table of the cloud GPU cache and the count of the blocks outside the view (#69).
// The draw still draws every block: the tests count, and compare the picture with the old path.
// The clouds lie in block order along X, so a view on part of the X range holds few blocks.
// Partial views follow the view rule: the fit view of a render is asserted first (RenderWithViewRule),
// then the view zooms in toward its pivot only (ZoomedTowardPivot).

// qCC_db
#include <ccChunk.h>
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLTestHarness.h"
#include "ViewFitHelpers.h"

// Qt
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <memory>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::SetDecimation;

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
		ccPointCloud::SetGLCacheEnabled(true);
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

		ccPointCloud::SetGLCacheEnabled(false);
		result.old = h.renderWithView(cloud, projection, modelView);
		ccPointCloud::SetGLCacheEnabled(true);

		result.ok = !result.cached.isNull() && !result.old.isNull();
		return result;
	}

	std::uint64_t BlockCount(unsigned count)
	{
		return (static_cast<std::uint64_t>(count) + ccChunk::SIZE - 1) / ccChunk::SIZE;
	}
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
};

void TestCloudCulling::cleanup()
{
	ccPointCloud::SetGLCacheEnabled(true);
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

	// the draw still draws every block: the picture equals the old path, and it shows points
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

QTEST_MAIN(TestCloudCulling)
#include "TestCloudCulling.moc"
