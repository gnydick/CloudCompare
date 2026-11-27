find_package(Qt6 REQUIRED COMPONENTS Test)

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

# 3D mouse sources: no SDK include outside the ccNavlib* files, and no ccLog::Error line
add_test(
    NAME Check3DMouseSources
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/../devices/3dConnexion
        -P ${CMAKE_CURRENT_SOURCE_DIR}/Check3DMouseSources.cmake
)
