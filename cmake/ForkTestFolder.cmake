# A test folder of the fork: one call gives the rules of the fork to the targets and the tests of the folder.
#
# cc_fork_test_folder( <id> )
#   Call it in a CMakeLists.txt that makes tests of the fork, above the targets of the fork. The rules:
#   - a dropped [[nodiscard]] result is an error in each target that the folder makes after the call (#268,
#     cc_dropped_result_is_error_from_here, cmake/DroppedResultAsError.cmake);
#   - ctest shows the QTest text of each failing test of the folder (#27, cc_qtest_detail_from_here,
#     cmake/QTestDetail.cmake).
#   A new rule for the tests of the fork goes here: the folders need no new line.
#   For one target or one test of the fork in a folder of upstream tests: cc_dropped_result_is_error_for and
#   cc_qtest_detail_for_tests.
# Test CMakeListsWithQtTestsAreForkTestFolders (cmake/tests/CheckForkTestFolders.cmake) names each CMakeLists.txt that
# makes Qt tests with no call of cc_fork_test_folder.

include( ${CMAKE_CURRENT_LIST_DIR}/DroppedResultAsError.cmake )
include( ${CMAKE_CURRENT_LIST_DIR}/QTestDetail.cmake )

function( cc_fork_test_folder id )
    cc_dropped_result_is_error_from_here( ${id} )
    cc_qtest_detail_from_here( ${id} )
endfunction()

if( BUILD_TESTING )
    # Each CMakeLists.txt that makes Qt tests calls cc_fork_test_folder, the upstream ones excepted.
    # The control reads a look-alike with no call, so it shows that the check can fail.
    # The look-alike is made in the build folder: in the source tree, the check itself would read it.
    # The upstream tests: no file of the fork is on this list
    add_test( NAME CMakeListsWithQtTestsAreForkTestFolders
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CMAKE_SOURCE_DIR}
            -DUPSTREAM=libs/qCC_io/test/CMakeLists.txt,qCC/test/CMakeLists.txt,plugins/core/IO/qE57IO/test/CMakeLists.txt,plugins/core/IO/qLASIO/test/CMakeLists.txt
            -P ${CMAKE_CURRENT_LIST_DIR}/tests/CheckForkTestFolders.cmake
    )

    set( CC_FORK_TEST_FOLDER_CONTROL_DIR "${CMAKE_BINARY_DIR}/CMakeListsWithQtTestsAreForkTestFoldersControl" )
    file( WRITE "${CC_FORK_TEST_FOLDER_CONTROL_DIR}/libs/look/test/CMakeLists.txt"
        "add_executable( TestLookAlike TestLookAlike.cpp )\ntarget_link_libraries( TestLookAlike PRIVATE Qt6::Test )\n# cc_fork_test_folder( LookAlike )\n" )
    add_test( NAME CMakeListsWithQtTestsAreForkTestFoldersControl
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CC_FORK_TEST_FOLDER_CONTROL_DIR}
            -DUPSTREAM=none
            -P ${CMAKE_CURRENT_LIST_DIR}/tests/CheckForkTestFolders.cmake
    )
    # (cmake breaks the long line of the message before the file name)
    set_tests_properties( CMakeListsWithQtTestsAreForkTestFoldersControl PROPERTIES
        PASS_REGULAR_EXPRESSION "cc_fork_test_folder:[ \r\n]+libs/look/test/CMakeLists.txt"
    )

    # The control of CheckTestHasQTestDetail.cmake (#27): a test of the top folder, which is no test folder of the
    # fork, has no switch. The check must refuse it.
    cc_add_qtest_switch_check( TestHasQTestDetailControl CMakeListsWithQtTestsAreForkTestFolders )
    set_tests_properties( TestHasQTestDetailControl PROPERTIES
        PASS_REGULAR_EXPRESSION "the[ \r\n]+test[ \r\n]+'CMakeListsWithQtTestsAreForkTestFolders'[ \r\n]+has[ \r\n]+no[ \r\n]+QT_FORCE_STDERR_LOGGING=1"
    )
endif()
