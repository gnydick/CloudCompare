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

// Whole-cloud GPU cache of a point cloud (ccPointCloudGLCache) and the sliced upload of ccGLBufferSlot
// (the route of a failed mapping; both routes: TestGLBufferUpload).
// These tests prepare buffers only: no image is drawn, so no view is set (view rule: draw tests only).

// qCC_db
#include <ccGLBufferSlot.h>
#include <ccGLDrawStats.h>
#include <ccGLMemoryResidency.h>
#include <ccLog.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>
#include <ccScalarField.h>

// Local
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "StoresOfTests.h"
#include "TestControl.h"

// CCCoreLib
#include <CCConst.h>

// Qt
#include <QObject>
#include <QOpenGLContext>
#include <QTest>

// System
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <vector>

Q_DECLARE_METATYPE(ccCloudBufferKind)

namespace
{
	using Kind    = ccCloudBufferKind;
	using Prepare = ccCloudCachePrepare;

	//! Number of points of the test cloud
	constexpr unsigned PointCount = 1000;

	//! Mask of every kind
	constexpr unsigned AllKinds = ccCloudBufferBit(Kind::Position) | ccCloudBufferBit(Kind::Color) | ccCloudBufferBit(Kind::SF) | ccCloudBufferBit(Kind::NormalIndex);

	constexpr Kind Kinds[] = {Kind::Position, Kind::Color, Kind::SF, Kind::NormalIndex};

	//! Bytes per entry of each kind (the spec's layout)
	std::size_t BytesPerEntry(Kind kind)
	{
		switch (kind)
		{
		case Kind::Position:
			return 3 * sizeof(PointCoordinateType);
		case Kind::Color:
			return 4;
		case Kind::SF:
			return sizeof(float);
		case Kind::NormalIndex:
			return sizeof(float);
		case Kind::NormalVector:
			return 3 * sizeof(PointCoordinateType);
		case Kind::VisibleIndex:
		case Kind::VisibleStepIndex:
			return sizeof(GLuint);
		case Kind::Count:
			break;
		}
		return 0;
	}

	//! Start of every warning of the cloud GPU cache
	const char* CacheWarningStart = "[Cloud GPU cache]";

	//! Counts the warnings of the cloud GPU cache
	class WarningCounter : public ccLog
	{
	  public:
		WarningCounter()
		{
			ccLog::RegisterInstance(this);
		}
		~WarningCounter() override
		{
			ccLog::RegisterInstance(nullptr);
		}

		void logMessage(const Message& message) override
		{
			if ((message.level & 7) == LOG_WARNING && message.text.startsWith(QLatin1String(CacheWarningStart)))
			{
				++cacheWarnings;
			}
		}

		int cacheWarnings = 0;
	};

	//! A cloud with points, colors, normals and two scalar fields (the first one displayed)
	std::unique_ptr<ccPointCloud> MakeCloud(unsigned count = PointCount)
	{
		auto cloud = std::make_unique<ccPointCloud>("cloud");
		if (!cloud->reserve(count) || !cloud->reserveTheRGBTable() || !cloud->reserveTheNormsTable())
		{
			return nullptr;
		}
		for (unsigned i = 0; i < count; ++i)
		{
			cloud->addPoint(CCVector3(static_cast<PointCoordinateType>(i % 37), static_cast<PointCoordinateType>(i / 37), static_cast<PointCoordinateType>(i % 5)));
			cloud->addColor(ccColor::Rgb(static_cast<ColorCompType>(i % 256), 100, 200));
			CCVector3 n(static_cast<PointCoordinateType>(i % 3), 1, 0);
			n.normalize();
			cloud->addNorm(n);
		}
		for (const char* name : {"sf0", "sf1"})
		{
			const int index = cloud->addScalarField(name);
			if (index < 0)
			{
				return nullptr;
			}
			ccScalarField::Shared sf = cloud->getCCScalarField(index);
			for (unsigned i = 0; i < count; ++i)
			{
				sf->setValue(i, static_cast<ScalarType>(i));
			}
			sf->computeMinAndMax();
		}
		cloud->setCurrentDisplayedScalarField(0);
		return cloud;
	}

	//! Rebuild count of each kind, as a mask of the kinds whose count differs from 'before'
	unsigned RebuiltKinds(const ccPointCloudGLCache& cache, const std::vector<unsigned>& before)
	{
		unsigned mask = 0;
		for (Kind kind : Kinds)
		{
			if (cache.rebuildCount(kind) != before[static_cast<unsigned>(kind)])
			{
				mask |= ccCloudBufferBit(kind);
			}
		}
		return mask;
	}

	std::vector<unsigned> RebuildCounts(const ccPointCloudGLCache& cache)
	{
		std::vector<unsigned> counts(static_cast<unsigned>(Kind::Count), 0);
		for (Kind kind : Kinds)
		{
			counts[static_cast<unsigned>(kind)] = cache.rebuildCount(kind);
		}
		return counts;
	}

