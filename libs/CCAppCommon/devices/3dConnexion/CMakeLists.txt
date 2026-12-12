if(WIN32)
	option( OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE "Build with 3DxWare (3D mouse support)" OFF )
	option( OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB "Build with the 3Dconnexion Navlib (3D mouse support)" OFF )
endif()
option( OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI "Build with hidapi (3D mouse support)" OFF )

# Navlib (3DxWare SDK 4): HID is the back end of Auto without the driver and of the Direct HID setting,
# and the former 3DxWare SDK is a different back end of the same device
if( OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB )
	if( NOT OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI )
		message( FATAL_ERROR "OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB needs OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI" )
	endif()
	if( OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE )
		message( FATAL_ERROR "OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB excludes OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE" )
	endif()
endif()

# 3D mouse core: the code that includes no SDK header (back-end setting, settings reader, selection, log helper,
# back-end interfaces, the supervisor, the driver probe, the view helpers of a motion,
# the Navlib session core with its own types, port and view interfaces, the view object of a 3D view,
# and the Navlib session back end over a port).
# It builds in each 3D mouse build, and for the tests with no 3D mouse option.
if( BUILD_TESTING OR OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI OR OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE )
	add_library( CC3DMouseCore STATIC )

	target_sources( CC3DMouseCore
		PRIVATE
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseBackEndSetting.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseBackEndSetting.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseLog.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseLog.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseSelection.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseSelection.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseBackEnd.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseSupervisor.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseTiming.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseSupervisor.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseDriverProbe.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseDriverProbe.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseViewHelpers.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseViewHelpers.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseView.h
			${CMAKE_CURRENT_LIST_DIR}/ccNavTypes.h
			${CMAKE_CURRENT_LIST_DIR}/ccNavPort.h
			${CMAKE_CURRENT_LIST_DIR}/ccNavSessionCore.h
			${CMAKE_CURRENT_LIST_DIR}/ccNavSessionCore.cpp
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseGLView.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseGLView.cpp
			${CMAKE_CURRENT_LIST_DIR}/ccNavSessionBackEnd.h
			${CMAKE_CURRENT_LIST_DIR}/ccNavSessionBackEnd.cpp
	)

	# cc3DMouseSupervisor and ccNavSessionCore are Q_OBJECTs
	set_target_properties( CC3DMouseCore PROPERTIES AUTOMOC ON )

	# the code of the fork only: a dropped [[nodiscard]] result is an error (#268)
	cc_dropped_result_is_error_for( CC3DMouseCore )

	# CCAppCommon is a shared library: the static core goes into it
	set_target_properties( CC3DMouseCore PROPERTIES POSITION_INDEPENDENT_CODE ON )

	target_include_directories( CC3DMouseCore
		PUBLIC
			${CMAKE_CURRENT_LIST_DIR}
		PRIVATE
			# ccPersistentSettings.h only (header only: no link to CCPluginAPI)
			$<TARGET_PROPERTY:CCPluginAPI,SOURCE_DIR>/include
	)

	target_link_libraries( CC3DMouseCore
		PUBLIC
			QCC_GL_LIB
			Qt6::Widgets
	)
endif()

if( OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE ) # former 3DxWare SDK (Windows only)

	if( OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI )
		message( WARNING "3DxWARE option takes precedence over HIDAPI")
	endif()

	set( 3DXWARE_INCLUDE_DIR "" CACHE PATH "3DxWare include directory" )
	set( 3DXWARE_LIB_DIR "" CACHE PATH "3DxWare libraries directory" )

	if( NOT 3DXWARE_INCLUDE_DIR )
		message( SEND_ERROR "3DXWARE include path is not specified (3DXWARE_INCLUDE_DIR)" )
	endif()

	if( NOT 3DXWARE_LIB_DIR )
		message( SEND_ERROR "3DXWARE include path is not specified (3DXWARE_LIB_DIR)" )
	endif()

	target_sources( ${PROJECT_NAME}
		PRIVATE
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseManager.h
			${CMAKE_CURRENT_LIST_DIR}/cc3DMouseManager.cpp
			${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput.h
			${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput.cpp
	)

	target_include_directories( ${PROJECT_NAME}
		PUBLIC
			${CMAKE_CURRENT_LIST_DIR}
			${3DXWARE_INCLUDE_DIR}
	)

	target_compile_definitions( ${PROJECT_NAME} PUBLIC CC_3DMOUSE_SUPPORT )

	target_link_libraries( ${PROJECT_NAME} PRIVATE CC3DMouseCore )

	function( target_link_3DxWARE ) # 1 argument: ARGV0 = target
		if( OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE )
			target_link_libraries( ${ARGV0} PUBLIC optimized ${3DXWARE_LIB_DIR}/siapp.lib ${3DXWARE_LIB_DIR}/spwmath.lib)
			if ( CMAKE_CONFIGURATION_TYPES )
				target_link_libraries( ${ARGV0} PUBLIC debug ${3DXWARE_LIB_DIR}/siapp.lib ${3DXWARE_LIB_DIR}/spwmathD.lib )
			endif()
		endif()
	endfunction()

elseif( OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI )

	find_package( hidapi 0.13.0 CONFIG )

	# hidapi-based 3DConnexion support, originally for macOS but also works on Linux and Windows (no more 3DxWare SDK required)
	# We drive the 3DConnexion device directly via hidapi (no 3DxWare SDK).
	# The hidapi sources are pulled in as a Git submodule under extern/hidapi.

	if( NOT hidapi_FOUND )
		message( STATUS "[3DMouse] HIDAPI Lib not found, using vendored HIDAPI" )
		set( HIDAPI_WITH_TESTS OFF CACHE BOOL "" FORCE )
		if( LINUX )
			set( HIDAPI_WITH_HIDRAW ON CACHE BOOL "" FORCE )
			set( HIDAPI_WITH_LIBUSB OFF CACHE BOOL "" FORCE )
		endif()
		# Build the hidapi submodule. The path to the source and binary directories is relative to the current CMakeLists.txt file
		# (useful when CloudCompare is a git submodule in another project).
		set( CURRENT_BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS}" )
		set( BUILD_SHARED_LIBS OFF )
		add_subdirectory( ${CMAKE_CURRENT_SOURCE_DIR}/extern/hidapi EXCLUDE_FROM_ALL)
		set( BUILD_SHARED_LIBS "${CURRENT_BUILD_SHARED_LIBS}" )
	endif()

	# Allow target_link_libraries() to act on targets defined in the parent directory.
	cmake_policy( SET CMP0079 NEW )

	# Optional verbose logging of raw HID reports to the CloudCompare console.
	# Off by default; turn on to diagnose device-specific report formats.
	option( OPTION_HID_DEBUG "Enable verbose HID report logging (3D mouse)" OFF )

	target_sources( ${PROJECT_NAME}
			PRIVATE
				${CMAKE_CURRENT_LIST_DIR}/cc3DMouseManager.h
				${CMAKE_CURRENT_LIST_DIR}/cc3DMouseManager.cpp
				${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput.h
				${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput.cpp
				${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput_hid.h
				${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput_hid.cpp
				${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput_macDriver.h
				${CMAKE_CURRENT_LIST_DIR}/Mouse3DInput_macDriver.cpp
		)

	target_include_directories( ${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR} )

	target_compile_definitions( ${PROJECT_NAME} PUBLIC CC_3DMOUSE_SUPPORT )

	target_link_libraries( ${PROJECT_NAME} PRIVATE CC3DMouseCore )

	# Used by Mouse3DInput.{h,cpp} and Mouse3DInput_hid.{h,cpp} to enable
	# the HID-based path. Defined as PUBLIC so that consumers (qCC,
	# ccViewer) also see it when compiling their mainwindow.cpp files.
	target_compile_definitions( ${PROJECT_NAME} PUBLIC CC_3DMOUSE_HID )

	if( OPTION_HID_DEBUG )
		target_compile_definitions( ${PROJECT_NAME} PRIVATE CC_HID_DEBUG )
	endif()

	target_link_libraries( ${PROJECT_NAME} PUBLIC hidapi::hidapi )

	if( OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB ) # 3Dconnexion Navlib (3DxWare SDK 4, Windows only)
		# The SDK is not in the repository: TDxWare_SDK_DIR names the builder's own SDK folder (its TDxWare_SDKConfig.cmake)
		find_package( TDxWare_SDK 4.0 CONFIG )
		if( NOT TDxWare_SDK_FOUND )
			message( FATAL_ERROR "3DxWare SDK 4 not found: set TDxWare_SDK_DIR to your own 3DxWare SDK folder (the one with TDxWare_SDKConfig.cmake)" )
		endif()

		# The adapter: the only sources that include SDK headers
		target_sources( ${PROJECT_NAME}
			PRIVATE
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibFunctions.h
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibRealFunctions.cpp
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibValue.h
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibValue.cpp
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibPort.h
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibPort.cpp
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibBackEnd.h
				${CMAKE_CURRENT_LIST_DIR}/ccNavlibBackEnd.cpp
		)

		# The SDK target 3DxWare::Navlib has no IMPORTED_LOCATION: link its variables, PRIVATE (no public header names the SDK)
		target_include_directories( ${PROJECT_NAME} PRIVATE ${TDxWare_INCLUDE_DIRS} )
		target_link_libraries( ${PROJECT_NAME} PRIVATE ${TDxWare_LIBRARIES} )

		# No run-time library is installed: the driver installs TDxNavLib.dll
		target_compile_definitions( ${PROJECT_NAME} PRIVATE CC_3DMOUSE_NAVLIB )
	endif()
endif()
