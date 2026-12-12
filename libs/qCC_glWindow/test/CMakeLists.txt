find_package(Qt6 REQUIRED COMPONENTS Test)

# the code of the fork: a dropped [[nodiscard]] result is an error in every target of this folder (#268)
cc_dropped_result_is_error_from_here( GLWindowTest )

# Auto-pick of the pivot through the asynchronous depth read of a 3D view (#73)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is shown on the screen: the test needs real paints and buffer swaps.
add_executable( TestWindowAutoPick
    TestWindowAutoPick.cpp
    GLWindowTestAccess.h
    WindowTestHelpers.h
)

set_target_properties( TestWindowAutoPick PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowAutoPick
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowAutoPick
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowAutoPick COMMAND TestWindowAutoPick )
# a window on the screen: never in parallel with another test
set_tests_properties( TestWindowAutoPick PROPERTIES RUN_SERIAL TRUE )

# Auto-pick of the pivot after a 3D view leaves its parent window, as the exclusive full screen does (#81)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is shown on the screen: the test needs real paints.
add_executable( TestWindowLeavesParent
    TestWindowLeavesParent.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowLeavesParent PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowLeavesParent
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowLeavesParent
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowLeavesParent COMMAND TestWindowLeavesParent )
# windows on the screen: never in parallel with another test
set_tests_properties( TestWindowLeavesParent PROPERTIES RUN_SERIAL TRUE )

# Measures and console line of the LOD frame-rate test (#65); no GL
add_executable( TestLODFrameRateResult
    TestLODFrameRateResult.cpp
    SteppedClock.h
)

set_target_properties( TestLODFrameRateResult PROPERTIES AUTOMOC ON )

target_link_libraries( TestLODFrameRateResult
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestLODFrameRateResult COMMAND TestLODFrameRateResult )

# LOD frame-rate test of a 3D view: LOD stays on, no mouse needed (#65)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is shown on the screen: the test needs real paints and buffer swaps.
add_executable( TestWindowLODFrameRate
    TestWindowLODFrameRate.cpp
    GLWindowTestAccess.h
    SteppedClock.h
    WindowTestHelpers.h
)

set_target_properties( TestWindowLODFrameRate PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowLODFrameRate
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowLODFrameRate
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowLODFrameRate COMMAND TestWindowLODFrameRate )
# frame times and a window on the screen: never in parallel with another test
set_tests_properties( TestWindowLODFrameRate PROPERTIES RUN_SERIAL TRUE )

# From the GPU memory budget setting of clouds to the limit of the process budget (#71)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
add_executable( TestCloudBudgetSetting
    TestCloudBudgetSetting.cpp
)

set_target_properties( TestCloudBudgetSetting PROPERTIES AUTOMOC ON )

target_include_directories( TestCloudBudgetSetting
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestCloudBudgetSetting
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestCloudBudgetSetting COMMAND TestCloudBudgetSetting )

# Level 0 of a cached cloud while the camera moves, and the frame after it stops (#65)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is shown on the screen: the test needs real paints and mouse events.
add_executable( TestWindowCloudLOD
    TestWindowCloudLOD.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowCloudLOD PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowCloudLOD
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowCloudLOD
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowCloudLOD COMMAND TestWindowCloudLOD )
# a window on the screen: never in parallel with another test
set_tests_properties( TestWindowCloudLOD PROPERTIES RUN_SERIAL TRUE )

# The frame of the GPU memory residency is one paint of one view: two views in turn, and stereo (#112)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The views are shown on the screen: the test needs real paints.
add_executable( TestWindowGPUResidency
    TestWindowGPUResidency.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowGPUResidency PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowGPUResidency
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowGPUResidency
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowGPUResidency COMMAND TestWindowGPUResidency )
# windows on the screen: never in parallel with another test
set_tests_properties( TestWindowGPUResidency PROPERTIES RUN_SERIAL TRUE )

