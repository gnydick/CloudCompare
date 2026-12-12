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

// The sink of the per-paint draw statistics lines (#275): a file with buffered writes, or a memory ring for the tests.
// No GL.

// qCC_db
#include <ccGLDrawStats.h>
#include <ccLog.h>

// Qt
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

// System
#include <cstdint>

namespace
{
	//! The environment variable of the child run of processEndFlushesTheFile: the file of the sink of the child
	const char ChildFileVariable[] = "CC_TEST_DRAW_STATS_CHILD_FILE";

	//! The time of the test clock (ns)
	std::int64_t s_nowNs = 0;

	std::int64_t TestNowNs()
	{
		return s_nowNs;
	}

	constexpr std::int64_t MsNs = 1000000;

	//! Closes the sink at the end of a test function, also when a check of the function fails
	struct SinkAtEnd
	{
		~SinkAtEnd()
		{
			ccGLDrawStatsSink::Close();
		}
	};

	//! The lines of a file as it is on the disk now (with no flush of the sink)
	QStringList LinesOnDisk(const QString& path)
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
		{
			return {QStringLiteral("(the file does not open)")};
		}
		const QString text = QString::fromUtf8(file.readAll());
		return text.split('\n', Qt::SkipEmptyParts);
	}

	//! A log that counts its lines
	class CountingLog : public ccLog
	{
	  public:
		int lines = 0;

	  protected:
		void logMessage(const Message&) override
		{
			++lines;
		}
	};
} // namespace

class TestDrawStatsSink : public QObject
{
	Q_OBJECT

  private Q_SLOTS:
	//! The run of the child process of processEndFlushesTheFile; with no file variable it does nothing
	/** The child opens the file sink, writes three lines and ends with no Close and no Flush
	    (no function of this class closes the sink of another function).
	 **/
	void childWritesAndLeaves()
	{
		const QString path = qEnvironmentVariable(ChildFileVariable);
		if (path.isEmpty())
		{
			return;
		}
		QVERIFY(ccGLDrawStatsSink::OpenFile(path));
		for (int i = 0; i < 3; ++i)
		{
			ccGLDrawStatsSink::Write(ccGLDrawStats{});
		}
		// the lines wait in the buffer of the process
		QCOMPARE(QFileInfo(path).size(), qint64(0));
	}

