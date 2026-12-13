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

// qCC_db
#include <ccColorScale.h>
#include <ccGLBufferSlot.h>
#include <ccGLMemoryResidency.h>
#include <ccMesh.h>
#include <ccMeshBufferFill.h>
#include <ccMeshGLCache.h>
#include <ccPointCloud.h>
#include <ccScalarField.h>
#include <ccSubMesh.h>

// Local
#include "GLTestHarness.h"
#include "StoresOfTests.h"
#include "MeshFixtures.h"
#include "TestControl.h"

// Qt
#include <QObject>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QTest>

// System
#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace
{
	using Kind = ccMeshBufferKind;

	//! Three full rows of the grid and a ragged last one
	constexpr unsigned TriangleCount = MeshFixtures::GridWidth * 2 * 3 + 5;

	constexpr unsigned KindCount = static_cast<unsigned>(Kind::Count);

	unsigned Bit(Kind kind)
	{
		return ccMeshBufferBit(kind);
	}

	const unsigned IndexedVertexKinds  = Bit(Kind::IdxPosition) | Bit(Kind::IdxRGBA) | Bit(Kind::IdxSFColor) | Bit(Kind::IdxVertexNormal);
	const unsigned ExpandedVertexKinds = Bit(Kind::ExpPosition) | Bit(Kind::ExpRGBA) | Bit(Kind::ExpSFColor) | Bit(Kind::ExpVertexNormal) | Bit(Kind::ExpTriNormal) | Bit(Kind::ExpTexCoord);
	const unsigned AllVertexKinds      = IndexedVertexKinds | ExpandedVertexKinds;
	//! The kinds of a 'prepare' of the index cache, by name: required kinds (a Moving kind does not compile, #168)
	template <Kind... Kinds>
	constexpr ccMeshRequiredKinds Ask()
	{
		return ccMeshRequiredKinds::Of<Kinds...>();
	}
	//! A ccMesh draws its expanded triangles with glDrawArrays: it has no TrianglesExpanded buffer
	constexpr ccMeshRequiredKinds MeshIndexAsk = Ask<Kind::TrianglesIndexed, Kind::WireIndexed, Kind::WireExpanded>();
	constexpr ccMeshRequiredKinds SubIndexAsk  = MeshIndexAsk | Ask<Kind::TrianglesExpanded>();
	//! The kept-triangle kinds (SF values that hide triangles). A ccMesh holds all four.
	constexpr ccMeshRequiredKinds KeptIndexAsk = Ask<Kind::TrianglesIndexedKept, Kind::TrianglesExpandedKept, Kind::WireIndexedKept, Kind::WireExpandedKept>();
	//! The masks of those asks
	const unsigned MeshIndexKinds = MeshIndexAsk.bits();
	const unsigned SubIndexKinds  = SubIndexAsk.bits();
	const unsigned KeptIndexKinds = KeptIndexAsk.bits();
	//! The kinds of the Moving sequence (#118). A ccMesh holds all four.
	const unsigned MovingIndexKinds = Bit(Kind::TrianglesIndexedMoving) | Bit(Kind::TrianglesExpandedMoving) | Bit(Kind::WireIndexedMoving) | Bit(Kind::WireExpandedMoving);
	//! The filters of the kept kinds in these tests: the hidden SF values only (the vertices have no visibility table)
	const ccMeshKeepFilters SFFilter{true, false};

	//! Whether a kind is a wire kind (6 entries per triangle)
	bool IsWire(Kind kind)
	{
		return kind == Kind::WireIndexed || kind == Kind::WireExpanded || kind == Kind::WireIndexedKept || kind == Kind::WireExpandedKept;
	}

	//! Hides the values of the displayed SF below the middle of its range (grey display off)
	bool HideLowSFValues(MeshFixtures::Grid& grid)
	{
		ccScalarField& sf = *grid.sf;
		sf.showNaNValuesInGrey(false);
		sf.setMinDisplayed(sf.displayRange().min() + (sf.displayRange().max() - sf.displayRange().min()) / 2);
		return sf.mayHaveHiddenValues();
	}

	//! Size of one entry of each kind of buffer (bytes)
	std::size_t BytesPerEntry(Kind kind)
	{
		switch (kind)
		{
		case Kind::IdxPosition:
		case Kind::ExpPosition:
			return 12;
		case Kind::IdxSFColor:
		case Kind::ExpSFColor:
			return 3;
		case Kind::ExpTexCoord:
			return 8;
		default:
			return 4;
		}
	}

	//! A grid with the three cache objects of a mesh and its sub-mesh
	/** The caches are on the heap, so a test can destroy them at a chosen time.
	    Members are destroyed in reverse order: the caches before the meshes.
	**/
	struct Caches
	{
		MeshFixtures::Grid                 grid;
		std::unique_ptr<ccMeshVertexCache> vertex;
		std::unique_ptr<ccMeshIndexCache>  meshIndex;
		std::unique_ptr<ccMeshIndexCache>  subIndex;
		//! Index of a second scalar field (not the displayed one)
		int otherSF = -1;

		bool make(unsigned triangleCount = TriangleCount)
		{
			if (!MeshFixtures::MakeGrid(triangleCount, grid))
			{
				return false;
			}
			// a second scalar field (the cloud touches every stamp when it gets one, so it is added first)
			grid.sub->setName("grid.sub");
			otherSF = grid.cloud->addScalarField("grid.sf2");
			if (otherSF < 0)
			{
				return false;
			}
			const int firstSF = grid.cloud->getScalarFieldIndexByName("grid.sf");
			grid.cloud->setCurrentDisplayedScalarField(firstSF);
			if (grid.cloud->getCurrentDisplayedScalarField().get() != grid.sf || otherSF == firstSF)
			{
				return false;
			}
			// room for one more vertex: 'reserve' touches the stamps of the cloud, so it runs before any build
			if (!grid.cloud->reserve(grid.cloud->size() + 1))
			{
				return false;
			}
			vertex    = std::make_unique<ccGLCacheList::Listed<ccMeshVertexCache>>(*grid.mesh);
			meshIndex = std::make_unique<ccGLCacheList::Listed<ccMeshIndexCache>>(*grid.mesh);
			subIndex  = std::make_unique<ccGLCacheList::Listed<ccMeshIndexCache>>(*grid.sub);
			return true;
		}

		//! Prepares the vertex cache as a draw does: with the largest vertex number of the parent's index cache
		ccMeshCachePrepare prepareVertex(QOpenGLFunctions_2_1* gl, unsigned kinds, QString& warning)
		{
			return vertex->prepare(gl, kinds, meshIndex->parentMaxVertex(), warning);
		}

		//! Prepares every buffer of the three caches
		bool prepareAll(QOpenGLFunctions_2_1* gl)
		{
			QString warning;
			return prepareVertex(gl, AllVertexKinds, warning) == ccMeshCachePrepare::Ready
			       && meshIndex->prepare(gl, MeshIndexAsk, SFFilter, warning) == ccMeshCachePrepare::Ready
			       && subIndex->prepare(gl, SubIndexAsk, SFFilter, warning) == ccMeshCachePrepare::Ready
			       && warning.isEmpty();
		}
	};

	//! Mask of the kinds whose slot has this rebuild count
	template <class Cache>
	unsigned KindsWithRebuildCount(Cache& cache, unsigned count)
	{
		unsigned mask = 0;
		for (unsigned k = 0; k < KindCount; ++k)
		{
			if (cache.slot(static_cast<Kind>(k)).rebuildCount() == count)
			{
				mask |= 1u << k;
			}
		}
		return mask;
	}

	//! Reads the content of a built slot
	std::vector<unsigned char> ReadBack(GLTestHarness& h, ccGLBufferSlot& slot, GLenum target)
	{
		std::vector<unsigned char> bytes(slot.byteCount());
		if (!bytes.empty() && slot.bind())
		{
			h.gl()->glGetBufferSubData(target, 0, static_cast<GLsizeiptr>(bytes.size()), bytes.data());
		}
		else
		{
			bytes.clear();
		}
		h.gl()->glBindBuffer(target, 0);
		return bytes;
	}

	//! Size of a GL buffer, as the GL implementation reports it
	GLint BufferSize(GLTestHarness& h, ccGLBufferSlot& slot, GLenum target)
	{
		GLint size = -1;
		if (slot.bind())
		{
			h.gl()->glGetBufferParameteriv(target, GL_BUFFER_SIZE, &size);
		}
		h.gl()->glBindBuffer(target, 0);
		return size;
	}

	//! Usage hint of a GL buffer, as the GL implementation reports it
	GLint BufferUsage(GLTestHarness& h, ccGLBufferSlot& slot, GLenum target)
	{
		GLint usage = -1;
		if (slot.bind())
		{
			h.gl()->glGetBufferParameteriv(target, GL_BUFFER_USAGE, &usage);
		}
		h.gl()->glBindBuffer(target, 0);
		return usage;
	}

	template <class T>
	bool SameBytes(const std::vector<unsigned char>& bytes, const T* expected, std::size_t count)
	{
		return bytes.size() == count * sizeof(T) && count != 0 && std::memcmp(bytes.data(), expected, bytes.size()) == 0;
	}

	//! Changes of the sources (one per row of changeRebuildsOnlyDependents)
	enum class Change
	{
		Points,
		Colors,
		Normals,
		SFDisplayRange,
		ColorScale,
		DisplayedSF,
		TriNormalIndexes,
		TexCoordIndexes,
		SwapTriangles,
		SubMeshTriangle,
		CloudGrowsWithNoNotice
	};

	bool Apply(Change change, Caches& c)
	{
		MeshFixtures::Grid& grid = c.grid;
		switch (change)
		{
		case Change::Points:
			grid.cloud->pointsHaveChanged();
			return true;
		case Change::Colors:
			grid.cloud->colorsHaveChanged();
			return true;
		case Change::Normals:
			grid.cloud->normalsHaveChanged();
			return true;
		case Change::SFDisplayRange:
			grid.sf->setMinDisplayed(grid.sf->displayRange().start() + 1);
			return true;
		case Change::ColorScale:
			if (!grid.sf->getColorScale())
			{
				return false;
			}
			grid.sf->getColorScale()->update();
			return true;
		case Change::DisplayedSF:
			grid.cloud->setCurrentDisplayedScalarField(c.otherSF);
			return grid.cloud->getCurrentDisplayedScalarField().get() != grid.sf
			       && grid.cloud->getCurrentDisplayedScalarField().get() != nullptr;
		case Change::TriNormalIndexes:
			grid.mesh->setTriangleNormalIndexes(0, 3, 2, 1);
			return true;
		case Change::TexCoordIndexes:
			grid.mesh->setTriangleTexCoordIndexes(0, 3, 2, 1);
			return true;
		case Change::SwapTriangles:
			grid.mesh->swapTriangles(0, 1);
			return true;
		case Change::SubMeshTriangle:
			grid.sub->setTriangleIndex(0, 1);
			return true;
		case Change::CloudGrowsWithNoNotice:
		{
			// one more vertex in each per-vertex array, written with no call that touches a stamp
			const unsigned oldSize = grid.cloud->size();
			if (grid.cloud->capacity() <= oldSize || grid.cloud->rgbaColors()->capacity() <= oldSize || grid.cloud->normals()->capacity() <= oldSize)
			{
				// Caches::make reserved the room
				return false;
			}
			grid.cloud->addPoint(CCVector3(1, 2, 3));
			grid.cloud->rgbaColors()->emplace_back(ccColor::Rgba(1, 2, 3, 4));
			grid.cloud->normals()->emplace_back(static_cast<CompressedNormType>(5));
			for (unsigned i = 0; i < grid.cloud->getNumberOfScalarFields(); ++i)
			{
				if (!grid.cloud->getScalarField(static_cast<int>(i))->resizeSafe(oldSize + 1, true, 7.0f))
				{
					return false;
				}
			}
			return grid.cloud->size() == oldSize + 1;
		}
		}
		return false;
	}

	//! Results of 'prepare' that a row of bindingsAreZeroAfterPrepare asks for
	enum class Outcome
	{
		Ready,
		SourceCheckFailed,
		RebuildFailed,
		Marked
	};
} // namespace

