# Fails when a C++ file other than the allowed ones has the name of the environment variable CC_TEST_REQUIRE_GL as a
# text of its own (#79): TestMachine::MustHaveAll (TestMachine.h) is the one reader of the variable.
# Run: cmake -DROOT=<source root> -DALLOWED=<files that can have it> -P CheckRequireGLReader.cmake
# ALLOWED: paths from the root, with a comma between them.
# The files: the C++ files of libs, qCC, ccViewer and plugins, product and test (SourceFiles.cmake).
# What the check reads: "CC_TEST_REQUIRE_GL" with its two quotes, on one line: the argument of qgetenv, of getenv, of
# qEnvironmentVariable and of the like. A comment with that text fails too.
# What the check does not read: a name that is built from parts or comes from a macro, a longer text with the name
# in it (the text of an answer), and a CMake file (CheckTestWithoutDesktop.cmake sets the variable for a run).

if( NOT ROOT OR NOT ALLOWED )
    message( FATAL_ERROR "CheckRequireGLReader: ROOT and ALLOWED are necessary" )
endif()

string( REPLACE "," ";" allowed "${ALLOWED}" )

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" product productFiles )
cc_source_files( "${ROOT}" test testFiles )

set( scanned 0 )
set( offenders "" )
foreach( file IN LISTS productFiles testFiles )
    if( file IN_LIST allowed )
        continue()
    endif()
    math( EXPR scanned "${scanned} + 1" )
    file( STRINGS "${ROOT}/${file}" hits REGEX "\"CC_TEST_REQUIRE_GL\"" LIMIT_COUNT 1 )
    if( hits )
        list( APPEND offenders "${file}" )
    endif()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckRequireGLReader: no source file under ${ROOT}" )
endif()
if( offenders )
    message( FATAL_ERROR "CheckRequireGLReader: the name of CC_TEST_REQUIRE_GL is for TestMachine::MustHaveAll only (${ALLOWED}), but these files have it: ${offenders}" )
endif()
message( STATUS "CheckRequireGLReader: no other file has the name of CC_TEST_REQUIRE_GL (${scanned} files read)" )