	void closedByDefault()
	{
		QVERIFY(!ccGLDrawStatsSink::IsOpen());
		QVERIFY(!ccGLDrawStats::IsEnabled());
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(0));
		QVERIFY(ccGLDrawStatsSink::MemoryLines().isEmpty());
	}

	//! A write with no sink does nothing (the switch is off)
	void writeWithNoSinkIsNothing()
	{
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		ccGLDrawStatsSink::Flush();
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(0));
		QVERIFY(!ccGLDrawStatsSink::IsOpen());
	}

	//! The statistics are on exactly while a sink is open
	void enabledIsAnOpenSink()
	{
		SinkAtEnd atEnd;
		ccGLDrawStatsSink::OpenMemory(4);
		QVERIFY(ccGLDrawStatsSink::IsOpen());
		QVERIFY(ccGLDrawStats::IsEnabled());
		ccGLDrawStatsSink::Close();
		QVERIFY(!ccGLDrawStatsSink::IsOpen());
		QVERIFY(!ccGLDrawStats::IsEnabled());
	}

	//! One name=value per field of the list (zeros included), after the mark, the paint number and the time
	void lineHasEveryField()
	{
		SinkAtEnd                    atEnd;
		ccGLScopedNsTimer::TestClock clock(&TestNowNs);
		s_nowNs = 5 * MsNs;
		ccGLDrawStatsSink::OpenMemory(4);
		s_nowNs = 47 * MsNs;
		ccGLDrawStatsSink::Write(ccGLDrawStats{});

		const QStringList lines = ccGLDrawStatsSink::MemoryLines();
		QCOMPARE(lines.size(), qsizetype(1));
		const QString line = lines.first();
		// the time of the line is the time since the sink opened: 47 - 5
		QVERIFY2(line.startsWith(QStringLiteral("[DrawStats] paint=1 ms=42 cloudDrawCalls=0 ")), qPrintable(line));
		int fields = 0;
#define CC_CHECK_IN_LINE(type, name) \
	++fields; \
	QVERIFY2(line.contains(QStringLiteral(" " #name "=0")), #name);
		CC_GL_DRAW_STATS_FIELDS(CC_CHECK_IN_LINE)
#undef CC_CHECK_IN_LINE
		// the fields, the paint number and the time: nothing else
		QCOMPARE(line.count('='), fields + 2);
		QVERIFY(line.endsWith(QStringLiteral(" lodDrawNs=0")));
		QVERIFY(!line.contains('\n'));
	}

	//! Positive control: the line follows the fields, it is not a constant
	void linePrintsValues()
	{
		SinkAtEnd atEnd;
		ccGLDrawStatsSink::OpenMemory(4);
		ccGLDrawStats s;
		s.pointsSent    = 12345;
		s.meshDrawCalls = 7;
		s.lodLevel      = 3;
		s.lodDrawNs     = -7;
		ccGLDrawStatsSink::Write(s);
		const QString line = ccGLDrawStatsSink::MemoryLines().value(0);
		QVERIFY2(line.contains(" pointsSent=12345 "), qPrintable(line));
		QVERIFY(line.contains(" meshDrawCalls=7 "));
		QVERIFY(line.contains(" lodLevel=3 "));
		QVERIFY(line.endsWith(" lodDrawNs=-7"));
		QVERIFY(!line.contains("pointsSent=0"));
	}

	//! The memory sink keeps its last lines only, and counts all of them
	void memoryRingKeepsTheLastLines()
	{
		SinkAtEnd atEnd;
		ccGLDrawStatsSink::OpenMemory(4);
		for (int i = 0; i < 10; ++i)
		{
			ccGLDrawStatsSink::Write(ccGLDrawStats{});
		}
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(10));
		const QStringList lines = ccGLDrawStatsSink::MemoryLines();
		QCOMPARE(lines.size(), qsizetype(4));
		for (int i = 0; i < 4; ++i)
		{
			QVERIFY2(lines[i].startsWith(QStringLiteral("[DrawStats] paint=%1 ").arg(7 + i)), qPrintable(lines[i]));
		}
	}

	//! A new sink starts its count again
	void openStartsANewCount()
	{
		SinkAtEnd atEnd;
		ccGLDrawStatsSink::OpenMemory(4);
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		ccGLDrawStatsSink::OpenMemory(4);
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(0));
		QVERIFY(ccGLDrawStatsSink::MemoryLines().isEmpty());
	}

	//! The file sink writes one line per record; no line goes through the log
	void fileGetsOneLinePerRecord()
	{
		SinkAtEnd     atEnd;
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath("stats.log");

		CountingLog log;
		ccLog::RegisterInstance(&log);
		const int Records = 1000;
		QVERIFY(ccGLDrawStatsSink::OpenFile(path));
		for (int i = 0; i < Records; ++i)
		{
			ccGLDrawStats s;
			s.pointsSent = static_cast<std::uint64_t>(i);
			ccGLDrawStatsSink::Write(s);
		}
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(Records));
		// a file sink keeps no line in memory
		QVERIFY(ccGLDrawStatsSink::MemoryLines().isEmpty());
		ccGLDrawStatsSink::Close();
		ccLog::RegisterInstance(nullptr);
		QCOMPARE(log.lines, 0);

		const QStringList lines = LinesOnDisk(path);
		QCOMPARE(lines.size(), qsizetype(Records));
		for (int i = 0; i < Records; ++i)
		{
			QVERIFY2(lines[i].startsWith(QStringLiteral("[DrawStats] paint=%1 ms=").arg(i + 1)), qPrintable(lines[i]));
			QVERIFY2(lines[i].contains(QStringLiteral(" pointsSent=%1 ").arg(i)), qPrintable(lines[i]));
		}
	}

	//! The file sink writes to the disk at most one time per second of its clock, and at its end: a paint pays no write
	void fileWritesAreBuffered()
	{
		SinkAtEnd                    atEnd;
		ccGLScopedNsTimer::TestClock clock(&TestNowNs);
		QTemporaryDir                dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath("stats.log");

		s_nowNs = 0;
		QVERIFY(ccGLDrawStatsSink::OpenFile(path));
		QVERIFY(QFileInfo::exists(path));
		for (int i = 0; i < 3; ++i)
		{
			s_nowNs += 100 * MsNs;
			ccGLDrawStatsSink::Write(ccGLDrawStats{});
		}
		// 300 ms after the start: the three lines wait in the buffer of the process
		QCOMPARE(LinesOnDisk(path).size(), qsizetype(0));
		QCOMPARE(ccGLDrawStatsSink::LinesWritten(), std::uint64_t(3));

		// 999 ms: still no write
		s_nowNs = 999 * MsNs;
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		QCOMPARE(LinesOnDisk(path).size(), qsizetype(0));

		// one second: the line of this time takes the waiting lines to the disk with it
		s_nowNs = 1000 * MsNs;
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		QCOMPARE(LinesOnDisk(path).size(), qsizetype(5));

		// the second starts again at the write
		s_nowNs = 1999 * MsNs;
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		QCOMPARE(LinesOnDisk(path).size(), qsizetype(5));

		// on request
		ccGLDrawStatsSink::Flush();
		QCOMPARE(LinesOnDisk(path).size(), qsizetype(6));

		s_nowNs += MsNs;
		ccGLDrawStatsSink::Write(ccGLDrawStats{});
		QCOMPARE(LinesOnDisk(path).size(), qsizetype(6));
		ccGLDrawStatsSink::Close();
		const QStringList lines = LinesOnDisk(path);
		QCOMPARE(lines.size(), qsizetype(7));
		QVERIFY2(lines.last().startsWith("[DrawStats] paint=7 ms=2000 "), qPrintable(lines.last()));
	}

	//! A file that does not open leaves the statistics off
	void fileThatDoesNotOpenLeavesTheStatisticsOff()
	{
		SinkAtEnd     atEnd;
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath("no such folder/stats.log");
		QVERIFY(!ccGLDrawStatsSink::OpenFile(path));
		QVERIFY(!ccGLDrawStatsSink::IsOpen());
		QVERIFY(!ccGLDrawStats::IsEnabled());
		QVERIFY(!QFileInfo::exists(path));
		// and it ends a former sink: no line goes to a place that the caller did not ask for
		ccGLDrawStatsSink::OpenMemory(4);
		QVERIFY(!ccGLDrawStatsSink::OpenFile(path));
		QVERIFY(!ccGLDrawStatsSink::IsOpen());
	}

	void startUpSwitch_data()
	{
		QTest::addColumn<QString>("value");
		QTest::addColumn<bool>("on");

		QTest::newRow("not set") << QString() << false;
		QTest::newRow("0") << QStringLiteral("0") << false;
		QTest::newRow("another text") << QStringLiteral("yes") << false;
		QTest::newRow("1") << QStringLiteral("1") << true;
	}

	//! The start-up switch: only the value 1 opens the file; any other value makes no file
	void startUpSwitch()
	{
		QFETCH(QString, value);
		QFETCH(bool, on);

		SinkAtEnd     atEnd;
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath("stats.log");

		const ccGLDrawStatsSink::StartUp startUp = ccGLDrawStatsSink::OpenFromSwitch(value, path);
		QCOMPARE(startUp.asked, on);
		QCOMPARE(startUp.open, on);
		QCOMPARE(ccGLDrawStatsSink::IsOpen(), on);
		QCOMPARE(ccGLDrawStats::IsEnabled(), on);
		QCOMPARE(QFileInfo::exists(path), on);
		QCOMPARE(startUp.path, on ? path : QString());
	}

	//! With no file name, the switch takes the default file: in the temporary folder, with the id of the process
	void startUpSwitchDefaultFile()
	{
		SinkAtEnd     atEnd;
		const QString expected = QDir(QDir::tempPath()).filePath(QStringLiteral("CloudCompare_DrawStats_%1.log").arg(QCoreApplication::applicationPid()));
		QCOMPARE(ccGLDrawStatsSink::DefaultFilePath(), expected);

		const ccGLDrawStatsSink::StartUp startUp = ccGLDrawStatsSink::OpenFromSwitch(QStringLiteral("1"), QString());
		QVERIFY(startUp.asked);
		QVERIFY(startUp.open);
		QCOMPARE(startUp.path, expected);
		QVERIFY(QFileInfo::exists(expected));
		ccGLDrawStatsSink::Close();
		QVERIFY(QFile::remove(expected));
	}

	//! The switch with a file that does not open: asked, not open, the statistics off
	void startUpSwitchWithABadFile()
	{
		SinkAtEnd     atEnd;
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString                    path    = dir.filePath("no such folder/stats.log");
		const ccGLDrawStatsSink::StartUp startUp = ccGLDrawStatsSink::OpenFromSwitch(QStringLiteral("1"), path);
		QVERIFY(startUp.asked);
		QVERIFY(!startUp.open);
		QCOMPARE(startUp.path, path);
		QVERIFY(!ccGLDrawStats::IsEnabled());
	}

	//! A process that ends with no Close has its last lines in the file
	void processEndFlushesTheFile()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath("child.log");

		// the child gets the file of this test only: no variable of the caller sends it to another place
		QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
		environment.remove("CC_TEST_CONTROL");
		environment.remove("CC_DIAG_CLOUD_DRAW_STATS");
		environment.remove("CC_DIAG_CLOUD_DRAW_STATS_FILE");
		environment.insert(ChildFileVariable, path);

		QProcess child;
		child.setProcessEnvironment(environment);
		child.setProcessChannelMode(QProcess::MergedChannels);
		child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("childWritesAndLeaves")});
		QVERIFY2(child.waitForFinished(60000), "the child process did not end");
		const QByteArray output = child.readAll();
		// exit code 0: the check of the child passed (it saw an empty file before its end)
		QVERIFY2(child.exitStatus() == QProcess::NormalExit && child.exitCode() == 0, output.constData());

		const QStringList lines = LinesOnDisk(path);
		QCOMPARE(lines.size(), qsizetype(3));
		QVERIFY2(lines.last().startsWith("[DrawStats] paint=3 ms="), qPrintable(lines.last()));
	}
};

QTEST_MAIN(TestDrawStatsSink)
#include "TestDrawStatsSink.moc"
