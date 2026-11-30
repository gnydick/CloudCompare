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
// #          COPYRIGHT: EDF R&D / TELECOM ParisTech (ENST-TSI)             #
// #                                                                        #
// ##########################################################################

#include "qCC_glWindow.h"

// Qt
#include <QString>
#include <QtGlobal>

class QOpenGLFunctions_2_1;

// qCC_db
#include <ccColorTypes.h>
#include <ccLog.h>

/***************************************************
                GUI parameters
***************************************************/

//! This class manages some persistent parameters (mostly for display)
/** Values of persistent parameters are stored by the system
    (either in the registry or in a separate file depending on the OS).
**/
class CCGLWINDOW_LIB_API ccGui
{
  public:
	//! GUI parameters
	struct CCGLWINDOW_LIB_API ParamStruct
	{
		//! Light diffuse color (RGBA)
		ccColor::Rgbaf lightDiffuseColor;
		//! Light ambient color (RGBA)
		ccColor::Rgbaf lightAmbientColor;
		//! Light specular color (RGBA)
		ccColor::Rgbaf lightSpecularColor;
		//! Double sided light
		bool lightDoubleSided;

		//! Default mesh diffuse color (front)
		ccColor::Rgbaf meshFrontDiff;
		//! Default mesh diffuse color (back)
		ccColor::Rgbaf meshBackDiff;
		//! Default mesh specular color
		ccColor::Rgbaf meshSpecular;

		//! Default text color
		ccColor::Rgba textDefaultCol;
		//! Default 3D points color
		ccColor::Rgba pointsDefaultCol;
		//! Background color
		ccColor::Rgbub backgroundCol;
		//! Labels background color
		ccColor::Rgba labelBackgroundCol;
		//! Labels marker color
		ccColor::Rgba labelMarkerCol;
		//! Bounding-boxes color
		ccColor::Rgba bbDefaultCol;

		//! Use background gradient
		bool drawBackgroundGradient;
		//! Decimate meshes when moved
		bool decimateMeshOnMove;
		//! Min mesh size for decimation
		unsigned minLoDMeshSize;
		//! Decimate clouds when moved
		bool decimateCloudOnMove;
		//! Min cloud size for decimation
		unsigned minLoDCloudSize;
		//! Display cross in the middle of the screen
		bool displayCross;
		//! Display the cross in the middle of the screen on top of the entities
		bool displayCrossOnTop;
		//! Whether to use VBOs for faster display
		bool useVBOs;

		//! GPU memory budget for the GPU buffers of every cloud and mesh, in bytes (0 = automatic)
		/** Automatic = half of the dedicated video memory, else 2 GiB (see ccGLAutomaticBudget).
		    ApplyCloudGPUBudget turns it into the limit of the process budget.
		    The key stays "cloudGPUBudget" (#112), so the settings of older versions carry over.
		**/
		quint64 cloudGPUBudgetBytes;

		//! Whether the selected objects rank above every other object in the GPU memory budget (#112)
		/** Each 3D paint gives it to ccGLMemoryResidency::setFocusSelection. Key "gpuFocusSelection", default off.
		**/
		bool gpuFocusSelection;

		//! Most points that one frame of a moving cloud draws, for clouds held on the GPU (#65)
		/** Level 0 of such a cloud draws every Nth point while the camera moves, N = ceil(size / this).
		**/
		unsigned movingCloudPointCount;

		//! The one route from a raw count to movingCloudPointCount: clamps to [100000, UINT_MAX] (no wrap)
		/** 100000 = the minimum of the dialog (0.1 M. points).
		**/
		static unsigned ClampMovingCloudPointCount(quint64 count);

		//! Most triangles that one frame of a moving mesh draws, for meshes held on the GPU (#118)
		/** Key "movingMeshTriangleCount", default ccGLDefaultMovingMeshTriangleCount.
		**/
		unsigned movingMeshTriangleCount;

		//! The one route from a raw count to movingMeshTriangleCount: the same clamp as ClampMovingCloudPointCount
		static unsigned ClampMovingMeshTriangleCount(quint64 count);

		//! Label marker size
		unsigned labelMarkerSize;

		//! Color scale option: show histogram next to color ramp
		bool colorScaleShowHistogram;
		//! Whether to use shader for color scale display (if available) or not
		bool colorScaleUseShader;
		//! Whether shader for color scale display is available or not
		bool colorScaleShaderSupported;
		//! Color scale ramp width (for display)
		unsigned colorScaleRampWidth;

		//! Default displayed font size
		unsigned defaultFontSize;
		//! Label font size
		unsigned labelFontSize;
		//! Displayed numbers precision
		unsigned displayedNumPrecision;
		//! Labels background opcaity
		unsigned labelOpacity;

		//! Zoom speed (1.0 by default)
		double zoomSpeed;

		//! Octree computation (for picking) behaviors
		enum ComputeOctreeForPicking
		{
			ALWAYS   = 0,
			ASK_USER = 1,
			NEVER    = 2
		};

		//! Octree computation (for picking) behavior
		ComputeOctreeForPicking autoComputeOctree;

		//! Whether to draw rounded points (slower) or not
		bool drawRoundedPoints;

		//! Whether to pick objects by single clicking in the GUI
		//! can be slow with large point clouds/large number of objects
		bool singleClickPicking;

		//! Picking cursor
		Qt::CursorShape pickingCursorShape;

		//! Log verbosity level
		ccLog::MessageLevelFlags logVerbosityLevel;

		//! Default constructor
		ParamStruct();

		//! Resets parameters to default values
		void reset();

		//! Loads from persistent DB
		void fromPersistentSettings();

		//! Saves to persistent DB
		void toPersistentSettings() const;

		//! Returns whether a given parameter is already defined in persistent settings or not
		/** \param paramName the corresponding attribute name
		 **/
		bool isInPersistentSettings(QString paramName) const;
	};

	//! Returns the stored values of each parameter.
	static const ParamStruct& Parameters();

	//! Sets GUI parameters
	static void Set(const ParamStruct& params);

	//! Sets the limit of the GPU memory budget of the process from the setting
	/** Every 3D paint calls it, so a change applies at the next frame.
	    After a lower limit, it names the eviction targets (ccGLMemoryResidency::trimToLimit, #112).
	    Nothing stops other code from calling ccGLProcessMemoryResidency().budget().setLimit (shared helper, no type guard).
	    \param settingBytes ParamStruct::cloudGPUBudgetBytes (0 = automatic)
	    \param gl the GL functions of the current context. With nullptr, an automatic setting uses the
	              value of the first context (KnownAutomaticCloudGPUBudget), or leaves the limit as it is
	              while no context has given one.
	**/
	static void ApplyCloudGPUBudget(quint64 settingBytes, QOpenGLFunctions_2_1* gl);

	//! The automatic budget as ApplyCloudGPUBudget got it from a context (0 while no context gave one)
	/** It is read once per process, at the first call with a context. **/
	static quint64 KnownAutomaticCloudGPUBudget();

  protected:
	//! Parameters set
	ParamStruct params;
};
