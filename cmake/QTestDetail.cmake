# ctest shows the QTest text of a failing test of the fork (#27).
# The cause: with no console window (a run from an IDE, an agent, a git hook or a service), the plain logger of QTest
# on Windows sends its text to the debugger only, not to stdout (QPlainTestLogger::outputMessage, Qt 6.11). ctest then
# shows "***Failed" and no text. With QT_FORCE_STDERR_LOGGING=1 in the environment, QTest prints to stdout.
#
# cc_qtest_detail_from_here( <id> )
#   Call it in a CMakeLists.txt that makes tests of the fork. With BUILD_TESTING, the call makes a probe program
#   (QTestDetailProbe_<id>) and two tests. TestQTestDetailProbe_<id> is the probe as a test of the folder, with no
#   property of its own. TestCtestShowsQTestDetail_<id> makes that test fail in a ctest run of its own, and fails
#   when ctest does not show the QTest text (cmake/tests/CheckCtestShowsQTestDetail.cmake).
#   Each test that the folder makes below the call gets QT_FORCE_STDERR_LOGGING=1 in its ENVIRONMENT property: a
#   test that a function adds too, and a cmake script test (a program that the script runs gets the environment of
#   the script). A new test needs no other line. A test above the call keeps the upstream output: in a folder with
#   upstream tests, the call is below them. The tests of a sub-folder do not get it: a sub-folder with tests has
#   its own call.
#   A part of cc_fork_test_folder (cmake/ForkTestFolder.cmake): a CMakeLists.txt calls that function, not this one.
# cc_qtest_detail_for_tests( <test>... )
#   For a test with test functions of the fork in a folder of upstream tests. A CMakeLists.txt calls it, below the
#   add_test of the test: such a folder is no test folder of the fork, so cc_fork_test_folder does not fit there.
#   The test gets the switch, and the call makes TestHasQTestDetail_<test>: it fails when the test does not have the
#   switch at the end (a later line that sets the ENVIRONMENT property of the test again takes the switch away).
#   The other tests of the folder keep the upstream output.
# The control (TestCtestShowsQTestDetailControl) runs the check on a look-alike: a test of the probe that sends its
# QTest text to a file (-o), so ctest gets none. The check must refuse it. The first call makes the control.

set( CC_QTEST_DETAIL_PROBE "${CMAKE_CURRENT_LIST_DIR}/tests/QTestDetailProbe.cpp" )
set( CC_CHECK_CTEST_SHOWS_QTEST_DETAIL "${CMAKE_CURRENT_LIST_DIR}/tests/CheckCtestShowsQTestDetail.cmake" )

set( CC_CHECK_TEST_HAS_QTEST_DETAIL "${CMAKE_CURRENT_LIST_DIR}/tests/CheckTestHasQTestDetail.cmake" )
set( CC_QTEST_DETAIL_SWITCH "QT_FORCE_STDERR_LOGGING=1" )

# A test that fails when <test>, a test of the folder of the call, does not have the switch
# (cmake/tests/CheckTestHasQTestDetail.cmake)
function( cc_add_qtest_switch_check name test )
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DCTEST=${CMAKE_CTEST_COMMAND}
            -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -DTEST_NAME=${test}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/${name}
            -DSWITCH=${CC_QTEST_DETAIL_SWITCH}
            -DCONFIG=$<CONFIG>
            -P ${CC_CHECK_TEST_HAS_QTEST_DETAIL}
    )
endfunction()

function( cc_qtest_detail_for_tests )
    if( NOT BUILD_TESTING )
        return()
    endif()
    foreach( test IN LISTS ARGN )
        set_property( TEST ${test} APPEND PROPERTY ENVIRONMENT "${CC_QTEST_DETAIL_SWITCH}" )
        cc_add_qtest_switch_check( TestHasQTestDetail_${test} ${test} )
    endforeach()
endfunction()