	//! The name of the GL buffer of a kind (0 if none). Leaves the binding at 0.
	GLuint BufferId(GLTestHarness& h, ccPointCloudGLCache& cache, Kind kind)
	{
		GLuint id = 0;
		if (cache.bind(kind))
		{
			id = static_cast<GLuint>(h.arrayBufferBinding());
		}
		h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
		return id;
	}

	//! The change that a row of eachChangeBuildsOnlyItsBuffer makes
	enum class Change
	{
		Points,
		Colors,
		Normals,
		SFData,
		OtherSF,
		PointCount
	};

	//! The source that a row of shortSourceFailsCheck shortens
	enum class Short
	{
		Colors,
		Normals,
		SF
	};

	//! How the box that an entity draws differs from the box of its points (#254)
	enum class DrawnBoxCase
	{
		DisplayOnlyPart, //!< the entity draws outside its points box (as the cubes of an octree do)
		GLTransformation //!< the entity is drawn moved by its GL transformation
	};

	//! The box of the display-only part of DisplayOnlyEntity: larger than the points box on each axis, with another centre
	ccBBox DisplayOnlyBox()
	{
		return ccBBox(CCVector3(-3, -2, -5), CCVector3(4, 6, 7), true);
	}

	//! An entity whose drawn box is larger than its data box. It holds a cloud, so it has something to draw.
	class DisplayOnlyEntity : public ccHObject
	{
	  public:
		explicit DisplayOnlyEntity(ccHObject& child)
		    : ccHObject(QString()) // no name: no PNG file
		{
			addChild(&child, DP_NONE);
		}

		~DisplayOnlyEntity() override
		{
			detachAllChildren();
		}

		ccBBox getOwnBB(bool withGLFeatures = false) override
		{
			return withGLFeatures ? DisplayOnlyBox() : ccBBox();
		}
	};
} // namespace

Q_DECLARE_METATYPE(Change)
Q_DECLARE_METATYPE(DrawnBoxCase)
Q_DECLARE_METATYPE(Short)

class TestCloudGLCache : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void glCacheSwitchDefaultsOn();
	void slicedUploadKeepsContent_data();
	void slicedUploadKeepsContent();
	void harnessResetsLastView();
	void harnessViewHoldsTheDrawnBox_data();
	void harnessViewHoldsTheDrawnBox();
	void firstPrepareBuildsEachKind();
	void secondPrepareBuildsNothing();
	void eachChangeBuildsOnlyItsBuffer_data();
	void eachChangeBuildsOnlyItsBuffer();
	void shortSourceFailsCheck_data();
	void shortSourceFailsCheck();
	void missingSourceFailsCheck();
	void shortSourceWarnsOnceOverFrames();
	void injectedAllocationFailureMarks();
	void lateSliceErrorMarks();
	void bindingsZeroAfterPrepare();
	void releaseGLCacheReleases();
	void releaseNeedsNoContext();
	void secondShareGroupRebuilds();
	void unusedNormalKindGivesRoom();
	void visibleKindsCheckTheirSources();
	void visibleKindsHoldTheVisiblePoints();
};

void TestCloudGLCache::cleanup()
{
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
	ccGLBufferTestHooks::failNextUploadMap  = false;
	ccGLBufferTestHooks::failNextUploadSlices = false;
}

void TestCloudGLCache::glCacheSwitchDefaultsOn()
{
	// the first test of the process: no test has changed the switch before
	QVERIFY(ccPointCloud::IsGLCacheEnabled());
	ccGLCacheTestAccess::SetCloudCacheEnabled(false);
	QVERIFY(!ccPointCloud::IsGLCacheEnabled());
	ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	QVERIFY(ccPointCloud::IsGLCacheEnabled());
}

void TestCloudGLCache::slicedUploadKeepsContent_data()
{
	QTest::addColumn<qulonglong>("byteCount");
	QTest::addColumn<unsigned>("slices");

	const qulonglong slice = ccGLBufferSlot::UploadSliceBytes;
	QTest::newRow("0 bytes") << qulonglong(0) << 0u;
	QTest::newRow("12 bytes") << qulonglong(12) << 1u;
	QTest::newRow("one slice") << slice << 1u;
	QTest::newRow("one slice + 12 bytes") << slice + 12 << 2u;
	QTest::newRow("two slices + 4 bytes") << 2 * slice + 4 << 3u;
}

