# Fails when a CMakeLists.txt makes Qt tests and does not make a dropped [[nodiscard]] result an error (#268).
# Run: cmake -DROOT=<source root> -DUPSTREAM=<files of upstream tests, from the root, with ',' between them, or 'none'>
#      -P CheckDroppedResultFolders.cmake
# What the check reads: each CMakeLists.txt of libs, qCC, ccViewer and plugins that names Qt6::Test must have a call of
# cc_dropped_result_is_error_from_here (cmake/DroppedResultAsError.cmake). An 'extern' or 'contrib' folder holds the
# code of other projects: the check does not read it. The files of UPSTREAM hold upstream tests: they keep the warning.
# What the check does not read: the place of the call in the file (a target above the call does not get the error;
# the probe tests of the call show that the targets below it get it), and a test that does not name Qt6::Test.

if( NOT ROOT OR NOT UPSTREAM )
    message( FATAL_ERROR "CheckDroppedResultFolders: ROOT and UPSTREAM are necessary" )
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
        file( STRINGS "${ROOT}/${file}" calls REGEX "^[ \t]*cc_dropped_result_is_error_from_here[ \t]*[(]" LIMIT_COUNT 1 )
        if( NOT calls )
            list( APPEND offenders "${file}" )
        endif()
    endforeach()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckDroppedResultFolders: no CMakeLists.txt with Qt tests under ${ROOT}" )
endif()
if( offenders )
    message( FATAL_ERROR "CheckDroppedResultFolders: these files make Qt tests with no call of cc_dropped_result_is_error_from_here: ${offenders}" )
endif()
message( STATUS "CheckDroppedResultFolders: each CMakeLists.txt with Qt tests makes a dropped result an error (${scanned} files read)" )