Q_DECLARE_METATYPE(Change)
Q_DECLARE_METATYPE(Outcome)
Q_DECLARE_METATYPE(ccMeshBufferKind)

//! Buffer slot, vertex cache and index cache of a mesh, in an offscreen GL context
class TestMeshGLCache : public QObject
{
	Q_OBJECT

  private slots:
	void cleanup();

	void firstPrepareBuildsOnlyTheAskedBuffers();
	void secondPrepareRebuildsNothing();
	void changeRebuildsOnlyDependents_data();
	void changeRebuildsOnlyDependents();
	void entryCountsAndByteCounts();
	void buffersUseTheCacheUsage();
	void buffersHoldTheSourceData();
	void largestIndexesFollowTheStamps();
	void shortSourceFailsTheCheck_data();
	void shortSourceFailsTheCheck();
	void indexOutOfRangeFailsTheCheck();
	void shortSourceWarnsOncePerStampValue();
	void twoShortSourcesWarnOnceEach();
	void kindNotHeldFailsTheCheck();
	void unmapFailureIsRetried();
	void allocationFailureSetsTheMark();
	void lateSliceErrorSetsTheMark();
	void markClearsOnStampChangeAndOnRelease();
	void bindingsAreZeroAfterPrepare_data();
	void bindingsAreZeroAfterPrepare();
	void slotFreshnessFollowsStampsAndEntryCount();
	void slotRefusesMoreEntriesThanOneDrawCall();
	void emptySlotIsFreshWithNoBuffer();
	void sfKindsRebuildOnSFStampOnly();
	void sfKindEntryCountFollowsKeptList();
	void meshAcceptsTrianglesExpandedKept();
	void allHiddenGivesEmptyReadySlot();
	void sfKindWithoutDisplayedSFFailsCheck();
	void secondShareGroupRebuilds();
	void sharedContextReusesBuffers();
	void deleteWithNoCurrentContext();
	void deleteAfterContextDestroyed();
	void reservationMatchesBuiltSlots();
	void optionalKindAskTakesNoByteOfAnotherObject();
	void runsFollowTheStamps();
	void keptRunsReadTheKeptList();
	void blockBoxesFollowTheStamps();
	void keptBlockBoxesReadTheKeptList();
	void blockBoxesNeedValidIndexes();
};

void TestMeshGLCache::cleanup()
{
	// a failed test must not leave an injected failure for the next one
	ccGLBufferTestHooks::failNextAllocation = false;
	ccGLBufferTestHooks::failNextUnmap      = false;
	ccGLBufferTestHooks::failNextUploadMap    = false;
	ccGLBufferTestHooks::failNextUploadSlices = false;
}

void TestMeshGLCache::firstPrepareBuildsOnlyTheAskedBuffers()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition) | Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::Ready);
	QVERIFY(warning.isEmpty());
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), Bit(Kind::IdxPosition) | Bit(Kind::IdxRGBA));
	QCOMPARE(c.vertex->slot(Kind::IdxPosition).rebuildCount(), 1u);
	QCOMPARE(c.vertex->slot(Kind::IdxVertexNormal).rebuildCount(), 0u);
	QVERIFY(!c.vertex->slot(Kind::IdxVertexNormal).bind());
	QVERIFY(!c.vertex->failed());

	QCOMPARE(c.meshIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed>(), SFFilter, warning), ccMeshCachePrepare::Ready);
	QVERIFY(warning.isEmpty());
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), Bit(Kind::TrianglesIndexed));
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 0), ~Bit(Kind::TrianglesIndexed) & ((1u << KindCount) - 1));

	QCOMPARE(c.subIndex->prepare(h.gl(), Ask<Kind::WireExpanded>(), SFFilter, warning), ccMeshCachePrepare::Ready);
	QVERIFY(warning.isEmpty());
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), Bit(Kind::WireExpanded));
}

void TestMeshGLCache::secondPrepareRebuildsNothing()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	QVERIFY(c.prepareAll(h.gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);

	QVERIFY(c.prepareAll(h.gl()));
	QVERIFY(c.prepareAll(h.gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);
}

void TestMeshGLCache::changeRebuildsOnlyDependents_data()
{
	QTest::addColumn<Change>("change");
	QTest::addColumn<unsigned>("vertexKinds");
	QTest::addColumn<unsigned>("meshIndexKinds");
	QTest::addColumn<unsigned>("subIndexKinds");

	const unsigned none = 0;
	QTest::newRow("pointsHaveChanged") << Change::Points << (Bit(Kind::IdxPosition) | Bit(Kind::ExpPosition)) << none << none;
	QTest::newRow("colorsHaveChanged") << Change::Colors << (Bit(Kind::IdxRGBA) | Bit(Kind::ExpRGBA)) << none << none;
	QTest::newRow("normalsHaveChanged") << Change::Normals << (Bit(Kind::IdxVertexNormal) | Bit(Kind::ExpVertexNormal)) << none << none;
	QTest::newRow("sf.setMinDisplayed") << Change::SFDisplayRange << (Bit(Kind::IdxSFColor) | Bit(Kind::ExpSFColor)) << none << none;
	QTest::newRow("scale.update") << Change::ColorScale << (Bit(Kind::IdxSFColor) | Bit(Kind::ExpSFColor)) << none << none;
	QTest::newRow("switch of displayed SF") << Change::DisplayedSF << (Bit(Kind::IdxSFColor) | Bit(Kind::ExpSFColor)) << none << none;
	QTest::newRow("mesh.setTriangleNormalIndexes") << Change::TriNormalIndexes << Bit(Kind::ExpTriNormal) << none << none;
	QTest::newRow("mesh.setTriangleTexCoordIndexes") << Change::TexCoordIndexes << Bit(Kind::ExpTexCoord) << none << none;
	// the expanded index buffers of a sub-mesh hold triangle numbers only: they do not read the parent's triangles
	QTest::newRow("mesh.swapTriangles") << Change::SwapTriangles << ExpandedVertexKinds << MeshIndexKinds << (Bit(Kind::TrianglesIndexed) | Bit(Kind::WireIndexed));
	QTest::newRow("sub.setTriangleIndex") << Change::SubMeshTriangle << none << none << SubIndexKinds;
	// no stamp changes: the entry count of the indexed set (the cloud size) differs
	QTest::newRow("cloud grows with no notice") << Change::CloudGrowsWithNoNotice << IndexedVertexKinds << none << none;
}

void TestMeshGLCache::changeRebuildsOnlyDependents()
{
	QFETCH(Change, change);
	QFETCH(unsigned, vertexKinds);
	QFETCH(unsigned, meshIndexKinds);
	QFETCH(unsigned, subIndexKinds);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	QVERIFY(c.prepareAll(h.gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);

	QVERIFY(Apply(change, c));
	QVERIFY(c.prepareAll(h.gl()));

	// the dependents were built a second time, every other buffer was not
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 2), vertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds & ~vertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 2), meshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds & ~meshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 2), subIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds & ~subIndexKinds);

	// and the change is consumed
	QVERIFY(c.prepareAll(h.gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 2), vertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 2), meshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 2), subIndexKinds);
}

void TestMeshGLCache::entryCountsAndByteCounts()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(h.gl()));

	const std::size_t vertexCount   = c.grid.cloud->size();
	const std::size_t triangleCount = c.grid.mesh->size();
	const std::size_t subCount      = c.grid.sub->size();
	QVERIFY(vertexCount != 0 && triangleCount == TriangleCount && subCount != 0 && subCount != triangleCount);

	QCOMPARE(c.vertex->slot(Kind::IdxPosition).entryCount(), vertexCount);
	QCOMPARE(c.vertex->slot(Kind::IdxPosition).byteCount(), vertexCount * 12);
	QCOMPARE(c.vertex->slot(Kind::ExpSFColor).entryCount(), 3 * triangleCount);
	QCOMPARE(c.vertex->slot(Kind::ExpSFColor).byteCount(), 3 * triangleCount * 3);

	for (unsigned k = 0; k < KindCount; ++k)
	{
		const Kind kind = static_cast<Kind>(k);
		if (AllVertexKinds & Bit(kind))
		{
			const std::size_t entries = (IndexedVertexKinds & Bit(kind)) ? vertexCount : 3 * triangleCount;
			ccGLBufferSlot&   slot    = c.vertex->slot(kind);
			QCOMPARE(slot.entryCount(), entries);
			QCOMPARE(slot.byteCount(), entries * BytesPerEntry(kind));
			// the GL implementation holds a buffer of that size
			QCOMPARE(static_cast<std::size_t>(BufferSize(h, slot, GL_ARRAY_BUFFER)), slot.byteCount());
		}
		else if (SubIndexKinds & Bit(kind))
		{
			const std::size_t perTriangle = IsWire(kind) ? 6 : 3;
			if (MeshIndexKinds & Bit(kind))
			{
				ccGLBufferSlot& slot = c.meshIndex->slot(kind);
				QCOMPARE(slot.entryCount(), perTriangle * triangleCount);
				QCOMPARE(slot.byteCount(), perTriangle * triangleCount * 4);
				QCOMPARE(static_cast<std::size_t>(BufferSize(h, slot, GL_ELEMENT_ARRAY_BUFFER)), slot.byteCount());
			}
			ccGLBufferSlot& slot = c.subIndex->slot(kind);
			QCOMPARE(slot.entryCount(), perTriangle * subCount);
			QCOMPARE(slot.byteCount(), perTriangle * subCount * 4);
			QCOMPARE(static_cast<std::size_t>(BufferSize(h, slot, GL_ELEMENT_ARRAY_BUFFER)), slot.byteCount());
		}
		else
		{
			// the kept-triangle kinds and the Moving kinds were not asked for (see sfKindEntryCountFollowsKeptList, TestMeshMovingDraw)
			QVERIFY((KeptIndexKinds | MovingIndexKinds) & Bit(kind));
			QCOMPARE(c.meshIndex->slot(kind).rebuildCount(), 0u);
			QCOMPARE(c.subIndex->slot(kind).rebuildCount(), 0u);
		}
	}
}

