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

// Qt
#include <QObject>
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
		ccGLMemoryReservation rf(residency, first.getUniqueID());
		ccGLMemoryReservation rl(residency, later.getUniqueID());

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
		ccGLSetRankOrder({&a, &b, &c});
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
		ccGLSetRankOrder({&c, &a, &b});
		QCOMPARE(c.getMetaData(RankKey).toLongLong(), 1ll);
		QCOMPARE(a.getMetaData(RankKey).toLongLong(), 2ll);
		QCOMPARE(b.getMetaData(RankKey).toLongLong(), 3ll);
	}
};

QTEST_MAIN(TestGLObjectPriority)
#include "TestGLObjectPriority.moc"
