#pragma once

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

// Qt
#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QProcessEnvironment>
#include <QString>

//! A probe program run as a child process (#274): a test whose subject is the stop of a program
namespace ChildProbe
{
	//! One run of a probe program
	struct Run
	{
		bool       ran           = false; //!< the program started and ended in the time limit (false: it did not start, or it hangs)
		bool       endedWithZero = false; //!< it returned 0 from 'main'
		int        exitCode      = -1;
		QByteArray out;
		QByteArray err;

		//! The text of the run, for a failure message
		QString text() const
		{
			return QString("ran %1, exit code %2, output '%3', errors '%4'").arg(ran ? 1 : 0).arg(exitCode).arg(QString::fromLocal8Bit(out).trimmed(), QString::fromLocal8Bit(err).trimmed());
		}
	};

	//! Runs 'program' (in the folder of this program) with one argument, as a child process
	/** A child that does not end in 'limitMs' is killed: the run has 'ran' false. **/
	inline Run RunProgram(const char* program, const char* argument, int limitMs = 60000)
	{
		Run           run;
		const QString path = QDir(QCoreApplication::applicationDirPath()).filePath(QString::fromLatin1(program));
		// the messages of Qt go to the error stream of the child, with the default text
		QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
		environment.insert("QT_FORCE_STDERR_LOGGING", "1");
		environment.remove("QT_MESSAGE_PATTERN");
		environment.remove("QT_LOGGING_RULES");
		environment.remove("QT_LOGGING_CONF");
		environment.remove("QT_FATAL_WARNINGS");
		environment.remove("CC_TEST_CONTROL");

		QProcess process;
		process.setProcessEnvironment(environment);
		process.start(path, {QString::fromLatin1(argument)});
		if (!process.waitForStarted(30000) || !process.waitForFinished(limitMs))
		{
			process.kill();
			process.waitForFinished(5000);
			return run;
		}
		run.ran           = true;
		run.exitCode      = process.exitCode();
		run.endedWithZero = (process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0);
		run.out           = process.readAllStandardOutput();
		run.err           = process.readAllStandardError();
		return run;
	}
} // namespace ChildProbe