void TestMeshGLCache::buffersUseTheCacheUsage()
{
	// GL_DYNAMIC_DRAW kept a large cache in system memory (#130)
	QCOMPARE(ccGLBufferSlot::CacheUsage, static_cast<GLenum>(GL_STATIC_DRAW));

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(h.gl()));

	// the buffers of the three caches
	std::vector<std::pair<ccGLBufferSlot*, GLenum>> buffers;
	for (unsigned k = 0; k < KindCount; ++k)
	{
		const Kind kind = static_cast<Kind>(k);
		if (AllVertexKinds & Bit(kind))
		{
			buffers.emplace_back(&c.vertex->slot(kind), GL_ARRAY_BUFFER);
		}
		if (MeshIndexKinds & Bit(kind))
		{
			buffers.emplace_back(&c.meshIndex->slot(kind), GL_ELEMENT_ARRAY_BUFFER);
		}
		if (SubIndexKinds & Bit(kind))
		{
			buffers.emplace_back(&c.subIndex->slot(kind), GL_ELEMENT_ARRAY_BUFFER);
		}
	}
	QVERIFY(buffers.size() >= 3);

	// control (TestMeshGLCacheUsageControl): one more buffer, with the usage hint that #130 took out of the caches
	StoresOfTests::SlotOfTests<ccGLBufferSlot> otherStore;
	ccGLBufferSlot& other = otherStore.slot;
	if (TestControl::Is("buffer-with-another-usage"))
	{
		const float values[3] = {1.0f, 2.0f, 3.0f};
		QCOMPARE(other.upload(h.gl(), QOpenGLBuffer::VertexBuffer, GL_DYNAMIC_DRAW, values, sizeof(values), 3, ccGLBufferSlot::Stamps{}), ccGLBufferSlot::Result::Ok);
		buffers.emplace_back(&other, GL_ARRAY_BUFFER);
	}

	const GLint expected = static_cast<GLint>(ccGLBufferSlot::CacheUsage);
	for (const auto& buffer : buffers)
	{
		const GLint usage = BufferUsage(h, *buffer.first, buffer.second);
		QVERIFY2(usage == expected, qPrintable(QString("a buffer does not have the usage hint of the caches: 0x%1, not 0x%2").arg(usage, 0, 16).arg(expected, 0, 16)));
	}
}

void TestMeshGLCache::buffersHoldTheSourceData()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(h.gl()));

	const ccMesh&       mesh          = *c.grid.mesh;
	const ccPointCloud& cloud         = *c.grid.cloud;
	const std::size_t   vertexCount   = cloud.size();
	const std::size_t   triangleCount = mesh.size();
	const std::size_t   subCount      = c.grid.sub->size();

	// direct uploads
	QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::IdxPosition), GL_ARRAY_BUFFER), cloud.getPoint(0)->u, vertexCount * 3));
	QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::IdxRGBA), GL_ARRAY_BUFFER), cloud.rgbaColors()->data(), vertexCount));
	QVERIFY(SameBytes(ReadBack(h, c.meshIndex->slot(Kind::TrianglesIndexed), GL_ELEMENT_ARRAY_BUFFER), mesh.triVertIndexesData(), triangleCount));

	// fills into the mapped buffer: the same bytes as a serial fill into memory
	{
		std::vector<ColorCompType> expected(vertexCount * 3);
		ccMeshBufferFill::FillSFColors(nullptr, cloud, *c.grid.sf, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::IdxSFColor), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<float> expected(vertexCount);
		ccMeshBufferFill::FillVertexNormalIndexes(nullptr, cloud, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::IdxVertexNormal), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<PointCoordinateType> expected(triangleCount * 9);
		ccMeshBufferFill::FillExpandedPositions(mesh, cloud, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::ExpPosition), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<ColorCompType> expected(triangleCount * 12);
		ccMeshBufferFill::FillExpandedRGBA(mesh, cloud, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::ExpRGBA), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<ColorCompType> expected(triangleCount * 9);
		ccMeshBufferFill::FillSFColors(&mesh, cloud, *c.grid.sf, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::ExpSFColor), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<float> expected(triangleCount * 3);
		ccMeshBufferFill::FillVertexNormalIndexes(&mesh, cloud, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::ExpVertexNormal), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<float> expected(triangleCount * 3);
		ccMeshBufferFill::FillTriNormalIndexes(mesh, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::ExpTriNormal), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	{
		std::vector<float> expected(triangleCount * 6);
		ccMeshBufferFill::FillTexCoords(mesh, expected.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.vertex->slot(Kind::ExpTexCoord), GL_ARRAY_BUFFER), expected.data(), expected.size()));
	}
	for (ccMeshBufferFill::Layout layout : {ccMeshBufferFill::Layout::Indexed, ccMeshBufferFill::Layout::Expanded})
	{
		const bool indexed = (layout == ccMeshBufferFill::Layout::Indexed);

		std::vector<unsigned> wire(triangleCount * 6);
		ccMeshBufferFill::FillWire(mesh, layout, wire.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.meshIndex->slot(indexed ? Kind::WireIndexed : Kind::WireExpanded), GL_ELEMENT_ARRAY_BUFFER), wire.data(), wire.size()));

		std::vector<unsigned> subWire(subCount * 6);
		ccMeshBufferFill::FillWire(*c.grid.sub, layout, subWire.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.subIndex->slot(indexed ? Kind::WireIndexed : Kind::WireExpanded), GL_ELEMENT_ARRAY_BUFFER), subWire.data(), subWire.size()));

		std::vector<unsigned> subTriangles(subCount * 3);
		ccMeshBufferFill::FillSubMeshTriangles(*c.grid.sub, layout, subTriangles.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, c.subIndex->slot(indexed ? Kind::TrianglesIndexed : Kind::TrianglesExpanded), GL_ELEMENT_ARRAY_BUFFER), subTriangles.data(), subTriangles.size()));
	}
}

void TestMeshGLCache::largestIndexesFollowTheStamps()
{
	// no GL call: the index cache computes the values from the triangles
	Caches c;
	QVERIFY(c.make());

	unsigned expected = 0;
	QVERIFY(ccMeshBufferFill::MaxVertexIndex(*c.grid.mesh, expected, ccParallel::Mode::Serial));
	unsigned value = 0;
	QVERIFY(c.meshIndex->maxVertexIndex(value));
	QCOMPARE(value, expected);
	QVERIFY(c.meshIndex->parentMaxVertex().any);
	QCOMPARE(c.meshIndex->parentMaxVertex().value, expected);
	// a ccMesh has no global triangle number
	QVERIFY(!c.meshIndex->maxGlobalTriangle(value));

	unsigned subExpected = 0;
	QVERIFY(ccMeshBufferFill::MaxVertexIndex(*c.grid.sub, subExpected, ccParallel::Mode::Serial));
	QVERIFY(c.subIndex->maxVertexIndex(value));
	QCOMPARE(value, subExpected);
	QVERIFY(c.subIndex->maxGlobalTriangle(value));
	QCOMPARE(value, 3 * ((TriangleCount - 1) / 3));
	// the largest vertex number of a sub-mesh never stands for the parent's
	QVERIFY(!c.subIndex->parentMaxVertex().any);

	// a new triangle with a larger vertex number
	const unsigned larger = c.grid.cloud->size() + 10;
	c.grid.mesh->addTriangle(0, 1, larger);
	QVERIFY(c.meshIndex->maxVertexIndex(value));
	QCOMPARE(value, larger);
	QCOMPARE(c.meshIndex->parentMaxVertex().value, larger);
	// the sub-mesh does not hold it yet
	QVERIFY(c.subIndex->maxVertexIndex(value));
	QCOMPARE(value, subExpected);
	QVERIFY(c.grid.sub->addTriangleIndex(c.grid.mesh->size() - 1));
	QVERIFY(c.subIndex->maxVertexIndex(value));
	QCOMPARE(value, larger);
	QVERIFY(c.subIndex->maxGlobalTriangle(value));
	QCOMPARE(value, c.grid.mesh->size() - 1);
}

void TestMeshGLCache::shortSourceFailsTheCheck_data()
{
	QTest::addColumn<ccMeshBufferKind>("kind");

	QTest::newRow("short RGBA, indexed") << Kind::IdxRGBA;
	QTest::newRow("short RGBA, expanded") << Kind::ExpRGBA;
	QTest::newRow("short normals, indexed") << Kind::IdxVertexNormal;
	QTest::newRow("short normals, expanded") << Kind::ExpVertexNormal;
	QTest::newRow("short SF, indexed") << Kind::IdxSFColor;
	QTest::newRow("short SF, expanded") << Kind::ExpSFColor;
}

void TestMeshGLCache::shortSourceFailsTheCheck()
{
	QFETCH(ccMeshBufferKind, kind);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	const unsigned shortSize = c.grid.cloud->size() - 1;
	if (kind == Kind::IdxRGBA || kind == Kind::ExpRGBA)
	{
		c.grid.cloud->rgbaColors()->resize(shortSize);
	}
	else if (kind == Kind::IdxVertexNormal || kind == Kind::ExpVertexNormal)
	{
		c.grid.cloud->normals()->resize(shortSize);
	}
	else
	{
		QVERIFY(c.grid.sf->resizeSafe(shortSize));
		QCOMPARE(c.grid.sf->size(), std::size_t(shortSize));
	}

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(kind) | Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains(c.grid.mesh->getName()));
	// a failed check builds nothing (also not the buffers with good sources) and sets no mark
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 0), (1u << KindCount) - 1);
	QVERIFY(!c.vertex->failed());

	// the buffers with good sources are still served
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.vertex->slot(Kind::IdxPosition).rebuildCount(), 1u);
}

void TestMeshGLCache::indexOutOfRangeFailsTheCheck()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// a global triangle number past the parent's size
	{
		Caches c;
		QVERIFY(c.make());
		c.grid.sub->setTriangleIndex(0, c.grid.mesh->size());

		QString warning;
		QCOMPARE(c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
		QVERIFY(warning.contains(c.grid.sub->getName()));
		QCOMPARE(KindsWithRebuildCount(*c.subIndex, 0), (1u << KindCount) - 1);
		QVERIFY(!c.subIndex->failed());
		// the parent is not concerned
		QCOMPARE(c.meshIndex->prepare(h.gl(), MeshIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
	}

	// a vertex number past the cloud's size
	{
		Caches c;
		QVERIFY(c.make());
		c.grid.mesh->addTriangle(0, 1, c.grid.cloud->size());
		c.grid.mesh->addTriangleNormalIndexes(0, 1, 2);
		c.grid.mesh->addTriangleTexCoordIndexes(0, 1, 2);

		QString warning;
		QCOMPARE(c.meshIndex->prepare(h.gl(), MeshIndexAsk, SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
		QVERIFY(warning.contains(c.grid.mesh->getName()));
		QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 0), (1u << KindCount) - 1);
		QVERIFY(!c.meshIndex->failed());

		// an expanded fill would read that vertex: it does not start
		warning.clear();
		QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::SourceCheckFailed);
		QVERIFY(!warning.isEmpty());
		QCOMPARE(KindsWithRebuildCount(*c.vertex, 0), (1u << KindCount) - 1);
		QVERIFY(!c.vertex->failed());

		// a default value (no parent index cache was asked) also stops an expanded fill
		QCOMPARE(c.vertex->prepare(h.gl(), Bit(Kind::ExpPosition), ccMeshBufferFill::ParentMaxVertex(), warning), ccMeshCachePrepare::SourceCheckFailed);
		QCOMPARE(KindsWithRebuildCount(*c.vertex, 0), (1u << KindCount) - 1);
	}
}

void TestMeshGLCache::shortSourceWarnsOncePerStampValue()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	c.grid.cloud->rgbaColors()->resize(c.grid.cloud->size() - 1);

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(!warning.isEmpty());

	warning = "old text";
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.isEmpty());

	// a change of another source gives no new warning
	c.grid.cloud->pointsHaveChanged();
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.isEmpty());

	c.grid.cloud->colorsHaveChanged();
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(!warning.isEmpty());
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.isEmpty());

	// the repaired table is served, with no warning
	QVERIFY(c.grid.cloud->resizeTheRGBTable());
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::Ready);
	QVERIFY(warning.isEmpty());
}

