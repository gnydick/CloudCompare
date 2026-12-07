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

// Qt
#include <QCoreApplication>
#include <QDir>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSettings>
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

//! Shows a test view that never takes the keyboard focus of the desktop (#222)
/** A view shown with QWidget::show becomes the active window, so it gets the keys that the person at the
    computer types: a key cancels an LOD frame-rate test. The events that a test sends to the view (QTest)
    do not need the focus.
    \return whether the view is on the screen
**/
inline bool ShowWithoutKeyboardFocus(QWidget& view, int waitMs)
{
	view.setAttribute(Qt::WA_ShowWithoutActivating, true);
	view.setWindowFlag(Qt::WindowDoesNotAcceptFocus, true);
	view.show();
	return QTest::qWaitForWindowExposed(&view, waitMs);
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

//! A grid of n x n x nz points, 10 units wide, centred on the origin
inline std::unique_ptr<ccPointCloud> GridCloud(const QString& name, unsigned n, unsigned nz)
{
	std::unique_ptr<ccPointCloud> cloud(new ccPointCloud(name));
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
