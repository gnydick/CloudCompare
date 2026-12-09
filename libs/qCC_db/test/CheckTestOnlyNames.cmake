# Fails when a product source file has a name that is for test code only, or a name that no product code has.
# Run: cmake -DROOT=<source root> -DNAME=<name> -DALLOWED=<files that declare the name> -P CheckTestOnlyNames.cmake
# ALLOWED: the files that can have the name, as paths from the root, with a comma between them. 'none': no file can have it.
# A product source file is a C++ file of libs, qCC, ccViewer or plugins that is not in a 'test' folder (SourceFiles.cmake).

if( NOT ROOT OR NOT NAME OR NOT ALLOWED )
    message( FATAL_ERROR "CheckTestOnlyNames: ROOT, NAME and ALLOWED are necessary" )
endif()

if( ALLOWED STREQUAL "none" )
    set( allowed "" )
else()
    string( REPLACE "," ";" allowed "${ALLOWED}" )
endif()

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" product files )

set( scanned 0 )
set( offenders "" )
foreach( file IN LISTS files )
    if( file IN_LIST allowed )
        continue()
    endif()
    math( EXPR scanned "${scanned} + 1" )
    file( STRINGS "${ROOT}/${file}" hits REGEX "${NAME}" LIMIT_COUNT 1 )
    if( hits )
        list( APPEND offenders "${file}" )
    endif()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckTestOnlyNames: no product source file under ${ROOT}" )
endif()
if( offenders )
    message( FATAL_ERROR "CheckTestOnlyNames: '${NAME}' is not for product code, but these product files have it: ${offenders}" )
endif()
message( STATUS "CheckTestOnlyNames: '${NAME}' is in no product file (${scanned} files read)" )
