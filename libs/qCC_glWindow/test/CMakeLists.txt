find_package(Qt6 REQUIRED COMPONENTS Test)

# Auto-pick of the pivot through the asynchronous depth read of a 3D view (#73)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is shown on the screen: the test needs real paints and buffer swaps.
add_executable( TestWindowAutoPick
    TestWindowAutoPick.cpp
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
# timing asserts (poll time) and a window on the screen: never in parallel with another test
set_tests_properties( TestWindowAutoPick PROPERTIES RUN_SERIAL TRUE )
