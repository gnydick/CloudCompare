#pragma once
// ##########################################################################
// #                                                                        #
// #                            CLOUDCOMPARE                                #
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
// #          COPYRIGHT: CloudCompare project                               #
// #                                                                        #
// ##########################################################################

// The list of the data members of the view for the scene of the LOD frame-rate test (#280)
/** The format of the lists of ccLODFrameRateTestObjectState.cpp (ccDataMemberList.h): each data member of
    ccGLWindowInterface, in the order of the class.
    READ: the statement that puts the member into 'scene'. It runs inside ccGLWindowInterface::lodFrameRateTestScene,
    so it names the member itself.
    SKIP: why a change of the member from outside the view does not change the picture of a test, or why the view
    changes it itself during a test (a read of it would cancel each test).
    The view parameters are not here: the test has them apart (ccLODFrameRateTest), and the turn of the test
    changes them.
    The test TestLODFrameRateSceneMembers reads the text of the header, and fails for each member that is not here.
**/

#define CC_LOD_SCENE_MEMBERS_OF_ccGLWindowInterface(READ, SKIP)                                                                              \
	SKIP(m_activeItems, "the items under the mouse: the events of the view set them")                                                     \
	SKIP(m_uniqueID, "set at the construction of the view")                                                                               \
	SKIP(m_initialized, "set at the first paint of the view")                                                                             \
	SKIP(m_trihedronGLList, "the GPU copy of the trihedron: the draw builds it from the members of this list")                            \
	SKIP(m_pivotGLList, "the GPU copy of the pivot: the draw builds it from the members of this list")                                    \
	SKIP(m_pivotSphereList, "the GPU copy of the pivot: the draw builds it from the members of this list")                                \
	SKIP(m_pivotSphere, "the GPU copy of the pivot: the draw builds it from the members of this list")                                    \
	SKIP(m_viewportParams, "the view parameters: the test has them apart, and its turn changes them")                                     \
	READ(m_projectiveViewportCenterOffset, scene.add(m_projectiveViewportCenterOffset))                                                   \
	SKIP(m_lastMousePos, "the events of the view set it")                                                                                 \
	SKIP(m_viewMatd, "computed from the view parameters and the size of the view")                                                        \
	SKIP(m_validModelviewMatrix, "computed from the view parameters and the size of the view")                                            \
	SKIP(m_projMatd, "computed from the view parameters, the size of the view and the objects")                                           \
	SKIP(m_validProjectionMatrix, "computed from the view parameters, the size of the view and the objects")                              \
	SKIP(m_visibleObjectsBBox, "computed from the objects (their lists)")                                                                 \
	READ(m_glViewport, scene.add(m_glViewport))                                                                                           \
	READ(m_LODEnabled, scene.add(m_LODEnabled))                                                                                           \
	SKIP(m_shouldBeRefreshed, "a request of a paint: the view sets it and clears it")                                                     \
	SKIP(m_mouseMoved, "the test sets it for its moving phase")                                                                           \
	SKIP(m_mouseButtonPressed, "the events of the view set it")                                                                           \
	SKIP(m_unclosable, "whether the user can close the view: no draw reads it")                                                           \
	READ(m_interactionFlags, scene.add(m_interactionFlags))                                                                               \
	SKIP(m_pickingMode, "what a click picks in the view: no draw reads it")                                                               \
	SKIP(m_pickingModeLocked, "what a click picks in the view: no draw reads it")                                                         \
	READ(m_captureMode, scene.add(m_captureMode))                                                                                         \
	SKIP(m_messagesToDisplay, "an overlay that ends by itself: a read would cancel each test when a message ends, its own one too")       \
	SKIP(m_lastClickTime_ticks, "the events of the view set it")                                                                          \
	READ(m_sunLightPos, scene.add(m_sunLightPos))                                                                                         \
	READ(m_sunLightEnabled, scene.add(m_sunLightEnabled))                                                                                 \
	READ(m_customLightPos, scene.add(m_customLightPos))                                                                                   \
	READ(m_customLightEnabled, scene.add(m_customLightEnabled))                                                                           \
	SKIP(m_clickableItems, "the draw writes it: a result of the picture")                                                                 \
	SKIP(m_clickableItemsVisible, "the mouse over the view sets it; setInteractionMode clears it with m_interactionFlags (read)")         \
	READ(m_activeShader, scene.add(m_activeShader))                                                                                       \
	READ(m_shadersEnabled, scene.add(m_shadersEnabled))                                                                                   \
	SKIP(m_activeFbo, "the paint changes it")                                                                                             \
	SKIP(m_fbo, "the GPU copy of the picture: the paint builds it from the size of the view (m_glViewport)")                              \
	SKIP(m_fbo2, "the GPU copy of the picture: the paint builds it from the size of the view (m_glViewport)")                             \
	SKIP(m_pickingFbo, "the GPU buffer of a pick: no draw of the picture reads it")                                                       \
	READ(m_alwaysUseFBO, scene.add(m_alwaysUseFBO))                                                                                       \
	SKIP(m_updateFBO, "the paint sets it and clears it")                                                                                  \
	SKIP(m_colorRampShader, "made at the start of the view")                                                                              \
	SKIP(m_customRenderingShader, "made at the start of the view")                                                                        \
	READ(m_activeGLFilter, scene.add(m_activeGLFilter))                                                                                   \
	READ(m_glFiltersEnabled, scene.add(m_glFiltersEnabled))                                                                               \
	READ(m_winDBRoot, AddRoot(scene, m_winDBRoot))                                                                                        \
	READ(m_globalDBRoot, AddRoot(scene, m_globalDBRoot))                                                                                  \
	READ(m_font, ccLODFrameRateTestObjectState::AddText(scene, m_font.toString()))                                                        \
	READ(m_pivotVisibility, scene.add(m_pivotVisibility))                                                                                 \
	READ(m_pivotSymbolShown, scene.add(m_pivotSymbolShown))                                                                               \
	SKIP(m_allowRectangularEntityPicking, "what a click picks in the view: no draw reads it")                                             \
	SKIP(m_rectPickingPoly, "a drag of the mouse in the view makes it (an event of the view)")                                            \
	READ(m_overriddenDisplayParameters, scene.add(getDisplayParameters()))                                                                \
	READ(m_overriddenDisplayParametersEnabled, scene.add(m_overriddenDisplayParametersEnabled))                                           \
	READ(m_showScale, scene.add(m_showScale))                                                                                             \
	READ(m_showTrihedron, scene.add(m_showTrihedron))                                                                                     \
	SKIP(m_silentInitialization, "the messages of the start of the view: no draw reads it")                                               \
	READ(m_bubbleViewModeEnabled, scene.add(m_bubbleViewModeEnabled))                                                                     \
	READ(m_bubbleViewFov_deg, scene.add(m_bubbleViewFov_deg))                                                                             \
	SKIP(m_preBubbleViewParameters, "a saved copy of the view parameters: no draw reads it")                                              \
	SKIP(m_currentLODState, "the LOD cycle of the view writes it at each pass")                                                           \
	SKIP(m_LODPendingRefresh, "the LOD cycle of the view writes it at each pass")                                                         \
	SKIP(m_LODPendingIgnore, "the LOD cycle of the view writes it at each pass")                                                          \
	SKIP(m_lastDrawStats, "the paint writes it: a result of the picture")                                                                 \
	SKIP(m_lodFrameRateTest, "the test itself")                                                                                           \
	SKIP(m_lastLODFrameRateTestResult, "the result of the last test")                                                                     \
	SKIP(m_timer, "the clock of the view")                                                                                                \
	SKIP(m_touchInProgress, "the touch events of the view set it")                                                                        \
	SKIP(m_touchBaseDist, "the touch events of the view set it")                                                                          \
	SKIP(m_modifierWheelRotation_deg, "the wheel events of the view set it")                                                              \
	SKIP(m_modifierWheelModifiers, "the wheel events of the view set it")                                                                 \
	SKIP(m_modifierWheelTimestamp, "the wheel events of the view set it")                                                                 \
	SKIP(m_scheduleTimer, "the timer of a scheduled paint: a paint changes no state of the scene")                                        \
	SKIP(m_scheduledFullRedrawTime, "the time of a scheduled paint: a paint changes no state of the scene")                               \
	READ(m_stereoParams, scene.add(m_stereoParams))                                                                                       \
	READ(m_stereoModeEnabled, scene.add(m_stereoModeEnabled))                                                                             \
	SKIP(m_residencyFrameOpen, "the paint sets it and clears it")                                                                         \
	SKIP(m_settlePaints, "the paints that the GPU memory residency asks for: the paint writes it")                                        \
	SKIP(m_formerParent, "a saved place of the view (full screen): the size of the view is read (m_glViewport)")                          \
	READ(m_exclusiveFullscreen, scene.add(m_exclusiveFullscreen))                                                                         \
	SKIP(m_formerGeometry, "a saved place of the view (full screen): the size of the view is read (m_glViewport)")                        \
	READ(m_showDebugTraces, scene.add(m_showDebugTraces))                                                                                 \
	SKIP(m_pickRadius, "the size of a pick: no draw reads it")                                                                            \
	SKIP(m_glExtFunc, "the GL functions: set at the start of the view")                                                                   \
	SKIP(m_glExtFuncSupported, "the GL functions: set at the start of the view")                                                          \
	SKIP(m_autoRefresh, "a timer of paints: a paint changes no state of the scene")                                                       \
	SKIP(m_autoRefreshTimer, "a timer of paints: a paint changes no state of the scene")                                                  \
	SKIP(m_hotZone, "the draw writes it: a result of the picture")                                                                        \
	READ(m_showCursorCoordinates, scene.add(m_showCursorCoordinates))                                                                     \
	SKIP(m_autoPickPivotAtCenter, "no draw reads it: a pivot that it moves is a change of the view parameters")                           \
	SKIP(m_autoPickPivotMode, "no draw reads it: a pivot that it moves is a change of the view parameters")                               \
	SKIP(m_deferredPickingTimer, "the timer of a pick: no draw reads it")                                                                 \
	SKIP(m_ignoreMouseReleaseEvent, "the events of the view set it")                                                                      \
	SKIP(m_rotationAxisLocked, "the rotation of the mouse: no draw reads it")                                                             \
	SKIP(m_lockedRotationAxis, "the rotation of the mouse: no draw reads it")                                                             \
	SKIP(m_lockedRotationAngle_rad, "the rotation of the mouse: no draw reads it")                                                        \
	SKIP(m_lockedRotationOrthoAngle_rad, "the rotation of the mouse: no draw reads it")                                                   \
	SKIP(m_lockedRotationBaseMat, "the rotation of the mouse: no draw reads it")                                                          \
	SKIP(m_uniqueTextures, "the GPU copy of the texts: the draw builds it")                                                               \
	SKIP(m_texturePool, "the GPU copy of the texts: the draw builds it")                                                                  \
	SKIP(m_texturePoolLastIndex, "the GPU copy of the texts: the draw builds it")                                                         \
	READ(m_clippingPlanesEnabled, scene.add(m_clippingPlanesEnabled))                                                                     \
	SKIP(m_defaultCursorShape, "the shape of the mouse cursor: not in the picture")                                                       \
	SKIP(m_signalEmitter, "the signals of the view: no draw reads it")                                                                    \
	READ(m_displayScale, scene.add(m_displayScale))                                                                                       \
	SKIP(m_autoPick, "the auto-pick of the pivot: a pivot that it moves is a change of the view parameters")                              \
	SKIP(m_autoPickNewest, "the auto-pick of the pivot: a pivot that it moves is a change of the view parameters")                        \
	SKIP(m_autoPickPollHeldForTest, "a hook of the tests: no draw reads it")                                                              \
	SKIP(m_autoPickPollTimer, "the auto-pick of the pivot: a pivot that it moves is a change of the view parameters")                     \
	SKIP(m_paintedCamera, "the paint writes it: a result of the picture")
