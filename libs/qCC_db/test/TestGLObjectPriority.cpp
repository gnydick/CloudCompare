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

// The place of an object in the GPU priority list (#112): metadata 'gpuRank' (smaller = more important);
// a missing, bad or duplicate rank goes to the bottom. No GL.

// qCC_db
#include <ccGLObjectPriority.h>
#include <ccHObject.h>
#include <ccMesh.h>
#include <ccPointCloud.h>

// qCC_io
#include <BinFilter.h>
#include <FileIO.h>

// Qt
#include <QObject>
#include <QTemporaryDir>
#include <QTest>
#include <QVariant>

namespace
{
	const QString RankKey = QStringLiteral("gpuRank");
} // namespace

class TestGLObjectPriority : public QObject
{
	Q_OBJECT

  private slots:
	void initTestCase()
	{
		FileIO::setWriterInfo("TestGLObjectPriority", "1.0"); // done by ccApplication in the real application
	}

	// the rank is metadata: a BIN file keeps it (pin: the metadata already round-trips)
	void rankRoundTripsThroughBin()
	{
		ccGLMemoryResidency residency;

		ccHObject group("group");
		auto*     cloud = new ccPointCloud("cloud");
		cloud->reserve(3);
		cloud->addPoint(CCVector3(0, 0, 0));
		cloud->addPoint(CCVector3(1, 0, 0));
		cloud->addPoint(CCVector3(0, 1, 0));
		auto* vertices = new ccPointCloud("vertices");
		vertices->reserve(3);
		vertices->addPoint(CCVector3(0, 0, 0));
		vertices->addPoint(CCVector3(1, 0, 0));
		vertices->addPoint(CCVector3(0, 1, 0));
		vertices->setEnabled(false);
		auto* mesh = new ccMesh(vertices);
		mesh->addChild(vertices);
		mesh->reserve(1);
		mesh->addTriangle(0, 1, 2);
		mesh->setName("mesh");
		group.addChild(cloud);
		group.addChild(mesh);
		cloud->setMetaData(RankKey, QVariant(4));
		mesh->setMetaData(RankKey, QVariant(9));

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filename = dir.filePath("ranks.bin");

		BinFilter                    filter;
		FileIOFilter::SaveParameters saveParams;
		saveParams.alwaysDisplaySaveDialog = false;
		QCOMPARE(filter.saveToFile(&group, filename, saveParams), CC_FERR_NO_ERROR);

		ccHObject                    container;
		FileIOFilter::LoadParameters loadParams;
		CCVector3d                   shift(0, 0, 0);
		bool                         shiftEnabled = false;
		loadParams.alwaysDisplayLoadDialog        = false;
		loadParams.shiftHandlingMode              = ccGlobalShiftManager::Mode::NO_DIALOG;
		loadParams._coordinatesShiftEnabled       = &shiftEnabled;
		loadParams._coordinatesShift              = &shift;
		QCOMPARE(filter.loadFile(filename, container, loadParams), CC_FERR_NO_ERROR);

		ccHObject::Container clouds;
		container.filterChildren(clouds, true, CC_TYPES::POINT_CLOUD, true);
		ccHObject::Container meshes;
		container.filterChildren(meshes, true, CC_TYPES::MESH, true);
		QCOMPARE(meshes.size(), static_cast<size_t>(1));
		ccHObject* loadedCloud = nullptr;
		for (ccHObject* c : clouds)
		{
			if (c->getName() == "cloud")
				loadedCloud = c;
		}
		QVERIFY(loadedCloud != nullptr);
		QCOMPARE(ccGLRankOf(*loadedCloud, residency), std::int64_t(4));
		QCOMPARE(ccGLRankOf(*meshes.front(), residency), std::int64_t(9));
	}

	void missingRankGetsBottom()
	{
		ccGLMemoryResidency residency;
		ccHObject           seen("seen");
		seen.setMetaData(RankKey, QVariant(4));
		QCOMPARE(ccGLRankOf(seen, residency), std::int64_t(4)); // positive control: a valid rank is kept
		ccHObject object("object");
		QVERIFY(!object.hasMetaData(RankKey));
		QCOMPARE(ccGLRankOf(object, residency), std::int64_t(5));
		QCOMPARE(object.getMetaData(RankKey).toLongLong(), 5ll); // written, so a BIN file keeps it
		// a second new object goes below the first one
		ccHObject second("second");
		QCOMPARE(ccGLRankOf(second, residency), std::int64_t(6));
	}