void TestCloudGLCache::slicedUploadKeepsContent()
{
	QFETCH(qulonglong, byteCount);
	QFETCH(unsigned, slices);

	QCOMPARE(ccGLBufferSlot::UploadSliceBytes, std::size_t(64) << 20);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// a pattern that differs at each 4-byte word, so a misplaced slice shows
	const std::size_t          words = static_cast<std::size_t>(byteCount) / 4;
	std::vector<std::uint32_t> src(words);
	for (std::size_t i = 0; i < words; ++i)
	{
		src[i] = static_cast<std::uint32_t>(i * 2654435761u);
	}

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	const ccGLBufferSlot::Stamps stamps{1, 0, 0, 0};
	ccGLBufferTestHooks::uploadSliceCount = 12345;
	// no mapping: the slices alone write the buffer (an upload of 0 bytes maps nothing, and leaves the flag set)
	ccGLBufferTestHooks::failNextUploadMap = true;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, src.empty() ? nullptr : src.data(), byteCount, words, stamps), ccGLBufferSlot::Result::Ok);
	QCOMPARE(ccGLBufferTestHooks::failNextUploadMap, words == 0);
	QCOMPARE(ccGLBufferTestHooks::uploadSliceCount, slices);
	QCOMPARE(slot.byteCount(), static_cast<std::size_t>(byteCount));
	QCOMPARE(h.arrayBufferBinding(), 0);

	if (words != 0)
	{
		std::vector<std::uint32_t> back(words, 0);
		QVERIFY(slot.bind());
		h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(byteCount), back.data());
		h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
		QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
		QVERIFY(back == src);
	}
}

void TestCloudGLCache::harnessResetsLastView()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	h.render(*cloud);
	QVERIFY(h.lastView().valid);
	QCOMPARE(CheckOrthoViewHoldsBox(h.lastView(), cloud->getOwnBB()), QString());

	// an entity with no box draws nothing: the view of the previous render is not reported again
	ccPointCloud empty("empty");
	h.render(empty);
	QVERIFY(!h.lastView().valid);
}

void TestCloudGLCache::harnessViewHoldsTheDrawnBox_data()
{
	QTest::addColumn<DrawnBoxCase>("boxCase");
	QTest::newRow("display-only part") << DrawnBoxCase::DisplayOnlyPart;
	QTest::newRow("GL transformation") << DrawnBoxCase::GLTransformation;
}

void TestCloudGLCache::harnessViewHoldsTheDrawnBox()
{
	// #254: the fit view of 'render' holds all that the entity draws, not only the box of its points
	QFETCH(DrawnBoxCase, boxCase);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccBBox points = cloud->getOwnBB();
	QVERIFY(points.isValid());

	// the box that the entity draws, from the test's own numbers (not from the harness)
	ccBBox drawn;
	std::unique_ptr<DisplayOnlyEntity> entity;
	ccHObject*                         subject = cloud.get();
	switch (boxCase)
	{
	case DrawnBoxCase::DisplayOnlyPart:
		entity  = std::make_unique<DisplayOnlyEntity>(*cloud);
		subject = entity.get();
		drawn   = DisplayOnlyBox();
		drawn += points;
		break;
	case DrawnBoxCase::GLTransformation:
	{
		ccGLMatrix move;
		move.setTranslation(CCVector3(5 * points.getDiagVec().x, 0, 3 * points.getDiagVec().z));
		cloud->setGLTransformation(move);
		drawn = points * move;
		break;
	}
	}
	QVERIFY(drawn.isValid());

	// positive control: the fit view of the points box alone does not hold the drawn box
	QVERIFY(!CheckOrthoViewHoldsBox(OrthoFitVolume(points), drawn).isEmpty());

	QVERIFY(!h.render(*subject).isNull());
	QVERIFY(h.lastView().valid);
	QCOMPARE(CheckOrthoViewHoldsBox(h.lastView(), drawn), QString());
	QCOMPARE(CheckOrthoViewHoldsBox(h.lastView(), GLTestHarness::DrawnBox(*subject)), QString());
}

