find_package(Qt6 REQUIRED COMPONENTS Test)

# a test folder of the fork: a dropped [[nodiscard]] result is an error in every target of this folder (#268),
# and ctest shows the QTest text of each test of the folder (#27)
cc_fork_test_folder( CCAppCommon3DMouseTest )

# 3D mouse back-end setting: offered values, setting text, settings reader and log helper (no SDK, no GL)
add_executable( Test3DMouseSetting
    Test3DMouseSetting.cpp
    Test3DMouseCommon.h
)

set_target_properties( Test3DMouseSetting PROPERTIES AUTOMOC ON )

target_include_directories( Test3DMouseSetting
    PRIVATE
        # ccPersistentSettings.h only (header only: no link to CCPluginAPI)
        $<TARGET_PROPERTY:CCPluginAPI,SOURCE_DIR>/include
)

target_link_libraries( Test3DMouseSetting
    PRIVATE
        CC3DMouseCore
        Qt6::Test
)

add_test( NAME Test3DMouseSetting COMMAND Test3DMouseSetting )

# 3D mouse back-end selection: selection rows, HID permit, warning form and texts (no SDK, no GL)
add_executable( Test3DMouseSelection
    Test3DMouseSelection.cpp
    Test3DMouseCommon.h
)

set_target_properties( Test3DMouseSelection PROPERTIES AUTOMOC ON )

target_include_directories( Test3DMouseSelection
    PRIVATE
        # ccPersistentSettings.h only (header only: no link to CCPluginAPI)
        $<TARGET_PROPERTY:CCPluginAPI,SOURCE_DIR>/include
)

target_link_libraries( Test3DMouseSelection
    PRIVATE
        CC3DMouseCore
        Qt6::Test
)

add_test( NAME Test3DMouseSelection COMMAND Test3DMouseSelection )

# 3D mouse supervisor: slot, reconcile function, timer, menu and dialog request, with a fake factory (no SDK, no GL)
add_executable( Test3DMouseSupervisor
    Test3DMouseSupervisor.cpp
    Test3DMouseCommon.h
    Fake3DMouse.h
)

set_target_properties( Test3DMouseSupervisor PROPERTIES AUTOMOC ON )

target_include_directories( Test3DMouseSupervisor
    PRIVATE
        # ccPersistentSettings.h only (header only: no link to CCPluginAPI)
        $<TARGET_PROPERTY:CCPluginAPI,SOURCE_DIR>/include
)

target_link_libraries( Test3DMouseSupervisor
    PRIVATE
        CC3DMouseCore
        Qt6::Test
)

add_test( NAME Test3DMouseSupervisor COMMAND Test3DMouseSupervisor )

# Navlib session core 1: guard, session life, target, frame pipeline and commit, with a fake port and fake views (no SDK, no GL)
add_executable( TestNavSessionFrame
    TestNavSessionFrame.cpp
    FakeNav.h
)

set_target_properties( TestNavSessionFrame PROPERTIES AUTOMOC ON )

target_link_libraries( TestNavSessionFrame
    PRIVATE
        CC3DMouseCore
        Qt6::Test
)

add_test( NAME TestNavSessionFrame COMMAND TestNavSessionFrame )

# Navlib session core 2: motion state, pivot, model, selection, hit and pointer, with a fake port and fake views (no SDK, no GL)
add_executable( TestNavSessionMotion
    TestNavSessionMotion.cpp
    FakeNav.h
)

set_target_properties( TestNavSessionMotion PROPERTIES AUTOMOC ON )

target_link_libraries( TestNavSessionMotion
    PRIVATE
        CC3DMouseCore
        Qt6::Test
)

add_test( NAME TestNavSessionMotion COMMAND TestNavSessionMotion )

# Navlib session back end and the view object of a real 3D view, with a fake port (no SDK, no driver)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( Test3DMouseGLView
    Test3DMouseGLView.cpp
    FakeNav.h
)

set_target_properties( Test3DMouseGLView PROPERTIES AUTOMOC ON )