	void firstRankOfEmptyResidencyIsOne()
	{
		ccGLMemoryResidency residency;
		ccHObject           object("object");
		QCOMPARE(ccGLRankOf(object, residency), std::int64_t(1));
	}

	void badRankGetsBottom_data()
	{
		QTest::addColumn<QVariant>("value");
		QTest::newRow("string High") << QVariant(QStringLiteral("High"));
		QTest::newRow("2.5") << QVariant(2.5);
		// not an integer type, even when it converts to a rank
		QTest::newRow("string 2") << QVariant(QStringLiteral("2"));
		QTest::newRow("2.0") << QVariant(2.0);
		// outside +-2^62 (#112 M8): a rank at the limits would stop bottomRank() or topRank() there, and new objects would tie
		QTest::newRow("INT64_MAX") << QVariant(static_cast<qlonglong>(INT64_MAX));
		QTest::newRow("INT64_MIN") << QVariant(static_cast<qlonglong>(INT64_MIN));
		QTest::newRow("2^62 + 1") << QVariant(static_cast<qlonglong>((1ll << 62) + 1));
		QTest::newRow("-2^62 - 1") << QVariant(static_cast<qlonglong>(-(1ll << 62) - 1));
	}

	// the limits themselves are good ranks (#112 M8 positive control)
	void rankAtLimitIsKept_data()
	{
		QTest::addColumn<qlonglong>("rank");
		QTest::newRow("2^62") << static_cast<qlonglong>(1ll << 62);
		QTest::newRow("-2^62") << static_cast<qlonglong>(-(1ll << 62));
	}

	void rankAtLimitIsKept()
	{
		QFETCH(qlonglong, rank);
		ccGLMemoryResidency residency;
		residency.noteRank(9);
		ccHObject object("object");
		object.setMetaData(RankKey, QVariant(rank));
		QCOMPARE(ccGLRankOf(object, residency), std::int64_t(rank));
	}

	void badRankGetsBottom()
	{
		QFETCH(QVariant, value);
		ccGLMemoryResidency residency;
		residency.noteRank(9);
		ccHObject object("object");
		object.setMetaData(RankKey, value);
		QCOMPARE(ccGLRankOf(object, residency), std::int64_t(10));
		QCOMPARE(object.getMetaData(RankKey).toLongLong(), 10ll);
	}

	void duplicateRankMovesLaterToBottom()
	{
		ccGLMemoryResidency residency;
		ccHObject           first("first");
		ccHObject           later("later");
		QVERIFY(first.getUniqueID() < later.getUniqueID());
		first.setMetaData(RankKey, QVariant(3));
		later.setMetaData(RankKey, QVariant(3));
		ccGLMemoryReservation rf(residency, first.glResidencyKey());
		ccGLMemoryReservation rl(residency, later.glResidencyKey());

		// the later object draws first: no holder has its rank yet
		rl.markDrawn(ccGLRankOf(later, residency), false);
		QCOMPARE(later.getMetaData(RankKey).toLongLong(), 3ll);
		// the first object keeps its rank: only a smaller unique ID takes it
		rf.markDrawn(ccGLRankOf(first, residency), false);
		QCOMPARE(first.getMetaData(RankKey).toLongLong(), 3ll);
		// the next draw of the later object moves it to the bottom
		const std::int64_t bottom = residency.bottomRank();
		QCOMPARE(bottom, std::int64_t(4));
		rl.markDrawn(ccGLRankOf(later, residency), false);
		QCOMPARE(later.getMetaData(RankKey).toLongLong(), qlonglong(bottom));
		QCOMPARE(ccGLRankOf(first, residency), std::int64_t(3));
	}

