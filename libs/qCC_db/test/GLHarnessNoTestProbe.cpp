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

// A program with a GL test harness and no running test, as a bench program (#179, #274). It is no test:
// TestGLHarnessTeardown runs it as a child process (harnessEndWithNoRunningTestStopsTheProgram).
// use: GLHarnessNoTestProbe leaves-a-buffer | leaves-no-object
// leaves-a-buffer: a GL buffer object is alive at the end of the harness. The harness has no test to fail: it stops
//                  the program (qFatal), and the last line below is not printed.
// leaves-no-object: the program deletes its buffer first. It prints its last line and returns 0.
// 3: no usable GL context. 2: bad argument.

#include "GLTestHarness.h"

// Qt
#include <QGuiApplication>
#include <QOpenGLFunctions_2_1>

// System
#include <cstdio>
#include <cstring>
#include <memory>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

int main(int argc, char** argv)
{
#ifdef Q_OS_WIN
	// the stop of the program is the subject: no dialog of the system for it
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
	QGuiApplication app(argc, argv);

	const bool leavesABuffer = (argc == 2 && std::strcmp(argv[1], "leaves-a-buffer") == 0);
	if (!leavesABuffer && !(argc == 2 && std::strcmp(argv[1], "leaves-no-object") == 0))
	{
		std::fprintf(stderr, "use: GLHarnessNoTestProbe leaves-a-buffer | leaves-no-object\n");
		return 2;
	}

	auto h = std::make_unique<GLTestHarness>();
	if (!h->create())
	{
		std::fprintf(stderr, "GLHarnessNoTestProbe: no usable GL context\n");
		return 3;
	}

	// one buffer object (a name is a buffer object from its first binding)
	QOpenGLFunctions_2_1* gl = h->gl();
	GLuint                id = 0;
	gl->glGenBuffers(1, &id);
	gl->glBindBuffer(GL_ARRAY_BUFFER, id);
	gl->glBindBuffer(GL_ARRAY_BUFFER, 0);
	if (!leavesABuffer)
	{
		gl->glDeleteBuffers(1, &id);
	}

	h.reset();

	std::printf("GLHarnessNoTestProbe: the harness ended\n");
	std::fflush(stdout);
	return 0;
}
