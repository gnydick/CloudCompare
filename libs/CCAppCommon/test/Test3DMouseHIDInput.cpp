// ##########################################################################
// #                                                                        #
// #                              CLOUDCOMPARE                              #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU General Public License as published by  #
// #  the Free Software Foundation; version 2 or later of the License.      #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// The input hop of the real HID wrapper (spec, "Back-end selection", a clean switch):
// the worker's input reaches the GUI side only through the event queue of its Mouse3DInput,
// so the delete of the Mouse3DInput (with its back end) drops the input that it queued.
// The supervisor test has the same check on a fake back end (queuedSignalOfClosedBackEndMovesNothing).
// No device opens: the worker is built, never opened and never started.

// CCAppCommon
#include <Mouse3DInput.h>
#include <Mouse3DInput_hid.h>

// Qt
#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QTest>

// System
#include <vector>

class Test3DMouseHIDInput : public QObject
{
	Q_OBJECT

  private:
	//! The counts of the four signals that the worker sends on (the two CMD signals come only from old 3DxWare)
	struct Counts
	{
		int moves    = 0;
		int releases = 0;
		int keyDowns = 0;
		int keyUps   = 0;
	};

	static void Listen(Mouse3DInput* input, QObject* receiver, Counts& counts)
	{
		QObject::connect(input, &Mouse3DInput::sigMove3d, receiver, [&counts](std::vector<float>&)
		                 { ++counts.moves; });
		QObject::connect(input, &Mouse3DInput::sigReleased, receiver, [&counts]()
		                 { ++counts.releases; });
		QObject::connect(input, &Mouse3DInput::sigOn3DMouseKeyDown, receiver, [&counts](int)
		                 { ++counts.keyDowns; });
		QObject::connect(input, &Mouse3DInput::sigOn3DMouseKeyUp, receiver, [&counts](int)
		                 { ++counts.keyUps; });
	}

	//! The four signals of the worker (as its thread emits them)
	static void EmitAll(HIDWorker* worker)
	{
		Q_EMIT worker->sigMove3d(std::vector<float>(6, 0.1f));
		Q_EMIT worker->sigReleased();
		Q_EMIT worker->sigOn3DMouseKeyDown(Mouse3DInput::V3DK_FIT);
		Q_EMIT worker->sigOn3DMouseKeyUp(Mouse3DInput::V3DK_FIT);
	}

  private Q_SLOTS:
	void queuedInputOfDeletedWrapperMovesNothing()
	{
		QPointer<Mouse3DInput> input  = new Mouse3DInput(nullptr);
		HIDWorker*             worker = new HIDWorker(input.data()); // a child of the wrapper; no device

		QObject receiver;
		Counts  counts;
		Listen(input.data(), &receiver, counts);

		// Positive control: the input goes through the event queue, and reaches the receiver while the wrapper lives
		EmitAll(worker);
		QCOMPARE(counts.moves, 0);
		QCoreApplication::processEvents();
		QCOMPARE(counts.moves, 1);
		QCOMPARE(counts.releases, 1);
		QCOMPARE(counts.keyDowns, 1);
		QCOMPARE(counts.keyUps, 1);

		// Queued, then the wrapper goes at once (as the back end deletes it): nothing arrives
		EmitAll(worker);
		delete input.data();
		QVERIFY(input.isNull());
		QCoreApplication::processEvents();
		QCOMPARE(counts.moves, 1);
		QCOMPARE(counts.releases, 1);
		QCOMPARE(counts.keyDowns, 1);
		QCOMPARE(counts.keyUps, 1);
	}
};

QTEST_MAIN(Test3DMouseHIDInput)
#include "Test3DMouseHIDInput.moc"
