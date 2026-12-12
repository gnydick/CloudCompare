#pragma once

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

// Shared parts of the tests of a 3D view on the screen (ccGLWindow)

// qCC_glWindow
#include <ccGLWindowInterface.h>

// qCC_db
#include <ccPointCloud.h>

// qCC_db tests (ShownTestWindow)
#include <TestWindowFocus.h>

// Qt
#include <QCoreApplication>
#include <QDir>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSettings>
#include <QSignalSpy>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>

// System
#include <memory>

//! A GL string of the current context ("" with no context)
inline QString GLString(GLenum name)
{
	QOpenGLContext* context = QOpenGLContext::currentContext();
	if (!context)
	{
		return {};
	}
	const GLubyte* text = context->functions()->glGetString(name);
	return text ? QString::fromLatin1(reinterpret_cast<const char*>(text)) : QString("(null)");
}

//! The surface format of a test view: as ccGLWindow::Create builds its window
inline QSurfaceFormat TestWindowFormat()
{
	QSurfaceFormat format = QSurfaceFormat::defaultFormat();
	format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
	format.setStereo(false);
	return format;
}

//! The settings that the view writes (QSettings) go to 'dir', not to the store of the user
/** \return whether the settings file is in 'dir'
 **/
inline bool IsolateSettings(const QTemporaryDir& dir, const QString& testName)
{
	if (!dir.isValid())
	{
		return false;
	}
	QCoreApplication::setOrganizationName("CC" + testName);
	QCoreApplication::setApplicationName(testName);
	QSettings::setDefaultFormat(QSettings::IniFormat);
	QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
	return QDir::fromNativeSeparators(QSettings().fileName()).startsWith(QDir::fromNativeSeparators(dir.path()));
}

//! Runs the event loop until 'ended' is true, with no paint of the view (the timers of the view still run)
/** The wait of a test for the end of work that the GPU does behind the paints (the auto-pick request of a view):
    the end of the work ends the wait, not a count of paints or a time (#263).
    \param view the widget of the view
    \param paints the spy of the 3D paints of the view
    eturn false when a 3D paint came, or when 'ended' is still false after waitMs
 **/
template <class Ended>
[[nodiscard]] bool WaitWithoutPaint(QWidget& view, const QSignalSpy& paints, Ended ended, int waitMs)
{
	const qsizetype count = paints.count();
	view.setUpdatesEnabled(false);
	const bool done = QTest::qWaitFor(ended, waitMs);
	view.setUpdatesEnabled(true);
	return done && paints.count() == count;
}

//! A grid of n x n x nz points, 10 units wide, centred on the origin
/** \tparam Cloud the class of the cloud (ccPointCloud, or a class of a test that derives from it) **/
template <class Cloud = ccPointCloud>
std::unique_ptr<Cloud> GridCloud(const QString& name, unsigned n, unsigned nz)
{
	std::unique_ptr<Cloud> cloud(new Cloud(name));
	if (!cloud->reserve(n * n * nz))
	{
		return {};
	}
	const PointCoordinateType step = static_cast<PointCoordinateType>(10) / n;
	for (unsigned k = 0; k < nz; ++k)
		for (unsigned j = 0; j < n; ++j)
			for (unsigned i = 0; i < n; ++i)
			{
				cloud->addPoint(CCVector3(i * step - 5, j * step - 5, k * step - 1));
			}
	return cloud;
}

//! Paints until the draw has built the LOD structure of a cloud (the draw starts the build, as in the application)
/** Never ccPointCloud::initLOD here: a second call on a cloud with a built structure starts the build again.
 **/
inline bool WaitForLOD(ccGLWindowInterface& win, const ccPointCloud& cloud, int waitMs)
{
	return QTest::qWaitFor([&win, &cloud]()
	                       {
		                       win.redraw();
		                       return cloud.hasUsableLOD(); },
	                       waitMs);
}