function( cc_add_qtest_detail_check name test )
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DCTEST=${CMAKE_CTEST_COMMAND}
            -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -DTEST_NAME=${test}
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/${name}
            -DPROBE_SOURCE=${CC_QTEST_DETAIL_PROBE}
            -DCONFIG=$<CONFIG>
            -P ${CC_CHECK_CTEST_SHOWS_QTEST_DETAIL}
    )
endfunction()

# Each test that the folder made below the call of cc_qtest_detail_from_here gets the switch. It runs at the end of
# the CMakeLists.txt of the folder.
function( cc_qtest_detail_for_tests_of_folder )
    get_property( tests DIRECTORY PROPERTY TESTS )
    get_property( above DIRECTORY PROPERTY CC_QTEST_DETAIL_TESTS_ABOVE )
    foreach( test IN LISTS tests )
        if( test IN_LIST above )
            continue()
        endif()
        set_property( TEST ${test} APPEND PROPERTY ENVIRONMENT "${CC_QTEST_DETAIL_SWITCH}" )
    endforeach()
endfunction()

function( cc_qtest_detail_from_here id )
    if( NOT BUILD_TESTING )
        return()
    endif()

    # A call at the end of the folder (cmake 3.19): no test of the folder is made after it, and no later line of the
    # folder can set the ENVIRONMENT property of a test again. With an older cmake, the tests keep the upstream
    # output, and TestCtestShowsQTestDetail_<id> fails on a machine with no console window.
    if( CMAKE_VERSION VERSION_GREATER_EQUAL 3.19 )
        # the tests above the call (upstream tests of a folder with both) keep the upstream output
        get_property( above DIRECTORY PROPERTY TESTS )
        set_property( DIRECTORY PROPERTY CC_QTEST_DETAIL_TESTS_ABOVE "${above}" )
        cmake_language( DEFER CALL cc_qtest_detail_for_tests_of_folder )
    else()
        message( WARNING "cmake ${CMAKE_VERSION}: ctest shows no QTest text for a failing test of ${CMAKE_CURRENT_SOURCE_DIR} when there is no console window (cmake 3.19 is necessary)" )
    endif()

    find_package( Qt6 REQUIRED COMPONENTS Test )
    add_executable( QTestDetailProbe_${id} "${CC_QTEST_DETAIL_PROBE}" )
    set_target_properties( QTestDetailProbe_${id} PROPERTIES AUTOMOC ON )
    target_link_libraries( QTestDetailProbe_${id} PRIVATE Qt6::Test )

    add_test( NAME TestQTestDetailProbe_${id} COMMAND QTestDetailProbe_${id} )
    cc_add_qtest_detail_check( TestCtestShowsQTestDetail_${id} TestQTestDetailProbe_${id} )

    get_property( controlMade GLOBAL PROPERTY CC_QTEST_DETAIL_CONTROL_MADE )
    if( NOT controlMade )
        set_property( GLOBAL PROPERTY CC_QTEST_DETAIL_CONTROL_MADE TRUE )
        # the look-alike and the control write the same file: one at a time
        add_test( NAME QTestDetailFileLookAlike
            COMMAND QTestDetailProbe_${id} -o ${CMAKE_CURRENT_BINARY_DIR}/QTestDetailFileLookAlike.txt,txt )
        cc_add_qtest_detail_check( TestCtestShowsQTestDetailControl QTestDetailFileLookAlike )
        set_tests_properties( TestCtestShowsQTestDetailControl PROPERTIES
            PASS_REGULAR_EXPRESSION "ctest[ \r\n]+shows[ \r\n]+no[ \r\n]+QTest[ \r\n]+detail[ \r\n]+for[ \r\n]+the[ \r\n]+failing[ \r\n]+test[ \r\n]+'QTestDetailFileLookAlike'"
        )
        set_tests_properties( QTestDetailFileLookAlike TestCtestShowsQTestDetailControl PROPERTIES
            RESOURCE_LOCK QTestDetailFileLookAlike
        )
    endif()
endfunction()
