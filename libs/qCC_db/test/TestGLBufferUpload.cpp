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
// A second build of a slot, by upload or by rebuild: it writes a new GL buffer object and the old one is destroyed (#227).

// qCC_db
#include <ccGLBufferSlot.h>

// Local
#include "GLTestHarness.h"
#include "StoresOfTests.h"
#include "TestControl.h"

// Qt
#include <QObject>
#include <QTest>

// System
#include <cstdint>
#include <cstring>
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

	//! The name of the GL buffer object of a slot (0 if the slot has no buffer)
	GLuint BufferName(GLTestHarness& h, ccGLBufferSlot& slot)
	{
		if (!slot.bind())
		{
			return 0;
		}
		const GLint name = h.arrayBufferBinding();
		h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
		return name > 0 ? static_cast<GLuint>(name) : 0;
	}

	//! The size that GL gives for the data store of the buffer of a slot (-1 if the slot has no buffer)
	GLint StoreBytes(GLTestHarness& h, ccGLBufferSlot& slot)
	{
		GLint bytes = -1;
		if (slot.bind())
		{
			h.gl()->glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &bytes);
			h.gl()->glBindBuffer(GL_ARRAY_BUFFER, 0);
		}
		return bytes;
	}

	//! Which call builds the slot
	enum class BuildCall
	{
		Upload, //!< ccGLBufferSlot::upload
		Rebuild //!< ccGLBufferSlot::rebuild (the fill callback)
	};

	//! Builds the vertex buffer of 'slot' from 'src' through 'call'
	ccGLBufferSlot::Result Build(GLTestHarness& h, ccGLBufferSlot& slot, BuildCall call, const std::vector<std::uint32_t>& src, std::uint64_t stamp)
	{
		const std::size_t            bytes = src.size() * 4;
		const ccGLBufferSlot::Stamps stamps{stamp, 0, 0, 0};
		if (call == BuildCall::Upload)
		{
			return slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, src.data(), bytes, src.size(), stamps);
		}
		return slot.rebuild(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, bytes, src.size(), stamps, [&src, bytes](void* dst) { std::memcpy(dst, src.data(), bytes); });
	}

	//! The upload() calls of the process, per route
	struct RouteCounts
	{
		std::uint64_t mapped = ccGLBufferSlot::MappedUploadCount();
		std::uint64_t sliced = ccGLBufferSlot::SlicedUploadCount();
	};
} // namespace

Q_DECLARE_METATYPE(MapFailure)
Q_DECLARE_METATYPE(BuildCall)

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
	void firstBuildCreatesOneBufferObject();
	void secondBuildReplacesBufferObject_data();
	void secondBuildReplacesBufferObject();
	void secondBuildAfterFailedMapReplacesBufferObject();
	void lateErrorAfterSlicesFailsUpload_data();
	void lateErrorAfterSlicesFailsUpload();
};

void TestGLBufferUpload::cleanup()
{
	ccGLBufferTestHooks::failNextUploadMap   = false;
	ccGLBufferTestHooks::failNextUploadUnmap = false;
	ccGLBufferTestHooks::failNextUploadSlices = false;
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

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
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

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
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

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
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

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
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

void TestGLBufferUpload::firstBuildCreatesOneBufferObject()
{
	// positive control of the two counters: they follow a creation and a release, so an equal count is no accident
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::uint64_t created = ccGLBufferSlot::CreatedBufferCount();
	const std::uint64_t live    = ccGLBufferSlot::LiveBufferCount();

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QCOMPARE(Build(h, slot, BuildCall::Upload, Pattern(64, 0), 1), ccGLBufferSlot::Result::Ok);
	QCOMPARE(ccGLBufferSlot::CreatedBufferCount(), created + 1);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live + 1);
	const GLuint name = BufferName(h, slot);
	QVERIFY(name != 0);
	QVERIFY(h.gl()->glIsBuffer(name) != GL_FALSE);

	slot.release();
	QCOMPARE(ccGLBufferSlot::CreatedBufferCount(), created + 1);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live);
	QVERIFY(h.gl()->glIsBuffer(name) == GL_FALSE);
}