void TestMeshGLCache::twoShortSourcesWarnOnceEach()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// two draws in turn (a mesh and a sub-mesh on one vertex cache), each with its own short source
	Caches c;
	QVERIFY(c.make());
	c.grid.cloud->rgbaColors()->resize(c.grid.cloud->size() - 1);
	QVERIFY(c.grid.sf->resizeSafe(c.grid.cloud->size() - 1));

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains("color"));
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxSFColor), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains("scalar field"));

	// the next frames: no warning comes back
	for (int frame = 0; frame < 3; ++frame)
	{
		warning = "old text";
		QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
		QVERIFY(warning.isEmpty());
		warning = "old text";
		QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxSFColor), warning), ccMeshCachePrepare::SourceCheckFailed);
		QVERIFY(warning.isEmpty());
	}

	// a change of one short source gives one new warning, for that source only
	c.grid.cloud->colorsHaveChanged();
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxSFColor), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.isEmpty());
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains("color"));
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.isEmpty());
}

void TestMeshGLCache::kindNotHeldFailsTheCheck()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	const unsigned allKinds = (1u << KindCount) - 1;
	QString        warning;

	// a ccMesh has no TrianglesExpanded buffer: the request is not 'Ready', and nothing is built
	QCOMPARE(c.meshIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed, Kind::TrianglesExpanded>(), SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains(c.grid.mesh->getName()));
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 0), allKinds);
	QVERIFY(!c.meshIndex->failed());
	warning = "old text";
	QCOMPARE(c.meshIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed, Kind::TrianglesExpanded>(), SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.isEmpty());
	// a sub-mesh has one
	QCOMPARE(c.subIndex->prepare(h.gl(), Ask<Kind::TrianglesExpanded>(), SFFilter, warning), ccMeshCachePrepare::Ready);

	// a kind of the other cache
	QCOMPARE(c.subIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed, Kind::IdxPosition>(), SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains(c.grid.sub->getName()));
	QCOMPARE(c.subIndex->slot(Kind::TrianglesIndexed).rebuildCount(), 0u);
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition) | Bit(Kind::WireIndexed), warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains(c.grid.mesh->getName()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 0), allKinds);
	QVERIFY(!c.vertex->failed());
	// the slot of such a kind is never built
	QVERIFY(!c.vertex->slot(Kind::WireIndexed).bind());
	QVERIFY(!c.subIndex->slot(Kind::IdxPosition).bind());

	// the requests that the caches can build are served
	QCOMPARE(c.meshIndex->prepare(h.gl(), MeshIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.prepareVertex(h.gl(), AllVertexKinds, warning), ccMeshCachePrepare::Ready);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
}

void TestMeshGLCache::unmapFailureIsRetried()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	QString warning;
	ccGLBufferTestHooks::failNextUnmap = true;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::RebuildFailed);
	QVERIFY(!ccGLBufferTestHooks::failNextUnmap);
	QVERIFY(warning.contains(c.grid.mesh->getName()));
	QVERIFY(!c.vertex->failed());
	QCOMPARE(c.vertex->slot(Kind::ExpPosition).rebuildCount(), 0u);
	QVERIFY(!c.vertex->slot(Kind::ExpPosition).bind());

	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::Ready);
	QVERIFY(warning.isEmpty());
	QCOMPARE(c.vertex->slot(Kind::ExpPosition).rebuildCount(), 1u);

	// a second failure of the same cache object is silent
	c.grid.cloud->pointsHaveChanged();
	ccGLBufferTestHooks::failNextUnmap = true;
	warning                            = "old text";
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::RebuildFailed);
	QVERIFY(!ccGLBufferTestHooks::failNextUnmap);
	QVERIFY(warning.isEmpty());
	QVERIFY(!c.vertex->failed());
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.vertex->slot(Kind::ExpPosition).rebuildCount(), 2u);

	// until the buffers are released (a display change): then it warns again
	c.vertex->releaseAll();
	ccGLBufferTestHooks::failNextUnmap = true;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::RebuildFailed);
	QVERIFY(warning.contains(c.grid.mesh->getName()));

	// the same for an index cache
	ccGLBufferTestHooks::failNextUnmap = true;
	QCOMPARE(c.subIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed>(), SFFilter, warning), ccMeshCachePrepare::RebuildFailed);
	QVERIFY(warning.contains(c.grid.sub->getName()));
	QVERIFY(!c.subIndex->failed());
	QCOMPARE(c.subIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed>(), SFFilter, warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.subIndex->slot(Kind::TrianglesIndexed).rebuildCount(), 1u);
}

void TestMeshGLCache::lateSliceErrorSetsTheMark()
{
	// #87: GL reports an error after the slices of the position upload (as a late GL_OUT_OF_MEMORY):
	// the cache takes the path of a failed allocation (mark, one warning, no buffer; the mesh draws on the old path)
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Ready);
	QVERIFY(c.vertex->slot(Kind::IdxPosition).entryCount() != 0);

	// control (TestMeshGLCacheLateErrorControl): an upload that does not see the error (the look-alike has no error to see)
	const bool lookAlike = TestControl::Is("slices-error-not-seen");
	c.grid.cloud->pointsHaveChanged();
	ccGLBufferTestHooks::failNextUploadMap    = true;
	ccGLBufferTestHooks::failNextUploadSlices = !lookAlike;
	const ccMeshCachePrepare prepared = c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning);
	QVERIFY(!ccGLBufferTestHooks::failNextUploadMap);
	QVERIFY(!ccGLBufferTestHooks::failNextUploadSlices);
	QVERIFY2(prepared == ccMeshCachePrepare::RebuildFailed, "a cache whose upload met a GL error after the slices did not fail");
	QVERIFY(c.vertex->failed());
	QVERIFY(warning.contains(c.grid.mesh->getName()));
	ccGLBufferSlot& slot = c.vertex->slot(Kind::IdxPosition);
	QVERIFY(!slot.bind());
	QCOMPARE(slot.byteCount(), std::size_t(0));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// a marked cache builds nothing and warns no more
	warning = "old text";
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Marked);
	QVERIFY(warning.isEmpty());
}

void TestMeshGLCache::allocationFailureSetsTheMark()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.meshIndex->prepare(h.gl(), MeshIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
	QVERIFY(c.vertex->slot(Kind::IdxPosition).entryCount() != 0);

	ccGLBufferTestHooks::failNextAllocation = true;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition) | Bit(Kind::ExpPosition), warning), ccMeshCachePrepare::RebuildFailed);
	QVERIFY(!ccGLBufferTestHooks::failNextAllocation);
	QVERIFY(c.vertex->failed());
	// the warning names the mesh and the reason
	QVERIFY(warning.contains(c.grid.mesh->getName()));
	QVERIFY(warning.contains("memory", Qt::CaseInsensitive));
	// every slot of that cache object is released
	for (unsigned k = 0; k < KindCount; ++k)
	{
		ccGLBufferSlot& slot = c.vertex->slot(static_cast<Kind>(k));
		QVERIFY(!slot.bind());
		QCOMPARE(slot.entryCount(), std::size_t(0));
		QCOMPARE(slot.byteCount(), std::size_t(0));
	}
	QCOMPARE(h.arrayBufferBinding(), 0);
	// the other cache objects keep their buffers
	QVERIFY(!c.meshIndex->failed());
	QVERIFY(c.meshIndex->slot(Kind::TrianglesIndexed).entryCount() != 0);

	// a marked cache builds nothing and warns no more
	warning = "old text";
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Marked);
	QVERIFY(warning.isEmpty());
	QCOMPARE(c.vertex->slot(Kind::IdxPosition).rebuildCount(), 1u);

	// the same for an index cache
	ccGLBufferTestHooks::failNextAllocation = true;
	QCOMPARE(c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning), ccMeshCachePrepare::RebuildFailed);
	QVERIFY(c.subIndex->failed());
	QVERIFY(warning.contains(c.grid.sub->getName()));
	QCOMPARE(c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning), ccMeshCachePrepare::Marked);
	QVERIFY(warning.isEmpty());
	QVERIFY(!c.meshIndex->failed());
}

void TestMeshGLCache::markClearsOnStampChangeAndOnRelease()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QString warning;

	// vertex cache: the three cloud stamps and the three mesh stamps
	const auto markVertexCache = [&]()
	{
		// no buffer is left, so the next call must build one
		c.vertex->releaseAll();
		ccGLBufferTestHooks::failNextAllocation = true;
		return c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning) == ccMeshCachePrepare::RebuildFailed && c.vertex->failed();
	};

	QVERIFY(markVertexCache());
	// the stamp of the scalar field is not one of the stored values
	c.grid.sf->setMinDisplayed(c.grid.sf->displayRange().start() + 1);
	QVERIFY(c.vertex->failed());
	QVERIFY(c.vertex->failed()); // the test itself changes nothing

	c.grid.cloud->pointsHaveChanged();
	QVERIFY(!c.vertex->failed());
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Ready);

	QVERIFY(markVertexCache());
	c.grid.cloud->colorsHaveChanged();
	QVERIFY(!c.vertex->failed());

	QVERIFY(markVertexCache());
	c.grid.cloud->normalsHaveChanged();
	QVERIFY(!c.vertex->failed());

	QVERIFY(markVertexCache());
	c.grid.mesh->setTriangleNormalIndexes(0, 3, 2, 1);
	QVERIFY(!c.vertex->failed());

	QVERIFY(markVertexCache());
	c.grid.mesh->setTriangleTexCoordIndexes(0, 3, 2, 1);
	QVERIFY(!c.vertex->failed());

	QVERIFY(markVertexCache());
	c.grid.mesh->flipTriangles();
	QVERIFY(!c.vertex->failed());

	// 'prepare' also runs the test: a changed stamp gives a new try in the same call
	QVERIFY(markVertexCache());
	c.grid.cloud->pointsHaveChanged();
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Ready);

	QVERIFY(markVertexCache());
	c.vertex->releaseAll();
	QVERIFY(!c.vertex->failed());
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition), warning), ccMeshCachePrepare::Ready);

	// index cache of a sub-mesh: the triangles stamp of the parent and the sub-mesh stamp
	const auto markSubIndexCache = [&]()
	{
		c.subIndex->releaseAll();
		ccGLBufferTestHooks::failNextAllocation = true;
		return c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning) == ccMeshCachePrepare::RebuildFailed && c.subIndex->failed();
	};

	QVERIFY(markSubIndexCache());
	c.grid.cloud->pointsHaveChanged();
	QVERIFY(c.subIndex->failed());

	c.grid.mesh->flipTriangles();
	QVERIFY(!c.subIndex->failed());

	QVERIFY(markSubIndexCache());
	c.grid.sub->setTriangleIndex(0, 1);
	QVERIFY(!c.subIndex->failed());

	QVERIFY(markSubIndexCache());
	c.subIndex->releaseAll();
	QVERIFY(!c.subIndex->failed());
	QCOMPARE(c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
}

void TestMeshGLCache::bindingsAreZeroAfterPrepare_data()
{
	QTest::addColumn<Outcome>("outcome");

	QTest::newRow("Ready") << Outcome::Ready;
	QTest::newRow("SourceCheckFailed") << Outcome::SourceCheckFailed;
	QTest::newRow("RebuildFailed") << Outcome::RebuildFailed;
	QTest::newRow("Marked") << Outcome::Marked;
}

