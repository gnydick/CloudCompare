# Runs one function of a QTest program, and fails when the function does not fail with the expected message.
# Run: cmake -DTEST_PROGRAM=<program> -DFUNCTION=<test function> -DMESSAGE=<regex of the failure message>
#      -DOUT_FILE=<file for the QTest text> [-DDATA_TAG=<data row>] -P CheckTestFailsAt.cmake
# The QTest text goes to OUT_FILE (-o): ctest does not get the text that these programs print (#27).
# The environment of the run is the one of the caller (a control sets its switch with the ENVIRONMENT test property).
# DATA_TAG: one data row of the function (letters, digits and spaces only: it is a part of a regex). The run is that
# row only, and the failure must be the one of that row.
# A test that is skipped (QSKIP: a GL test on a machine with no GL context, in the function or in initTestCase) did
# not run: the script then prints "the control is skipped too" and ends with no error. cc_add_control_test makes
# ctest skip a test with that text (SKIP_REGULAR_EXPRESSION).
# The function that adds such a test: cc_add_control_test (ControlTests.cmake).

if( NOT TEST_PROGRAM OR NOT FUNCTION OR NOT MESSAGE OR NOT OUT_FILE )
    message( FATAL_ERROR "CheckTestFailsAt: TEST_PROGRAM, FUNCTION, MESSAGE and OUT_FILE are necessary" )
endif()

file( REMOVE "${OUT_FILE}" )

set( run "${FUNCTION}" )
if( DATA_TAG )
    set( run "${FUNCTION}:${DATA_TAG}" )
endif()

execute_process(
    COMMAND "${TEST_PROGRAM}" "${run}" -o "${OUT_FILE},txt"
    RESULT_VARIABLE result
)

set( text "" )
if( EXISTS "${OUT_FILE}" )
    file( READ "${OUT_FILE}" text )
endif()

if( result EQUAL 0 )
    if( text MATCHES "PASS   : [^\n]*::${FUNCTION}[(]${DATA_TAG}[)]" )
        message( FATAL_ERROR "CheckTestFailsAt: '${run}' passed, but it must fail (${MESSAGE}):\n${text}" )
    endif()
    if( text MATCHES "SKIP   : [^\n]*::(initTestCase|${FUNCTION})[(]" )
        message( STATUS "CheckTestFailsAt: '${run}' was skipped, so the control is skipped too:\n${text}" )
        return()
    endif()
    message( FATAL_ERROR "CheckTestFailsAt: '${run}' did not run, but it must fail (${MESSAGE}):\n${text}" )
endif()
if( NOT text MATCHES "FAIL!  : [^\n]*::${FUNCTION}[(]${DATA_TAG}[)] [^\n]*${MESSAGE}" )
    message( FATAL_ERROR "CheckTestFailsAt: '${run}' failed, but not with the expected message (${MESSAGE}):\n${text}" )
endif()
message( STATUS "CheckTestFailsAt: '${run}' failed with the expected message (${MESSAGE})" )