void TestCloudGLCache::firstPrepareBuildsEachKind()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(&cloud->glCache(), &cache);

	ccGLDrawStats stats;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, &stats), Prepare::Ready);

	std::size_t bytes = 0;
	for (Kind kind : Kinds)
	{
		QCOMPARE(cache.rebuildCount(kind), 1u);
		QCOMPARE(cache.entryCount(kind), static_cast<std::size_t>(PointCount));
		bytes += PointCount * BytesPerEntry(kind);
	}
	QCOMPARE(cache.byteCount(), bytes);
	QCOMPARE(stats.bytesBufferBuilds, static_cast<std::uint64_t>(bytes));
	QCOMPARE(stats.buildsPosition, 1u);
	QCOMPARE(stats.buildsColor, 1u);
	QCOMPARE(stats.buildsSF, 1u);
	QCOMPARE(stats.buildsNormal, 1u);

	// every buffer has the usage hint of the whole-object caches (#130)
	// control (TestCloudGLCacheUsageControl): one more buffer, with the usage hint that #130 took out of the caches
	StoresOfTests::SlotOfTests<ccGLBufferSlot> otherUsageStore;
	ccGLBufferSlot& otherUsage = otherUsageStore.slot;
	const bool     withOther = TestControl::Is("buffer-with-another-usage");
	if (withOther)
	{
		const float values[3] = {1.0f, 2.0f, 3.0f};
		QCOMPARE(otherUsage.upload(h.gl(), QOpenGLBuffer::VertexBuffer, GL_DYNAMIC_DRAW, values, sizeof(values), 3, ccGLBufferSlot::Stamps{}), ccGLBufferSlot::Result::Ok);
	}
	// the buffers to read: each kind of the cache (an index of Kinds), then the other buffer of the control
	const std::size_t bufferCount = std::size(Kinds) + (withOther ? 1 : 0);
	for (std::size_t i = 0; i < bufferCount; ++i)
	{
		GLint usage = -1;
		QVERIFY(i < std::size(Kinds) ? cache.bind(Kinds[i]) : otherUsage.bind());
		h.gl()->glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_USAGE, &usage);
		QVERIFY2(usage == static_cast<GLint>(ccGLBufferSlot::CacheUsage),
		         qPrintable(QString("a buffer does not have the usage hint of the caches: 0x%1, not 0x%2").arg(usage, 0, 16).arg(static_cast<GLint>(ccGLBufferSlot::CacheUsage), 0, 16)));
	}
	h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);

	// the content of the direct uploads is the source array as it is
	std::vector<float> positions(3 * PointCount);
	QVERIFY(cache.bind(Kind::Position));
	h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(positions.size() * sizeof(float)), positions.data());
	QVERIFY(std::memcmp(positions.data(), cloud->getPoint(0)->u, positions.size() * sizeof(float)) == 0);
	std::vector<float> sfValues(PointCount);
	QVERIFY(cache.bind(Kind::SF));
	h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(sfValues.size() * sizeof(float)), sfValues.data());
	QVERIFY(std::memcmp(sfValues.data(), cloud->getCurrentDisplayedScalarField()->getLocalValues(), sfValues.size() * sizeof(float)) == 0);
	std::vector<float> normalCodes(PointCount);
	QVERIFY(cache.bind(Kind::NormalIndex));
	h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(normalCodes.size() * sizeof(float)), normalCodes.data());
	h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
	QCOMPARE(normalCodes[7], static_cast<float>(cloud->getPointNormalIndex(7)));
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// a mask of one kind builds that kind only
	std::unique_ptr<ccPointCloud> other = MakeCloud();
	QVERIFY(other);
	QCOMPARE(other->glCache().prepare(h.gl(), ccCloudBufferBit(Kind::Position), nullptr), Prepare::Ready);
	QCOMPARE(other->glCache().rebuildCount(Kind::Position), 1u);
	QCOMPARE(other->glCache().rebuildCount(Kind::Color), 0u);
	QCOMPARE(other->glCache().byteCount(), PointCount * BytesPerEntry(Kind::Position));
}

void TestCloudGLCache::secondPrepareBuildsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();

	ccGLDrawStats first;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, &first), Prepare::Ready);
	QVERIFY(first.bytesBufferBuilds != 0);

	ccGLDrawStats second;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, &second), Prepare::Ready);
	for (Kind kind : Kinds)
	{
		QCOMPARE(cache.rebuildCount(kind), 1u);
	}
	QCOMPARE(second.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(second.buildsPosition + second.buildsColor + second.buildsSF + second.buildsNormal, 0u);
}

void TestCloudGLCache::eachChangeBuildsOnlyItsBuffer_data()
{
	QTest::addColumn<Change>("change");
	QTest::addColumn<unsigned>("rebuilt");

	QTest::newRow("points touched") << Change::Points << ccCloudBufferBit(Kind::Position);
	QTest::newRow("colors touched") << Change::Colors << ccCloudBufferBit(Kind::Color);
	QTest::newRow("normals touched") << Change::Normals << ccCloudBufferBit(Kind::NormalIndex);
	QTest::newRow("SF data touched") << Change::SFData << ccCloudBufferBit(Kind::SF);
	QTest::newRow("another SF displayed") << Change::OtherSF << ccCloudBufferBit(Kind::SF);
	QTest::newRow("point count changed") << Change::PointCount << AllKinds;
}

void TestCloudGLCache::eachChangeBuildsOnlyItsBuffer()
{
	QFETCH(Change, change);
	QFETCH(unsigned, rebuilt);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	const std::vector<unsigned> before = RebuildCounts(cache);

	switch (change)
	{
	case Change::Points:
		cloud->pointsHaveChanged();
		break;
	case Change::Colors:
		cloud->colorsHaveChanged();
		break;
	case Change::Normals:
		cloud->normalsHaveChanged();
		break;
	case Change::SFData:
		cloud->getCurrentDisplayedScalarField()->computeMinAndMax();
		break;
	case Change::OtherSF:
		cloud->setCurrentDisplayedScalarField(1);
		break;
	case Change::PointCount:
		QVERIFY(cloud->resize(PointCount + 1));
		break;
	}

	ccGLDrawStats stats;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, &stats), Prepare::Ready);
	QCOMPARE(RebuiltKinds(cache, before), rebuilt);
	QCOMPARE(stats.buildsPosition, (rebuilt & ccCloudBufferBit(Kind::Position)) ? 1u : 0u);
	QCOMPARE(stats.buildsColor, (rebuilt & ccCloudBufferBit(Kind::Color)) ? 1u : 0u);
	QCOMPARE(stats.buildsSF, (rebuilt & ccCloudBufferBit(Kind::SF)) ? 1u : 0u);
	QCOMPARE(stats.buildsNormal, (rebuilt & ccCloudBufferBit(Kind::NormalIndex)) ? 1u : 0u);
	for (Kind kind : Kinds)
	{
		QCOMPARE(cache.entryCount(kind), static_cast<std::size_t>(cloud->size()));
	}

	// and the change is consumed: the next prepare builds nothing
	const std::vector<unsigned> after = RebuildCounts(cache);
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QCOMPARE(RebuiltKinds(cache, after), 0u);
}

