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

// #212: a cloud with more points than one GL draw call takes (2,147,483,647) draws from its GPU cache, in several calls.
// No machine of the project holds such a cloud: the tests set a small limit (ccGLDrawLimit::TestOverride), so a small
// cloud is above it. Each test compares the split draw with the draw of the same cloud in one call (the limit of GL),
// pixel by pixel, and reads the ranges that GL got from the record of the override.
// The expected counts come from arithmetic on the point count, the limit and the block size, never from a run.

// qCC_db
#include <ccBBox.h>
#include <ccChunk.h>
#include <ccGLBufferSlot.h>
#include <ccGLDrawSplit.h>
#include <ccGLDrawStats.h>
#include <ccPointCloud.h>
#include <ccPointCloudGLCache.h>

// Local
#include "CachedDrawTestHelpers.h"
#include "CloudFixtures.h"
#include "GLCacheTestAccess.h"
#include "GLTestHarness.h"
#include "StoresOfTests.h"

// Qt
#include <QImage>
#include <QObject>
#include <QString>
#include <QTest>

// System
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace
{
	using CachedDrawTestHelpers::DifferingPixels;
	using CachedDrawTestHelpers::FixedFrame;
	using CachedDrawTestHelpers::SetDecimation;
	using CloudFixtures::DecimatedPointCount;
	using CloudFixtures::HideEveryThird;
	using CloudFixtures::MakeCloud;
	using CloudFixtures::VisibleSent;

	using DrawPath = ccPointCloud::DrawPath;

	//! The injected limit of one draw call
	constexpr std::size_t Limit = 1000;

	//! 3 blocks of ccChunk::SIZE points: 65536, 65536 and 18928
	constexpr unsigned ThreeBlocks = 150000;

	//! Number of draw calls of a run of 'count' entries: ceil(count / Limit)
	std::uint64_t CallsOf(std::uint64_t count)
	{
		return (count + Limit - 1) / Limit;
	}

	//! One draw of a cloud from its cache
	struct Frame
	{
		QImage                            image;
		ccGLDrawStats                     stats;
		DrawPath                          path = DrawPath::Old;
		std::vector<ccGLDrawLimit::Piece> pieces; //!< the ranges that GL got (recorded only with a limit)
		std::uint64_t                     calls = 0; //!< the GL draw calls (recorded only with a limit)
		QString                           glState; //!< empty: the bindings are 0 and GL holds no error
	};

	//! Draws 'entity' with the cache on; with a limit, the draw calls split at it
	Frame Draw(GLTestHarness& h, ccHObject& entity, ccPointCloud& cloud, std::optional<std::size_t> limit)
	{
		Frame frame;
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
		h.context().entityPicking.reset();
		h.context().drawStats = &frame.stats;
		{
			std::optional<ccGLDrawLimit::TestOverride> override;
			if (limit)
			{
				override.emplace(*limit);
			}
			frame.image = RenderWithViewRule(h, entity);
			if (override)
			{
				frame.pieces = override->pieces();
				frame.calls  = override->calls();
			}
		}
		h.context().drawStats = nullptr;
		frame.path            = cloud.lastDrawPath();
		if (h.arrayBufferBinding() != 0 || h.elementArrayBufferBinding() != 0)
		{
			frame.glState = QString("bindings: array %1, element %2").arg(h.arrayBufferBinding()).arg(h.elementArrayBufferBinding());
		}
		else if (const GLenum error = h.gl()->glGetError(); error != GL_NO_ERROR)
		{
			frame.glState = QString("GL error 0x%1").arg(error, 0, 16);
		}
		return frame;
	}

	//! Empty when every recorded range fits the limit (count and first), else the first range that does not
	QString PiecesOverLimit(const std::vector<ccGLDrawLimit::Piece>& pieces)
	{
		for (std::size_t i = 0; i < pieces.size(); ++i)
		{
			if (pieces[i].count == 0 || pieces[i].count > Limit || pieces[i].first > Limit)
			{
				return QString("range %1: first %2, count %3").arg(i).arg(pieces[i].first).arg(pieces[i].count);
			}
		}
		return {};
	}

	//! Sum of the counts of the recorded ranges
	std::uint64_t PieceSum(const std::vector<ccGLDrawLimit::Piece>& pieces)
	{
		std::uint64_t sum = 0;
		for (const ccGLDrawLimit::Piece& piece : pieces)
		{
			sum += piece.count;
		}
		return sum;
	}

	//! What the cloud shows in a test
	enum class Shown
	{
		RGB,
		SF,
		NormalsLight
	};

	void Show(ccPointCloud& cloud, CC_DRAW_CONTEXT& ctx, Shown shown)
	{
		ctx.drawingFlags = CC_DRAW_3D;
		switch (shown)
		{
		case Shown::RGB:
			cloud.showColors(true);
			return;
		case Shown::SF:
			cloud.showSF(true);
			return;
		case Shown::NormalsLight:
			cloud.showNormals(true);
			ctx.drawingFlags |= CC_LIGHT_ENABLED;
			return;
		}
	}
	//! Stands for the GL functions in the tests of ccGLDrawSplit with no GL: it keeps the arguments of each draw call
	struct FakeGL
	{
		struct Range
		{
			GLint   first;
			GLsizei count;
		};
		struct Elements
		{
			std::vector<GLsizei>     counts;
			std::vector<std::size_t> byteOffsets;
		};
		std::vector<Range>              arrays;        //!< one entry per glDrawArrays
		std::vector<std::vector<Range>> multiArrays;   //!< one entry per glMultiDrawArrays
		std::vector<Elements>           multiElements; //!< one entry per glMultiDrawElements

		void glDrawArrays(GLenum, GLint first, GLsizei count)
		{
			arrays.push_back({first, count});
		}
		void glMultiDrawArrays(GLenum, const GLint* first, const GLsizei* count, GLsizei drawCount)
		{
			std::vector<Range> ranges;
			for (GLsizei i = 0; i < drawCount; ++i)
			{
				ranges.push_back({first[i], count[i]});
			}
			multiArrays.push_back(ranges);
		}
		void glMultiDrawElements(GLenum, const GLsizei* count, GLenum, const void* const* indices, GLsizei drawCount)
		{
			Elements elements;
			for (GLsizei i = 0; i < drawCount; ++i)
			{
				elements.counts.push_back(count[i]);
				elements.byteOffsets.push_back(reinterpret_cast<std::size_t>(indices[i]));
			}
			multiElements.push_back(elements);
		}
	};
} // namespace

