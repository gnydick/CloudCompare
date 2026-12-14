# ctest shows the QTest text of a failing test of the fork (#27).
# The cause: with no console window (a run from an IDE, an agent, a git hook or a service), the plain logger of QTest
# on Windows sends its text to the debugger only, not to stdout (QPlainTestLogger::outputMessage, Qt 6.11). ctest then
# shows "***Failed" and no text. With QT_FORCE_STDERR_LOGGING=1 in the environment, QTest prints to stdout.
#
# cc_qtest_detail_from_here()
#   Call it in a CMakeLists.txt that makes tests of the fork.
#   Each test that the folder makes below the call gets QT_FORCE_STDERR_LOGGING=1 in its ENVIRONMENT property: a
#   test that a function adds too, and a cmake script test (a program that the script runs gets the environment of
#   the script). A new test needs no other line. A test above the call keeps the upstream output: in a folder with
#   upstream tests, the call is below them. The tests of a sub-folder do not get it: a sub-folder with tests has
#   its own call.
#   A part of cc_fork_test_folder (cmake/ForkTestFolder.cmake): a CMakeLists.txt calls that function, not this one.
# cc_qtest_detail_for_tests( <test>... )
#   For a test with test functions of the fork in a folder of upstream tests. A CMakeLists.txt calls it, below the
#   add_test of the test: such a folder is no test folder of the fork, so cc_fork_test_folder does not fit there.
#   The test gets the switch. The other tests of the folder keep the upstream output.

set( CC_QTEST_DETAIL_SWITCH "QT_FORCE_STDERR_LOGGING=1" )

function( cc_qtest_detail_for_tests )
    if( NOT BUILD_TESTING )
        return()
    endif()
    foreach( test IN LISTS ARGN )
        set_property( TEST ${test} APPEND PROPERTY ENVIRONMENT "${CC_QTEST_DETAIL_SWITCH}" )
    endforeach()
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

function( cc_qtest_detail_from_here )
    if( NOT BUILD_TESTING )
        return()
    endif()

    # A call at the end of the folder (cmake 3.19): no test of the folder is made after it, and no later line of the
    # folder can set the ENVIRONMENT property of a test again. With an older cmake, the tests keep the upstream
    # output.
    if( CMAKE_VERSION VERSION_GREATER_EQUAL 3.19 )
        # the tests above the call (upstream tests of a folder with both) keep the upstream output
        get_property( above DIRECTORY PROPERTY TESTS )
        set_property( DIRECTORY PROPERTY CC_QTEST_DETAIL_TESTS_ABOVE "${above}" )
        cmake_language( DEFER CALL cc_qtest_detail_for_tests_of_folder )
    else()
        message( WARNING "cmake ${CMAKE_VERSION}: ctest shows no QTest text for a failing test of ${CMAKE_CURRENT_SOURCE_DIR} when there is no console window (cmake 3.19 is necessary)" )
    endif()

endfunction()
