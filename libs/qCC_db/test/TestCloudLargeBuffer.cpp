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

// Whole-cloud position buffer above 4 GiB (#67). Runs only with CC_TEST_LARGE_GL=1:
// it needs about 10 GiB of RAM and 4.3 GiB of video memory, and a few seconds to fill the cloud.

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "ViewFitHelpers.h"

// Qt
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <limits>
#include <memory>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;

	//! 358,000,000 points: 4,296,000,000 bytes of positions, above 4 GiB (4,294,967,296)
	constexpr unsigned LargeCount = 358000000u;
	//! The known square: a grid of 200 x 200 points, the last points of the cloud (in the last block)
	constexpr unsigned SquareSide  = 200;
	constexpr unsigned SquareCount = SquareSide * SquareSide;

	//! The position of the point 'i' of the square (z = 0)
	CCVector3 SquarePoint(unsigned i)
	{
		return CCVector3(static_cast<PointCoordinateType>(i % SquareSide), static_cast<PointCoordinateType>(i / SquareSide), 0);
	}

	//! The square alone: the small reference cloud
	std::unique_ptr<ccPointCloud> MakeSquareCloud()
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(SquareCount))
		{
			return nullptr;
		}
		for (unsigned i = 0; i < SquareCount; ++i)
		{
			cloud->addPoint(SquarePoint(i));
		}
		cloud->setPointSize(3);
		return cloud;
	}

	//! The large cloud: filler points, then the square (the last SquareCount points)
	/** Every filler point lies on the first point of the square (0, 0, 0): the box of the large cloud
	    is the box of the square, so both clouds are drawn in the same view (the view that fits the large cloud),
	    and the fillers draw on a pixel that the square draws too.
	    \return null if the allocation fails
	**/
	std::unique_ptr<ccPointCloud> MakeLargeCloud()
	{
		auto cloud = std::make_unique<ccPointCloud>(QString());
		if (!cloud->reserve(LargeCount))
		{
			return nullptr;
		}
		const CCVector3 filler = SquarePoint(0);
		for (unsigned i = 0; i < LargeCount - SquareCount; ++i)
		{
			cloud->addPoint(filler);
		}
		for (unsigned i = 0; i < SquareCount; ++i)
		{
			cloud->addPoint(SquarePoint(i));
		}
		cloud->setPointSize(3);
		return cloud;
	}

	//! Same view volume (same pivot, same extent)
	bool SameView(const OrthoViewVolume& a, const OrthoViewVolume& b)
	{
		return a.valid && b.valid && (a.minCorner - b.minCorner).norm() < 1.0e-9 && (a.maxCorner - b.maxCorner).norm() < 1.0e-9;
	}
} // namespace

class TestCloudLargeBuffer : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void largePositionBufferDrawsLastBlock();
};

void TestCloudLargeBuffer::largePositionBufferDrawsLastBlock()
{
	if (qgetenv("CC_TEST_LARGE_GL") != "1")
	{
		QSKIP("needs CC_TEST_LARGE_GL=1");
	}

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// the 4.3 GiB buffer is above the default GPU memory budget (2 GiB, #71): this test measures the buffer, not the budget
	ccGLProcessMemoryResidency().budget().setLimit(std::numeric_limits<std::uint64_t>::max());

	// the reference: the square alone, drawn from the cache
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	std::unique_ptr<ccPointCloud> square = MakeSquareCloud();
	QVERIFY(square);
	const QImage reference = RenderWithViewRule(h, *square);
	QVERIFY2(!reference.isNull(), "view rule or GL failed (reference)");
	QCOMPARE(square->lastDrawPath(), ccPointCloud::DrawPath::Cached);
	const OrthoViewVolume referenceView = h.lastView();
	// positive control: the reference shows the square (the comparison below can fail)
	QVERIFY(GLTestHarness::DrawnFraction(reference) > 0.1);
	QVERIFY(DifferingPixels(reference, GLTestHarness::BlankImage()) > 0);
	square.reset();

	QElapsedTimer fillTimer;
	fillTimer.start();
	std::unique_ptr<ccPointCloud> large = MakeLargeCloud();
	QVERIFY2(large, "cannot allocate 358,000,000 points");
	QCOMPARE(large->size(), LargeCount);
	qInfo("fill: %lld ms", static_cast<long long>(fillTimer.elapsed()));

	QElapsedTimer drawTimer;
	drawTimer.start();
	const QImage image = RenderWithViewRule(h, *large);
	qInfo("first draw (build and upload): %lld ms", static_cast<long long>(drawTimer.elapsed()));
	QVERIFY2(!image.isNull(), "view rule or GL failed (large cloud)");
	QCOMPARE(large->lastDrawPath(), ccPointCloud::DrawPath::Cached);

	// the same view for both images (the view that fits the large cloud)
	QVERIFY2(SameView(referenceView, h.lastView()), "the two images are not drawn in the same view");

	// the position buffer is above 4 GiB
	QVERIFY2(large->glCache().byteCount() > 4294967296ull, qPrintable(QString("byteCount %1").arg(large->glCache().byteCount())));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), GLenum(GL_NO_ERROR));

	// the last block is drawn: the image equals the image of the square alone
	QCOMPARE(DifferingPixels(image, reference), 0);
}

QTEST_MAIN(TestCloudLargeBuffer)
#include "TestCloudLargeBuffer.moc"
