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

// qCC_db
#include <ccGenericGLDisplay.h>
#include <ccViewportParameters.h>

// Qt
#include <QFont>
#include <QPointF>
#include <QSize>
#include <QString>

//! A display that does nothing, shared by the tests
/** An entity only compares its address: a test can give an entity a display, or change it, with no GL window.
    A cloud builds its VBOs only when it has a display.
**/
class StubDisplay : public ccGenericGLDisplay
{
  public:
	//! Width and height of the screen that the display reports (pixels)
	static constexpr int ScreenSize = 256;

	QSize getScreenSize() const override
	{
		return QSize(ScreenSize, ScreenSize);
	}
	void redraw(bool, bool) override
	{
	}
	void toBeRefreshed() override
	{
	}
	void refresh(bool) override
	{
	}
	void invalidateViewport() override
	{
	}
	void deprecate3DLayer() override
	{
	}
	QFont getTextDisplayFont() const override
	{
		return {};
	}
	QFont getLabelDisplayFont() const override
	{
		return {};
	}
	void displayText(QString, int, int, unsigned char, float, const ccColor::Rgba*, const QFont*) override
	{
	}
	void display3DLabel(const QString&, const CCVector3&, const ccColor::Rgba*, const QFont&) override
	{
	}
	void getGLCameraParameters(ccGLCameraParameters&) override
	{
	}
	QPointF toCenteredGLCoordinates(int x, int y) const override
	{
		return QPointF(x, y);
	}
	QPointF toCornerGLCoordinates(int x, int y) const override
	{
		return QPointF(x, y);
	}
	const ccViewportParameters& getViewportParameters() const override
	{
		return m_viewportParameters;
	}
	void setupProjectiveViewport(const ccGLMatrixd&, float, bool, bool, const QPointF&) override
	{
	}
	void aboutToBeRemoved(ccDrawableObject*) override
	{
	}

  private:
	ccViewportParameters m_viewportParameters;
};
