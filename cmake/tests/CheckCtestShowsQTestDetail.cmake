# Fails when ctest does not show the QTest text of a failing test (#27).
# Run: cmake -DCTEST=<ctest> -DTEST_DIR=<build folder of the test> -DTEST_NAME=<name of the test> -DWORK_DIR=<folder>
#      -DPROBE_SOURCE=<QTestDetailProbe.cpp> [-DCONFIG=<configuration>] -P CheckCtestShowsQTestDetail.cmake
# TEST_NAME is a test of QTestDetailProbe: the script makes it fail (CC_QTEST_DETAIL_PROBE=fail) and runs it through ctest
# with --output-on-failure. ctest reads the test from the test file of TEST_DIR, so the test has the properties that
# its folder gave it. The run is in WORK_DIR: the files that ctest writes do not go to the build folder.
# The output of ctest must have the "FAIL!" line of QTest, with the message, and the file and the line of the failure.
# The line number comes from the source of the probe (the line with "the-failure-line").
# The switches of Qt that give the text are removed from the environment of the run: only the properties of TEST_NAME can
# give them. What the script cannot remove: a console window. With one (a run from a terminal), Qt prints the text
# with no switch, so the check passes there for a test with no property.

if( NOT CTEST OR NOT TEST_DIR OR NOT TEST_NAME OR NOT WORK_DIR OR NOT PROBE_SOURCE )
    message( FATAL_ERROR "CheckCtestShowsQTestDetail: CTEST, TEST_DIR, TEST_NAME, WORK_DIR and PROBE_SOURCE are necessary" )
endif()

file( READ "${PROBE_SOURCE}" source )
string( FIND "${source}" "// the-failure-line" position )
if( position EQUAL -1 )
    message( FATAL_ERROR "CheckCtestShowsQTestDetail: no 'the-failure-line' in ${PROBE_SOURCE}" )
endif()
string( SUBSTRING "${source}" 0 ${position} above )
string( REGEX REPLACE "[^\n]" "" lineEnds "${above}" )
string( LENGTH "${lineEnds}" line )
math( EXPR line "${line} + 1" )

file( REMOVE_RECURSE "${WORK_DIR}" )
file( WRITE "${WORK_DIR}/CTestTestfile.cmake" "subdirs( [==[${TEST_DIR}]==] )\n" )

set( ENV{CC_QTEST_DETAIL_PROBE} fail )
unset( ENV{QT_FORCE_STDERR_LOGGING} )
unset( ENV{QT_ASSUME_STDERR_HAS_CONSOLE} )
unset( ENV{QT_LOGGING_TO_CONSOLE} )

set( configuration "" )
if( CONFIG )
    set( configuration -C "${CONFIG}" )
endif()

execute_process(
    COMMAND "${CTEST}" -R "^${TEST_NAME}$" --output-on-failure ${configuration}
    WORKING_DIRECTORY "${WORK_DIR}"
    OUTPUT_VARIABLE text
    ERROR_VARIABLE text
    RESULT_VARIABLE result
)

# the probe ran, alone, and it failed: with no failure, ctest has no detail to show
if( result EQUAL 0 OR NOT text MATCHES "1/1 Test +#[0-9]+: ${TEST_NAME} [^\n]*Failed" )
    message( FATAL_ERROR "CheckCtestShowsQTestDetail: the test '${TEST_NAME}' did not run and fail in ctest:\n${text}" )
endif()
if( NOT text MATCHES "FAIL!  : QTestDetailProbe::failsOnDemand[(][)] [^\n]*the probe fails on purpose"
    OR NOT text MATCHES "QTestDetailProbe[.]cpp[(:]${line}[^0-9]" )
    message( FATAL_ERROR "CheckCtestShowsQTestDetail: ctest shows no QTest detail for the failing test '${TEST_NAME}' (the FAIL! line and QTestDetailProbe.cpp, line ${line}):\n${text}" )
endif()
message( STATUS "CheckCtestShowsQTestDetail: ctest shows the QTest detail of the failing test '${TEST_NAME}' (QTestDetailProbe.cpp, line ${line})" )
