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

// The two write routes of ccGLBufferSlot::upload (#204): the mapped route, and the sliced route when the mapping fails.
// Each case reads the buffer back and compares it with the bytes written. No image is drawn, so no view is set.
// The slice counts at the slice borders are in TestCloudGLCache (slicedUploadKeepsContent).

// qCC_db
#include <ccGLBufferSlot.h>

// Local
#include "GLTestHarness.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <vector>

namespace
{
	//! How the mapping of an upload fails
	enum class MapFailure
	{
		NoPointer, //!< glMapBuffer gives no pointer
		Unmap      //!< glUnmapBuffer returns GL_FALSE
	};

	//! A range smaller than one slice
	constexpr std::size_t SmallBytes = 12;
	//! A range larger than two slices
	constexpr std::size_t LargeBytes = 2 * ccGLBufferSlot::UploadSliceBytes + 4;

	//! 'words' 4-byte words that differ at each word (so a misplaced range shows) and with each seed
	std::vector<std::uint32_t> Pattern(std::size_t words, std::uint32_t seed)
	{
		std::vector<std::uint32_t> values(words);
		for (std::size_t i = 0; i < words; ++i)
		{
			values[i] = static_cast<std::uint32_t>(i) * 2654435761u + seed;
		}
		return values;
	}

	//! The content of the vertex buffer of a slot (empty if the slot has no buffer or GL reports an error)
	std::vector<std::uint32_t> ReadBack(GLTestHarness& h, ccGLBufferSlot& slot)
	{
		std::vector<std::uint32_t> back(slot.byteCount() / 4, 0);
		if (back.empty() || !slot.bind())
		{
			return {};
		}
		h.gl()->glGetBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(slot.byteCount()), back.data());
		h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
		if (h.gl()->glGetError() != GL_NO_ERROR)
		{
			return {};
		}
		return back;
	}

	//! The upload() calls of the process, per route
	struct RouteCounts
	{
		std::uint64_t mapped = ccGLBufferSlot::MappedUploadCount();
		std::uint64_t sliced = ccGLBufferSlot::SlicedUploadCount();
	};
} // namespace

Q_DECLARE_METATYPE(MapFailure)

class TestGLBufferUpload : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	void cleanup();

	void mappedRouteKeepsContent_data();
	void mappedRouteKeepsContent();
	void differentInputReadsBackDifferent();
	void failedMapFallsBackToSlices_data();
	void failedMapFallsBackToSlices();
	void emptyUploadTakesNoRoute();
};

void TestGLBufferUpload::cleanup()
{
	ccGLBufferTestHooks::failNextUploadMap   = false;
	ccGLBufferTestHooks::failNextUploadUnmap = false;
}

void TestGLBufferUpload::mappedRouteKeepsContent_data()
{
	QTest::addColumn<qulonglong>("byteCount");

	QTest::newRow("smaller than one slice") << qulonglong(SmallBytes);
	QTest::newRow("larger than two slices") << qulonglong(LargeBytes);
}

