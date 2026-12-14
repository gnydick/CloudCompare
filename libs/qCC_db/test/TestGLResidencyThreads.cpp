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

// The holder list of the process residency and threads (#112 final review I4, Ruling 18):
// a holder registers at its first draw (GUI thread), not in the constructor; a mutex guards every operation on the list.
// So a cloud made and deleted on a worker thread touches no list, and the GUI thread can read the list meanwhile.
// No GL.

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccPointCloud.h>

// Qt
#include <QObject>
#include <QTest>

// System
#include <atomic>
#include <cstdint>
#include <memory>
#include <thread>
#include <vector>

namespace
{
	//! Whether a row of the snapshot belongs to the object of 'key'
	bool Listed(const ccGLMemoryResidency& residency, ccGLResidencyKey::Id key)
	{
		for (const ccGLMemoryResidency::HolderInfo& row : residency.snapshot())
		{
			if (row.key == key)
			{
				return true;
			}
		}
		return false;
	}
} // namespace

class TestGLResidencyThreads : public QObject
{
	Q_OBJECT

  private slots:
	//! A cloud that never drew is no holder: its constructor and destructor leave the list as it is
	void neverDrawnCloudIsNotListed()
	{
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		const std::size_t    before    = residency.snapshot().size();
		{
			ccPointCloud cloud("never drawn");
			QVERIFY(!Listed(residency, cloud.glResidencyKey()));
			QCOMPARE(residency.snapshot().size(), before);
		}
		QCOMPARE(residency.snapshot().size(), before);
	}

	//! A reservation registers at its first draw (markDrawn) or its first bytes (resize), not before
	void reservationRegistersAtFirstUse()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(100);
		ccGLMemoryReservation drawn(residency);
		ccGLMemoryReservation sized(residency);
		ccGLMemoryReservation idle(residency);
		QCOMPARE(residency.snapshot().size(), std::size_t(0));
		drawn.markDrawn(1, false);
		QVERIFY(sized.resize(10));
		QVERIFY(Listed(residency, drawn.key()));
		QVERIFY(Listed(residency, sized.key()));
		QVERIFY(!Listed(residency, idle.key()));
		QCOMPARE(residency.budget().inUse(), std::uint64_t(10));
	}

	//! Clouds made and deleted on a worker thread while the GUI thread reads the list and draws a holder
	void workerCloudsWhileGuiReadsList()
	{
		ccGLMemoryResidency& residency = ccGLProcessMemoryResidency();
		// a holder drawn on the GUI thread: the list is not empty while the worker runs
		ccGLMemoryReservation guiHolder(residency);
		guiHolder.markDrawn(residency.bottomRank(), false);

		constexpr int     Clouds = 20000;
		std::atomic<bool> done{false};
		std::atomic<int>  made{0};
		std::thread       worker(
            [&]()
            {
                for (int i = 0; i < Clouds; ++i)
                {
                    auto cloud = std::make_unique<ccPointCloud>("worker");
                    cloud->reserve(4);
                    cloud->addPoint(CCVector3(0, 0, 0));
                    made.fetch_add(1, std::memory_order_relaxed);
                }
                done.store(true);
            });

		std::size_t reads = 0;
		while (!done.load())
		{
			const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
			QVERIFY(!rows.empty());
			guiHolder.markDrawn(residency.bottomRank(), false);
			(void)residency.rankTakenByOther(1, guiHolder.key());
			++reads;
		}
		worker.join();
		QCOMPARE(made.load(), Clouds);
		qInfo("workerCloudsWhileGuiReadsList: %d clouds on the worker, %zu reads of the list on the GUI thread", Clouds, reads);
		QVERIFY(Listed(residency, guiHolder.key()));
	}

	//! Holders registered and deregistered on a worker thread while the GUI thread reads: the mutex keeps the list whole
	void workerHoldersWhileGuiReadsList()
	{
		ccGLMemoryResidency residency;
		residency.budget().setLimit(1ull << 30);
		ccGLMemoryReservation guiHolder(residency);
		guiHolder.markDrawn(1, false);

		constexpr int     Holders = 20000;
		std::atomic<bool> done{false};
		std::thread       worker(
            [&]()
            {
                for (int i = 0; i < Holders; ++i)
                {
                    ccGLMemoryReservation holder(residency); // a new key from the worker thread
                    holder.markDrawn(1000 + i, false);
                }
                done.store(true);
            });

		while (!done.load())
		{
			const std::vector<ccGLMemoryResidency::HolderInfo> rows = residency.snapshot();
			QVERIFY(!rows.empty());
			QVERIFY(rows.size() <= 2);
			(void)residency.bytesOf(guiHolder.key());
		}
		worker.join();
		QCOMPARE(residency.snapshot().size(), std::size_t(1));
	}
};

QTEST_MAIN(TestGLResidencyThreads)
#include "TestGLResidencyThreads.moc"