void TestMeshGLCache::bindingsAreZeroAfterPrepare()
{
	QFETCH(Outcome, outcome);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	// buffers of other code, bound before each call
	QOpenGLBuffer otherArray(QOpenGLBuffer::VertexBuffer);
	QOpenGLBuffer otherIndex(QOpenGLBuffer::IndexBuffer);
	QVERIFY(otherArray.create());
	QVERIFY(otherIndex.create());
	const auto bindOthers = [&]()
	{
		return otherArray.bind() && otherIndex.bind() && h.arrayBufferBinding() != 0 && h.elementArrayBufferBinding() != 0;
	};

	{
		Caches c;
		QVERIFY(c.make());
		QString warning;

		ccMeshCachePrepare expected = ccMeshCachePrepare::Ready;
		switch (outcome)
		{
		case Outcome::Ready:
			break;
		case Outcome::SourceCheckFailed:
			// short colors for the vertex cache, a bad triangle number for the index cache
			c.grid.cloud->rgbaColors()->resize(c.grid.cloud->size() - 1);
			c.grid.sub->setTriangleIndex(0, c.grid.mesh->size());
			expected = ccMeshCachePrepare::SourceCheckFailed;
			break;
		case Outcome::RebuildFailed:
			expected = ccMeshCachePrepare::RebuildFailed;
			break;
		case Outcome::Marked:
			ccGLBufferTestHooks::failNextAllocation = true;
			QCOMPARE(c.prepareVertex(h.gl(), AllVertexKinds, warning), ccMeshCachePrepare::RebuildFailed);
			ccGLBufferTestHooks::failNextAllocation = true;
			QCOMPARE(c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning), ccMeshCachePrepare::RebuildFailed);
			expected = ccMeshCachePrepare::Marked;
			break;
		}

		QVERIFY(bindOthers());
		ccGLBufferTestHooks::failNextUnmap = (outcome == Outcome::RebuildFailed);
		QCOMPARE(c.prepareVertex(h.gl(), AllVertexKinds, warning), expected);
		QCOMPARE(h.arrayBufferBinding(), 0);
		QCOMPARE(h.elementArrayBufferBinding(), 0);

		QVERIFY(bindOthers());
		ccGLBufferTestHooks::failNextUnmap = (outcome == Outcome::RebuildFailed);
		QCOMPARE(c.subIndex->prepare(h.gl(), SubIndexAsk, SFFilter, warning), expected);
		QCOMPARE(h.arrayBufferBinding(), 0);
		QCOMPARE(h.elementArrayBufferBinding(), 0);
	}

	otherArray.destroy();
	otherIndex.destroy();
}

void TestMeshGLCache::slotFreshnessFollowsStampsAndEntryCount()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const ccGLBufferSlot::Stamps stamps{11, 12, 0, 0};
	const std::vector<float>     data{1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
	const std::size_t            byteCount = data.size() * sizeof(float);

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QVERIFY(!slot.isFresh(stamps, 2));
	QVERIFY(!slot.bind());

	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, GL_DYNAMIC_DRAW, data.data(), byteCount, 2, stamps), ccGLBufferSlot::Result::Ok);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(slot.rebuildCount(), 1u);
	QCOMPARE(slot.entryCount(), std::size_t(2));
	QCOMPARE(slot.byteCount(), byteCount);
	QVERIFY(slot.isFresh(stamps, 2));
	// another entry count, or one other stamp value
	QVERIFY(!slot.isFresh(stamps, 3));
	QVERIFY(!slot.isFresh(ccGLBufferSlot::Stamps{11, 13, 0, 0}, 2));
	QVERIFY(!slot.isFresh(ccGLBufferSlot::Stamps{11, 12, 0, 1}, 2));
	QVERIFY(SameBytes(ReadBack(h, slot, GL_ARRAY_BUFFER), data.data(), data.size()));

	// a rebuild writes through the mapped pointer, into the same slot
	const ccGLBufferSlot::Stamps newStamps{21, 0, 0, 0};
	const std::vector<float>     newData{9.0f, 8.0f, 7.0f};
	bool                         called = false;
	QCOMPARE(slot.rebuild(h.gl(), QOpenGLBuffer::VertexBuffer, GL_DYNAMIC_DRAW, newData.size() * sizeof(float), 3, newStamps,
	                      [&](void* mapped)
	                      {
		                      called = true;
		                      std::memcpy(mapped, newData.data(), newData.size() * sizeof(float));
	                      }),
	         ccGLBufferSlot::Result::Ok);
	QVERIFY(called);
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(slot.rebuildCount(), 2u);
	QVERIFY(slot.isFresh(newStamps, 3));
	QVERIFY(!slot.isFresh(stamps, 2));
	QVERIFY(SameBytes(ReadBack(h, slot, GL_ARRAY_BUFFER), newData.data(), newData.size()));

	// no context is current: the buffer cannot be used, so it is not fresh
	h.doneCurrent();
	QVERIFY(!slot.isFresh(newStamps, 3));
	h.makeCurrent();
	QVERIFY(slot.isFresh(newStamps, 3));

	slot.release();
	QVERIFY(!slot.isFresh(newStamps, 3));
	QVERIFY(!slot.bind());
	QCOMPARE(slot.entryCount(), std::size_t(0));
	QCOMPARE(slot.byteCount(), std::size_t(0));
	QCOMPARE(slot.rebuildCount(), 2u);
}

void TestMeshGLCache::slotRefusesMoreEntriesThanOneDrawCall()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const ccGLBufferSlot::Stamps stamps{11, 0, 0, 0};
	const unsigned char          bytes[4]{1, 2, 3, 4};

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::IndexBuffer, GL_STATIC_DRAW, bytes, sizeof(bytes), ccGLBufferSlot::MaxEntryCount, stamps), ccGLBufferSlot::Result::Ok);
	QVERIFY(slot.isFresh(stamps, ccGLBufferSlot::MaxEntryCount));

	// one entry more: refused, and the old buffer is released
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::IndexBuffer, GL_STATIC_DRAW, bytes, sizeof(bytes), ccGLBufferSlot::MaxEntryCount + 1, stamps), ccGLBufferSlot::Result::AllocationFailed);
	QVERIFY(!slot.bind());
	QCOMPARE(slot.rebuildCount(), 1u);
	bool called = false;
	QCOMPARE(slot.rebuild(h.gl(), QOpenGLBuffer::IndexBuffer, GL_STATIC_DRAW, sizeof(bytes), ccGLBufferSlot::MaxEntryCount + 1, stamps, [&](void*)
	                      { called = true; }),
	         ccGLBufferSlot::Result::AllocationFailed);
	QVERIFY(!called);
	QCOMPARE(h.elementArrayBufferBinding(), 0);
}

void TestMeshGLCache::emptySlotIsFreshWithNoBuffer()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const ccGLBufferSlot::Stamps stamps{31, 32, 33, 34};
	const unsigned               indexes[3]{0, 1, 2};

	// a slot with a GL buffer
	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::IndexBuffer, GL_STATIC_DRAW, indexes, sizeof(indexes), 3, ccGLBufferSlot::Stamps{1, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	QVERIFY(slot.bind());
	h.gl()->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

	// empty: fresh for its stamps and 0 entries, with no GL buffer
	slot.makeEmpty(stamps);
	QVERIFY(slot.isFresh(stamps, 0));
	QVERIFY(!slot.isFresh(stamps, 3));
	QVERIFY(!slot.isFresh(ccGLBufferSlot::Stamps{31, 32, 33, 35}, 0));
	QVERIFY(!slot.bind());
	QCOMPARE(h.elementArrayBufferBinding(), 0);
	QCOMPARE(slot.entryCount(), std::size_t(0));
	QCOMPARE(slot.byteCount(), std::size_t(0));
	QCOMPARE(slot.rebuildCount(), 2u);

	// no context is current: not fresh, as a slot with a buffer
	h.doneCurrent();
	QVERIFY(!slot.isFresh(stamps, 0));
	h.makeCurrent();
	QVERIFY(slot.isFresh(stamps, 0));

	// a release ends it
	slot.release();
	QVERIFY(!slot.isFresh(stamps, 0));
	QCOMPARE(slot.rebuildCount(), 2u);

	// a slot that was never built is not fresh for zero stamps and 0 entries
	StoresOfTests::SlotOfTests<ccGLBufferSlot> neverStore;
	ccGLBufferSlot& never = neverStore.slot;
	QVERIFY(!never.isFresh(ccGLBufferSlot::Stamps{}, 0));

	// an upload after an empty state gives a normal buffer
	slot.makeEmpty(stamps);
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::IndexBuffer, GL_STATIC_DRAW, indexes, sizeof(indexes), 3, stamps), ccGLBufferSlot::Result::Ok);
	QVERIFY(slot.isFresh(stamps, 3));
	QVERIFY(!slot.isFresh(stamps, 0));
	QVERIFY(SameBytes(ReadBack(h, slot, GL_ELEMENT_ARRAY_BUFFER), indexes, 3));
}

void TestMeshGLCache::sfKindsRebuildOnSFStampOnly()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(HideLowSFValues(c.grid));

	const ccMeshRequiredKinds meshKinds   = KeptIndexAsk | MeshIndexAsk;
	const ccMeshRequiredKinds subKinds    = KeptIndexAsk | SubIndexAsk;
	const auto     prepareBoth = [&]()
	{
		QString meshWarning;
		QString subWarning;
		return c.meshIndex->prepare(h.gl(), meshKinds, SFFilter, meshWarning) == ccMeshCachePrepare::Ready
		       && c.subIndex->prepare(h.gl(), subKinds, SFFilter, subWarning) == ccMeshCachePrepare::Ready
		       && meshWarning.isEmpty() && subWarning.isEmpty();
	};

	QVERIFY(prepareBoth());
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), meshKinds.bits());
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), subKinds.bits());

	// no change: nothing is built
	QVERIFY(prepareBoth());
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), meshKinds.bits());
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), subKinds.bits());

	// the SF stamp: the SF kinds are built again once, the other kinds stay
	c.grid.sf->setMinDisplayed(c.grid.sf->displayRange().start() + 1);
	QVERIFY(prepareBoth());
	QVERIFY(prepareBoth());
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 2), KeptIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 2), KeptIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);

	// the color scale stamp (the kept list stays the same): the SF kinds are built again once
	const std::size_t keptBefore = c.meshIndex->keptTriangleCount();
	QVERIFY(c.grid.sf->getColorScale());
	c.grid.sf->getColorScale()->update();
	QVERIFY(prepareBoth());
	QVERIFY(prepareBoth());
	QCOMPARE(c.meshIndex->keptTriangleCount(), keptBefore);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 3), KeptIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 3), KeptIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);

	// the triangles stamp: every kind that reads the triangles is built again
	c.grid.mesh->swapTriangles(0, 1);
	QVERIFY(prepareBoth());
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 4), KeptIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 2), MeshIndexKinds);
}

