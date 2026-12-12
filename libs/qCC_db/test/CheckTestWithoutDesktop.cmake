# Runs a QTest program on a machine with no desktop, and fails when the program does not give the answer of
# TestMachine (TestMachine.h, #79): each test function that needs a desktop or an OpenGL context is skipped with the
# text of the lack, or fails with that text when CC_TEST_REQUIRE_GL is 1. No function fails for another reason.
# Run: cmake -DTEST_PROGRAM=<program> -DREQUIRED=<0|1> -DANSWER=<regex of the text of the lack>
#      -P CheckTestWithoutDesktop.cmake
# The machine with no desktop: the run has QT_QPA_PLATFORM=offscreen, the Qt platform that shows no window on a
# screen. On Windows that platform has no OpenGL context either. The run has CC_TEST_REQUIRE_GL=<REQUIRED> and no
# CC_TEST_CONTROL. The rest of the environment is the one of the caller: the folder of the test gives the switch that
# makes QTest print with no console window (#27, cmake/QTestDetail.cmake). A run by hand: set QT_FORCE_STDERR_LOGGING=1.
# REQUIRED=0: no function fails, and one function at least is skipped with ANSWER.
# REQUIRED=1: one function at least fails with ANSWER and ", and CC_TEST_REQUIRE_GL is 1", and no function fails
#             with another text.
# Unchecked here: a machine with no desktop of another kind (a Linux machine with no display server: Qt stops the
# program before the first test function).
# The function that adds such tests: cc_add_no_desktop_tests (NoDesktopTests.cmake).

if( NOT TEST_PROGRAM OR NOT DEFINED REQUIRED OR NOT ANSWER )
    message( FATAL_ERROR "CheckTestWithoutDesktop: TEST_PROGRAM, REQUIRED and ANSWER are necessary" )
endif()

set( ENV{QT_QPA_PLATFORM} offscreen )
set( ENV{CC_TEST_REQUIRE_GL} ${REQUIRED} )
unset( ENV{CC_TEST_CONTROL} )

execute_process(
    COMMAND "${TEST_PROGRAM}"
    OUTPUT_VARIABLE text
    ERROR_VARIABLE text
    RESULT_VARIABLE result
)

get_filename_component( name "${TEST_PROGRAM}" NAME_WE )

# the lines of the failures (a ';' of the text would cut a line in two: no check here reads past the function name
# and the start of the message, so '[' and ';' are taken out first)
string( REGEX REPLACE "[][;]" "." lines "${text}" )
string( REGEX MATCHALL "FAIL!  : [^\n]*" failures "${lines}" )
string( REGEX MATCHALL "SKIP   : [^\n]*" skips "${lines}" )

if( REQUIRED )
    set( answered 0 )
    foreach( failure IN LISTS failures )
        if( failure MATCHES "${ANSWER}[^\n]*, and CC_TEST_REQUIRE_GL is 1" )
            math( EXPR answered "${answered} + 1" )
        else()
            message( FATAL_ERROR "CheckTestWithoutDesktop: with no desktop and CC_TEST_REQUIRE_GL=1, '${name}' has a failure with another text than the answer (${ANSWER}):\n${text}" )
        endif()
    endforeach()
    if( answered EQUAL 0 )
        message( FATAL_ERROR "CheckTestWithoutDesktop: with no desktop and CC_TEST_REQUIRE_GL=1, '${name}' did not fail with the answer (${ANSWER}):\n${text}" )
    endif()
    if( result EQUAL 0 )
        message( FATAL_ERROR "CheckTestWithoutDesktop: with no desktop and CC_TEST_REQUIRE_GL=1, '${name}' printed a failure, but its result is 0:\n${text}" )
    endif()
    message( STATUS "CheckTestWithoutDesktop: with no desktop and CC_TEST_REQUIRE_GL=1, '${name}' failed with the answer in ${answered} functions (${ANSWER})" )
else()
    if( failures )
        message( FATAL_ERROR "CheckTestWithoutDesktop: with no desktop, '${name}' fails, but it must skip (${ANSWER}):\n${text}" )
    endif()
    if( NOT result EQUAL 0 )
        message( FATAL_ERROR "CheckTestWithoutDesktop: with no desktop, '${name}' ended with the result '${result}', but it must skip (${ANSWER}):\n${text}" )
    endif()
    set( answered 0 )
    foreach( skip IN LISTS skips )
        if( skip MATCHES "${ANSWER}" )
            math( EXPR answered "${answered} + 1" )
        endif()
    endforeach()
    if( answered EQUAL 0 )
        message( FATAL_ERROR "CheckTestWithoutDesktop: with no desktop, '${name}' was not skipped with the answer (${ANSWER}):\n${text}" )
    endif()
    message( STATUS "CheckTestWithoutDesktop: with no desktop, '${name}' was skipped with the answer in ${answered} functions (${ANSWER})" )
endif()
