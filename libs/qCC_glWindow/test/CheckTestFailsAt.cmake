# Runs one function of a QTest program, and fails when the function does not fail with the expected message.
# Run: cmake -DTEST_PROGRAM=<program> -DFUNCTION=<test function> -DMESSAGE=<regex of the failure message>
#      -DOUT_FILE=<file for the QTest text> -P CheckTestFailsAt.cmake
# The QTest text goes to OUT_FILE (-o): ctest does not get the text that these programs print (#27).
# The environment of the run is the one of the caller (a control sets its switch with the ENVIRONMENT test property).

if( NOT TEST_PROGRAM OR NOT FUNCTION OR NOT MESSAGE OR NOT OUT_FILE )
    message( FATAL_ERROR "CheckTestFailsAt: TEST_PROGRAM, FUNCTION, MESSAGE and OUT_FILE are necessary" )
endif()

file( REMOVE "${OUT_FILE}" )

execute_process(
    COMMAND "${TEST_PROGRAM}" "${FUNCTION}" -o "${OUT_FILE},txt"
    RESULT_VARIABLE result
)

set( text "" )
if( EXISTS "${OUT_FILE}" )
    file( READ "${OUT_FILE}" text )
endif()

if( result EQUAL 0 )
    message( FATAL_ERROR "CheckTestFailsAt: '${FUNCTION}' passed, but it must fail (${MESSAGE}):\n${text}" )
endif()
if( NOT text MATCHES "FAIL!  : [^\n]*::${FUNCTION}[(][)] [^\n]*${MESSAGE}" )
    message( FATAL_ERROR "CheckTestFailsAt: '${FUNCTION}' failed, but not with the expected message (${MESSAGE}):\n${text}" )
endif()
message( STATUS "CheckTestFailsAt: '${FUNCTION}' failed with the expected message (${MESSAGE})" )
