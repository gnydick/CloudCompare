# A test folder of the fork: one call gives the rules of the fork to the tests of the folder.
#
# cc_fork_test_folder()
#   Call it in a CMakeLists.txt that makes tests of the fork, above the targets of the fork. The rule:
#   - ctest shows the QTest text of each failing test of the folder (#27, cc_qtest_detail_from_here,
#     cmake/QTestDetail.cmake).
#   A new rule for the tests of the fork goes here: the folders need no new line.
#   For one test of the fork in a folder of upstream tests: cc_qtest_detail_for_tests.

include( ${CMAKE_CURRENT_LIST_DIR}/QTestDetail.cmake )

function( cc_fork_test_folder )
    cc_qtest_detail_from_here()
endfunction()
