project( CCAppCommon )

add_library( ${PROJECT_NAME} SHARED )

add_subdirectory( devices )
add_subdirectory( include )
add_subdirectory( src )
add_subdirectory( ui )

target_link_libraries( ${PROJECT_NAME}
	PUBLIC
		CCPluginAPI
	PRIVATE
		CC_FBO_LIB
)

target_compile_definitions( ${PROJECT_NAME} PRIVATE CCAPPCOMMON_LIBRARY_BUILD )

if( APPLE AND NOT OPTION_DEPLOY_QT )
	# bin/, lib/cloudcompare and share/cloudcompare instead of an application bundle
	target_compile_definitions( ${PROJECT_NAME} PRIVATE CC_INSTALL_FHS_LAYOUT )
endif()

set_target_properties( ${PROJECT_NAME} PROPERTIES
	AUTOUIC ON # FIXME Remove after everything has moved to targets and we can set it globally
	CXX_VISIBILITY_PRESET hidden
)

# the qdarkstyle folder of QDarkStyleSheet (the submodule, or e.g. an installed
# qdarkstyle Python package, which ships the same style sheets)
set( QDARKSTYLESHEET_DIR "${CMAKE_CURRENT_LIST_DIR}/QDarkStyleSheet/qdarkstyle" CACHE PATH "QDarkStyleSheet's qdarkstyle folder (dark/ and light/ style sheets)" )

target_sources(${PROJECT_NAME}
		PRIVATE
		${QDARKSTYLESHEET_DIR}/dark/darkstyle.qrc
		${QDARKSTYLESHEET_DIR}/light/lightstyle.qrc
)

# We run find_package here for HIDAPI since it will link to the CCAppCommon
# if we run it only in the 3dConnexion subdir, it fails to create hidapi::hidapi targets in scope
find_package( hidapi 0.13.0 CONFIG QUIET )

if( OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE )
	target_link_3DxWARE( ${PROJECT_NAME} )
endif()

InstallSharedLibrary( TARGET ${PROJECT_NAME} )

if( BUILD_TESTING )
	add_test(
		NAME CheckDecimateTooltip
		COMMAND ${CMAKE_COMMAND}
			-DUI_FILE=${CMAKE_CURRENT_SOURCE_DIR}/ui/displaySettingsDlg.ui
			-P ${CMAKE_CURRENT_SOURCE_DIR}/test/CheckDecimateTooltip.cmake
	)

	find_package( Qt6 REQUIRED COMPONENTS Test )

	# a test folder of the fork: a dropped [[nodiscard]] result is an error in every target below this line (#268),
	# and ctest shows the QTest text of each test of the folder (#27)
	# (the library of this folder is above the line: it has upstream code)
	cc_fork_test_folder( CCAppCommonTest )

	# the tests of a test program on a machine with no desktop (#79): cc_add_no_desktop_tests
	include( ${CMAKE_CURRENT_SOURCE_DIR}/../qCC_db/test/NoDesktopTests.cmake )

	# Display settings dialog: the GPU memory budget for clouds (#71)
	# (the text of the automatic value needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
	add_executable( TestDisplaySettingsDlg
		test/TestDisplaySettingsDlg.cpp
	)

	set_target_properties( TestDisplaySettingsDlg PROPERTIES AUTOMOC ON )

	target_include_directories( TestDisplaySettingsDlg
		PRIVATE
			$<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
	)

	target_link_libraries( TestDisplaySettingsDlg
		PRIVATE
			CCAppCommon
			GLTestHarness
			QCC_GL_LIB
			Qt6::Test
	)

	add_test( NAME TestDisplaySettingsDlg COMMAND TestDisplaySettingsDlg )

	# GPU memory panel: the priority list (#112)
	# Two functions show the panel on the screen: they need a desktop, and are skipped with the text of the lack on a
	# machine with none (CC_TEST_REQUIRE_GL=1: they fail there. #79)
	add_executable( TestGPUMemoryPanel
		test/TestGPUMemoryPanel.cpp
	)

	set_target_properties( TestGPUMemoryPanel PROPERTIES AUTOMOC ON )

	target_include_directories( TestGPUMemoryPanel
		PRIVATE
			# TestWindowFocus.h only (header only: no link to GLTestHarness)
			$<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
	)

	target_link_libraries( TestGPUMemoryPanel
		PRIVATE
			CCAppCommon
			QCC_GL_LIB
			Qt6::Test
	)

	add_test( NAME TestGPUMemoryPanel COMMAND TestGPUMemoryPanel )
	# with no desktop, the functions that show a window on the screen are skipped (#79)
	cc_add_no_desktop_tests( TestGPUMemoryPanel )

	# Scene selection: the selection read from the 'selected' flags, as ccViewer uses it (#221; no GL)
	add_executable( TestSceneSelection
		test/TestSceneSelection.cpp
	)

	set_target_properties( TestSceneSelection PROPERTIES AUTOMOC ON )

	target_link_libraries( TestSceneSelection
		PRIVATE
			CCAppCommon
			Qt6::Test
	)

	add_test( NAME TestSceneSelection COMMAND TestSceneSelection )

	# Auto-pick of the rotation center: the state of a 3D view in the persistent settings (#236; the view is not shown: no GL)
	add_executable( TestAutoPickPivotSetting
		test/TestAutoPickPivotSetting.cpp
	)

	set_target_properties( TestAutoPickPivotSetting PROPERTIES AUTOMOC ON )

	target_link_libraries( TestAutoPickPivotSetting
		PRIVATE
			CCAppCommon
			QCC_GL_LIB
			Qt6::Test
	)

	add_test( NAME TestAutoPickPivotSetting COMMAND TestAutoPickPivotSetting )

	# Auto-pick of the rotation center: the menu and the highlight of its tool bar button (#236)
	# A tool bar is shown on the screen (the press on the button opens the menu). No GL.
	# The functions that show it need a desktop: they are skipped with the text of the lack on a machine with none
	# (CC_TEST_REQUIRE_GL=1: they fail there. #79)
	add_executable( TestAutoPickPivotControl
		test/TestAutoPickPivotControl.cpp
	)

	set_target_properties( TestAutoPickPivotControl PROPERTIES AUTOMOC ON )

	target_include_directories( TestAutoPickPivotControl
		PRIVATE
			# TestWindowFocus.h only (header only: no link to GLTestHarness)
			$<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
	)

	target_link_libraries( TestAutoPickPivotControl
		PRIVATE
			CCAppCommon
			QCC_GL_LIB
			Qt6::Test
	)

	add_test( NAME TestAutoPickPivotControl COMMAND TestAutoPickPivotControl )
	# with no desktop, the functions that show a window on the screen are skipped (#79)
	cc_add_no_desktop_tests( TestAutoPickPivotControl )
	# a window on the screen and mouse events: never in parallel with another test
	set_tests_properties( TestAutoPickPivotControl PROPERTIES RUN_SERIAL TRUE )

	add_subdirectory( test )
endif()