void TestGLBufferUpload::secondBuildReplacesBufferObject_data()
{
	QTest::addColumn<BuildCall>("call");
	QTest::addColumn<qulonglong>("firstWords");
	QTest::addColumn<qulonglong>("secondWords");

	QTest::newRow("upload, same size") << BuildCall::Upload << qulonglong(1024) << qulonglong(1024);
	QTest::newRow("upload, larger") << BuildCall::Upload << qulonglong(1024) << qulonglong(4096);
	QTest::newRow("upload, smaller") << BuildCall::Upload << qulonglong(4096) << qulonglong(1024);
	QTest::newRow("rebuild, same size") << BuildCall::Rebuild << qulonglong(1024) << qulonglong(1024);
	QTest::newRow("rebuild, larger") << BuildCall::Rebuild << qulonglong(1024) << qulonglong(4096);
	QTest::newRow("rebuild, smaller") << BuildCall::Rebuild << qulonglong(4096) << qulonglong(1024);
}

void TestGLBufferUpload::secondBuildReplacesBufferObject()
{
	// #227: a GL buffer object of a slot is written by one build only. The next build writes a new object
	// and the old one is destroyed (a second write-only mapping moved a 400 MB buffer out of video memory).
	QFETCH(BuildCall, call);
	QFETCH(qulonglong, firstWords);
	QFETCH(qulonglong, secondWords);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::vector<std::uint32_t> first  = Pattern(static_cast<std::size_t>(firstWords), 0);
	const std::vector<std::uint32_t> second = Pattern(static_cast<std::size_t>(secondWords), 7);

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QCOMPARE(Build(h, slot, call, first, 1), ccGLBufferSlot::Result::Ok);
	const GLuint firstName = BufferName(h, slot);
	QVERIFY(firstName != 0);
	QVERIFY(ReadBack(h, slot) == first);

	const std::uint64_t created = ccGLBufferSlot::CreatedBufferCount();
	const std::uint64_t live    = ccGLBufferSlot::LiveBufferCount();
	QCOMPARE(Build(h, slot, call, second, 2), ccGLBufferSlot::Result::Ok);

	// one object created, and as many alive as before: the old one is destroyed
	QCOMPARE(ccGLBufferSlot::CreatedBufferCount(), created + 1);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live);
	const GLuint secondName = BufferName(h, slot);
	QVERIFY(secondName != 0);
	QVERIFY(h.gl()->glIsBuffer(secondName) != GL_FALSE);
	if (secondName != firstName)
	{
		// GL can give the name of the destroyed object to the new one: then the name says nothing
		QVERIFY(h.gl()->glIsBuffer(firstName) == GL_FALSE);
	}

	// the new object holds the new bytes, and the slot counts its size
	QCOMPARE(slot.byteCount(), second.size() * 4);
	QCOMPARE(slot.entryCount(), second.size());
	QCOMPARE(StoreBytes(h, slot), static_cast<GLint>(second.size() * 4));
	QVERIFY(ReadBack(h, slot) == second);
	QVERIFY(slot.isFresh(ccGLBufferSlot::Stamps{2, 0, 0, 0}, second.size()));
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

void TestGLBufferUpload::secondBuildAfterFailedMapReplacesBufferObject()
{
	// the sliced route of a second build writes a new object too
	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::vector<std::uint32_t> first  = Pattern(1024, 0);
	const std::vector<std::uint32_t> second = Pattern(1024, 7);

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QCOMPARE(Build(h, slot, BuildCall::Upload, first, 1), ccGLBufferSlot::Result::Ok);

	const std::uint64_t created = ccGLBufferSlot::CreatedBufferCount();
	const std::uint64_t live    = ccGLBufferSlot::LiveBufferCount();
	const RouteCounts   before;
	ccGLBufferTestHooks::failNextUploadMap = true;
	QCOMPARE(Build(h, slot, BuildCall::Upload, second, 2), ccGLBufferSlot::Result::Ok);
	QCOMPARE(ccGLBufferSlot::SlicedUploadCount(), before.sliced + 1);

	QCOMPARE(ccGLBufferSlot::CreatedBufferCount(), created + 1);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live);
	QVERIFY(ReadBack(h, slot) == second);
}