void TestMeshGLCache::sfKindEntryCountFollowsKeptList()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QCOMPARE(c.meshIndex->keptTriangleCount(), std::size_t(0));
	QVERIFY(HideLowSFValues(c.grid));

	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache&    cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		const ccGenericMesh& owner = onSubMesh ? static_cast<const ccGenericMesh&>(*c.grid.sub) : *c.grid.mesh;

		QString warning;
		QCOMPARE(cache.prepare(h.gl(), KeptIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
		QVERIFY(warning.isEmpty());

		std::vector<unsigned> reference;
		ccMeshBufferFill::KeptTriangles(owner, c.grid.sf, nullptr, reference, ccParallel::Mode::Serial);
		const std::size_t kept = cache.keptTriangleCount();
		QCOMPARE(kept, reference.size());
		QVERIFY(kept != 0 && kept < owner.size());

		for (Kind kind : {Kind::TrianglesIndexedKept, Kind::TrianglesExpandedKept, Kind::WireIndexedKept, Kind::WireExpandedKept})
		{
			ccGLBufferSlot&   slot    = cache.slot(kind);
			const std::size_t entries = (IsWire(kind) ? 6 : 3) * kept;
			QCOMPARE(slot.entryCount(), entries);
			QCOMPARE(slot.byteCount(), entries * 4);
			QCOMPARE(static_cast<std::size_t>(BufferSize(h, slot, GL_ELEMENT_ARRAY_BUFFER)), slot.byteCount());
		}

		// the content is the fill of the kept list
		std::vector<unsigned> triangles(3 * kept);
		std::vector<unsigned> wire(6 * kept);
		ccMeshBufferFill::FillKeptTriangles(owner, reference, ccMeshBufferFill::Layout::Indexed, triangles.data(), ccParallel::Mode::Serial);
		ccMeshBufferFill::FillKeptWire(owner, reference, ccMeshBufferFill::Layout::Expanded, wire.data(), ccParallel::Mode::Serial);
		QVERIFY(SameBytes(ReadBack(h, cache.slot(Kind::TrianglesIndexedKept), GL_ELEMENT_ARRAY_BUFFER), triangles.data(), triangles.size()));
		QVERIFY(SameBytes(ReadBack(h, cache.slot(Kind::WireExpandedKept), GL_ELEMENT_ARRAY_BUFFER), wire.data(), wire.size()));
	}

	// a lower start shows more triangles: the count follows
	const std::size_t before = c.meshIndex->keptTriangleCount();
	c.grid.sf->setMinDisplayed(c.grid.sf->displayRange().min() + (c.grid.sf->displayRange().max() - c.grid.sf->displayRange().min()) / 4);
	QString warning;
	QCOMPARE(c.meshIndex->prepare(h.gl(), KeptIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
	QVERIFY(c.meshIndex->keptTriangleCount() > before);
	QCOMPARE(c.meshIndex->slot(Kind::TrianglesIndexedKept).entryCount(), 3 * c.meshIndex->keptTriangleCount());
	QCOMPARE(c.meshIndex->slot(Kind::WireIndexedKept).entryCount(), 6 * c.meshIndex->keptTriangleCount());
}

void TestMeshGLCache::meshAcceptsTrianglesExpandedKept()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(HideLowSFValues(c.grid));

	QString warning;
	QCOMPARE(c.meshIndex->prepare(h.gl(), Ask<Kind::TrianglesExpandedKept>(), SFFilter, warning), ccMeshCachePrepare::Ready);
	QVERIFY(warning.isEmpty());
	QCOMPARE(c.meshIndex->slot(Kind::TrianglesExpandedKept).rebuildCount(), 1u);
	QCOMPARE(c.meshIndex->slot(Kind::TrianglesExpandedKept).entryCount(), 3 * c.meshIndex->keptTriangleCount());

	// the unfiltered kind stays refused
	QCOMPARE(c.meshIndex->prepare(h.gl(), Ask<Kind::TrianglesExpanded>(), SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
	QCOMPARE(c.meshIndex->slot(Kind::TrianglesExpanded).rebuildCount(), 0u);
}

void TestMeshGLCache::allHiddenGivesEmptyReadySlot()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	for (unsigned v = 0; v < c.grid.sf->size(); ++v)
	{
		c.grid.sf->setValue(v, std::numeric_limits<ScalarType>::quiet_NaN());
	}
	c.grid.sf->computeMinAndMax();
	c.grid.sf->showNaNValuesInGrey(false);
	QVERIFY(c.grid.sf->getValueColor(0) == nullptr);

	// buffers of other code, bound before each call
	QOpenGLBuffer otherArray(QOpenGLBuffer::VertexBuffer);
	QOpenGLBuffer otherIndex(QOpenGLBuffer::IndexBuffer);
	QVERIFY(otherArray.create());
	QVERIFY(otherIndex.create());

	for (ccMeshIndexCache* cache : {c.meshIndex.get(), c.subIndex.get()})
	{
		for (unsigned round = 1; round <= 2; ++round)
		{
			QVERIFY(otherArray.bind() && otherIndex.bind());
			QVERIFY(h.arrayBufferBinding() != 0 && h.elementArrayBufferBinding() != 0);

			QString warning;
			QCOMPARE(cache->prepare(h.gl(), KeptIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);
			QVERIFY(warning.isEmpty());
			QCOMPARE(h.arrayBufferBinding(), 0);
			QCOMPARE(h.elementArrayBufferBinding(), 0);
			QCOMPARE(cache->keptTriangleCount(), std::size_t(0));

			for (Kind kind : {Kind::TrianglesIndexedKept, Kind::TrianglesExpandedKept, Kind::WireIndexedKept, Kind::WireExpandedKept})
			{
				ccGLBufferSlot& slot = cache->slot(kind);
				QCOMPARE(slot.entryCount(), std::size_t(0));
				QCOMPARE(slot.byteCount(), std::size_t(0));
				// no GL buffer
				QVERIFY(!slot.bind());
				// built once: the second round finds it fresh
				QCOMPARE(slot.rebuildCount(), 1u);
			}
		}
	}

	otherArray.destroy();
	otherIndex.destroy();
}

void TestMeshGLCache::sfKindWithoutDisplayedSFFailsCheck()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	const unsigned allKinds = (1u << KindCount) - 1;
	const int      sfIndex  = c.grid.cloud->getScalarFieldIndexByName("grid.sf");

	// no displayed SF
	c.grid.cloud->setCurrentDisplayedScalarField(-1);
	QVERIFY(!c.grid.cloud->getCurrentDisplayedScalarField());
	for (ccMeshIndexCache* cache : {c.meshIndex.get(), c.subIndex.get()})
	{
		QString warning;
		QCOMPARE(cache->prepare(h.gl(), Ask<Kind::TrianglesIndexedKept, Kind::TrianglesIndexed>(), SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
		QVERIFY(!warning.isEmpty());
		QCOMPARE(KindsWithRebuildCount(*cache, 0), allKinds);
		QVERIFY(!cache->failed());
		QCOMPARE(cache->keptTriangleCount(), std::size_t(0));
	}
	// the other kinds need no SF
	QString warning;
	QCOMPARE(c.meshIndex->prepare(h.gl(), MeshIndexAsk, SFFilter, warning), ccMeshCachePrepare::Ready);

	// a displayed SF shorter than the cloud
	c.grid.cloud->setCurrentDisplayedScalarField(sfIndex);
	QVERIFY(c.grid.cloud->getCurrentDisplayedScalarField().get() == c.grid.sf);
	QVERIFY(c.grid.sf->resizeSafe(c.grid.cloud->size() - 1));
	QCOMPARE(c.subIndex->prepare(h.gl(), KeptIndexAsk, SFFilter, warning), ccMeshCachePrepare::SourceCheckFailed);
	QVERIFY(warning.contains(c.grid.sub->getName()));
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 0), allKinds);
	QCOMPARE(c.subIndex->keptTriangleCount(), std::size_t(0));
}

void TestMeshGLCache::secondShareGroupRebuilds()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(pair.first->gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);

	// a second context that shares nothing with the first one (no test here draws: see GLTestHarnessPair)
	if (!pair.createSecond(GLTestHarnessPair::Sharing::NotShared))
		CC_GL_SKIP();
	QVERIFY(QOpenGLContext::currentContext() == pair.second->context().qGLContext);
	QVERIFY(!QOpenGLContext::areSharing(pair.first->context().qGLContext, pair.second->context().qGLContext));

	QVERIFY(c.prepareAll(pair.second->gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 2), AllVertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 2), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 2), SubIndexKinds);
	// the new buffers hold the data, in the second context
	QVERIFY(SameBytes(ReadBack(*pair.second, c.vertex->slot(Kind::IdxPosition), GL_ARRAY_BUFFER), c.grid.cloud->getPoint(0)->u, std::size_t(c.grid.cloud->size()) * 3));

	// and back in the first group: a third build
	pair.first->makeCurrent();
	QVERIFY(c.prepareAll(pair.first->gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 3), AllVertexKinds);
}

void TestMeshGLCache::sharedContextReusesBuffers()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(pair.first->gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);

	if (!pair.createSecond(GLTestHarnessPair::Sharing::Shared))
		CC_GL_SKIP();
	QVERIFY(QOpenGLContext::currentContext() == pair.second->context().qGLContext);
	QVERIFY(QOpenGLContext::areSharing(pair.first->context().qGLContext, pair.second->context().qGLContext));

	QVERIFY(c.prepareAll(pair.second->gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.meshIndex, 1), MeshIndexKinds);
	QCOMPARE(KindsWithRebuildCount(*c.subIndex, 1), SubIndexKinds);
	// the second context reads the buffer that the first one built
	QVERIFY(SameBytes(ReadBack(*pair.second, c.vertex->slot(Kind::IdxPosition), GL_ARRAY_BUFFER), c.grid.cloud->getPoint(0)->u, std::size_t(c.grid.cloud->size()) * 3));
}

void TestMeshGLCache::deleteWithNoCurrentContext()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(pair.first->gl()));
	// the cache objects hold built buffers
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QVERIFY(c.vertex->slot(Kind::IdxPosition).byteCount() != 0);
	QVERIFY(c.subIndex->slot(Kind::TrianglesIndexed).byteCount() != 0);

	pair.first->doneCurrent();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);

	c.vertex.reset();
	c.meshIndex.reset();
	c.subIndex.reset();

	// the destructors made no context current, and the context still works
	QVERIFY(QOpenGLContext::currentContext() == nullptr);
	pair.first->makeCurrent();
	QVERIFY(QOpenGLContext::currentContext() == pair.first->context().qGLContext);
	QCOMPARE(pair.first->gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

void TestMeshGLCache::deleteAfterContextDestroyed()
{
	GLTestHarnessPair pair;
	if (!pair.createFirst())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	QVERIFY(c.prepareAll(pair.first->gl()));
	QCOMPARE(KindsWithRebuildCount(*c.vertex, 1), AllVertexKinds);
	QVERIFY(c.vertex->slot(Kind::IdxPosition).byteCount() != 0);

	GLTestHarness::DestroyContextBeforeTestObjects(pair.first);
	QVERIFY(QOpenGLContext::currentContext() == nullptr);
	// the buffers died with their share group: the slots know it, with no GL call
	QVERIFY(!c.vertex->slot(Kind::IdxPosition).bind());
	QVERIFY(!c.subIndex->slot(Kind::TrianglesIndexed).bind());

	c.vertex.reset();
	c.meshIndex.reset();
	c.subIndex.reset();
	QVERIFY(QOpenGLContext::currentContext() == nullptr);
}

void TestMeshGLCache::reservationMatchesBuiltSlots()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const ccGLMemoryBudget& budget  = ccGLProcessMemoryResidency().budget();
	const std::uint64_t     inUse0  = budget.inUse();
	Caches                  c;
	QVERIFY(c.make());
	QCOMPARE(budget.inUse(), inUse0); // no build, no byte

	QString warning;
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition) | Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.meshIndex->prepare(h.gl(), Ask<Kind::TrianglesIndexed>(), SFFilter, warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.subIndex->prepare(h.gl(), Ask<Kind::WireExpanded>(), SFFilter, warning), ccMeshCachePrepare::Ready);

	// the planned bytes of the built slots, from the buffer layout
	const std::uint64_t vertexCount   = c.grid.cloud->size();
	const std::uint64_t triangleCount = c.grid.mesh->size();
	const std::uint64_t subCount      = c.grid.sub->size();
	const std::uint64_t vertexBytes   = vertexCount * (BytesPerEntry(Kind::IdxPosition) + BytesPerEntry(Kind::IdxRGBA));
	const std::uint64_t meshBytes     = 3 * triangleCount * 4;
	const std::uint64_t subBytes      = 6 * subCount * 4;
	QVERIFY(vertexBytes != 0 && meshBytes != 0 && subBytes != 0);
	QCOMPARE(c.vertex->reservedBytes(), vertexBytes);
	QCOMPARE(c.meshIndex->reservedBytes(), meshBytes);
	QCOMPARE(c.subIndex->reservedBytes(), subBytes);
	QCOMPARE(budget.inUse(), inUse0 + vertexBytes + meshBytes + subBytes);

	// a rebuild of a stale slot keeps the bytes of the built slots (the peak of the build is given back)
	c.grid.cloud->pointsHaveChanged();
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxPosition) | Bit(Kind::IdxRGBA), warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.vertex->slot(Kind::IdxPosition).rebuildCount(), 2u);
	QCOMPARE(c.vertex->reservedBytes(), vertexBytes);
	// one more kind adds its bytes
	QCOMPARE(c.prepareVertex(h.gl(), Bit(Kind::IdxVertexNormal), warning), ccMeshCachePrepare::Ready);
	QCOMPARE(c.vertex->reservedBytes(), vertexBytes + vertexCount * BytesPerEntry(Kind::IdxVertexNormal));

	// releaseAll gives every byte back
	c.vertex->releaseAll();
	c.meshIndex->releaseAll();
	c.subIndex->releaseAll();
	QCOMPARE(c.vertex->reservedBytes(), std::uint64_t(0));
	QCOMPARE(c.meshIndex->reservedBytes(), std::uint64_t(0));
	QCOMPARE(c.subIndex->reservedBytes(), std::uint64_t(0));
	QCOMPARE(budget.inUse(), inUse0);
}