# Control of the first wait of the "priority change" cases (#268): with room for both objects the waited residency never
# comes, and the test must fail at the wait, with the message of the wait. A wait with a dropped result does not.
add_test( NAME TestWindowGPUResidencySettleWaitControl
    COMMAND ${CMAKE_COMMAND}
        -DTEST_PROGRAM=$<TARGET_FILE:TestWindowGPUResidency>
        -DFUNCTION=priorityChangeSettlesWithoutInput
        "-DMESSAGE=the first residency did not come in [0-9]+ ms"
        -DOUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/TestWindowGPUResidencySettleWaitControl.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestFailsAt.cmake
)
set_tests_properties( TestWindowGPUResidencySettleWaitControl PROPERTIES
    ENVIRONMENT "CC_TEST_SETTLE_WAIT_CONTROL=1"
    RUN_SERIAL TRUE
)

# Controls of CheckTestFailsAt.cmake: it refuses a function that passes, and a failure with another message
# (cmake breaks the line of the message at a space that depends on the length of the names)
add_test( NAME TestCheckTestFailsAtPassControl
    COMMAND ${CMAKE_COMMAND}
        -DTEST_PROGRAM=$<TARGET_FILE:TestWindowGPUResidency>
        -DFUNCTION=priorityChangeSettlesWithoutInput
        "-DMESSAGE=the first residency did not come in [0-9]+ ms"
        -DOUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/TestCheckTestFailsAtPassControl.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestFailsAt.cmake
)
set_tests_properties( TestCheckTestFailsAtPassControl PROPERTIES
    PASS_REGULAR_EXPRESSION "passed,[ \r\n]+but[ \r\n]+it[ \r\n]+must[ \r\n]+fail"
    RUN_SERIAL TRUE
)

add_test( NAME TestCheckTestFailsAtMessageControl
    COMMAND ${CMAKE_COMMAND}
        -DTEST_PROGRAM=$<TARGET_FILE:TestWindowGPUResidency>
        -DFUNCTION=priorityChangeSettlesWithoutInput
        "-DMESSAGE=a message that the test never prints"
        -DOUT_FILE=${CMAKE_CURRENT_BINARY_DIR}/TestCheckTestFailsAtMessageControl.txt
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestFailsAt.cmake
)
set_tests_properties( TestCheckTestFailsAtMessageControl PROPERTIES
    ENVIRONMENT "CC_TEST_SETTLE_WAIT_CONTROL=1"
    PASS_REGULAR_EXPRESSION "failed,[ \r\n]+but[ \r\n]+not[ \r\n]+with[ \r\n]+the[ \r\n]+expected[ \r\n]+message"
    RUN_SERIAL TRUE
)

# View volume from the projection matrix, and the fov and focal conversions (no GL context)
add_executable( TestViewVolume
    TestViewVolume.cpp
)

set_target_properties( TestViewVolume PROPERTIES AUTOMOC ON )

target_link_libraries( TestViewVolume
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestViewVolume COMMAND TestViewVolume )

# Locked rotation angles from a view matrix: the inverse of ccGLUtils::GenerateViewMat (no GL context)
add_executable( TestLockedAngles
    TestLockedAngles.cpp
)

set_target_properties( TestLockedAngles PROPERTIES AUTOMOC ON )

target_link_libraries( TestLockedAngles
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestLockedAngles COMMAND TestLockedAngles )

# Ray fit, pixel, depth window, hit acceptance and cursor pixel of the painted frame (no GL context)
add_executable( TestPaintedFrameHit
    TestPaintedFrameHit.cpp
)

set_target_properties( TestPaintedFrameHit PROPERTIES AUTOMOC ON )

target_link_libraries( TestPaintedFrameHit
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestPaintedFrameHit COMMAND TestPaintedFrameHit )

# Hit test of the last painted frame, view volume and cursor position of a 3D view
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowHit
    TestWindowHit.cpp
)

set_target_properties( TestWindowHit PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowHit
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowHit
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowHit COMMAND TestWindowHit )

# The sphere of the pivot symbol draws from GPU buffers; the display list is its backup (#210)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowPivotSymbol
    TestWindowPivotSymbol.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowPivotSymbol PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowPivotSymbol
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowPivotSymbol
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowPivotSymbol COMMAND TestWindowPivotSymbol )

# The "Refresh GPU cache" command reaches the GPU caches of the objects of every DB, of the views and of the process helpers (#33)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The views are not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowRefreshGPUCache
    TestWindowRefreshGPUCache.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowRefreshGPUCache PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowRefreshGPUCache
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowRefreshGPUCache
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowRefreshGPUCache COMMAND TestWindowRefreshGPUCache )