void TestCloudGLCache::shortSourceFailsCheck_data()
{
	QTest::addColumn<Short>("source");
	QTest::newRow("short color table") << Short::Colors;
	QTest::newRow("short normals table") << Short::Normals;
	QTest::newRow("short SF") << Short::SF;
}

void TestCloudGLCache::shortSourceFailsCheck()
{
	QFETCH(Short, source);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	switch (source)
	{
	case Short::Colors:
		cloud->rgbaColors()->resize(PointCount - 1);
		break;
	case Short::Normals:
		cloud->normals()->resize(PointCount - 1);
		break;
	case Short::SF:
		QVERIFY(cloud->getCurrentDisplayedScalarField()->resizeSafe(PointCount - 1));
		break;
	}

	WarningCounter counter;
	ccPointCloudGLCache& cache = cloud->glCache();
	ccGLDrawStats        stats;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, &stats), Prepare::SourceCheckFailed);
	QCOMPARE(cache.prepare(h.gl(), AllKinds, &stats), Prepare::SourceCheckFailed);
	QCOMPARE(counter.cacheWarnings, 1);

	// a failed check builds nothing at all
	for (Kind kind : Kinds)
	{
		QCOMPARE(cache.rebuildCount(kind), 0u);
	}
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QCOMPARE(stats.bytesBufferBuilds, std::uint64_t(0));
	QCOMPARE(stats.buildsPosition + stats.buildsColor + stats.buildsSF + stats.buildsNormal, 0u);
	QCOMPARE(h.arrayBufferBinding(), 0);

	// the positions alone read no short source
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::Position), &stats), Prepare::Ready);
}

void TestCloudGLCache::missingSourceFailsCheck()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// no colors, no normals, no SF; an unknown bit
	ccPointCloud cloud("bare");
	QVERIFY(cloud.reserve(10));
	for (unsigned i = 0; i < 10; ++i)
	{
		cloud.addPoint(CCVector3(static_cast<PointCoordinateType>(i), 0, 0));
	}

	WarningCounter       counter;
	ccPointCloudGLCache& cache = cloud.glCache();
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::Color), nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::NormalIndex), nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::SF), nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::Count), nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(counter.cacheWarnings, 4);
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::Position), nullptr), Prepare::Ready);
	QCOMPARE(cache.entryCount(Kind::Position), std::size_t(10));
	// a kind out of range has no buffer
	QVERIFY(!cache.bind(Kind::Count));
	QCOMPARE(cache.entryCount(Kind::Count), std::size_t(0));
	QCOMPARE(cache.rebuildCount(Kind::Count), 0u);
}

void TestCloudGLCache::shortSourceWarnsOnceOverFrames()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	const unsigned       kinds = ccCloudBufferBit(Kind::Position) | ccCloudBufferBit(Kind::Color);
	QVERIFY(cache.canTry(kinds)); // positive control
	QCOMPARE(cache.prepare(h.gl(), kinds, nullptr), Prepare::Ready);
	QVERIFY(cache.byteCount() > 0);

	// each frame of a draw that is refused: canTry, then releaseBuffers (as the draw leaves the cached path)
	cloud->rgbaColors()->resize(PointCount - 1);
	WarningCounter warnings;
	h.doneCurrent(); // no GL call
	for (int frame = 0; frame < 3; ++frame)
	{
		QVERIFY(!cache.canTry(kinds));
		cache.releaseBuffers();
	}
	QCOMPARE(warnings.cacheWarnings, 1);
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QVERIFY(cache.canTry(ccCloudBufferBit(Kind::Position))); // the colors only are short

	// release() clears the warning memory: the next refusal warns again
	cache.release();
	QVERIFY(!cache.canTry(kinds));
	QCOMPARE(warnings.cacheWarnings, 2);
}

void TestCloudGLCache::injectedAllocationFailureMarks()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QVERIFY(cache.byteCount() != 0);

	// the color buffer fails: every slot is released, not only the failed one
	WarningCounter counter;
	cloud->colorsHaveChanged();
	ccGLBufferTestHooks::failNextAllocation = true;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::RebuildFailed);
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QCOMPARE(counter.cacheWarnings, 1);
	QCOMPARE(h.arrayBufferBinding(), 0);

	// the mark holds while no value differs: nothing is tried, no new warning
	const std::vector<unsigned> marked = RebuildCounts(cache);
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Marked);
	QCOMPARE(cache.prepare(h.gl(), ccCloudBufferBit(Kind::Position), nullptr), Prepare::Marked);
	QCOMPARE(RebuiltKinds(cache, marked), 0u);
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QCOMPARE(counter.cacheWarnings, 1);

	// a changed value clears the mark
	cloud->pointsHaveChanged();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QVERIFY(cache.byteCount() != 0);
	QCOMPARE(counter.cacheWarnings, 1);
}