void TestGLBufferUpload::mappedRouteKeepsContent()
{
	QFETCH(qulonglong, byteCount);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::vector<std::uint32_t> src = Pattern(static_cast<std::size_t>(byteCount) / 4, 0);

	ccGLBufferSlot    slot;
	const RouteCounts before;
	ccGLBufferTestHooks::uploadSliceCount = 12345;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, src.data(), byteCount, src.size(), ccGLBufferSlot::Stamps{1, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	const RouteCounts after;

	// the mapped route ran, and no glBufferSubData call
	QCOMPARE(after.mapped, before.mapped + 1);
	QCOMPARE(after.sliced, before.sliced);
	QCOMPARE(ccGLBufferTestHooks::uploadSliceCount, 0u);

	QCOMPARE(slot.byteCount(), static_cast<std::size_t>(byteCount));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
	QVERIFY(ReadBack(h, slot) == src);
}

void TestGLBufferUpload::differentInputReadsBackDifferent()
{
	// positive control of the read-back: it follows the input, so an equal read-back is no accident
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::size_t                words  = 1024;
	const std::vector<std::uint32_t> first  = Pattern(words, 0);
	const std::vector<std::uint32_t> second = Pattern(words, 7);
	QVERIFY(first != second);

	ccGLBufferSlot slot;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, first.data(), words * 4, words, ccGLBufferSlot::Stamps{1, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	const std::vector<std::uint32_t> firstBack = ReadBack(h, slot);
	QVERIFY(firstBack == first);

	// a second upload to the same slot replaces the content
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, second.data(), words * 4, words, ccGLBufferSlot::Stamps{2, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	const std::vector<std::uint32_t> secondBack = ReadBack(h, slot);
	QVERIFY(secondBack == second);
	QVERIFY(secondBack != firstBack);
}

void TestGLBufferUpload::failedMapFallsBackToSlices_data()
{
	QTest::addColumn<MapFailure>("failure");
	QTest::addColumn<qulonglong>("byteCount");
	QTest::addColumn<unsigned>("slices");

	// with no pointer nothing but the slices writes the buffer: the large row shows every slice at its place
	QTest::newRow("no pointer, smaller than one slice") << MapFailure::NoPointer << qulonglong(SmallBytes) << 1u;
	QTest::newRow("no pointer, larger than two slices") << MapFailure::NoPointer << qulonglong(LargeBytes) << 3u;
	QTest::newRow("unmap, smaller than one slice") << MapFailure::Unmap << qulonglong(SmallBytes) << 1u;
}

void TestGLBufferUpload::failedMapFallsBackToSlices()
{
	QFETCH(MapFailure, failure);
	QFETCH(qulonglong, byteCount);
	QFETCH(unsigned, slices);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::vector<std::uint32_t> src = Pattern(static_cast<std::size_t>(byteCount) / 4, 3);

	ccGLBufferSlot    slot;
	const RouteCounts before;
	bool&             hook = (failure == MapFailure::NoPointer ? ccGLBufferTestHooks::failNextUploadMap : ccGLBufferTestHooks::failNextUploadUnmap);
	hook                   = true;
	ccGLBufferTestHooks::uploadSliceCount = 12345;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, src.data(), byteCount, src.size(), ccGLBufferSlot::Stamps{1, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	const RouteCounts after;
	QVERIFY(!hook); // the failure was used

	// the sliced route ran, and it alone counts
	QCOMPARE(after.sliced, before.sliced + 1);
	QCOMPARE(after.mapped, before.mapped);
	QCOMPARE(ccGLBufferTestHooks::uploadSliceCount, slices);

	QCOMPARE(slot.byteCount(), static_cast<std::size_t>(byteCount));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
	QVERIFY(ReadBack(h, slot) == src);

	// the failure was for one upload: the next one maps again
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, src.data(), SmallBytes, SmallBytes / 4, ccGLBufferSlot::Stamps{2, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	QCOMPARE(ccGLBufferSlot::MappedUploadCount(), after.mapped + 1);
	QCOMPARE(ccGLBufferSlot::SlicedUploadCount(), after.sliced);
}

void TestGLBufferUpload::emptyUploadTakesNoRoute()
{
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	ccGLBufferSlot    slot;
	const RouteCounts before;
	// nothing to map: a set failure stays for the next upload that writes
	ccGLBufferTestHooks::failNextUploadMap = true;
	ccGLBufferTestHooks::uploadSliceCount  = 12345;
	QCOMPARE(slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, nullptr, 0, 0, ccGLBufferSlot::Stamps{1, 0, 0, 0}), ccGLBufferSlot::Result::Ok);
	const RouteCounts after;

	QCOMPARE(after.mapped, before.mapped);
	QCOMPARE(after.sliced, before.sliced);
	QCOMPARE(ccGLBufferTestHooks::uploadSliceCount, 0u);
	QVERIFY(ccGLBufferTestHooks::failNextUploadMap);
	QCOMPARE(h.arrayBufferBinding(), 0);
}

QTEST_MAIN(TestGLBufferUpload)
#include "TestGLBufferUpload.moc"
