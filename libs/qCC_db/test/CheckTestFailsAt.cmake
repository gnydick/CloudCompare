# Runs one function of a QTest program, and fails when the function does not fail with the expected message.
# Run: cmake -DTEST_PROGRAM=<program> -DFUNCTION=<test function> -DMESSAGE=<regex of the failure message>
#      [-DDATA_TAG=<data row>] [-DEXPECT_XPASS=1] -P CheckTestFailsAt.cmake
# The script reads the QTest text that the program prints. The environment of the run is the one of the caller: a
# control sets its switch with the ENVIRONMENT test property, and the folder of the test gives the switch that makes
# QTest print with no console window (#27, cmake/QTestDetail.cmake). A run by hand: set QT_FORCE_STDERR_LOGGING=1.
# DATA_TAG: one data row of the function (letters, digits and spaces only: it is a part of a regex). The run is that
# row only, and the failure must be the one of that row.
# A test that is skipped (QSKIP: a GL test on a machine with no GL context, in the function or in initTestCase) did
# not run: the script then prints "the control is skipped too" and ends with no error. cc_add_control_test makes
# ctest skip a test with that text (SKIP_REGULAR_EXPRESSION).
# The function that adds such a test: cc_add_control_test (ControlTests.cmake).

if( NOT TEST_PROGRAM OR NOT FUNCTION OR NOT MESSAGE )
    message( FATAL_ERROR "CheckTestFailsAt: TEST_PROGRAM, FUNCTION and MESSAGE are necessary" )
endif()

set( run "${FUNCTION}" )
if( DATA_TAG )
    set( run "${FUNCTION}:${DATA_TAG}" )
endif()

execute_process(
    COMMAND "${TEST_PROGRAM}" "${run}"
    OUTPUT_VARIABLE text
    RESULT_VARIABLE result
)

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
# the line of the failure: "FAIL!", or, with EXPECT_XPASS only, "XPASS": a check that passed under QEXPECT_FAIL (the
# failure that the function expects did not come). With no EXPECT_XPASS an XPASS line is no failure of the control: in
# a function that expects the failure of a check, the pass of that check would say that the fault did not show
set( kind "FAIL!" )
if( EXPECT_XPASS )
    set( kind "XPASS" )
endif()
if( NOT text MATCHES "${kind}  : [^\n]*::${FUNCTION}[(]${DATA_TAG}[)] [^\n]*${MESSAGE}" )
    message( FATAL_ERROR "CheckTestFailsAt: '${run}' failed, but not with the expected message (${MESSAGE}):\n${text}" )
endif()
message( STATUS "CheckTestFailsAt: '${run}' failed with the expected message (${MESSAGE})" )
