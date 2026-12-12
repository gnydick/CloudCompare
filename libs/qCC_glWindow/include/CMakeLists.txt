
target_sources( ${PROJECT_NAME}
	PRIVATE
		${CMAKE_CURRENT_LIST_DIR}/ccGLUtils.h
		${CMAKE_CURRENT_LIST_DIR}/ccGLWindow.h
		${CMAKE_CURRENT_LIST_DIR}/ccGLWindowInterface.h
		${CMAKE_CURRENT_LIST_DIR}/ccGLWindowSignalEmitter.h
		${CMAKE_CURRENT_LIST_DIR}/ccGLWindowStereo.h
		${CMAKE_CURRENT_LIST_DIR}/ccGuiParameters.h
		${CMAKE_CURRENT_LIST_DIR}/ccLODFrameRateTest.h
		${CMAKE_CURRENT_LIST_DIR}/ccLODFrameRateTestObjectState.h
		${CMAKE_CURRENT_LIST_DIR}/ccPaintedFrameHit.h
		${CMAKE_CURRENT_LIST_DIR}/ccRenderingTools.h
		${CMAKE_CURRENT_LIST_DIR}/ccViewVolume.h
		${CMAKE_CURRENT_LIST_DIR}/qCC_glWindow.h
)

target_include_directories( ${PROJECT_NAME}
	PUBLIC
		${CMAKE_CURRENT_LIST_DIR}
)
