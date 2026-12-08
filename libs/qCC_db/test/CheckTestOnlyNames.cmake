# Fails when a product source file has a name that is for test code only.
# Run: cmake -DROOT=<source root> -DNAME=<name> -DALLOWED=<file that declares the name, from the root> -P CheckTestOnlyNames.cmake
# A product source file is a C++ file of libs, qCC, ccViewer or plugins that is not in a 'test' folder.

if( NOT ROOT OR NOT NAME OR NOT ALLOWED )
    message( FATAL_ERROR "CheckTestOnlyNames: ROOT, NAME and ALLOWED are necessary" )
endif()

set( scanned 0 )
set( offenders "" )
foreach( top libs qCC ccViewer plugins )
    file( GLOB_RECURSE files RELATIVE "${ROOT}"
        "${ROOT}/${top}/*.h" "${ROOT}/${top}/*.hpp" "${ROOT}/${top}/*.inl"
        "${ROOT}/${top}/*.cpp" "${ROOT}/${top}/*.cc" "${ROOT}/${top}/*.cxx" )
    foreach( file IN LISTS files )
        if( file MATCHES "(^|/)test/" OR file STREQUAL ALLOWED )
            continue()
        endif()
        math( EXPR scanned "${scanned} + 1" )
        file( STRINGS "${ROOT}/${file}" hits REGEX "${NAME}" LIMIT_COUNT 1 )
        if( hits )
            list( APPEND offenders "${file}" )
        endif()
    endforeach()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckTestOnlyNames: no product source file under ${ROOT}" )
endif()
if( offenders )
    message( FATAL_ERROR "CheckTestOnlyNames: '${NAME}' is for test code only, but these product files have it: ${offenders}" )
endif()
message( STATUS "CheckTestOnlyNames: '${NAME}' is in no product file (${scanned} files read)" )