void TestGLBufferUpload::lateErrorAfterSlicesFailsUpload_data()
{
	QTest::addColumn<MapFailure>("failure");
	QTest::addColumn<qulonglong>("byteCount");

	// no commas in the names: the control names a row in a regex (CheckTestFailsAt.cmake)
	QTest::newRow("no pointer one slice") << MapFailure::NoPointer << qulonglong(SmallBytes);
	QTest::newRow("no pointer three slices") << MapFailure::NoPointer << qulonglong(LargeBytes);
	QTest::newRow("unmap one slice") << MapFailure::Unmap << qulonglong(SmallBytes);
}

void TestGLBufferUpload::lateErrorAfterSlicesFailsUpload()
{
	// #87: a driver can report GL_OUT_OF_MEMORY at a slice, not at glBufferData. The content is then not defined:
	// the upload fails as an allocation, the buffer goes, and the slot is not fresh (the caches take their failure path)
	QFETCH(MapFailure, failure);
	QFETCH(qulonglong, byteCount);

	GLTestHarness h;
	if (!h.create())
		CC_GL_SKIP();

	const std::vector<std::uint32_t> first  = Pattern(1024, 0);
	const std::vector<std::uint32_t> second = Pattern(static_cast<std::size_t>(byteCount) / 4, 7);
	const ccGLBufferSlot::Stamps     firstStamps{1, 0, 0, 0};
	const ccGLBufferSlot::Stamps     secondStamps{2, 0, 0, 0};

	StoresOfTests::SlotOfTests<ccGLBufferSlot> slotStore;
	ccGLBufferSlot& slot = slotStore.slot;
	QCOMPARE(Build(h, slot, BuildCall::Upload, first, 1), ccGLBufferSlot::Result::Ok);
	const std::uint64_t live     = ccGLBufferSlot::LiveBufferCount();
	const unsigned      rebuilds = slot.rebuildCount();
	const RouteCounts   before;

	// control (TestGLBufferUploadLateErrorControl): an upload that does not see the error (the look-alike has no error to see)
	const bool lookAlike = TestControl::Is("slices-error-not-seen");
	bool&      mapHook   = (failure == MapFailure::NoPointer ? ccGLBufferTestHooks::failNextUploadMap : ccGLBufferTestHooks::failNextUploadUnmap);
	mapHook              = true;
	ccGLBufferTestHooks::failNextUploadSlices = !lookAlike;
	const ccGLBufferSlot::Result result = slot.upload(h.gl(), QOpenGLBuffer::VertexBuffer, ccGLBufferSlot::CacheUsage, second.data(), byteCount, second.size(), secondStamps);
	QVERIFY(!mapHook);
	QVERIFY(!ccGLBufferTestHooks::failNextUploadSlices); // the error was made
	QCOMPARE(ccGLBufferSlot::SlicedUploadCount(), before.sliced + 1);

	QVERIFY2(result == ccGLBufferSlot::Result::AllocationFailed, "an upload whose slices met a GL error did not fail");
	// the buffer is released: the old one and the new one
	QVERIFY(!slot.isFresh(secondStamps, second.size()));
	QVERIFY(!slot.isFresh(firstStamps, first.size()));
	QVERIFY(!slot.bind());
	QCOMPARE(slot.byteCount(), std::size_t(0));
	QCOMPARE(slot.entryCount(), std::size_t(0));
	QCOMPARE(slot.rebuildCount(), rebuilds);
	QCOMPARE(ccGLBufferSlot::LiveBufferCount(), live - 1);
	// the binding is reset, and the error does not speak for a later GL call
	QCOMPARE(h.arrayBufferBinding(), 0);
	QCOMPARE(h.gl()->glGetError(), static_cast<GLenum>(GL_NO_ERROR));

	// the failure was for one upload: the next one builds the slot
	QCOMPARE(Build(h, slot, BuildCall::Upload, second, 3), ccGLBufferSlot::Result::Ok);
	QVERIFY(ReadBack(h, slot) == second);
}

QTEST_MAIN(TestGLBufferUpload)
#include "TestGLBufferUpload.moc"
