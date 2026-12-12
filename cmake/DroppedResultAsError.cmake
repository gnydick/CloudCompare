# A dropped [[nodiscard]] result is an error in the code of the fork: its test folders and its own libraries (#268).
# The other targets (qCC, ccViewer, the libraries and plugins with upstream code) keep the warning: upstream code drops results.
#
# cc_dropped_result_is_error_from_here( <id> )
#   Call it in a CMakeLists.txt, above the targets of the fork. Every target that this folder and its sub-folders make
#   after the call gets the error: a new target needs no other line. With BUILD_TESTING, the call also makes two probe
#   targets and two tests (TestDroppedResultRefused_<id>, TestDroppedResultKeptCompiles_<id>): the probes have no flag
#   of their own, so the tests show that the folder gives the error to its targets.
#   A part of cc_fork_test_folder (cmake/ForkTestFolder.cmake): a CMakeLists.txt calls that function, not this one.
# cc_dropped_result_is_error_for( <target>... )
#   For a target of the fork in a folder with upstream targets above and below it. A CMakeLists.txt calls it: such a
#   folder is no test folder of the fork, so cc_fork_test_folder does not fit there.
# cc_add_compile_check_test( <test> <target> <refused|accepted> [<pattern>] )
#   A test that builds <target> and checks what the compiler does with it (libs/qCC_db/test/CheckCompileRefused.cmake).
#   <pattern>: the regex of the diagnostic of a refusal. Without it: the one of a dropped result.
#   No build makes such a target (EXCLUDE_FROM_ALL). The tests build in the build folder: one at a time (RESOURCE_LOCK).

if( MSVC )
    set( CC_DROPPED_RESULT_AS_ERROR /we4834 )
    # a test run does not always have the environment of the compiler: the one of the configuration is kept for it
    file( WRITE "${CMAKE_BINARY_DIR}/CompilerEnvironment.cmake"
        "if( NOT DEFINED ENV{INCLUDE} )\n    set( ENV{INCLUDE} [==[$ENV{INCLUDE}]==] )\nendif()\n" )
else()
    # GCC and Clang (not measured: no build of the fork with them yet)
    set( CC_DROPPED_RESULT_AS_ERROR -Werror=unused-result )
    file( WRITE "${CMAKE_BINARY_DIR}/CompilerEnvironment.cmake" "" )
endif()
set( CC_DROPPED_RESULT_PATTERN "C4834|unused-result|nodiscard" )
set( CC_DROPPED_RESULT_PROBE "${CMAKE_CURRENT_LIST_DIR}/tests/DroppedResultProbe.cpp" )
set( CC_CHECK_COMPILE_REFUSED "${CMAKE_CURRENT_LIST_DIR}/../libs/qCC_db/test/CheckCompileRefused.cmake" )

function( cc_add_compile_check_test name target expect )
    set( pattern "${CC_DROPPED_RESULT_PATTERN}" )
    if( ARGC GREATER 3 )
        set( pattern "${ARGV3}" )
    endif()
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DBUILD_DIR=${CMAKE_BINARY_DIR}
            -DPROBE=${target}
            -DEXPECT=${expect}
            "-DPATTERN=${pattern}"
            -DENV_FILE=${CMAKE_BINARY_DIR}/CompilerEnvironment.cmake
            -P ${CC_CHECK_COMPILE_REFUSED}
    )
    set_tests_properties( ${name} PROPERTIES RESOURCE_LOCK BuildFolder )
endfunction()

function( cc_dropped_result_is_error_from_here id )
    add_compile_options( ${CC_DROPPED_RESULT_AS_ERROR} )
    if( BUILD_TESTING )
        add_library( DroppedResultProbe_${id}_Drop OBJECT EXCLUDE_FROM_ALL "${CC_DROPPED_RESULT_PROBE}" )
        target_compile_definitions( DroppedResultProbe_${id}_Drop PRIVATE CC_PROBE_DROP=1 )
        add_library( DroppedResultProbe_${id}_Kept OBJECT EXCLUDE_FROM_ALL "${CC_DROPPED_RESULT_PROBE}" )
        target_compile_definitions( DroppedResultProbe_${id}_Kept PRIVATE CC_PROBE_DROP=0 )
        cc_add_compile_check_test( TestDroppedResultRefused_${id} DroppedResultProbe_${id}_Drop refused )
        cc_add_compile_check_test( TestDroppedResultKeptCompiles_${id} DroppedResultProbe_${id}_Kept accepted )
    endif()
endfunction()

function( cc_dropped_result_is_error_for )
    foreach( target IN LISTS ARGN )
        target_compile_options( ${target} PRIVATE ${CC_DROPPED_RESULT_AS_ERROR} )
    endforeach()
endfunction()

if( BUILD_TESTING )
    # cc_dropped_result_is_error_for gives the error to a target: the top folder gives no flag to these probes
    add_library( DroppedResultProbe_ForTarget_Drop OBJECT EXCLUDE_FROM_ALL "${CC_DROPPED_RESULT_PROBE}" )
    target_compile_definitions( DroppedResultProbe_ForTarget_Drop PRIVATE CC_PROBE_DROP=1 )
    add_library( DroppedResultProbe_ForTarget_Kept OBJECT EXCLUDE_FROM_ALL "${CC_DROPPED_RESULT_PROBE}" )
    target_compile_definitions( DroppedResultProbe_ForTarget_Kept PRIVATE CC_PROBE_DROP=0 )
    cc_dropped_result_is_error_for( DroppedResultProbe_ForTarget_Drop DroppedResultProbe_ForTarget_Kept )
    cc_add_compile_check_test( TestDroppedResultRefused_ForTarget DroppedResultProbe_ForTarget_Drop refused )
    cc_add_compile_check_test( TestDroppedResultKeptCompiles_ForTarget DroppedResultProbe_ForTarget_Kept accepted )
endif()