//! B5 (#118, #168): an ask for an optional buffer (a Moving kind) takes the room only. With the budget full, it
//! names no other object as an eviction target, and no other object loses a byte
/** Before #168 the 'prepare' of the index cache took a mask of any kinds, and its build asked the budget with
    ccGLMemoryReservation::reserveFor: a Moving kind in that mask named the other object. Now that call does not compile
    (the TestOptionalKind tests); the asks for a Moving kind that are left are reserveOptional and the 'prepare' of its hold.
    The build of a hold whose bytes went back reaches the code of that build of before #168: it must ask for the room only.
    The controls ask with a look-alike of the ask of before #168, a holder that asks with reserveFor: in the place of
    the ask of the draw (TestMeshGLCacheOptionalAskControl), and of the build of the hold (TestMeshGLCacheStaleHoldControl).
**/
void TestMeshGLCache::optionalKindAskTakesNoByteOfAnotherObject()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	Caches c;
	QVERIFY(c.make());
	ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
	const bool           askControl   = TestControl::Is("optional-ask-that-evicts");
	const bool           buildControl = TestControl::Is("stale-hold-build-that-evicts");

	// the ask: the Moving kind of the indexed triangles, every N-th triangle
	constexpr unsigned         Limit = TriangleCount / 4;
	const ccMeshSequenceInputs inputs{ccMeshKeepFilters{}, ccGLMovingLimit::Of(Limit)};
	const ccMeshOptionalKinds  moving = ccMeshOptionalKinds::OfMoving(false, ccMeshBufferFill::Layout::Indexed);
	// N = ceil(count / limit); the Moving list has ceil(count / N) triangles, 3 entries of 4 bytes each
	constexpr unsigned      Step            = (TriangleCount + Limit - 1) / Limit;
	constexpr std::uint64_t MovingTriangles = (TriangleCount + Step - 1) / Step;
	constexpr std::uint64_t MovingBytes     = 3 * 4 * MovingTriangles;
	QVERIFY(Step > 1);
	QCOMPARE(c.meshIndex->movingStep(inputs), Step);

	// the asker is drawn: more important (rank 1) than the other object (rank 2). In a control the asker is the
	// look-alike: a holder that asks for the bytes of the Moving buffer with the ask that can evict
	ccGLMemoryReservation askOfBefore168(residency);
	if (askControl || buildControl)
	{
		askOfBefore168.markDrawn(1, false);
	}
	else
	{
		c.meshIndex->markDrawn(1, false);
	}

	// with room, the ask is taken and the Moving buffer is built: this test sees a build of an optional kind
	{
		std::optional<ccMeshOptionalHold> hold = c.meshIndex->reserveOptional(ccMeshRequiredKinds(), moving, inputs);
		QVERIFY(hold.has_value());
		QString warning;
		QCOMPARE(c.meshIndex->prepare(h.gl(), std::move(*hold), warning), ccMeshCachePrepare::Ready);
		QVERIFY(warning.isEmpty());
		QCOMPARE(c.meshIndex->slot(Kind::TrianglesIndexedMoving).rebuildCount(), 1u);
		QCOMPARE(c.meshIndex->reservedBytes(), MovingBytes);
	}
	// a hold of the room, then the cache gives its bytes back: the hold is stale (used below)
	std::optional<ccMeshOptionalHold> staleHold = c.meshIndex->reserveOptional(ccMeshRequiredKinds(), moving, inputs);
	QVERIFY(staleHold.has_value());
	c.meshIndex->releaseAll();
	QCOMPARE(c.meshIndex->reservedBytes(), std::uint64_t(0));

	// another object, less important, holds every byte that the budget has left: the budget is full, and the bytes of
	// the other object alone cover the Moving buffer. So an ask that can evict names it
	ccGLMemoryReservation other(residency);
	other.setOnEvict([&other]()
	                 { other.clear(); });
	other.markDrawn(2, false);
	const std::uint64_t otherBytes = residency.budget().limit() - residency.budget().inUse();
	QVERIFY(otherBytes >= MovingBytes);
	QVERIFY(other.resize(otherBytes));
	QCOMPARE(residency.budget().inUse(), residency.budget().limit());

	const auto otherKeepsItsBytes = [&]()
	{
		if (other.evictRequested())
		{
			return false;
		}
		// the end of the paint: the open eviction requests are served
		residency.releaseRequested();
		return other.bytes() == otherBytes;
	};

	if (askControl)
	{
		QCOMPARE(askOfBefore168.reserveFor(MovingBytes), ccGLReserveResult::Evicting);
	}
	else
	{
		// the ask of a draw: no room, so no hold, and with no hold no build can be asked
		QVERIFY(!c.meshIndex->reserveOptional(ccMeshRequiredKinds(), moving, inputs).has_value());
	}
	QVERIFY2(otherKeepsItsBytes(), "an ask for an optional buffer took the bytes of another object");

	// the build of the stale hold: the cache no longer holds the bytes. It asks for the room only: nothing is built
	if (buildControl)
	{
		QCOMPARE(askOfBefore168.reserveFor(MovingBytes), ccGLReserveResult::Evicting);
	}
	else
	{
		QString warning;
		QCOMPARE(c.meshIndex->prepare(h.gl(), std::move(*staleHold), warning), ccMeshCachePrepare::BudgetRefused);
		QVERIFY(warning.isEmpty());
	}
	QVERIFY2(otherKeepsItsBytes(), "the build of an optional buffer took the bytes of another object");
	QCOMPARE(c.meshIndex->slot(Kind::TrianglesIndexedMoving).rebuildCount(), 1u);
	QCOMPARE(c.meshIndex->reservedBytes(), std::uint64_t(0));
}

namespace
{
	//! The runs of a fresh scan (ccMeshBufferFill::MaterialRuns, serial)
	std::vector<ccMeshBufferFill::Run> ScanRuns(const ccGenericMesh& owner, const std::vector<unsigned>* sequence)
	{
		std::vector<ccMeshBufferFill::Run> runs;
		ccMeshBufferFill::MaterialRuns(owner, sequence, runs, ccParallel::Mode::Serial);
		return runs;
	}
} // namespace

