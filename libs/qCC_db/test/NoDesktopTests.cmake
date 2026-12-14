# Tests of a test program on a machine with no desktop (#79).
#
# cc_add_no_desktop_tests( <program target> )
#   Adds two tests, which run the program with the Qt platform that shows no window on a screen
#   (CheckTestWithoutDesktop.cmake):
#   <program>WithoutDesktopSkips: with CC_TEST_REQUIRE_GL=0, no function fails, and one at least is skipped with the
#   text of TestMachine (TestMachine.h) for a machine with no desktop;
#   <program>WithoutDesktopFailsWhenRequired: with CC_TEST_REQUIRE_GL=1, the functions fail with that text only.
#   For a program that shows a window on the screen (ShownTestWindow::OnScreen), or that draws (GLTestHarness).
#   The runs show no window: they need no RUN_SERIAL.
# The text is in TestMachine.h only (TestMachine::NoDesktopReasonOf): this file has the regex of its start.

set( CC_CHECK_TEST_WITHOUT_DESKTOP "${CMAKE_CURRENT_LIST_DIR}/CheckTestWithoutDesktop.cmake" )
# The start of the text of TestMachine for the Qt platform 'offscreen'
set( CC_NO_DESKTOP_ANSWER "no desktop: the Qt platform 'offscreen'" )

function( cc_add_no_desktop_check name program required )
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DTEST_PROGRAM=$<TARGET_FILE:${program}>
            -DREQUIRED=${required}
            "-DANSWER=${CC_NO_DESKTOP_ANSWER}"
            -P ${CC_CHECK_TEST_WITHOUT_DESKTOP}
    )
endfunction()

function( cc_add_no_desktop_tests program )
    cc_add_no_desktop_check( ${program}WithoutDesktopSkips ${program} 0 )
    cc_add_no_desktop_check( ${program}WithoutDesktopFailsWhenRequired ${program} 1 )
endfunction()