void TestCloudGLCache::lateSliceErrorMarks()
{
	// #87: GL reports an error after the slices of the color upload (as a late GL_OUT_OF_MEMORY):
	// the cache takes the path of a failed allocation (mark, one warning, no buffer; the cloud draws on the old path)
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QVERIFY(cache.byteCount() != 0);

	// control (TestCloudGLCacheLateErrorControl): an upload that does not see the error (the look-alike has no error to see)
	const bool lookAlike = TestControl::Is("slices-error-not-seen");
	WarningCounter counter;
	cloud->colorsHaveChanged();
	ccGLBufferTestHooks::failNextUploadMap    = true;
	ccGLBufferTestHooks::failNextUploadSlices = !lookAlike;
	const Prepare prepared = cache.prepare(h.gl(), AllKinds, nullptr);
	QVERIFY(!ccGLBufferTestHooks::failNextUploadMap);
	QVERIFY(!ccGLBufferTestHooks::failNextUploadSlices);
	QVERIFY2(prepared == Prepare::RebuildFailed, "a cache whose upload met a GL error after the slices did not fail");
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QCOMPARE(counter.cacheWarnings, 1);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// the mark holds while no value differs: nothing is tried, no new warning
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Marked);
	QCOMPARE(counter.cacheWarnings, 1);

	// a changed value clears the mark
	cloud->colorsHaveChanged();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QVERIFY(cache.byteCount() != 0);
}

void TestCloudGLCache::bindingsZeroAfterPrepare()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);

	// positive control: a bound buffer shows in the check
	QVERIFY(cache.bind(Kind::Color));
	QVERIFY(h.arrayBufferBinding() != 0);
	h.gl()->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLuint>(h.arrayBufferBinding()));
	QVERIFY(h.elementArrayBufferBinding() != 0);

	// Ready (a stale buffer is built)
	cloud->pointsHaveChanged();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	WarningCounter counter;
	// SourceCheckFailed
	QVERIFY(cache.bind(Kind::Color));
	cloud->rgbaColors()->resize(PointCount - 1);
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	cloud->rgbaColors()->resize(PointCount);

	// RebuildFailed
	QVERIFY(cache.bind(Kind::Position));
	cloud->pointsHaveChanged();
	ccGLBufferTestHooks::failNextAllocation = true;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::RebuildFailed);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);

	// Marked
	std::unique_ptr<ccPointCloud> other = MakeCloud();
	QVERIFY(other);
	QCOMPARE(other->glCache().prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	QVERIFY(other->glCache().bind(Kind::SF));
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Marked);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestCloudGLCache::releaseGLCacheReleases()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	// no cache object yet: the release makes none and does nothing
	cloud->releaseGLCache();

	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
	const GLuint id = BufferId(h, cache, Kind::Position);
	QVERIFY(id != 0);

	cloud->releaseGLCache();
	QCOMPARE(&cloud->glCache(), &cache);
	QCOMPARE(cache.byteCount(), std::size_t(0));
	QVERIFY(!cache.bind(Kind::Position));
	QVERIFY(h.gl()->glIsBuffer(id) == GL_FALSE);

	// the release also clears a failed mark
	ccGLBufferTestHooks::failNextAllocation = true;
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::RebuildFailed);
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Marked);
	cloud->releaseGLCache();
	QCOMPARE(cache.prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
}

void TestCloudGLCache::releaseNeedsNoContext()
{
	// 1. the context is alive, not current
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		std::unique_ptr<ccPointCloud> cloud = MakeCloud();
		QVERIFY(cloud);
		QCOMPARE(cloud->glCache().prepare(h.gl(), AllKinds, nullptr), Prepare::Ready);
		const GLuint id = BufferId(h, cloud->glCache(), Kind::Position);
		QVERIFY(id != 0);

		h.doneCurrent();
		QVERIFY(QOpenGLContext::currentContext() == nullptr);
		cloud->releaseGLCache();
		cloud.reset();
		QVERIFY(QOpenGLContext::currentContext() == nullptr);

		// Qt frees the buffers when the context is current again
		h.makeCurrent();
		QVERIFY(h.gl()->glIsBuffer(id) == GL_FALSE);
		QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
	}

	// 2. the context is destroyed first
	{
		GLTestHarnessPair pair;
		if (!pair.createFirst())
			CC_GL_SKIP();

		std::unique_ptr<ccPointCloud> cloud = MakeCloud();
		QVERIFY(cloud);
		QCOMPARE(cloud->glCache().prepare(pair.first->gl(), AllKinds, nullptr), Prepare::Ready);

		GLTestHarness::DestroyContextBeforeTestObjects(pair.first);
		QVERIFY(QOpenGLContext::currentContext() == nullptr);
		cloud->releaseGLCache();
		cloud.reset();
		QVERIFY(QOpenGLContext::currentContext() == nullptr);

		// a second destruction with a built cache and no context at all
		if (!pair.createFirst())
			CC_GL_SKIP();
		std::unique_ptr<ccPointCloud> other = MakeCloud();
		QVERIFY(other);
		QCOMPARE(other->glCache().prepare(pair.first->gl(), AllKinds, nullptr), Prepare::Ready);
		GLTestHarness::DestroyContextBeforeTestObjects(pair.first);
		other.reset();
		QVERIFY(QOpenGLContext::currentContext() == nullptr);
	}
}