Q_DECLARE_METATYPE(Shown)

class TestCloudSplitDraw : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup()
	{
		ccGLCacheTestAccess::SetCloudCacheEnabled(true);
	}

	//! The seam: the limit of GL with no override, the limit of the override while it lives, clamped to [1, GLMax]
	void overrideSetsTheLimitWhileItLives()
	{
		QCOMPARE(ccGLDrawLimit::GLMax, std::size_t(2147483647));
		QCOMPARE(ccGLDrawLimit::Current(), ccGLDrawLimit::GLMax);
		{
			const ccGLDrawLimit::TestOverride override(Limit);
			QCOMPARE(ccGLDrawLimit::Current(), Limit);
			QCOMPARE(override.calls(), std::uint64_t(0));
			QVERIFY(override.pieces().empty());
		}
		QCOMPARE(ccGLDrawLimit::Current(), ccGLDrawLimit::GLMax);
		{
			const ccGLDrawLimit::TestOverride zero(0);
			QCOMPARE(ccGLDrawLimit::Current(), std::size_t(1));
		}
		{
			const ccGLDrawLimit::TestOverride above(ccGLDrawLimit::GLMax + 1);
			QCOMPARE(ccGLDrawLimit::Current(), ccGLDrawLimit::GLMax);
		}
	}

	//! The invariant at the limit of GL, with no GL: a run of 5,000,000,000 entries goes out in calls that fit a GLsizei
	/** 5,000,000,000 = 2 * 2,147,483,647 + 705,032,706. Each call draws from entry 0 of arrays that start at its offset. **/
	void runAboveTheGLLimitSplits()
	{
		if (sizeof(std::size_t) < 8)
		{
			QSKIP("needs a 64-bit size_t");
		}
		const std::size_t          total = static_cast<std::size_t>(5000000000ull);
		FakeGL                     gl;
		std::vector<std::size_t>   offsets;
		std::vector<std::uint64_t> sent;
		QVERIFY(ccGLDrawSplit::DrawArrays(
		    &gl, GL_POINTS, total,
		    [&](std::size_t offset)
		    {
			    offsets.push_back(offset);
			    return true;
		    },
		    [&](std::uint64_t entries) { sent.push_back(entries); }));

		QCOMPARE(gl.arrays.size(), std::size_t(3));
		QCOMPARE(gl.arrays[0].count, GLsizei(2147483647));
		QCOMPARE(gl.arrays[1].count, GLsizei(2147483647));
		QCOMPARE(gl.arrays[2].count, GLsizei(705032706));
		for (const FakeGL::Range& call : gl.arrays)
		{
			QCOMPARE(call.first, GLint(0));
		}
		QCOMPARE(offsets, (std::vector<std::size_t>{0, static_cast<std::size_t>(2147483647ull), static_cast<std::size_t>(4294967294ull)}));
		QCOMPARE(sent, (std::vector<std::uint64_t>{2147483647ull, 2147483647ull, 705032706ull}));

		// a run that fits: one call, as before the split existed
		FakeGL one;
		QVERIFY(ccGLDrawSplit::DrawArrays(
		    &one, GL_POINTS, ccGLDrawLimit::GLMax, [](std::size_t) { return true; }, [](std::uint64_t) {}));
		QCOMPARE(one.arrays.size(), std::size_t(1));
		QCOMPARE(one.arrays[0].count, GLsizei(2147483647));

		// no entry: no call. A failed rebase: no call, and the answer is false
		FakeGL none;
		QVERIFY(ccGLDrawSplit::DrawArrays(
		    &none, GL_POINTS, 0, [](std::size_t) { return true; }, [](std::uint64_t) {}));
		QVERIFY(!ccGLDrawSplit::DrawArrays(
		    &none, GL_POINTS, 10, [](std::size_t) { return false; }, [](std::uint64_t) {}));
		QVERIFY(none.arrays.empty());
	}

	//! Element ranges above the limit of GL: each count fits a GLsizei, the starts are byte offsets (64-bit)
	/** Two ranges that touch make one run of 4,000,000,000 entries = 2,147,483,647 + 1,852,516,353. **/
	void elementRangesAboveTheGLLimitSplit()
	{
		if (sizeof(std::size_t) < 8)
		{
			QSKIP("needs a 64-bit size_t");
		}
		ccGLDrawSplit::ElementRanges ranges(GL_UNSIGNED_INT, sizeof(GLuint));
		QVERIFY(ranges.empty());
		ranges.add(0, static_cast<std::size_t>(3000000000ull));
		ranges.add(static_cast<std::size_t>(3000000000ull), 1000000000);
		ranges.add(0, 0); // nothing
		ranges.add(static_cast<std::size_t>(4100000000ull), 5); // apart from the run
		QVERIFY(!ranges.empty());
		QCOMPARE(ranges.entries(), std::uint64_t(4000000005ull));

		FakeGL                     gl;
		std::vector<std::uint64_t> sent;
		ranges.draw(&gl, GL_POINTS, [&](std::uint64_t entries) { sent.push_back(entries); });
		QCOMPARE(gl.multiElements.size(), std::size_t(1));
		QCOMPARE(gl.multiElements[0].counts, (std::vector<GLsizei>{2147483647, 1852516353, 5}));
		QCOMPARE(gl.multiElements[0].byteOffsets,
		         (std::vector<std::size_t>{0, static_cast<std::size_t>(4ull * 2147483647ull), static_cast<std::size_t>(4ull * 4100000000ull)}));
		QCOMPARE(sent, (std::vector<std::uint64_t>{4000000005ull}));
	}

	//! Array ranges: a range that one call cannot name from entry 0 (first + count above the limit) is refused
	void arrayRangesRefuseWhatACallCannotName()
	{
		ccGLDrawSplit::ArrayRanges ranges;
		QVERIFY(ranges.add(0, 10));
		QVERIFY(ranges.add(ccGLDrawLimit::GLMax - 5, 5)); // ends at the limit
		QVERIFY(!ranges.add(ccGLDrawLimit::GLMax - 4, 5)); // ends one entry above it
		QVERIFY(!ranges.add(ccGLDrawLimit::GLMax + 1, 1));
		QVERIFY(!ranges.add(0, ccGLDrawLimit::GLMax + 1));
		QCOMPARE(ranges.entries(), std::uint64_t(15));

		FakeGL                     gl;
		std::vector<std::uint64_t> sent;
		ranges.draw(&gl, GL_POINTS, [&](std::uint64_t entries) { sent.push_back(entries); });
		QCOMPARE(gl.multiArrays.size(), std::size_t(1));
		QCOMPARE(gl.multiArrays[0].size(), std::size_t(2));
		QCOMPARE(gl.multiArrays[0][0].first, GLint(0));
		QCOMPARE(gl.multiArrays[0][0].count, GLsizei(10));
		QCOMPARE(gl.multiArrays[0][1].first, GLint(2147483642));
		QCOMPARE(gl.multiArrays[0][1].count, GLsizei(5));
		QCOMPARE(sent, (std::vector<std::uint64_t>{15}));
	}

	//! The number of ranges of one multi-draw call is a count too: 5 ranges with a limit of 2 go out as 2 + 2 + 1
	void rangeCountOfAMultiDrawSplits()
	{
		const ccGLDrawLimit::TestOverride override(2);

		ccGLDrawSplit::ElementRanges elements(GL_UNSIGNED_INT, sizeof(GLuint));
		for (std::size_t i = 0; i < 5; ++i)
		{
			elements.add(5 * i, 1); // apart: no two touch
		}
		FakeGL                     gl;
		std::vector<std::uint64_t> sent;
		elements.draw(&gl, GL_POINTS, [&](std::uint64_t entries) { sent.push_back(entries); });
		QCOMPARE(gl.multiElements.size(), std::size_t(3));
		QCOMPARE(gl.multiElements[0].counts.size(), std::size_t(2));
		QCOMPARE(gl.multiElements[1].counts.size(), std::size_t(2));
		QCOMPARE(gl.multiElements[2].counts.size(), std::size_t(1));
		QCOMPARE(gl.multiElements[2].byteOffsets, (std::vector<std::size_t>{20 * sizeof(GLuint)}));
		QCOMPARE(sent, (std::vector<std::uint64_t>{2, 2, 1}));

		// a run of 5 entries that touch: counts of 2, 2 and 1
		ccGLDrawSplit::ElementRanges run(GL_UNSIGNED_INT, sizeof(GLuint));
		run.add(0, 1);
		run.add(1, 3);
		run.add(4, 1);
		FakeGL runGL;
		run.draw(&runGL, GL_POINTS, [](std::uint64_t) {});
		QCOMPARE(runGL.multiElements.size(), std::size_t(2));
		QCOMPARE(runGL.multiElements[0].counts, (std::vector<GLsizei>{2, 2}));
		QCOMPARE(runGL.multiElements[1].counts, (std::vector<GLsizei>{1}));
		QCOMPARE(runGL.multiElements[1].byteOffsets, (std::vector<std::size_t>{4 * sizeof(GLuint)}));

		ccGLDrawSplit::ArrayRanges arrays;
		for (int i = 0; i < 5; ++i)
		{
			QVERIFY(arrays.add(1, 1));
		}
		QVERIFY(!arrays.add(2, 1)); // ends at entry 3, above the limit of 2
		FakeGL arraysGL;
		arrays.draw(&arraysGL, GL_POINTS, [](std::uint64_t) {});
		QCOMPARE(arraysGL.multiArrays.size(), std::size_t(3));
		QCOMPARE(arraysGL.multiArrays[2].size(), std::size_t(1));
		// the record of the override: 5 + 3 + 5 ranges (the run of 5 entries is 3 ranges), 3 + 2 + 3 calls
		QCOMPARE(override.pieces().size(), std::size_t(13));
		QCOMPARE(override.calls(), std::uint64_t(8));
	}

	//! The slot of the cloud cache takes more entries than one draw call does; the slot of the mesh caches still refuses them
	/** The entry count is a description of the buffer (the bytes here are 4): no machine of the project holds a real one. **/
	void splitSlotTakesMoreEntriesThanOneDrawCall()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		const ccGLBufferSlot::Stamps stamps{11, 0, 0, 0};
		const unsigned char          bytes[4]{1, 2, 3, 4};
		const std::size_t            above = ccGLBufferSlot::MaxEntryCount + 1;

		StoresOfTests::SlotOfTests<ccGLSplitDrawBufferSlot> splitSlotStore;
		ccGLSplitDrawBufferSlot& splitSlot = splitSlotStore.slot;
		QCOMPARE(splitSlot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, bytes, sizeof(bytes), above, stamps), ccGLBufferSlot::Result::Ok);
		QVERIFY(splitSlot.isFresh(stamps, above));
		QCOMPARE(splitSlot.entryCount(), above);
		bool called = false;
		QCOMPARE(splitSlot.rebuild(h.gl(), QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, sizeof(bytes), above, stamps, [&](void*) { called = true; }),
		         ccGLBufferSlot::Result::Ok);
		QVERIFY(called);

		// positive control: the slot of one draw call refuses the same build
		StoresOfTests::SlotOfTests<ccGLBufferSlot> oneCallSlotStore;
		ccGLBufferSlot& oneCallSlot = oneCallSlotStore.slot;
		QCOMPARE(oneCallSlot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, GL_STATIC_DRAW, bytes, sizeof(bytes), above, stamps), ccGLBufferSlot::Result::AllocationFailed);
		QCOMPARE(h.arrayBufferBinding(), 0);
	}

	void fullDrawSplits_data()
	{
		QTest::addColumn<unsigned>("count");
		QTest::addColumn<Shown>("shown");
		// 2000: two full calls. 2001: one more call, of one point. ThreeBlocks: the calls cross the block borders
		QTest::newRow("2000/RGB") << 2000u << Shown::RGB;
		QTest::newRow("2001/RGB") << 2001u << Shown::RGB;
		QTest::newRow("150000/RGB") << ThreeBlocks << Shown::RGB;
		QTest::newRow("150000/SF") << ThreeBlocks << Shown::SF;
		QTest::newRow("150000/NormalsLight") << ThreeBlocks << Shown::NormalsLight;
	}

	//! A full draw of a cloud above the limit: from the cache, every point, ceil(count / limit) calls, the same picture
	void fullDrawSplits()
	{
		QFETCH(unsigned, count);
		QFETCH(Shown, shown);

		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		std::unique_ptr<ccPointCloud> cloud = MakeCloud(count);
		QVERIFY(cloud);
		Show(*cloud, h.context(), shown);

		// the draw in one call (the limit of GL)
		const Frame whole = Draw(h, *cloud, *cloud, std::nullopt);
		QVERIFY2(!whole.image.isNull(), "view rule or GL failed");
		QCOMPARE(whole.path, DrawPath::Cached);
		QCOMPARE(whole.stats.cloudDrawCalls, std::uint64_t(1));
		QCOMPARE(whole.stats.pointsSent, std::uint64_t(count));
		// positive control: the picture shows the cloud (the comparison below can fail)
		QVERIFY(GLTestHarness::DrawnFraction(whole.image) > 0.0);
		QVERIFY(DifferingPixels(whole.image, GLTestHarness::BlankImage()) > 0);

		const Frame split = Draw(h, *cloud, *cloud, Limit);
		QVERIFY2(!split.image.isNull(), "view rule or GL failed");
		QCOMPARE(split.path, DrawPath::Cached);
		QCOMPARE(split.glState, QString());
		QCOMPARE(split.stats.pointsSent, std::uint64_t(count));
		QCOMPARE(split.stats.cloudDrawCalls, CallsOf(count));
		QCOMPARE(split.stats.bytesStreamUploads, std::uint64_t(0));
		// what GL got: one range per call, each within the limit, every point once
		QCOMPARE(split.calls, CallsOf(count));
		QCOMPARE(std::uint64_t(split.pieces.size()), CallsOf(count));
		QCOMPARE(PiecesOverLimit(split.pieces), QString());
		QCOMPARE(PieceSum(split.pieces), std::uint64_t(count));
		QCOMPARE(DifferingPixels(split.image, whole.image), 0);
	}

	void strideDrawSplits_data()
	{
		QTest::addColumn<unsigned>("decimStep");
		// the points of a block of 65536: step 2: 32768 (33 calls); step 3: 21845 (22 calls); step 170: 385 (1 call, no split)
		QTest::newRow("2") << 2u;
		QTest::newRow("3") << 3u;
		QTest::newRow("170") << 170u;
	}

	//! A stride draw (the camera moves) of a cloud above the limit: per block, ceil(floor(blockSize / step) / limit) calls
	void strideDrawSplits()
	{
		QFETCH(unsigned, decimStep);

		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		std::unique_ptr<ccPointCloud> cloud = MakeCloud(ThreeBlocks);
		QVERIFY(cloud);
		Show(*cloud, h.context(), Shown::RGB);
		SetDecimation(h.context(), ThreeBlocks, decimStep);

		std::uint64_t expectedCalls = 0;
		for (unsigned start = 0; start < ThreeBlocks; start += ccChunk::SIZE)
		{
			expectedCalls += CallsOf(std::min<unsigned>(ccChunk::SIZE, ThreeBlocks - start) / decimStep);
		}
		const std::uint64_t expectedPoints = DecimatedPointCount(ThreeBlocks, decimStep);

		const Frame whole = Draw(h, *cloud, *cloud, std::nullopt);
		QVERIFY2(!whole.image.isNull(), "view rule or GL failed");
		QCOMPARE(whole.path, DrawPath::Cached);
		QCOMPARE(whole.stats.pointsSent, expectedPoints);
		QCOMPARE(whole.stats.cloudDrawCalls, std::uint64_t(3)); // one call per block
		QVERIFY(GLTestHarness::DrawnFraction(whole.image) > 0.0);

		const Frame split = Draw(h, *cloud, *cloud, Limit);
		QVERIFY2(!split.image.isNull(), "view rule or GL failed");
		QCOMPARE(split.path, DrawPath::Cached);
		QCOMPARE(split.glState, QString());
		QCOMPARE(split.stats.pointsSent, expectedPoints);
		QCOMPARE(split.stats.cloudDrawCalls, expectedCalls);
		QCOMPARE(split.calls, expectedCalls);
		QCOMPARE(std::uint64_t(split.pieces.size()), expectedCalls);
		QCOMPARE(PiecesOverLimit(split.pieces), QString());
		QCOMPARE(PieceSum(split.pieces), expectedPoints);
		QCOMPARE(DifferingPixels(split.image, whole.image), 0);
	}

	void cutDrawSplits_data()
	{
		QTest::addColumn<unsigned>("decimStep");
		QTest::newRow("full") << 1u;
		QTest::newRow("stride2") << 2u;
	}

	//! A cut (a visibility table) of a cloud above the limit: the visible points only, in ranges of at most the limit
	/** The ranges of the sent blocks touch in the element buffer: one run of every sent point, so ceil(sent / limit) ranges,
	    in one multi-draw call (its range count is far below the limit).
	**/
	void cutDrawSplits()
	{
		QFETCH(unsigned, decimStep);

		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		std::unique_ptr<ccPointCloud> cloud = MakeCloud(ThreeBlocks);
		QVERIFY(cloud);
		Show(*cloud, h.context(), Shown::RGB);
		QVERIFY(HideEveryThird(*cloud, 0));
		if (decimStep > 1)
		{
			SetDecimation(h.context(), ThreeBlocks, decimStep);
		}
		const std::uint64_t sent = VisibleSent(ThreeBlocks, 0, decimStep);
		QVERIFY(sent > Limit && sent < DecimatedPointCount(ThreeBlocks, decimStep)); // some points are hidden, and the draw must split

		const Frame whole = Draw(h, *cloud, *cloud, std::nullopt);
		QVERIFY2(!whole.image.isNull(), "view rule or GL failed");
		QCOMPARE(whole.path, DrawPath::Cached);
		QCOMPARE(whole.stats.pointsSent, sent);
		QCOMPARE(whole.stats.cloudDrawCalls, std::uint64_t(1));
		QVERIFY(GLTestHarness::DrawnFraction(whole.image) > 0.0);

		const Frame split = Draw(h, *cloud, *cloud, Limit);
		QVERIFY2(!split.image.isNull(), "view rule or GL failed");
		QCOMPARE(split.path, DrawPath::Cached);
		QCOMPARE(split.glState, QString());
		QCOMPARE(split.stats.pointsSent, sent);
		QCOMPARE(split.stats.cloudDrawCalls, std::uint64_t(1));
		QCOMPARE(split.calls, std::uint64_t(1));
		QCOMPARE(std::uint64_t(split.pieces.size()), CallsOf(sent));
		QCOMPARE(PiecesOverLimit(split.pieces), QString());
		QCOMPARE(PieceSum(split.pieces), sent);
		QCOMPARE(DifferingPixels(split.image, whole.image), 0);
	}

	//! The normal lines of a cloud above the limit: from the cache, one line per point, ceil(count / limit) calls
	void normalLinesSplit()
	{
		GLTestHarness h;
		if (!h.create())
			CC_GL_SKIP();

		constexpr unsigned Count      = 4500;
		constexpr float    LineLength = 0.5f;
		std::unique_ptr<ccPointCloud> cloud = MakeCloud(Count);
		QVERIFY(cloud);
		for (unsigned i = 0; i < Count; ++i)
		{
			// lines that lean every way in the image plane
			const double a = 0.37 * i;
			CCVector3    n(static_cast<PointCoordinateType>(std::cos(a)), static_cast<PointCoordinateType>(std::sin(a)), 1);
			n.normalize();
			cloud->setPointNormal(i, n);
		}
		Show(*cloud, h.context(), Shown::RGB);
		cloud->setNormalLength(LineLength);
		cloud->showNormalsAsLines(true);
		QVERIFY(cloud->normalsAreDrawn());
		// the lines leave the box of the points: a fixed frame holds them
		const ccBBox    box = cloud->getOwnBB();
		const CCVector3 grow(LineLength, LineLength, LineLength);
		FixedFrame      frame(*cloud, ccBBox(box.minCorner() - grow, box.maxCorner() + grow, true));

		const Frame whole = Draw(h, frame, *cloud, std::nullopt);
		QVERIFY2(!whole.image.isNull(), "view rule or GL failed");
		QCOMPARE(whole.path, DrawPath::Cached);
		if (whole.stats.normalLinesFromCache == 0)
		{
			QSKIP("no DrawNormals program (no geometry shader): the lines do not draw from the cache");
		}
		QCOMPARE(whole.stats.normalLinesFromCache, std::uint64_t(Count));
		// positive control: the lines change the picture
		cloud->showNormalsAsLines(false);
		const Frame noLines = Draw(h, frame, *cloud, std::nullopt);
		QVERIFY(DifferingPixels(whole.image, noLines.image) > 0);
		cloud->showNormalsAsLines(true);

		const Frame split = Draw(h, frame, *cloud, Limit);
		QVERIFY2(!split.image.isNull(), "view rule or GL failed");
		QCOMPARE(split.path, DrawPath::Cached);
		QCOMPARE(split.glState, QString());
		QCOMPARE(split.stats.normalLinesSent, std::uint64_t(Count));
		QCOMPARE(split.stats.normalLinesFromCache, std::uint64_t(Count));
		QCOMPARE(split.stats.pointsSent, std::uint64_t(Count));
		QCOMPARE(split.stats.cloudDrawCalls, CallsOf(Count));
		// the points, then the lines: ceil(count / limit) calls each
		QCOMPARE(split.calls, 2 * CallsOf(Count));
		QCOMPARE(std::uint64_t(split.pieces.size()), 2 * CallsOf(Count));
		QCOMPARE(PiecesOverLimit(split.pieces), QString());
		QCOMPARE(PieceSum(split.pieces), 2 * std::uint64_t(Count));
		QCOMPARE(DifferingPixels(split.image, whole.image), 0);
	}
};

QTEST_MAIN(TestCloudSplitDraw)
#include "TestCloudSplitDraw.moc"