//! The runs of every triangle follow the material indexes, the triangles and the sub-mesh (#9). No GL call.
void TestMeshGLCache::runsFollowTheStamps()
{
	Caches c;
	QVERIFY(c.make());
	QVERIFY(MeshFixtures::SetMaterialBlocks(c.grid, 4, false));
	ccMesh& mesh = *c.grid.mesh;

	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache&    cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		const ccGenericMesh& owner = onSubMesh ? static_cast<const ccGenericMesh&>(*c.grid.sub) : mesh;

		const std::vector<ccMeshBufferFill::Run>* runs = cache.runs(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(runs);
		QCOMPARE(runs->size(), std::size_t(4));
		QVERIFY(*runs == ScanRuns(owner, nullptr));

		// a write of the material indexes (triangle 0 is in the sub-mesh too)
		mesh.setTriangleMtlIndex(0, 3);
		runs = cache.runs(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(runs);
		QVERIFY(*runs == ScanRuns(owner, nullptr));
		QCOMPARE(runs->front().count, 1u);
		QCOMPARE(runs->front().material, 3);

		// a write through the shared table, then the notice
		mesh.getTriangleMtlIndexesTable()->setValue(0, 0);
		mesh.resetHasUniqueMaterial();
		runs = cache.runs(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(runs);
		QCOMPARE(runs->size(), std::size_t(4));
		QVERIFY(*runs == ScanRuns(owner, nullptr));
	}

	// the triangles: a swap moves the material indexes with the triangles
	mesh.swapTriangles(0, mesh.size() - 1);
	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache&    cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		const ccGenericMesh& owner = onSubMesh ? static_cast<const ccGenericMesh&>(*c.grid.sub) : mesh;
		const auto*          runs  = cache.runs(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(runs);
		QVERIFY(*runs == ScanRuns(owner, nullptr));
		QCOMPARE(runs->front().material, 3);
	}

	// the sub-mesh: its first triangle is now one of the last block
	ccSubMesh& sub = *c.grid.sub;
	sub.setTriangleIndex(0, mesh.size() - 2);
	const auto* subRuns = c.subIndex->runs(ccMeshSequence::Full, ccMeshKeepFilters{});
	QVERIFY(subRuns);
	QVERIFY(*subRuns == ScanRuns(sub, nullptr));
	QCOMPARE(subRuns->front().material, 3);

	// a release drops the tables; the next call makes them again
	c.meshIndex->releaseAll();
	const auto* again = c.meshIndex->runs(ccMeshSequence::Full, ccMeshKeepFilters{});
	QVERIFY(again);
	QVERIFY(*again == ScanRuns(mesh, nullptr));
}

//! The runs of the kept sequence are the runs of the kept list of the filters (#9). No GL call.
void TestMeshGLCache::keptRunsReadTheKeptList()
{
	Caches c;
	QVERIFY(c.make());
	QVERIFY(MeshFixtures::SetMaterialBlocks(c.grid, 4, false));
	QVERIFY(HideLowSFValues(c.grid));

	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache&    cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		const ccGenericMesh& owner = onSubMesh ? static_cast<const ccGenericMesh&>(*c.grid.sub) : *c.grid.mesh;

		std::vector<unsigned> kept;
		ccMeshBufferFill::KeptTriangles(owner, c.grid.sf, nullptr, kept, ccParallel::Mode::Serial);
		QVERIFY(!kept.empty() && kept.size() < owner.size());

		const auto* runs = cache.runs(ccMeshSequence::Kept, SFFilter);
		QVERIFY(runs);
		// the runs and the kept list of the cache are one list
		QCOMPARE(cache.keptTriangleCount(), kept.size());
		QVERIFY(*runs == ScanRuns(owner, &kept));
		QCOMPARE(static_cast<std::size_t>(runs->back().first + runs->back().count), kept.size());

		// the Full runs are another table
		const auto* full = cache.runs(ccMeshSequence::Full, SFFilter);
		QVERIFY(full);
		QVERIFY(*full == ScanRuns(owner, nullptr));
	}

	// a lower start shows more triangles: the kept list and its runs follow
	const std::size_t before = c.meshIndex->keptTriangleCount();
	c.grid.sf->setMinDisplayed(c.grid.sf->displayRange().min() + (c.grid.sf->displayRange().max() - c.grid.sf->displayRange().min()) / 4);
	const auto* runs = c.meshIndex->runs(ccMeshSequence::Kept, SFFilter);
	QVERIFY(runs);
	QVERIFY(c.meshIndex->keptTriangleCount() > before);
	std::vector<unsigned> kept;
	ccMeshBufferFill::KeptTriangles(*c.grid.mesh, c.grid.sf, nullptr, kept, ccParallel::Mode::Serial);
	QVERIFY(*runs == ScanRuns(*c.grid.mesh, &kept));

	// a write of the material indexes of a kept triangle
	c.grid.mesh->setTriangleMtlIndex(kept.front(), 2);
	runs = c.meshIndex->runs(ccMeshSequence::Kept, SFFilter);
	QVERIFY(runs);
	QVERIFY(*runs == ScanRuns(*c.grid.mesh, &kept));

	// the SF filter with no displayed SF: no kept list, no runs
	c.grid.cloud->setCurrentDisplayedScalarField(-1);
	QVERIFY(!c.meshIndex->runs(ccMeshSequence::Kept, SFFilter));
	// the Full runs do not read the SF
	QVERIFY(c.meshIndex->runs(ccMeshSequence::Full, SFFilter));
}

namespace
{
	//! A grid whose sub-mesh (every third triangle) has 2 blocks of ccMeshBlockTriangles: the mesh has 4
	constexpr unsigned BlockGridTriangles = static_cast<unsigned>(3 * ccMeshBlockTriangles + 5);

	//! The boxes of a sequence, from a brute-force scan of the vertices of its triangles (no fill, no block code)
	/** 'sequence' holds local triangle numbers (null: every triangle). Block b holds the triangles b * ccMeshBlockTriangles
	    to (b + 1) * ccMeshBlockTriangles - 1 of the sequence.
	**/
	std::vector<ccBlockBoxes::Box> ScanBoxes(ccGenericMesh& owner, const ccPointCloud& cloud, const std::vector<unsigned>* sequence)
	{
		const std::size_t              count = sequence ? sequence->size() : owner.size();
		std::vector<ccBlockBoxes::Box> boxes;
		for (std::size_t i = 0; i < count; ++i)
		{
			const unsigned                    t = sequence ? (*sequence)[i] : static_cast<unsigned>(i);
			const CCCoreLib::VerticesIndexes* v = owner.getTriangleVertIndexes(t);
			if (i % ccMeshBlockTriangles == 0)
			{
				const CCVector3& p = *cloud.getPoint(v->i[0]);
				boxes.push_back(ccBlockBoxes::Box{{p.x, p.y, p.z}, {p.x, p.y, p.z}});
			}
			ccBlockBoxes::Box& box = boxes.back();
			for (int k = 0; k < 3; ++k)
			{
				const CCVector3& p = *cloud.getPoint(v->i[k]);
				for (int d = 0; d < 3; ++d)
				{
					box.min[d] = std::min(box.min[d], p.u[d]);
					box.max[d] = std::max(box.max[d], p.u[d]);
				}
			}
		}
		return boxes;
	}

	bool SameBoxes(const std::vector<ccBlockBoxes::Box>& a, const std::vector<ccBlockBoxes::Box>& b)
	{
		return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(ccBlockBoxes::Box)) == 0;
	}
} // namespace

//! The boxes of every triangle follow the points, the triangles and the sub-mesh (#19). No GL call.
void TestMeshGLCache::blockBoxesFollowTheStamps()
{
	Caches c;
	QVERIFY(c.make(BlockGridTriangles));
	ccMesh&       mesh  = *c.grid.mesh;
	ccPointCloud& cloud = *c.grid.cloud;

	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache& cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		ccGenericMesh&    owner = onSubMesh ? static_cast<ccGenericMesh&>(*c.grid.sub) : mesh;

		const std::vector<ccBlockBoxes::Box>* boxes = cache.blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(boxes);
		QCOMPARE(boxes->size(), std::size_t(onSubMesh ? 2 : 4));
		QVERIFY(SameBoxes(*boxes, ScanBoxes(owner, cloud, nullptr)));
	}

	// the points: vertex 0 (of triangle 0, in the mesh and in the sub-mesh) moves far up, then the notice
	const_cast<CCVector3*>(cloud.getPoint(0))->z = 1000;
	cloud.pointsHaveChanged();
	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache& cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		ccGenericMesh&    owner = onSubMesh ? static_cast<ccGenericMesh&>(*c.grid.sub) : mesh;

		// the first call with the new points stamp: its key is not settled, no scan (#19 M-4); the next call makes the table
		QVERIFY(!cache.blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{}));
		const auto* boxes = cache.blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(boxes);
		QCOMPARE(boxes->front().max[2], 1000.0f);
		QVERIFY(SameBoxes(*boxes, ScanBoxes(owner, cloud, nullptr)));
	}

	// the triangles: triangle 0 goes to the last block
	mesh.swapTriangles(0, mesh.size() - 1);
	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache& cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		ccGenericMesh&    owner = onSubMesh ? static_cast<ccGenericMesh&>(*c.grid.sub) : mesh;

		QVERIFY(!cache.blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{}));
		const auto* boxes = cache.blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{});
		QVERIFY(boxes);
		QVERIFY(SameBoxes(*boxes, ScanBoxes(owner, cloud, nullptr)));
	}
	QCOMPARE(c.meshIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{})->back().max[2], 1000.0f);

	// the sub-mesh: its first triangle is now the last triangle of the mesh (the one with vertex 0)
	ccSubMesh& sub = *c.grid.sub;
	sub.setTriangleIndex(0, mesh.size() - 1);
	QVERIFY(!c.subIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{}));
	const auto* subBoxes = c.subIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{});
	QVERIFY(subBoxes);
	QCOMPARE(subBoxes->front().max[2], 1000.0f);
	QVERIFY(SameBoxes(*subBoxes, ScanBoxes(sub, cloud, nullptr)));

	// a release drops the tables; the next call makes them again
	c.meshIndex->releaseAll();
	const auto* again = c.meshIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{});
	QVERIFY(again);
	QVERIFY(SameBoxes(*again, ScanBoxes(mesh, cloud, nullptr)));
}

//! The boxes of the kept sequence are the boxes of the kept list of the filters (#19). No GL call.
void TestMeshGLCache::keptBlockBoxesReadTheKeptList()
{
	Caches c;
	QVERIFY(c.make(BlockGridTriangles));
	QVERIFY(HideLowSFValues(c.grid));
	ccPointCloud& cloud = *c.grid.cloud;

	for (bool onSubMesh : {false, true})
	{
		ccMeshIndexCache& cache = onSubMesh ? *c.subIndex : *c.meshIndex;
		ccGenericMesh&    owner = onSubMesh ? static_cast<ccGenericMesh&>(*c.grid.sub) : *c.grid.mesh;

		std::vector<unsigned> kept;
		ccMeshBufferFill::KeptTriangles(owner, c.grid.sf, nullptr, kept, ccParallel::Mode::Serial);
		QVERIFY(kept.size() > 1000 && kept.size() < owner.size());

		const auto* boxes = cache.blockBoxes(ccMeshSequence::Kept, SFFilter);
		QVERIFY(boxes);
		// the boxes and the kept list of the cache are one list
		QCOMPARE(cache.keptTriangleCount(), kept.size());
		QVERIFY(SameBoxes(*boxes, ScanBoxes(owner, cloud, &kept)));

		// the Full boxes are another table
		const auto* full = cache.blockBoxes(ccMeshSequence::Full, SFFilter);
		QVERIFY(full);
		QVERIFY(SameBoxes(*full, ScanBoxes(owner, cloud, nullptr)));
		QVERIFY(!SameBoxes(*full, *cache.blockBoxes(ccMeshSequence::Kept, SFFilter)));
	}

	// a lower start shows more triangles: the kept list and its boxes follow
	const std::size_t before = c.meshIndex->keptTriangleCount();
	c.grid.sf->setMinDisplayed(c.grid.sf->displayRange().min() + (c.grid.sf->displayRange().max() - c.grid.sf->displayRange().min()) / 4);
	QVERIFY(!c.meshIndex->blockBoxes(ccMeshSequence::Kept, SFFilter)); // a new kept list: the key is not settled yet
	const auto* boxes = c.meshIndex->blockBoxes(ccMeshSequence::Kept, SFFilter);
	QVERIFY(boxes);
	QVERIFY(c.meshIndex->keptTriangleCount() > before);
	std::vector<unsigned> kept;
	ccMeshBufferFill::KeptTriangles(*c.grid.mesh, c.grid.sf, nullptr, kept, ccParallel::Mode::Serial);
	QVERIFY(SameBoxes(*boxes, ScanBoxes(*c.grid.mesh, cloud, &kept)));

	// the points of the kept triangles: a moved vertex of the first kept triangle
	const unsigned moved = c.grid.mesh->getTriangleVertIndexes(kept.front())->i[0];
	const_cast<CCVector3*>(cloud.getPoint(moved))->z = -1000;
	cloud.pointsHaveChanged();
	QVERIFY(!c.meshIndex->blockBoxes(ccMeshSequence::Kept, SFFilter));
	boxes = c.meshIndex->blockBoxes(ccMeshSequence::Kept, SFFilter);
	QVERIFY(boxes);
	QCOMPARE(boxes->front().min[2], -1000.0f);
	QVERIFY(SameBoxes(*boxes, ScanBoxes(*c.grid.mesh, cloud, &kept)));

	// the SF filter with no displayed SF: no kept list, no boxes
	c.grid.cloud->setCurrentDisplayedScalarField(-1);
	QVERIFY(!c.meshIndex->blockBoxes(ccMeshSequence::Kept, SFFilter));
	// the Full boxes do not read the SF (the points moved since the last Full call: the second call makes the table)
	QVERIFY(!c.meshIndex->blockBoxes(ccMeshSequence::Full, SFFilter));
	QVERIFY(c.meshIndex->blockBoxes(ccMeshSequence::Full, SFFilter));
}

//! No boxes when a triangle names a vertex past the cloud, or a sub-mesh a triangle past its parent (#19). No GL call.
void TestMeshGLCache::blockBoxesNeedValidIndexes()
{
	{
		Caches c;
		QVERIFY(c.make());
		QVERIFY(c.meshIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{})); // positive control
		c.grid.mesh->addTriangle(0, 1, c.grid.cloud->size());
		QVERIFY(!c.meshIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{}));
		QVERIFY(!c.meshIndex->blockBoxes(ccMeshSequence::Kept, SFFilter));
	}
	{
		Caches c;
		QVERIFY(c.make());
		QVERIFY(c.subIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{})); // positive control
		c.grid.sub->setTriangleIndex(0, c.grid.mesh->size());
		QVERIFY(!c.subIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{}));
		// the parent is not concerned
		QVERIFY(c.meshIndex->blockBoxes(ccMeshSequence::Full, ccMeshKeepFilters{}));
	}
}

QTEST_MAIN(TestMeshGLCache)
#include "TestMeshGLCache.moc"