void TestCloudGLCache::secondShareGroupRebuilds()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache = cloud->glCache();
	QCOMPARE(cache.prepare(pair.first->gl(), AllKinds, nullptr), Prepare::Ready);
	QOpenGLContext* firstContext = pair.first->context().qGLContext;

	// no draw ran: no process static of qCC_db exists in the first group
	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	QOpenGLContext* secondContext = pair.second->context().qGLContext;
	QVERIFY(secondContext->shareGroup() != firstContext->shareGroup());

	ccGLDrawStats stats;
	QCOMPARE(cache.prepare(pair.second->gl(), AllKinds, &stats), Prepare::Ready);
	for (Kind kind : Kinds)
	{
		QCOMPARE(cache.rebuildCount(kind), 2u);
	}
	QCOMPARE(stats.buildsPosition + stats.buildsColor + stats.buildsSF + stats.buildsNormal, 4u);
	QCOMPARE(pair.second->arrayBufferBinding(), 0);

	// a second prepare in that group builds nothing
	QCOMPARE(cache.prepare(pair.second->gl(), AllKinds, nullptr), Prepare::Ready);
	for (Kind kind : Kinds)
	{
		QCOMPARE(cache.rebuildCount(kind), 2u);
	}

	cloud.reset();
}

//! B-3 (#29): the cloud cache has the unused kinds of the mesh caches. The normals stay while the budget has room, and
//! they go (alone) when another holder needs the room; the positions that the draws ask for stay
void TestCloudGLCache::unusedNormalKindGivesRoom()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	constexpr std::uintptr_t View      = 1;
	ccGLMemoryResidency&     residency = ccGLProcessMemoryResidency();
	const std::uint64_t      limit0    = residency.budget().limit();
	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	ccPointCloudGLCache& cache       = cloud->glCache();
	const unsigned       withNormals = ccCloudBufferBit(Kind::Position) | ccCloudBufferBit(Kind::NormalIndex);
	const auto           paint       = [&](unsigned kinds) -> bool
	{
		residency.beginFrame(View);
		cache.markDrawn(1, false);
		const bool ready = cache.prepare(h.gl(), kinds, nullptr) == Prepare::Ready;
		residency.endFrame();
		residency.releaseRequested();
		return ready;
	};

	QVERIFY(paint(withNormals));
	// the normals hidden: from the second paint on they are unused; with room they stay
	for (int i = 0; i < 3; ++i)
	{
		QVERIFY(paint(ccCloudBufferBit(Kind::Position)));
		QCOMPARE(cache.entryCount(Kind::NormalIndex), static_cast<std::size_t>(PointCount));
	}

	// a less important holder asks for the bytes of the normals with no room: the normals go, the positions stay
	const std::uint64_t   normalBytes = PointCount * BytesPerEntry(Kind::NormalIndex);
	ccGLMemoryReservation other(residency); // another object: a key of its own
	residency.budget().setLimit(residency.budget().inUse());
	residency.beginFrame(View);
	other.markDrawn(9, false);
	const ccGLReserveResult asked = other.reserveFor(normalBytes);
	residency.endFrame();
	residency.releaseRequested();
	residency.budget().setLimit(limit0);
	QCOMPARE(asked, ccGLReserveResult::Evicting);
	QCOMPARE(cache.entryCount(Kind::NormalIndex), std::size_t(0));
	QCOMPARE(cache.entryCount(Kind::Position), static_cast<std::size_t>(PointCount));
	QCOMPARE(cache.rebuildCount(Kind::Position), 1u);
	QCOMPARE(static_cast<std::uint64_t>(cache.reservedBytes()), static_cast<std::uint64_t>(cache.byteCount()));
	QVERIFY(!cache.hasFailedMark());
}