target_include_directories( Test3DMouseGLView
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( Test3DMouseGLView
    PRIVATE
        CC3DMouseCore
        GLTestHarness
        Qt6::Test
)

add_test( NAME Test3DMouseGLView COMMAND Test3DMouseGLView )

# 3D mouse driver probe: the process test of "driver runs" finds the test's own process (no driver, no SDK, no GL)
add_executable( Test3DMouseDriverProbe
    Test3DMouseDriverProbe.cpp
)

set_target_properties( Test3DMouseDriverProbe PROPERTIES AUTOMOC ON )

target_link_libraries( Test3DMouseDriverProbe
    PRIVATE
        CC3DMouseCore
        Qt6::Test
)

add_test( NAME Test3DMouseDriverProbe COMMAND Test3DMouseDriverProbe )

# HID wrapper: the worker's input reaches the GUI side only through the queue of its Mouse3DInput,
# so the delete of the wrapper drops queued input (no device opens). It builds only with the HID back end.
if( OPTION_SUPPORT_3DMOUSE_WITH_HIDAPI AND NOT OPTION_SUPPORT_3DMOUSE_WITH_3DxWARE )
    set( HID_WRAPPER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../devices/3dConnexion )

    # The worker is internal to CCAppCommon (not exported): the test builds its own copy of it
    add_executable( Test3DMouseHIDInput
        Test3DMouseHIDInput.cpp
        ${HID_WRAPPER_DIR}/Mouse3DInput_hid.h
        ${HID_WRAPPER_DIR}/Mouse3DInput_hid.cpp
    )

    set_target_properties( Test3DMouseHIDInput PROPERTIES AUTOMOC ON )

    target_link_libraries( Test3DMouseHIDInput
        PRIVATE
            CCAppCommon
            CC3DMouseCore
            Qt6::Test
    )

    add_test( NAME Test3DMouseHIDInput COMMAND Test3DMouseHIDInput )
endif()

# 3D mouse SDK credit of the About boxes: the license text with OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB, else an empty text
add_executable( Test3DMouseCredit
    Test3DMouseCredit.cpp
)

set_target_properties( Test3DMouseCredit PROPERTIES AUTOMOC ON )

target_link_libraries( Test3DMouseCredit
    PRIVATE
        CCAppCommon
        Qt6::Test
)

if( OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB )
    target_compile_definitions( Test3DMouseCredit PRIVATE CC_TEST_3DMOUSE_NAVLIB )
endif()

add_test( NAME Test3DMouseCredit COMMAND Test3DMouseCredit )

# Navlib adapter: accessor table, value conversion, result codes and product port, with fake navlib functions
# (SDK headers, no TDxNavLib.lib link, no driver). It builds only with the option: it needs the builder's own SDK.
if( OPTION_SUPPORT_3DMOUSE_WITH_NAVLIB )
    # the same cache variable TDxWare_SDK_DIR as the CCAppCommon branch (devices/3dConnexion/CMakeLists.txt)
    find_package( TDxWare_SDK 4.0 CONFIG REQUIRED )

    set( NAVLIB_ADAPTER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../devices/3dConnexion )

    add_executable( TestNavlibAdapter
        TestNavlibAdapter.cpp
        ${NAVLIB_ADAPTER_DIR}/ccNavlibFunctions.h
        ${NAVLIB_ADAPTER_DIR}/ccNavlibValue.h
        ${NAVLIB_ADAPTER_DIR}/ccNavlibValue.cpp
        ${NAVLIB_ADAPTER_DIR}/ccNavlibPort.h
        ${NAVLIB_ADAPTER_DIR}/ccNavlibPort.cpp
    )

    set_target_properties( TestNavlibAdapter PROPERTIES AUTOMOC ON )

    target_include_directories( TestNavlibAdapter
        PRIVATE
            ${NAVLIB_ADAPTER_DIR}
            ${TDxWare_INCLUDE_DIRS}
    )

    target_link_libraries( TestNavlibAdapter
        PRIVATE
            CC3DMouseCore
            Qt6::Test
    )

    add_test( NAME TestNavlibAdapter COMMAND TestNavlibAdapter )
endif()

# 3D mouse sources: no SDK include outside the ccNavlib* files, and no ccLog::Error line
add_test(
    NAME Check3DMouseSources
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../devices/3dConnexion
        -P ${CMAKE_CURRENT_SOURCE_DIR}/Check3DMouseSources.cmake
)

# The check itself, on fixture folders: a bracket line must not hide a later line from rules 1 and 3
set( CHECK_FIXTURES ${CMAKE_CURRENT_SOURCE_DIR}/Check3DMouseSourcesFixtures )
foreach( FIXTURE bracketThenLog bracketThenInclude clean )
    add_test(
        NAME Check3DMouseSources_${FIXTURE}
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CHECK_FIXTURES}/${FIXTURE}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/Check3DMouseSources.cmake
    )
endforeach()
# A fixture that must fail passes only on the message of its own rule (a failure of any other cause does not pass).
# CMake wraps a long message: the regular expressions accept a line break after the colon.
# REQUIRED_FILES makes a missing fixture "Not Run" (a failure), not a pass.
set_tests_properties( Check3DMouseSources_bracketThenLog PROPERTIES
    PASS_REGULAR_EXPRESSION "calls ccLog outside cc3DMouseLog[.]cpp:[\r\n\t ]+[^\r\n]*must be found after the bracket line"
    REQUIRED_FILES ${CHECK_FIXTURES}/bracketThenLog/cc3DMouseFixture.cpp )
set_tests_properties( Check3DMouseSources_bracketThenInclude PROPERTIES
    PASS_REGULAR_EXPRESSION "includes an SDK header outside the ccNavlib[*] files:[\r\n\t ]+#include <navlib/navlib[.]h>"
    REQUIRED_FILES ${CHECK_FIXTURES}/bracketThenInclude/cc3DMouseFixture.h )
set_tests_properties( Check3DMouseSources_clean PROPERTIES REQUIRED_FILES ${CHECK_FIXTURES}/clean/cc3DMouseFixture.cpp )
