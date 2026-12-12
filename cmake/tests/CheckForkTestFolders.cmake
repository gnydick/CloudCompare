# Fails when a CMakeLists.txt makes Qt tests and is not a test folder of the fork (#268, #27).
# Run: cmake -DROOT=<source root> -DUPSTREAM=<files of upstream tests, from the root, with ',' between them, or 'none'>
#      -P CheckForkTestFolders.cmake
# What the check reads: each CMakeLists.txt of libs, qCC, ccViewer and plugins that names Qt6::Test must have a call of
# cc_fork_test_folder (cmake/ForkTestFolder.cmake): the call gives the rules of the fork to the tests of the folder.
# A call of one rule only (cc_dropped_result_is_error_from_here, cc_qtest_detail_from_here) is not enough.
# An 'extern' or 'contrib' folder holds the code of other projects: the check does not read it. The files of UPSTREAM
# hold upstream tests: they keep the upstream behaviour.
# What the check does not read: the place of the call in the file (a target above the call does not get the dropped
# result error; the probe tests of the call show what the folder gets), and a test that does not name Qt6::Test.

if( NOT ROOT OR NOT UPSTREAM )
    message( FATAL_ERROR "CheckForkTestFolders: ROOT and UPSTREAM are necessary" )
endif()
string( REPLACE "," ";" upstream "${UPSTREAM}" )

set( scanned 0 )
set( offenders "" )
foreach( top libs qCC ccViewer plugins )
    file( GLOB_RECURSE files RELATIVE "${ROOT}" "${ROOT}/${top}/CMakeLists.txt" )
    foreach( file IN LISTS files )
        if( file MATCHES "(^|/)(extern|contrib)/" OR file IN_LIST upstream )
            continue()
        endif()
        file( STRINGS "${ROOT}/${file}" tests REGEX "Qt6::Test" LIMIT_COUNT 1 )
        if( NOT tests )
            continue()
        endif()
        math( EXPR scanned "${scanned} + 1" )
        file( STRINGS "${ROOT}/${file}" calls REGEX "^[ \t]*cc_fork_test_folder[ \t]*[(]" LIMIT_COUNT 1 )
        if( NOT calls )
            list( APPEND offenders "${file}" )
        endif()
    endforeach()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckForkTestFolders: no CMakeLists.txt with Qt tests under ${ROOT}" )
endif()
if( offenders )
    message( FATAL_ERROR "CheckForkTestFolders: these files make Qt tests with no call of cc_fork_test_folder: ${offenders}" )
endif()
message( STATUS "CheckForkTestFolders: each CMakeLists.txt with Qt tests is a test folder of the fork (${scanned} files read)" )
