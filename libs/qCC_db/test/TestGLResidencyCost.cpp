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

// Per-frame cost of the residency (#112 final review I3, Ruling 17): the calls that a drawn cloud makes at each draw
// (its two holders follow its ID, ccGLRankOf, markDrawn on both, the eviction checks), for N objects, timed with
// QElapsedTimer (the clock of the draw statistics). The mesh variant adds the bytesOf of the family, as the cached
// mesh draw does once per draw (ccMeshVertexCache::reserveForDraw). It prints the median frame time; it asserts no time.
// No GL.

// qCC_db
#include <ccGLMemoryResidency.h>
#include <ccGLObjectPriority.h>
#include <ccHObject.h>

// Qt
#include <QElapsedTimer>
#include <QObject>
#include <QTest>

// System
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace
{
	//! Frames of one measure (the median is printed)
	constexpr int Frames = 101;

	//! One drawn object: a cloud with its cache holder and its old-VBO holder
	struct DrawnObject
	{
		std::unique_ptr<ccHObject>             object;
		std::unique_ptr<ccGLMemoryReservation> cache;
		std::unique_ptr<ccGLMemoryReservation> vbos;
	};

	//! Bytes that each object asks in the cases with a budget (MedianFrameMs 'fitting' above 0)
	constexpr std::uint64_t AskBytes = 1000;

	//! Median frame time (ms) of the per-draw residency calls of 'count' objects (with the bytesOf of a mesh family: 'mesh')
	/** 'fitting' above 0: the cache holder of each object asks AskBytes at each draw, and the budget holds 'fitting'
	    of them; the others are refused at each frame (no holder is a target: the residents rank above them).
	**/
	double MedianFrameMs(int count, bool mesh, int fitting = 0, int frames = Frames)
	{
		ccGLMemoryResidency      residency;
		if (fitting > 0)
		{
			residency.budget().setLimit(AskBytes * static_cast<std::uint64_t>(fitting));
		}
		std::vector<DrawnObject> objects;
		objects.reserve(count);
		for (int i = 0; i < count; ++i)
		{
			DrawnObject o;
			o.object.reset(new ccHObject("object"));
			o.cache.reset(new ccGLMemoryReservation(residency, o.object->getUniqueID()));
			o.vbos.reset(new ccGLMemoryReservation(residency, o.object->getUniqueID()));
			objects.push_back(std::move(o));
		}

		std::vector<double> frameMs;
		frameMs.reserve(frames);
		bool evicted = false;
		for (int f = 0; f < frames; ++f)
		{
			QElapsedTimer timer;
			timer.start();
			residency.beginFrame();
			for (DrawnObject& o : objects)
			{
				const std::uint64_t id = o.object->getUniqueID();
				o.vbos->setOwnerId(id);
				o.cache->setOwnerId(id);
				const std::int64_t rank = ccGLRankOf(*o.object, residency);
				o.cache->markDrawn(rank, false);
				evicted = evicted || o.cache->evictRequested();
				if (fitting > 0)
				{
					// Taken for the residents, Refused for the others: no target, so no eviction
					evicted = evicted || o.cache->reserveFor(AskBytes) == ccGLReserveResult::Evicting;
				}
				o.vbos->markDrawn(rank, false);
				evicted = evicted || o.vbos->evictRequested();
				if (mesh)
				{
					// no budget: no holder holds bytes. With a budget: a resident holds AskBytes, a refused one 0
					const std::uint64_t held = residency.bytesOf(id);
					evicted                  = evicted || (fitting > 0 ? (held != 0 && held != AskBytes) : held != 0);
				}
			}
			// the end of the paint, as ccGLWindowInterface::endResidencyFrame ends it
			residency.endFrame();
			residency.releaseRequested();
			frameMs.push_back(timer.nsecsElapsed() / 1.0e6);
		}
		if (evicted)
		{
			return -1.0;
		}
		std::sort(frameMs.begin(), frameMs.end());
		return frameMs[frameMs.size() / 2];
	}
} // namespace

class TestGLResidencyCost : public QObject
{
	Q_OBJECT

  private slots:
	void perFrameCost_data()
	{
		QTest::addColumn<int>("count");
		QTest::addColumn<bool>("mesh");
		QTest::addColumn<int>("fitting");
		QTest::newRow("1000 clouds") << 1000 << false << 0;
		QTest::newRow("4000 clouds") << 4000 << false << 0;
		QTest::newRow("1000 meshes") << 1000 << true << 0;
		QTest::newRow("4000 meshes") << 4000 << true << 0;
		QTest::newRow("4000 meshes, 1000 fit") << 4000 << true << 1000;
	}

	void perFrameCost()
	{
		QFETCH(int, count);
		QFETCH(bool, mesh);
		QFETCH(int, fitting);
		// the case with refused holders: each refused ask scans the list, so fewer frames
		const int    frames = (fitting > 0) ? 21 : Frames;
		const double ms     = MedianFrameMs(count, mesh, fitting, frames);
		QVERIFY(ms >= 0.0); // no eviction
		if (fitting > 0)
		{
			qInfo("TestGLResidencyCost: %d %s (%d holders), %d fit, %d refused per frame, median per-frame residency cost = %.4f ms over %d frames", count, mesh ? "meshes" : "clouds", 2 * count, fitting, count - fitting, ms, frames);
		}
		else
		{
			qInfo("TestGLResidencyCost: %d %s (%d holders), median per-frame residency cost = %.4f ms over %d frames", count, mesh ? "meshes" : "clouds", 2 * count, ms, frames);
		}
	}
};

QTEST_MAIN(TestGLResidencyCost)
#include "TestGLResidencyCost.moc"