//! #202: the visible kinds need a visibility table of one entry per point, and VisibleStepIndex a step of 2 or more
void TestCloudGLCache::visibleKindsCheckTheirSources()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	std::unique_ptr<ccPointCloud> cloud = MakeCloud();
	QVERIFY(cloud);
	WarningCounter       counter;
	ccPointCloudGLCache& cache   = cloud->glCache();
	const unsigned       visible = ccCloudBufferBit(Kind::VisibleIndex);
	const unsigned       stepped = ccCloudBufferBit(Kind::VisibleStepIndex);

	// no visibility table
	QVERIFY(!cache.canTry(visible));
	QCOMPARE(cache.prepare(h.gl(), visible, nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(cache.prepare(h.gl(), stepped, nullptr, 2), Prepare::SourceCheckFailed);
	QCOMPARE(cache.byteCount(), std::size_t(0));

	// a table: VisibleIndex is Ready; VisibleStepIndex with no step (1) fails its check, with a step of 2 it is Ready
	QVERIFY(cloud->resetVisibilityArray());
	QCOMPARE(cache.prepare(h.gl(), visible, nullptr), Prepare::Ready);
	QVERIFY(!cache.canTry(stepped));
	QCOMPARE(cache.prepare(h.gl(), stepped, nullptr), Prepare::SourceCheckFailed);
	QCOMPARE(cache.prepare(h.gl(), stepped, nullptr, 2), Prepare::Ready);

	// a table shorter than the cloud
	cloud->getTheVisibilityArray().resize(PointCount - 1);
	QVERIFY(!cache.canTry(visible));
	QCOMPARE(cache.prepare(h.gl(), visible, nullptr), Prepare::SourceCheckFailed);
	// one warning per failed check value: no table, no step, short table (the first canTry and prepare share one)
	QCOMPARE(counter.cacheWarnings, 3);
}

//! #202: the buffer of a visible kind holds the visible points of the draw, and its block starts count them per block
void TestCloudGLCache::visibleKindsHoldTheVisiblePoints()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// two blocks: 65536 + 4464 points
	constexpr unsigned Count = 70000;
	std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
	QVERIFY(cloud);
	QVERIFY(cloud->resetVisibilityArray());
	ccGenericPointCloud::VisibilityTableType& visibility = cloud->getTheVisibilityArray();
	for (unsigned i = 0; i < Count; ++i)
	{
		visibility[i] = (i % 3 == 0) ? CCCoreLib::POINT_HIDDEN : CCCoreLib::POINT_VISIBLE;
	}

	ccPointCloudGLCache& cache = cloud->glCache();
	const unsigned       kinds = ccCloudBufferBit(Kind::Position) | ccCloudBufferBit(Kind::VisibleIndex) | ccCloudBufferBit(Kind::VisibleStepIndex);
	QCOMPARE(cache.prepare(h.gl(), kinds, nullptr, 2), Prepare::Ready);

	// VisibleIndex: i % 3 == 0 hidden. Block 0 [0, 65536): 21846 hidden, 43690 visible.
	// Block 1 [65536, 70000): 65536 % 3 == 1, so 65538, ..., 69999 hidden: 1488; 4464 - 1488 = 2976 visible
	const std::vector<std::size_t> full = {0, 43690, 43690 + 2976};
	QCOMPARE(cache.visibleBlockStarts(Kind::VisibleIndex), full);
	QCOMPARE(cache.entryCount(Kind::VisibleIndex), full.back());
	// VisibleStepIndex, step 2: block 0 sends 0, 2, ..., 65534 (32768 points), of which the multiples of 6 are hidden
	// (10923: 0, 6, ..., 65532), 21845 visible. Block 1 sends 65536 + 2k for k < 2232; 65536 + 2k is a multiple of 3
	// when k % 3 == 1 (744 of them), 1488 visible
	const std::vector<std::size_t> stepped = {0, 21845, 21845 + 1488};
	QCOMPARE(cache.visibleBlockStarts(Kind::VisibleStepIndex), stepped);
	QCOMPARE(cache.entryCount(Kind::VisibleStepIndex), stepped.back());
	QCOMPARE(cache.byteCount(), std::size_t(Count) * BytesPerEntry(Kind::Position) + (full.back() + stepped.back()) * sizeof(GLuint));

	// the content of VisibleIndex: the visible point numbers, ascending
	QVERIFY(cache.bind(Kind::VisibleIndex));
	std::vector<GLuint> indexes(full.back());
	h.gl()->glGetBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(indexes.size() * sizeof(GLuint)), indexes.data());
	h.gl()->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	std::vector<GLuint> expected;
	for (unsigned i = 0; i < Count; ++i)
	{
		if (i % 3 != 0)
		{
			expected.push_back(i);
		}
	}
	QCOMPARE(indexes, expected);

	// a new table builds the visible kinds only
	const unsigned positionBuilds = cache.rebuildCount(Kind::Position);
	const unsigned visibleBuilds  = cache.rebuildCount(Kind::VisibleIndex);
	cloud->getTheVisibilityArray()[1] = CCCoreLib::POINT_HIDDEN;
	QCOMPARE(cache.prepare(h.gl(), kinds, nullptr, 2), Prepare::Ready);
	QCOMPARE(cache.rebuildCount(Kind::Position), positionBuilds);
	QCOMPARE(cache.rebuildCount(Kind::VisibleIndex), visibleBuilds + 1);
	QCOMPARE(cache.entryCount(Kind::VisibleIndex), full.back() - 1);

	// the release takes the block starts with the buffers
	cache.releaseBuffers();
	QVERIFY(cache.visibleBlockStarts(Kind::VisibleIndex).empty());
	QCOMPARE(cache.byteCount(), std::size_t(0));
}

QTEST_MAIN(TestCloudGLCache)
#include "TestCloudGLCache.moc"