	void moveToTopAndBottom()
	{
		ccGLMemoryResidency residency;
		ccHObject           a("a");
		ccHObject           b("b");
		ccHObject           c("c");
		ccGLSetRankOrder({&a, &b, &c}, residency);
		QCOMPARE(ccGLRankOf(a, residency), std::int64_t(1));
		QCOMPARE(ccGLRankOf(b, residency), std::int64_t(2));
		QCOMPARE(ccGLRankOf(c, residency), std::int64_t(3));

		ccGLMoveToTop(c, residency);
		QCOMPARE(ccGLRankOf(c, residency), std::int64_t(0)); // above a
		ccGLMoveToBottom(a, residency);
		QCOMPARE(ccGLRankOf(a, residency), std::int64_t(4)); // below b
		QVERIFY(ccGLRankOf(c, residency) < ccGLRankOf(b, residency));
		QVERIFY(ccGLRankOf(b, residency) < ccGLRankOf(a, residency));
	}

	void setRankOrderWritesOneToN()
	{
		ccHObject a("a");
		ccHObject b("b");
		ccHObject c("c");
		a.setMetaData(RankKey, QVariant(40));
		ccGLMemoryResidency residency;
		ccGLSetRankOrder({&c, &a, &b}, residency);
		QCOMPARE(c.getMetaData(RankKey).toLongLong(), 1ll);
		QCOMPARE(a.getMetaData(RankKey).toLongLong(), 2ll);
		QCOMPARE(b.getMetaData(RankKey).toLongLong(), 3ll);
	}
	void reorderRenewsRankOfHiddenHolder()
	{
		// a hidden object with a smaller ID still holds its last drawn rank 1 (#112 review I1)
		ccGLMemoryResidency   residency;
		ccHObject             a("a");
		ccHObject             b("b");
		ccGLMemoryReservation ra(residency, a.glResidencyKey());
		ccGLMemoryReservation rb(residency, b.glResidencyKey());
		ra.markDrawn(1, false);
		rb.markDrawn(2, false);

		ccGLSetRankOrder({&b, &a}, residency); // b to the top
		QCOMPARE(ccGLRankOf(b, residency), std::int64_t(1));
		QCOMPARE(b.getMetaData(RankKey).toLongLong(), 1ll);
		QCOMPARE(ccGLRankOf(a, residency), std::int64_t(2));
		for (const ccGLMemoryResidency::HolderInfo& row : residency.snapshot())
		{
			QCOMPARE(row.rank, row.key == b.glResidencyKey() ? std::int64_t(1) : std::int64_t(2));
		}
	}

	void reorderHoldsWhenHigherIdDrawsFirst()
	{
		ccGLMemoryResidency   residency;
		ccHObject             a("a");
		ccHObject             b("b");
		ccHObject             c("c");
		ccGLMemoryReservation ra(residency, a.glResidencyKey());
		ccGLMemoryReservation rb(residency, b.glResidencyKey());
		ccGLMemoryReservation rc(residency, c.glResidencyKey());
		ra.markDrawn(1, false);
		rb.markDrawn(2, false);
		rc.markDrawn(3, false);

		ccGLSetRankOrder({&c, &b, &a}, residency);
		// the largest ID draws first
		rc.markDrawn(ccGLRankOf(c, residency), false);
		rb.markDrawn(ccGLRankOf(b, residency), false);
		ra.markDrawn(ccGLRankOf(a, residency), false);
		QCOMPARE(c.getMetaData(RankKey).toLongLong(), 1ll);
		QCOMPARE(b.getMetaData(RankKey).toLongLong(), 2ll);
		QCOMPARE(a.getMetaData(RankKey).toLongLong(), 3ll);
	}

	void moveToTopRenewsHolderRank()
	{
		ccGLMemoryResidency   residency;
		ccHObject             a("a");
		ccHObject             b("b");
		ccGLMemoryReservation ra(residency, a.glResidencyKey());
		ccGLMemoryReservation rb(residency, b.glResidencyKey());
		ra.markDrawn(5, false);
		rb.markDrawn(6, false);
		ccGLMoveToTop(b, residency); // rank 4
		ccGLMoveToBottom(a, residency);
		for (const ccGLMemoryResidency::HolderInfo& row : residency.snapshot())
		{
			QCOMPARE(row.rank, row.key == b.glResidencyKey() ? std::int64_t(4) : std::int64_t(7));
		}
	}
};

QTEST_MAIN(TestGLObjectPriority)
#include "TestGLObjectPriority.moc"
