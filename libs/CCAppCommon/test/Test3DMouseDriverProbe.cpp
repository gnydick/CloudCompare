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

// The process test of the driver probe (spec, "Back-end selection", "Driver runs"): the test finds its own process.
// No test needs the 3Dconnexion driver: the probe of "3DxService.exe" uses the same process test.

// CCAppCommon (3D mouse core)
#include <cc3DMouseDriverProbe.h>

// Qt
#include <QCoreApplication>
#include <QFileInfo>
#include <QObject>
#include <QString>
#include <QTest>

// System
#include <algorithm>
#include <vector>

class Test3DMouseDriverProbe : public QObject
{
	Q_OBJECT

#ifdef Q_OS_WIN
  private:
	static quint64 OwnId()
	{
		return static_cast<quint64>(QCoreApplication::applicationPid());
	}

	static bool Contains(const std::vector<quint64>& ids, quint64 id)
	{
		return std::find(ids.begin(), ids.end(), id) != ids.end();
	}
#endif

  private Q_SLOTS:
#ifdef Q_OS_WIN
	//! A second running copy of the test can come first: the own process ID is among the matches
	void findsOwnProcess()
	{
		const QString name = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
		const std::vector<quint64> ids = cc3DMouseFindProcesses(name);
		QVERIFY2(Contains(ids, OwnId()), qPrintable(name));
		// The probe form gives the first match
		const cc3DMouse::DriverState state = cc3DMouseFindProcess(name);
		QVERIFY(state.runs);
		QCOMPARE(state.processId, ids.front());
	}

	void findsOwnProcessInOtherLetterCase()
	{
		const QString name = QFileInfo(QCoreApplication::applicationFilePath()).fileName().toUpper();
		QVERIFY2(Contains(cc3DMouseFindProcesses(name), OwnId()), qPrintable(name));
		QVERIFY(cc3DMouseFindProcess(name).runs);
	}

	void unknownNameDoesNotRun()
	{
		const cc3DMouse::DriverState state = cc3DMouseFindProcess(QStringLiteral("cc-no-such-process-53.exe"));
		QVERIFY(!state.runs);
		QCOMPARE(state.processId, quint64(0));
	}

	void unknownNameHasNoMatch()
	{
		QVERIFY(cc3DMouseFindProcesses(QStringLiteral("cc-no-such-process-53.exe")).empty());
	}
#endif
};

QTEST_MAIN(Test3DMouseDriverProbe)
#include "Test3DMouseDriverProbe.moc"
