# A dropped [[nodiscard]] result is an error in the code of the fork: its test folders and its own libraries (#268).
# The other targets (qCC, ccViewer, the libraries and plugins with upstream code) keep the warning: upstream code drops results.
#
# cc_dropped_result_is_error_from_here( <id> )
#   Call it in a CMakeLists.txt, above the targets of the fork. Every target that this folder and its sub-folders make
#   after the call gets the error: a new target needs no other line. With BUILD_TESTING, the call also makes two probe
#   targets and two tests (TestDroppedResultRefused_<id>, TestDroppedResultKeptCompiles_<id>): the probes have no flag
#   of their own, so the tests show that the folder gives the error to its targets.
# cc_dropped_result_is_error_for( <target>... )
#   For a target of the fork in a folder with upstream targets above and below it.
# cc_add_compile_check_test( <test> <target> <refused|accepted> )
#   A test that builds <target> and checks what the compiler does with it (libs/qCC_db/test/CheckCompileRefused.cmake).
#   No build makes such a target (EXCLUDE_FROM_ALL). The tests build in the build folder: one at a time (RESOURCE_LOCK).
# Test CMakeListsMakeDroppedResultAnError (cmake/tests/CheckDroppedResultFolders.cmake) names each CMakeLists.txt
# that makes Qt tests with no call of the first function.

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
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DBUILD_DIR=${CMAKE_BINARY_DIR}
            -DPROBE=${target}
            -DEXPECT=${expect}
            -DPATTERN=${CC_DROPPED_RESULT_PATTERN}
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

    # Each CMakeLists.txt that makes Qt tests calls cc_dropped_result_is_error_from_here, the upstream ones excepted.
    # The control reads a look-alike with no call, so it shows that the check can fail.
    # The look-alike is made in the build folder: in the source tree, the check itself would read it.
    # The upstream tests: no file of the fork is on this list
    add_test( NAME CMakeListsMakeDroppedResultAnError
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CMAKE_SOURCE_DIR}
            -DUPSTREAM=libs/qCC_io/test/CMakeLists.txt,qCC/test/CMakeLists.txt,plugins/core/IO/qE57IO/test/CMakeLists.txt,plugins/core/IO/qLASIO/test/CMakeLists.txt
            -P ${CMAKE_CURRENT_LIST_DIR}/tests/CheckDroppedResultFolders.cmake
    )

    set( CC_DROPPED_RESULT_CONTROL_DIR "${CMAKE_BINARY_DIR}/CMakeListsMakeDroppedResultAnErrorControl" )
    file( WRITE "${CC_DROPPED_RESULT_CONTROL_DIR}/libs/look/test/CMakeLists.txt"
        "add_executable( TestLookAlike TestLookAlike.cpp )\ntarget_link_libraries( TestLookAlike PRIVATE Qt6::Test )\n# cc_dropped_result_is_error_from_here( LookAlike )\n" )
    add_test( NAME CMakeListsMakeDroppedResultAnErrorControl
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CC_DROPPED_RESULT_CONTROL_DIR}
            -DUPSTREAM=none
            -P ${CMAKE_CURRENT_LIST_DIR}/tests/CheckDroppedResultFolders.cmake
    )
    # (cmake breaks the long line of the message before the file name)
    set_tests_properties( CMakeListsMakeDroppedResultAnErrorControl PROPERTIES
        PASS_REGULAR_EXPRESSION "cc_dropped_result_is_error_from_here:[ \r\n]+libs/look/test/CMakeLists.txt"
    )
endif()
