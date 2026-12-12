# Fails when a test does not have the switch that makes QTest print its text with no console window (#27).
# Run: cmake -DCTEST=<ctest> -DTEST_DIR=<build folder of the test> -DTEST_NAME=<name of the test> -DWORK_DIR=<folder>
#      -DSWITCH=<NAME=value> [-DCONFIG=<configuration>] -P CheckTestHasQTestDetail.cmake
# The script reads the test from ctest (--show-only: no test runs): the ENVIRONMENT property of the test must have
# SWITCH. ctest reads the test file of TEST_DIR from WORK_DIR: --show-only writes a log file too, and it must not go
# to the build folder. The check reads a property, so it gives the same answer with a console window and with none. What it does not read: whether the program prints (TestCtestShowsQTestDetail_<id> reads that).

if( NOT CTEST OR NOT TEST_DIR OR NOT TEST_NAME OR NOT WORK_DIR OR NOT SWITCH )
    message( FATAL_ERROR "CheckTestHasQTestDetail: CTEST, TEST_DIR, TEST_NAME, WORK_DIR and SWITCH are necessary" )
endif()

file( REMOVE_RECURSE "${WORK_DIR}" )
file( WRITE "${WORK_DIR}/CTestTestfile.cmake" "subdirs( [==[${TEST_DIR}]==] )\n" )

set( configuration "" )
if( CONFIG )
    set( configuration -C "${CONFIG}" )
endif()

execute_process(
    COMMAND "${CTEST}" --show-only=json-v1 -R "^${TEST_NAME}$" ${configuration}
    WORKING_DIRECTORY "${WORK_DIR}"
    OUTPUT_VARIABLE json
    RESULT_VARIABLE result
)
if( NOT result EQUAL 0 )
    message( FATAL_ERROR "CheckTestHasQTestDetail: ctest gave no list of tests of ${TEST_DIR} (${result})" )
endif()

string( JSON count LENGTH "${json}" tests )
if( NOT count EQUAL 1 )
    message( FATAL_ERROR "CheckTestHasQTestDetail: ${count} tests with the name '${TEST_NAME}' in ${TEST_DIR}, 1 is necessary" )
endif()
string( JSON name GET "${json}" tests 0 name )
if( NOT name STREQUAL TEST_NAME )
    message( FATAL_ERROR "CheckTestHasQTestDetail: ctest gave the test '${name}', not '${TEST_NAME}'" )
endif()

set( found FALSE )
string( JSON properties ERROR_VARIABLE none LENGTH "${json}" tests 0 properties )
if( properties )
    math( EXPR last "${properties} - 1" )
    foreach( index RANGE ${last} )
        string( JSON property GET "${json}" tests 0 properties ${index} name )
        if( NOT property STREQUAL "ENVIRONMENT" )
            continue()
        endif()
        string( JSON values LENGTH "${json}" tests 0 properties ${index} value )
        math( EXPR lastValue "${values} - 1" )
        foreach( valueIndex RANGE ${lastValue} )
            string( JSON value GET "${json}" tests 0 properties ${index} value ${valueIndex} )
            if( value STREQUAL SWITCH )
                set( found TRUE )
            endif()
        endforeach()
    endforeach()
endif()

if( NOT found )
    message( FATAL_ERROR "CheckTestHasQTestDetail: the test '${TEST_NAME}' has no ${SWITCH} in its ENVIRONMENT property: ctest shows no QTest text for it with no console window" )
endif()
message( STATUS "CheckTestHasQTestDetail: the test '${TEST_NAME}' has ${SWITCH}" )
