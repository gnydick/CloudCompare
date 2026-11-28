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

// Qt
#include <QCoreApplication>
#include <QDir>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QSettings>
#include <QSurfaceFormat>
#include <QTemporaryDir>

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
