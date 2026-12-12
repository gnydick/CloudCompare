# Builds one target (PROBE), and fails when the compiler does not do what is expected with its code.
# Run: cmake -DBUILD_DIR=<build folder> -DPROBE=<target> -DEXPECT=<refused|accepted> -DPATTERN=<regex> [-DENV_FILE=<file>]
#      -P CheckCompileRefused.cmake
# refused: the build must fail, and its output must match PATTERN (the diagnostic that is expected; another failure does not count).
# accepted: the build must succeed.
# ENV_FILE: a CMake file that sets the environment of the compiler when the caller does not have it (MSVC: INCLUDE).

if( NOT BUILD_DIR OR NOT PROBE OR NOT EXPECT OR NOT PATTERN )
    message( FATAL_ERROR "CheckCompileRefused: BUILD_DIR, PROBE, EXPECT and PATTERN are necessary" )
endif()

if( ENV_FILE AND EXISTS "${ENV_FILE}" )
    include( "${ENV_FILE}" )
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --target "${PROBE}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
)

if( EXPECT STREQUAL "accepted" )
    if( NOT result EQUAL 0 )
        message( FATAL_ERROR "CheckCompileRefused: the compiler refused the code of '${PROBE}', but it must accept it:\n${output}" )
    endif()
    message( STATUS "CheckCompileRefused: the compiler accepted the code of '${PROBE}'" )
elseif( EXPECT STREQUAL "refused" )
    if( result EQUAL 0 )
        message( FATAL_ERROR "CheckCompileRefused: the compiler accepted the code of '${PROBE}', but it must refuse it (${PATTERN})" )
    endif()
    if( NOT output MATCHES "${PATTERN}" )
        message( FATAL_ERROR "CheckCompileRefused: the build of '${PROBE}' failed, but not with the expected diagnostic (${PATTERN}):\n${output}" )
    endif()
    message( STATUS "CheckCompileRefused: the compiler refused the code of '${PROBE}' (${PATTERN})" )
else()
    message( FATAL_ERROR "CheckCompileRefused: EXPECT is 'refused' or 'accepted'" )
endif()
