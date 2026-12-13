find_package(Qt6 REQUIRED COMPONENTS Test)

# a test folder of the fork: a dropped [[nodiscard]] result is an error in every target of this folder (#268),
# and ctest shows the QTest text of each test of the folder (#27)
cc_fork_test_folder( QccDbTest )

# the controls of the tests (#274): cc_add_control_test
include( ${CMAKE_CURRENT_SOURCE_DIR}/ControlTests.cmake )

# the tests of a test program on a machine with no desktop (#79): cc_add_no_desktop_tests
include( ${CMAKE_CURRENT_SOURCE_DIR}/NoDesktopTests.cmake )

# The tests of CheckTestFailsAt.cmake for a test that is skipped (a GL test with no GL context): the control of a
# skipped test is skipped too, and it is no failure. ControlSkipProbe is a QTest program with a skipped function.
# These three tests read the text of the script, so they do not go through cc_add_control_test: that function makes
# ctest skip a test with the "skipped too" text. The last one is the positive control: a function that passes is
# still "passed, but it must fail".
add_executable( ControlSkipProbe
    ControlSkipProbe.cpp
)

set_target_properties( ControlSkipProbe PROPERTIES AUTOMOC ON )

target_link_libraries( ControlSkipProbe
    PRIVATE
        Qt6::Test
)

function( cc_add_skip_probe_test name function expected )
    add_test( NAME ${name}
        COMMAND ${CMAKE_COMMAND}
            -DTEST_PROGRAM=$<TARGET_FILE:ControlSkipProbe>
            -DFUNCTION=${function}
            "-DMESSAGE=a message that the probe never prints"
            -P ${CC_CHECK_TEST_FAILS_AT}
    )
    set_tests_properties( ${name} PROPERTIES PASS_REGULAR_EXPRESSION "${expected}" )
endfunction()

cc_add_skip_probe_test( TestCheckTestFailsAtSkippedFunction skipped "${CC_CONTROL_SKIPPED_TEXT}" )
cc_add_skip_probe_test( TestCheckTestFailsAtSkippedProgram passes "${CC_CONTROL_SKIPPED_TEXT}" )
set_tests_properties( TestCheckTestFailsAtSkippedProgram PROPERTIES ENVIRONMENT "CC_SKIP_PROBE_INIT=1" )
cc_add_skip_probe_test( TestCheckTestFailsAtPassedFunction passes "passed,[ \r\n]+but[ \r\n]+it[ \r\n]+must[ \r\n]+fail" )

# What a test needs of the machine that runs it, and the one answer of a test whose machine lacks it (#79; no GL)
add_executable( TestTestMachine
    TestTestMachine.cpp
    TestMachine.h
)

set_target_properties( TestTestMachine PROPERTIES AUTOMOC ON )

target_link_libraries( TestTestMachine
    PRIVATE
        Qt6::Gui
        Qt6::Test
)

add_test( NAME TestTestMachine COMMAND TestTestMachine )
# with no desktop, the functions that ask for a desktop are skipped with the text of the lack
cc_add_no_desktop_tests( TestTestMachine )

# The controls of CheckTestWithoutDesktop.cmake (#79): the script must refuse a look-alike that does not give the
# answer of TestMachine. ControlSkipProbe is skipped with another text, and has no failure. The probe of the QTest
# detail (cmake/QTestDetail.cmake) fails with another text.
# (cmake breaks the line of a message at a space)
function( cc_add_no_desktop_check_control name program required refusal )
    cc_add_no_desktop_check( ${name} ${program} ${required} )
    set_tests_properties( ${name} PROPERTIES PASS_REGULAR_EXPRESSION "${refusal}" )
endfunction()

cc_add_no_desktop_check_control( TestCheckTestWithoutDesktopOtherSkipControl ControlSkipProbe 0
    "was[ \r\n]+not[ \r\n]+skipped[ \r\n]+with[ \r\n]+the[ \r\n]+answer" )
cc_add_no_desktop_check_control( TestCheckTestWithoutDesktopFailureControl QTestDetailProbe_QccDbTest 0
    "fails,[ \r\n]+but[ \r\n]+it[ \r\n]+must[ \r\n]+skip" )
cc_add_no_desktop_check_control( TestCheckTestWithoutDesktopNoFailureControl ControlSkipProbe 1
    "did[ \r\n]+not[ \r\n]+fail[ \r\n]+with[ \r\n]+the[ \r\n]+answer" )
cc_add_no_desktop_check_control( TestCheckTestWithoutDesktopOtherFailureControl QTestDetailProbe_QccDbTest 1
    "has[ \r\n]+a[ \r\n]+failure[ \r\n]+with[ \r\n]+another[ \r\n]+text" )
set_property( TEST TestCheckTestWithoutDesktopFailureControl TestCheckTestWithoutDesktopOtherFailureControl
    APPEND PROPERTY ENVIRONMENT "CC_QTEST_DETAIL_PROBE=fail" )

# Smoke test
add_executable( TestQccDbSmoke
    TestQccDbSmoke.cpp
)

set_target_properties( TestQccDbSmoke PROPERTIES AUTOMOC ON )

target_link_libraries( TestQccDbSmoke
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestQccDbSmoke COMMAND TestQccDbSmoke )

# Change stamp
# The probe is a second shared library: it reads the stamp sequence from outside qCC_db.
add_library( StampSequenceProbe SHARED
    StampSequenceProbe.cpp
    StampSequenceProbe.h
)

target_compile_definitions( StampSequenceProbe PRIVATE STAMP_SEQUENCE_PROBE_BUILD )

target_link_libraries( StampSequenceProbe
    PRIVATE
        QCC_DB_LIB
)

add_executable( TestChangeStamp
    TestChangeStamp.cpp
)

set_target_properties( TestChangeStamp PROPERTIES AUTOMOC ON )

target_link_libraries( TestChangeStamp
    PRIVATE
        QCC_DB_LIB
        StampSequenceProbe
        Qt6::Test
)

add_test( NAME TestChangeStamp COMMAND TestChangeStamp )

# The list of the GPU stores of the process: entries join and leave on any thread, in any order (#33); a store is in
# the list while it is whole, and the list releases and measures the stores of given owners (#273); no GL
add_executable( TestGLCacheList
    TestGLCacheList.cpp
    ChildProbe.h
    StoresOfTests.h
)

set_target_properties( TestGLCacheList PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLCacheList
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLCacheList COMMAND TestGLCacheList )

# A callback of the list that touches the list (#33, #273): GLCacheListReentryProbe is a program with such a callback.
# TestGLCacheList runs it as a child process: the list stops the program, it does not hang.
add_executable( GLCacheListReentryProbe
    GLCacheListReentryProbe.cpp
)

target_link_libraries( GLCacheListReentryProbe
    PRIVATE
        QCC_DB_LIB
)

add_dependencies( TestGLCacheList GLCacheListReentryProbe )

# Control (#273): a probe whose callbacks leave the list alone ends with no fault
cc_add_control_test( TestGLCacheListReentryControl TestGLCacheList callbackThatTouchesTheListStopsTheProgram
    probe-leaves-the-list-alone "the program did not stop at the callback that touches the list" DATA_TAG "builds an entry" )

# Control (#274): a list that keeps the entries that left gives a release for a dead entry, and the guard of the
# thread test must see it
cc_add_control_test( TestGLCacheListDeadEntryControl TestGLCacheList entriesJoinAndLeaveOnOtherThreads
    list-keeps-dead-entries "a release ran for an entry that left the list" )
# Control (#273): a look-alike of ccGLCacheList::Listed whose entry is built before its store is in the list while
# the store is not whole, and the check must see it
# Control (#274, for #262): the owner of one entity, taken two times, is one owner
cc_add_control_test( TestGLCacheListOwnerOfSameObjectControl TestGLCacheList ownerOfAnEntityAtTheAddressOfAGoneOneIsNew
    owner-of-the-same-object "an entity made at the address of a gone one has the owner of the gone one" )
# Control (#274, for #284): the release of the owners with the entity alone misses the object that the entity shows
cc_add_control_test( TestGLCacheListShownByIsOwnedByControl TestGLCacheList releaseShownByReachesTheStoresThatTheEntityShows
    shown-by-is-owned-by "the release of what an entity shows freed [0-9]+ bytes of 145" )
cc_add_control_test( TestGLCacheListStoreJoinsFirstControl TestGLCacheList storeIsInTheListOnlyWhileItIsWhole
    store-joins-first "the store was in the list before the end of its construction" )

# Parallel block loop
add_executable( TestParallelBlocks
    TestParallelBlocks.cpp
)

set_target_properties( TestParallelBlocks PROPERTIES AUTOMOC ON )

target_link_libraries( TestParallelBlocks
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestParallelBlocks COMMAND TestParallelBlocks )

# Change stamps on cloud, scalar field and color scale
add_executable( TestSourceStamps
    TestSourceStamps.cpp
    StubDisplay.h
)

set_target_properties( TestSourceStamps PROPERTIES AUTOMOC ON )

target_link_libraries( TestSourceStamps
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestSourceStamps COMMAND TestSourceStamps )

# Change stamps on mesh and sub-mesh
add_executable( TestMeshStamps
    TestMeshStamps.cpp
)

set_target_properties( TestMeshStamps PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshStamps
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshStamps COMMAND TestMeshStamps )

# A mesh that replaces its vertices does not use the ones it deleted (#128; no GL)
# FreedObjectTrap.h makes a use of a deleted object a fault that the test sees (Windows, MSVC, x64).
add_executable( TestMeshVerticesSwap
    TestMeshVerticesSwap.cpp
    FreedObjectTrap.h
)

set_target_properties( TestMeshVerticesSwap PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshVerticesSwap
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

if( MSVC )
    # the trap names the code that used the deleted object
    target_link_libraries( TestMeshVerticesSwap PRIVATE dbghelp )
endif()

add_test( NAME TestMeshVerticesSwap COMMAND TestMeshVerticesSwap )
# Red on purpose: the fault is upstream (ccMesh::mergeDuplicatedVertices, 6147c051), deferred as pre-existing (owner, #128).
# Remove this line with the fix; the test must then pass.
set_tests_properties( TestMeshVerticesSwap PROPERTIES DISABLED TRUE )

# A sub-mesh always has a parent mesh (#213; no GL)
add_executable( TestSubMeshParent
    TestSubMeshParent.cpp
)

set_target_properties( TestSubMeshParent PROPERTIES AUTOMOC ON )

target_link_libraries( TestSubMeshParent
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestSubMeshParent COMMAND TestSubMeshParent )

# The guard types of the LOD cycle: what they refuse at compile time (#215; no GL)
add_executable( TestLODGuards
    TestLODGuards.cpp
)

set_target_properties( TestLODGuards PROPERTIES AUTOMOC ON )

target_link_libraries( TestLODGuards
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestLODGuards COMMAND TestLODGuards )

# The switches of the GPU caches: what product code cannot do at compile time (#211; no GL)
add_executable( TestGLCacheGuards
    TestGLCacheGuards.cpp
)

set_target_properties( TestGLCacheGuards PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLCacheGuards
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLCacheGuards COMMAND TestGLCacheGuards )

# A copy of the values of a state: equal copies, and each kind of difference (#94; no GL)
add_executable( TestStateSnapshot
    TestStateSnapshot.cpp
)

set_target_properties( TestStateSnapshot PROPERTIES AUTOMOC ON )

target_link_libraries( TestStateSnapshot
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestStateSnapshot COMMAND TestStateSnapshot )

# Control (#274): a copy of a state with one value not added does not see a change of that value
cc_add_control_test( TestStateSnapshotDroppedValueControl TestStateSnapshot eachValueCounts
    snapshot-drops-a-value "a change of 'count' gives an equal copy" )

# The route of the tests to a new round of a one-way flag stays in test code (#215): no product file has its name.
# The control reads a look-alike product file that has the name, so it shows that the check can fail
add_test( NAME TestOnlyNames
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -DNAME=ccOneWayFlagTestAccess
        -DALLOWED=libs/qCC_db/include/ccOneWayFlag.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

add_test( NAME TestOnlyNamesControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/TestOnlyNamesControl
        -DNAME=ccOneWayFlagTestAccess
        -DALLOWED=libs/qCC_db/include/ccOneWayFlag.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

set_tests_properties( TestOnlyNamesControl PROPERTIES
    PASS_REGULAR_EXPRESSION "these product files have it: libs/ProductLookAlike.h"
)

# The route of the tests to the switches of the GPU caches stays in test code (#211): no product file has its name,
# but the two headers that name it as a friend. The control reads the same look-alike product file
add_test( NAME TestOnlyNamesGLCache
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -DNAME=ccGLCacheTestAccess
        -DALLOWED=libs/qCC_db/include/ccPointCloud.h,libs/qCC_db/include/ccGenericMesh.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

add_test( NAME TestOnlyNamesGLCacheControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/TestOnlyNamesControl
        -DNAME=ccGLCacheTestAccess
        -DALLOWED=libs/qCC_db/include/ccPointCloud.h,libs/qCC_db/include/ccGenericMesh.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

set_tests_properties( TestOnlyNamesGLCacheControl PROPERTIES
    PASS_REGULAR_EXPRESSION "these product files have it: libs/ProductLookAlike.h"
)

# The route of the tests to the hold of the auto-pick poll stays in test code (#83): no product file has its name,
# but the header that names it as a friend. The control reads the same look-alike product file
add_test( NAME TestOnlyNamesGLWindow
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -DNAME=ccGLWindowTestAccess
        -DALLOWED=libs/qCC_glWindow/include/ccGLWindowInterface.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

add_test( NAME TestOnlyNamesGLWindowControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/TestOnlyNamesControl
        -DNAME=ccGLWindowTestAccess
        -DALLOWED=libs/qCC_glWindow/include/ccGLWindowInterface.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

set_tests_properties( TestOnlyNamesGLWindowControl PROPERTIES
    PASS_REGULAR_EXPRESSION "these product files have it: libs/ProductLookAlike.h"
)

# No product file has the name of the start-up switch CC_CLOUD_GL_CACHE (#211): the application does not read it.
# The check reads the source text only. The control reads the same look-alike product file
add_test( NAME TestNoCloudCacheStartUpSwitch
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -DNAME=CC_CLOUD_GL_CACHE
        -DALLOWED=none
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

add_test( NAME TestNoCloudCacheStartUpSwitchControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/TestOnlyNamesControl
        -DNAME=CC_CLOUD_GL_CACHE
        -DALLOWED=none
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

# (cmake breaks the line of the message at a space that depends on the length of the name)
set_tests_properties( TestNoCloudCacheStartUpSwitchControl PROPERTIES
    PASS_REGULAR_EXPRESSION "product[ \r\n]+files[ \r\n]+have[ \r\n]+it:[ \r\n]+libs/ProductLookAlike.h"
)

# The one type of a shown test window, with the keyboard focus rule (#255; plain widgets, no GL)
# The functions that show a window on the screen need a desktop: they are skipped with the text of the lack on a
# machine with none (CC_TEST_REQUIRE_GL=1: they fail there. #79, TestMachine.h)
add_executable( TestShownTestWindow
    TestShownTestWindow.cpp
    TestWindowFocus.h
)

set_target_properties( TestShownTestWindow PROPERTIES AUTOMOC ON )

target_link_libraries( TestShownTestWindow
    PRIVATE
        Qt6::Widgets
        Qt6::Test
)

add_test( NAME TestShownTestWindow COMMAND TestShownTestWindow )
# with no desktop, the functions that show a window on the screen are skipped (#79)
cc_add_no_desktop_tests( TestShownTestWindow )

# A test shows a window through ShownTestWindow only (#255): no other test file calls QWidget::show.
# The control reads a look-alike test file that calls it, so it shows that the check can fail
add_test( NAME TestWindowShowRoute
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -DALLOWED=libs/qCC_db/test/TestWindowFocus.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestWindowShow.cmake
)

# The look-alike is made in the build folder: in the source tree, the check itself would read it.
# CMake breaks the long line of the message before the file name: the expression of the control allows it
set( CC_TEST_WINDOW_SHOW_CONTROL_DIR "${CMAKE_CURRENT_BINARY_DIR}/TestWindowShowRouteControl" )
file( WRITE "${CC_TEST_WINDOW_SHOW_CONTROL_DIR}/libs/look/test/TestLookAlike.cpp"
    "#include <QWidget>\nvoid ShowByAnotherRoute( QWidget& window )\n{\n\twindow.show();\n}\n" )

add_test( NAME TestWindowShowRouteControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CC_TEST_WINDOW_SHOW_CONTROL_DIR}
        -DALLOWED=libs/qCC_db/test/TestWindowFocus.h
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestWindowShow.cmake
)

set_tests_properties( TestWindowShowRouteControl PROPERTIES
    PASS_REGULAR_EXPRESSION "these test files call it:[ \r\n]+libs/look/test/TestLookAlike.cpp"
)

# CC_TEST_REQUIRE_GL has one reader, TestMachine::MustHaveAll (#79): no other C++ file has the name of the variable
# as a text of its own. TestTestMachine.cpp sets the variable for the test of that reader.
# The control reads a look-alike test file that reads the variable, so it shows that the check can fail.
# The look-alike is made in the build folder: in the source tree, the check itself would read it.
add_test( NAME TestRequireGLHasOneReader
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -DALLOWED=libs/qCC_db/test/TestMachine.h,libs/qCC_db/test/TestTestMachine.cpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckRequireGLReader.cmake
)

set( CC_REQUIRE_GL_READER_CONTROL_DIR "${CMAKE_CURRENT_BINARY_DIR}/TestRequireGLHasOneReaderControl" )
file( WRITE "${CC_REQUIRE_GL_READER_CONTROL_DIR}/libs/look/test/TestLookAlike.cpp"
    "#include <QtGlobal>\nbool LookAlikeMustHaveAll()\n{\n\treturn qgetenv( \"CC_TEST_REQUIRE_GL\" ) == \"1\";\n}\n" )

add_test( NAME TestRequireGLHasOneReaderControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CC_REQUIRE_GL_READER_CONTROL_DIR}
        -DALLOWED=libs/qCC_db/test/TestMachine.h,libs/qCC_db/test/TestTestMachine.cpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckRequireGLReader.cmake
)

# (cmake breaks the long line of the message before the file name)
set_tests_properties( TestRequireGLHasOneReaderControl PROPERTIES
    PASS_REGULAR_EXPRESSION "these files have it:[ \r\n]+libs/look/test/TestLookAlike.cpp"
)

# A test shows a window on the screen with the proof of a desktop only, and reads the result of GLTestHarness::create
# (#79): TestDesktopProbe.cpp has the routes with no proof, with a proof of its own, and with the result dropped, and
# the compiler must refuse each. The 'Kept' target has the route of a test: the compiler must accept it, so a refusal
# comes from the route only. The control asks for a refusal of the 'Kept' target, so it shows that the check can fail.
# No build makes these targets.
function( cc_add_desktop_probe_test name target route expect pattern )
    if( NOT TARGET ${target} )
        add_library( ${target} OBJECT EXCLUDE_FROM_ALL TestDesktopProbe.cpp )
        target_compile_definitions( ${target} PRIVATE CC_PROBE_ROUTE=${route} )
        target_link_libraries( ${target} PRIVATE GLTestHarness Qt6::Widgets Qt6::Test )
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

cc_add_desktop_probe_test( TestDesktopProofKeptCompiles TestDesktopProbeKept 0 accepted "accepted" )
cc_add_desktop_probe_test( TestWindowOnScreenWithNoDesktopProofRefused TestDesktopProbeNoProof 1 refused
    "OnScreen.: function does not take 2 arguments|no matching function for call to .ShownTestWindow::OnScreen|too few arguments" )
cc_add_desktop_probe_test( TestDesktopProofOfATestRefused TestDesktopProbeOwnProof 2 refused
    "TestDesktop::TestDesktop.: cannot access private member|TestDesktop::TestDesktop.* is private" )
cc_add_desktop_probe_test( TestGLHarnessCreateResultDroppedRefused TestDesktopProbeDroppedCreate 3 refused
    "${CC_DROPPED_RESULT_PATTERN}" )
cc_add_desktop_probe_test( TestDesktopProofRefusalControl TestDesktopProbeKept 0 refused "a diagnostic that the compiler never prints" )
set_tests_properties( TestDesktopProofRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# CPU fills and source checks of the mesh buffers
add_executable( TestMeshBufferFill
    TestMeshBufferFill.cpp
    MeshFixtures.h
)

set_target_properties( TestMeshBufferFill PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshBufferFill
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshBufferFill COMMAND TestMeshBufferFill )

# Camera pose conversion of the viewport parameters (no GL context)
add_executable( TestCameraPose
    TestCameraPose.cpp
)

set_target_properties( TestCameraPose PROPERTIES AUTOMOC ON )

target_link_libraries( TestCameraPose
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCameraPose COMMAND TestCameraPose )

# Offscreen GL harness, shared by the tests that draw
add_library( GLTestHarness STATIC
    GLTestHarness.cpp
    GLTestHarness.h
)

target_link_libraries( GLTestHarness
    PUBLIC
        QCC_DB_LIB
        Qt6::Test
)

# The shader folder of this source tree: GLTestHarness::create gives it to qCC_db (ccPointCloud::SetShaderPath), so the
# tests draw with the shader programs of the application (the normal lines: DrawNormals). Read from the source tree
# of this build, so each worktree reads its own shaders.
get_filename_component( CC_TEST_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../qCC/shaders" ABSOLUTE )
if( NOT EXISTS "${CC_TEST_SHADER_DIR}/DrawNormals/DrawNormals.vs" )
    message( FATAL_ERROR "GLTestHarness: no DrawNormals shader in '${CC_TEST_SHADER_DIR}'" )
endif()
target_compile_definitions( GLTestHarness PRIVATE CC_TEST_SHADER_DIR="${CC_TEST_SHADER_DIR}" )

# Draw paths of a mesh (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
add_executable( TestMeshDrawPaths
    TestMeshDrawPaths.cpp
    MeshFixtures.h
)

set_target_properties( TestMeshDrawPaths PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshDrawPaths
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshDrawPaths COMMAND TestMeshDrawPaths )
# with no desktop and so no GL context, the functions are skipped with the text of the lack (#79)
cc_add_no_desktop_tests( TestMeshDrawPaths )

# Display-flag evaluation of a mesh (no GL context; the harness library gives the display modes)
add_executable( TestMeshDisplayFlags
    TestMeshDisplayFlags.cpp
    MeshFixtures.h
)

set_target_properties( TestMeshDisplayFlags PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshDisplayFlags
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshDisplayFlags COMMAND TestMeshDisplayFlags )

# GL buffer slot, vertex cache and index cache of a mesh (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshGLCache
    TestMeshGLCache.cpp
    MeshFixtures.h
)

set_target_properties( TestMeshGLCache PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshGLCache
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshGLCache COMMAND TestMeshGLCache )

# Control (#274, for #130): a buffer with another usage hint among the buffers of the caches
cc_add_control_test( TestMeshGLCacheUsageControl TestMeshGLCache buffersUseTheCacheUsage
    buffer-with-another-usage "a buffer does not have the usage hint of the caches" )
# Controls (#168): an ask for the bytes of a Moving buffer with the ask of before #168, which can evict: in the place
# of the ask of the draw, and of the build of a hold whose bytes went back
cc_add_control_test( TestMeshGLCacheOptionalAskControl TestMeshGLCache optionalKindAskTakesNoByteOfAnotherObject
    optional-ask-that-evicts "an ask for an optional buffer took the bytes of another object" )
cc_add_control_test( TestMeshGLCacheStaleHoldControl TestMeshGLCache optionalKindAskTakesNoByteOfAnotherObject
    stale-hold-build-that-evicts "the build of an optional buffer took the bytes of another object" )
# Control (#274, for #87): an upload that does not see a GL error after its slices, in the place of the upload that meets one
cc_add_control_test( TestMeshGLCacheLateErrorControl TestMeshGLCache lateSliceErrorSetsTheMark
    slices-error-not-seen "a cache whose upload met a GL error after the slices did not fail" )

# Cached draw of a mesh and the frame order (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshCachedDraw
    TestMeshCachedDraw.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
    StubDisplay.h
)

set_target_properties( TestMeshCachedDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshCachedDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshCachedDraw COMMAND TestMeshCachedDraw )

# Controls (#274, for #267): a mesh and its sub-mesh in the place of the two meshes with the unique ID 0. They are one
# object of the residency on purpose, so they have the fault that the tests name: one record for two meshes.
cc_add_control_test( TestMeshCachedDrawOneRecordControl TestMeshCachedDraw meshesWithUniqueIDZeroHaveTheirOwnResidencyRecords
    meshes-of-one-family "two meshes that hold GPU bytes are not two objects of the residency" )
cc_add_control_test( TestMeshCachedDrawSharedReleaseControl TestMeshCachedDraw slowDrawOfAMeshWithUniqueIDZeroKeepsTheBuffersOfTheOther
    meshes-of-one-family "the slow draw of one mesh released the buffers of another mesh" )

# Normals drawn as lines: on the vertices of a cached mesh, and from the GPU buffers of a cloud (#63; needs an OpenGL 2.1 compatibility context)
add_executable( TestNormalLines
    TestNormalLines.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
    MeshFixtures.h
)

set_target_properties( TestNormalLines PROPERTIES AUTOMOC ON )

target_link_libraries( TestNormalLines
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestNormalLines COMMAND TestNormalLines )

# Cached draw of a sub-mesh from the buffers of its parent (needs an OpenGL 2.1 compatibility context)
add_executable( TestSubMeshCachedDraw
    TestSubMeshCachedDraw.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
)

set_target_properties( TestSubMeshCachedDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestSubMeshCachedDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestSubMeshCachedDraw COMMAND TestSubMeshCachedDraw )

# Life of the GPU buffers of a mesh: display change, share group, deletion (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshBufferLife
    TestMeshBufferLife.cpp
    MeshFixtures.h
    StubDisplay.h
)

set_target_properties( TestMeshBufferLife PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshBufferLife
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshBufferLife COMMAND TestMeshBufferLife )

# Each change of a source reaches the next cached frame of a mesh (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshCacheFreshness
    TestMeshCacheFreshness.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
    StampTestHelpers.h
)

set_target_properties( TestMeshCacheFreshness PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshCacheFreshness
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshCacheFreshness COMMAND TestMeshCacheFreshness )

# Release of every GPU cache of the process: the "Refresh GPU cache" command (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshGLCacheRelease
    TestMeshGLCacheRelease.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
)

set_target_properties( TestMeshGLCacheRelease PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshGLCacheRelease
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshGLCacheRelease COMMAND TestMeshGLCacheRelease )

# Controls (#274, for #33): a release that walks a tree, as the command did before #33, misses an object in no tree;
# a store whose release leaves its buffer is seen by the count of the buffer slots (#273: a class with a slot and no
# place in the list does not compile, see the TestSlotSeat tests)
cc_add_control_test( TestMeshGLCacheReleaseMissedMeshControl TestMeshGLCacheRelease releasesMeshesAndCloudsInNoTree
    release-misses-the-mesh "the mesh in no tree keeps GPU data after the release" )
cc_add_control_test( TestMeshGLCacheReleaseMissedCloudControl TestMeshGLCacheRelease releasesMeshesAndCloudsInNoTree
    release-misses-the-cloud "the cloud in no tree keeps GPU data after the release" )
cc_add_control_test( TestMeshGLCacheReleaseKeptBufferControl TestMeshGLCacheRelease eachCacheObjectIsInTheListWhileItExists
    store-keeps-its-buffer "the release of the list left 1 GPU buffer\\(s\\) in the stores" )

# Default of the mesh GPU cache switch (a process of its own, so no other test changes the switch first)
add_executable( TestMeshCacheDefault
    TestMeshCacheDefault.cpp
)

set_target_properties( TestMeshCacheDefault PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshCacheDefault
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshCacheDefault COMMAND TestMeshCacheDefault )

# The per-frame VBOs of the mesh shader path cannot be created (#206): a process of its own, because the mark of the failure
# stays for the process (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshStreamBufferFailure
    TestMeshStreamBufferFailure.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
)

set_target_properties( TestMeshStreamBufferFailure PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshStreamBufferFailure
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshStreamBufferFailure COMMAND TestMeshStreamBufferFailure )

# The GL test harness leaves no GL buffer object of qCC_db in a context that ends (#179; needs an OpenGL 2.1 compatibility context)
add_executable( TestGLHarnessTeardown
    TestGLHarnessTeardown.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
)

set_target_properties( TestGLHarnessTeardown PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLHarnessTeardown
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLHarnessTeardown COMMAND TestGLHarnessTeardown )

# The end of a harness in a program with no running test (a bench program): GLHarnessNoTestProbe is that program.
# TestGLHarnessTeardown runs it as a child process (#274, for #179).
add_executable( GLHarnessNoTestProbe
    GLHarnessNoTestProbe.cpp
)

target_link_libraries( GLHarnessNoTestProbe
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
)

add_dependencies( TestGLHarnessTeardown GLHarnessNoTestProbe )

# Controls (#274, for #179): a count that is taken with a current context is no -1; a probe that leaves no GL object
# ends with no fault
cc_add_control_test( TestGLHarnessTeardownCountControl TestGLHarnessTeardown bufferObjectCountNeedsACurrentContext
    count-with-a-current-context "the count with no current context is not -1" )
cc_add_control_test( TestGLHarnessTeardownFatalRouteControl TestGLHarnessTeardown harnessEndWithNoRunningTestStopsTheProgram
    probe-leaves-no-object "the program did not stop at the end of the harness" )

# Controls (#274, for #262):
# - a share group that does not end keeps the buffers of its stores, and those of the normal symbol of a plane;
# - a first context that is the last of its group takes the buffer of its store at its end;
# - a release of the statics that also releases the stores takes the buffers of a store, and no release leaves the statics;
# - a test that destroys its mesh, or deletes its GL buffer, before its harness gets no failure from the harness
#   (the check under QEXPECT_FAIL passes: XPASS)
cc_add_control_test( TestGLShareGroupEndContextLivesControl TestGLHarnessTeardown shareGroupEndReleasesItsStoresWithNoCall
    context-does-not-end "the store keeps [0-9]+ bytes after the end of its share group" )
cc_add_control_test( TestGLShareGroupEndOtherGroupControl TestGLHarnessTeardown shareGroupEndsWithItsLastContext
    second-context-does-not-share "the store lost its buffer while a context of its share group lives" )
cc_add_control_test( TestGLHarnessTeardownSymbolKeptControl TestGLHarnessTeardown planeNormalSymbolLeavesNoBufferWhenTheContextEnds
    context-does-not-end "the normal symbol of a plane keeps [0-9]+ GL buffer[(]s[)] after the end of its context" )
cc_add_control_test( TestGLProcessReleaseTakesTheStoresControl TestGLHarnessTeardown processReleaseFreesTheStaticsAndLeavesTheStores
    release-with-the-stores "the release of the statics took buffers of a GPU store" )
cc_add_control_test( TestGLProcessReleaseNotRunControl TestGLHarnessTeardown processReleaseFreesTheStaticsAndLeavesTheStores
    no-release "[0-9]+ GL buffer object[(]s[)] of the statics are left after their release" )
cc_add_control_test( TestGLHarnessTeardownMeshGoesFirstControl TestGLHarnessTeardown harnessEndFailsATestWhoseObjectOutlivesTheContext
    test-destroys-its-mesh-first "returned TRUE unexpectedly. [(]takes the expectation when the harness end reported no failure" XPASS )
cc_add_control_test( TestGLHarnessTeardownBufferDeletedControl TestGLHarnessTeardown harnessEndFailsATestWhoseGLBufferOutlivesTheContext
    test-deletes-its-buffer "returned TRUE unexpectedly. [(]takes the expectation when the harness end reported no failure" XPASS )
cc_add_control_test( TestGLHarnessTeardownGroupMeshGoesFirstControl TestGLHarnessTeardown lastHarnessOfAShareGroupChecksTheObjectsOfEachHarness
    test-destroys-its-mesh-first "returned TRUE unexpectedly. [(]takes the expectation when the harness end reported no failure" XPASS )

# A control takes an unexpected pass (an XPASS line of QTest) as its failure only when it says so (XPASS): the same
# run with no such word must be refused by CheckTestFailsAt.cmake, as a failure with another message
cc_add_control_test( TestCheckTestFailsAtRefusesAnXPassByDefault TestGLHarnessTeardown harnessEndFailsATestWhoseObjectOutlivesTheContext
    test-destroys-its-mesh-first "returned TRUE unexpectedly. [(]takes the expectation when the harness end reported no failure"
    SCRIPT_TEXT "failed,[ \r\n]+but[ \r\n]+not[ \r\n]+with[ \r\n]+the[ \r\n]+expected[ \r\n]+message" )

# The statics of qCC_db that hold GL objects have one release, ccGLProcessObjects::Release (#262, for #179): the
# application quit and the GL test harness call it, and no file names a part of it. The check reads the source text
# only (CheckGLContextEndRelease.cmake, with what it does not read).
# The controls read look-alike trees, made in the build folder (in the source tree, the check itself would read them).
# Each tree has the files of the check as they must be, with one fault:
# - appHandList, harnessHandList: the application quit, and the harness, with the three releases by name (as before #262);
# - otherFile, otherFileShaders: another product file that names one release of the statics, and one that names a
#   release that the three functions call;
# - appWithNoCall: an application quit with the name of the one release in a comment only;
# - ownerWithTwoParts: an owner that does not call one of the three releases;
# - noOwner, noDefinition: a tree with no owner, and one with no definition of a release, so the check shows that it
#   fails when it reads another code than the one it was written for
add_test( NAME TestGLContextEndHasOneRelease
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckGLContextEndRelease.cmake
)

set( CC_GL_CONTEXT_END_CONTROL_DIR "${CMAKE_CURRENT_BINARY_DIR}/TestGLContextEndHasOneReleaseControl" )
set( CC_GL_CONTEXT_END_HAND_LIST "\tccMaterial::ReleaseTextures();\n\tccGenericMesh::ReleaseOpenGLRessources();\n\tccPointCloud::ReleaseOpenGLRessources();\n" )
set( CC_GL_CONTEXT_END_CONTROLS appHandList harnessHandList otherFile otherFileShaders appWithNoCall ownerWithTwoParts noOwner noDefinition )
# Writes the files of the check, as they must be, in the tree of one control
function( cc_write_context_end_tree control )
    set( root "${CC_GL_CONTEXT_END_CONTROL_DIR}/${control}" )
    file( REMOVE_RECURSE "${root}" )
    file( WRITE "${root}/libs/qCC_db/src/ccGLProcessObjects.cpp"
        "void ccGLProcessObjects::Release()\n{\n${CC_GL_CONTEXT_END_HAND_LIST}}\n" )
    file( WRITE "${root}/libs/qCC_db/src/ccMaterial.cpp" "void ccMaterial::ReleaseTextures()\n{\n}\n" )
    file( WRITE "${root}/libs/qCC_db/src/ccGenericMesh.cpp"
        "void ccGenericMesh::ReleaseOpenGLRessources()\n{\n\tccGLSL::ReleaseOpenGLRessources();\n}\n" )
    file( WRITE "${root}/libs/qCC_db/src/ccPointCloud.cpp"
        "void ccPointCloud::ReleaseShaders()\n{\n}\nvoid ccPointCloud::ReleaseOpenGLRessources()\n{\n\tccPointCloud::ReleaseShaders();\n\tccGLSL::ReleaseOpenGLRessources();\n}\n" )
    file( WRITE "${root}/libs/qCC_db/src/ccGLSLHelper.cpp" "void ccGLSL::ReleaseOpenGLRessources()\n{\n}\n" )
    file( WRITE "${root}/libs/CCAppCommon/src/ccApplicationBase.cpp"
        "void LookAlikeQuit()\n{\n\tconnect(this, &ccApplicationBase::aboutToQuit, &ccGLProcessObjects::Release);\n}\n" )
    file( WRITE "${root}/libs/qCC_db/test/GLTestHarness.cpp"
        "void LookAlikeEnd()\n{\n\tccGLProcessObjects::Release();\n}\n" )
endfunction()

foreach( control IN LISTS CC_GL_CONTEXT_END_CONTROLS )
    cc_write_context_end_tree( ${control} )
endforeach()
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/appHandList/libs/CCAppCommon/src/ccApplicationBase.cpp"
    "void LookAlikeQuit()\n{\n${CC_GL_CONTEXT_END_HAND_LIST}}\n" )
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/harnessHandList/libs/qCC_db/test/GLTestHarness.cpp"
    "void LookAlikeEnd()\n{\n${CC_GL_CONTEXT_END_HAND_LIST}}\n" )
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/otherFile/libs/look/src/LookAlikeView.cpp"
    "void LookAlikeView::close()\n{\n\tccPointCloud::ReleaseOpenGLRessources();\n}\n" )
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/otherFileShaders/libs/look/src/LookAlikeView.cpp"
    "void LookAlikeView::close()\n{\n\tccPointCloud::ReleaseShaders();\n}\n" )
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/appWithNoCall/libs/CCAppCommon/src/ccApplicationBase.cpp"
    "void LookAlikeQuit()\n{\n\t// ccGLProcessObjects::Release();\n}\n" )
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/ownerWithTwoParts/libs/qCC_db/src/ccGLProcessObjects.cpp"
    "void ccGLProcessObjects::Release()\n{\n\tccGenericMesh::ReleaseOpenGLRessources();\n\tccPointCloud::ReleaseOpenGLRessources();\n}\n" )
file( REMOVE "${CC_GL_CONTEXT_END_CONTROL_DIR}/noOwner/libs/qCC_db/src/ccGLProcessObjects.cpp" )
file( WRITE "${CC_GL_CONTEXT_END_CONTROL_DIR}/noDefinition/libs/qCC_db/src/ccMaterial.cpp" "void LookAlike()\n{\n}\n" )

foreach( control IN LISTS CC_GL_CONTEXT_END_CONTROLS )
    add_test( NAME TestGLContextEndHasOneReleaseControl_${control}
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CC_GL_CONTEXT_END_CONTROL_DIR}/${control}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckGLContextEndRelease.cmake
    )
endforeach()

# (cmake breaks the long line of the message at a space)
set_tests_properties( TestGLContextEndHasOneReleaseControl_appHandList PROPERTIES
    PASS_REGULAR_EXPRESSION "on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/CCAppCommon/src/ccApplicationBase.cpp" )
set_tests_properties( TestGLContextEndHasOneReleaseControl_harnessHandList PROPERTIES
    PASS_REGULAR_EXPRESSION "on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/qCC_db/test/GLTestHarness.cpp" )
set_tests_properties( TestGLContextEndHasOneReleaseControl_otherFile TestGLContextEndHasOneReleaseControl_otherFileShaders PROPERTIES
    PASS_REGULAR_EXPRESSION "on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/look/src/LookAlikeView.cpp" )
set_tests_properties( TestGLContextEndHasOneReleaseControl_appWithNoCall PROPERTIES
    PASS_REGULAR_EXPRESSION "libs/CCAppCommon/src/ccApplicationBase.cpp[ \r\n]+releases[ \r\n]+the[ \r\n]+statics.*no[ \r\n]+call[ \r\n]+of[ \r\n]+ccGLProcessObjects::Release" )
set_tests_properties( TestGLContextEndHasOneReleaseControl_ownerWithTwoParts PROPERTIES
    PASS_REGULAR_EXPRESSION "calls[ \r\n]+ccMaterial::ReleaseTextures[ \r\n]+0[ \r\n]+times" )
set_tests_properties( TestGLContextEndHasOneReleaseControl_noOwner PROPERTIES
    PASS_REGULAR_EXPRESSION "no[ \r\n]+owner[ \r\n]+libs/qCC_db/src/ccGLProcessObjects.cpp" )
set_tests_properties( TestGLContextEndHasOneReleaseControl_noDefinition PROPERTIES
    PASS_REGULAR_EXPRESSION "allowed[ \r\n]+line[ \r\n]+is[ \r\n]+not[ \r\n]+there[ \r\n]+one[ \r\n]+time" )

# CC_GL_SKIP gives the answer of the lack to a function that has none (#79): the function ends at the macro after a
# refusal that is not of GLTestHarness::create, and must fail on a machine that must have all. A macro that only
# returns gives a function that passes, which CheckTestFailsAt.cmake refuses.
cc_add_control_test( TestGLSkipMacroGivesTheAnswer TestGLHarnessTeardown refusalThatIsNotOfCreateGetsItsAnswerAtTheSkipMacro
    ends-at-the-skip-macro "No OpenGL 2[.]1 compatibility context[^\n]*, and CC_TEST_REQUIRE_GL is 1" )
set_property( TEST TestGLSkipMacroGivesTheAnswer APPEND PROPERTY ENVIRONMENT "CC_TEST_REQUIRE_GL=1" )

# Controls of TestGLSkipMacroGivesTheAnswer (#274, for #79): the function ends at a look-alike of the macro (test code).
# A look-alike that only returns gives no answer: the function passes, and CheckTestFailsAt.cmake must refuse it.
# A look-alike that gives the answer and does not return lets the function go on: its own check must fail.
cc_add_control_test( TestGLSkipMacroOnlyReturnsControl TestGLHarnessTeardown refusalThatIsNotOfCreateGetsItsAnswerAtTheSkipMacro
    ends-at-a-macro-that-only-returns "No OpenGL 2[.]1 compatibility context[^\n]*, and CC_TEST_REQUIRE_GL is 1"
    SCRIPT_TEXT "passed,[ \r\n]+but[ \r\n]+it[ \r\n]+must[ \r\n]+fail" )
cc_add_control_test( TestGLSkipMacroDoesNotReturnControl TestGLHarnessTeardown refusalThatIsNotOfCreateGetsItsAnswerAtTheSkipMacro
    ends-at-a-macro-that-does-not-return "the function went on past the skip macro" )
set_property( TEST TestGLSkipMacroOnlyReturnsControl TestGLSkipMacroDoesNotReturnControl
    APPEND PROPERTY ENVIRONMENT "CC_TEST_REQUIRE_GL=1" )

# Draw-time benchmark of a mesh, cached against per-frame (a program, not a test: run it by hand on an idle machine)
add_executable( BenchMeshDraw
    BenchMeshDraw.cpp
    MeshFixtures.h
)

target_link_libraries( BenchMeshDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
)

# Time of a CPU point pick at the centre pixel of a large cloud, and of its octree build (#237).
# A program, not a test: no add_test, so no commit runs it. Run it by hand on an idle machine.
add_executable( BenchCloudPick
    BenchCloudPick.cpp
)

target_link_libraries( BenchCloudPick
    PRIVATE
        QCC_DB_LIB
)

# Smoke runs of BenchMeshDraw: tiny sizes, 3 frames; each one checks the result lines (not a measurement).
# The bench runs only through these tests. A run without GL prints "(skip)" and is skipped.
# 'regex' must match the whole output; '.*' also crosses lines.
function( cc_bench_mesh_smoke name regex )
    add_test( NAME BenchMeshDrawSmoke_${name} COMMAND BenchMeshDraw ${ARGN} )
    set_tests_properties( BenchMeshDrawSmoke_${name} PROPERTIES
        PASS_REGULAR_EXPRESSION "${regex}"
        SKIP_REGULAR_EXPRESSION "no OpenGL 2.1 compatibility context \\(skip\\)"
        TIMEOUT 120
    )
endfunction()

# the four series of a run print in this order: static cached, static perframe, dynamic cached, dynamic perframe
set( CC_SMOKE_MS "culling=0 ms=[0-9.]+" )
cc_bench_mesh_smoke( grid
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 meshRuns=1 cloudDrawCalls=0 normalLinesSent=0.*static perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=0 meshBlocksTotal=0 meshRuns=0.*dynamic cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048.*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048"
    2048 3 scene=grid )
# 30 % hidden: the cache draws the kept triangles (#7); 614 of the 2048 triangles keep three visible vertices.
# With the cache off, the mesh takes the glBegin path
cc_bench_mesh_smoke( hidden30
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=614 .*static perframe path=Fallback ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=614 .*dynamic cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=614 .*dynamic perframe path=Fallback ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=614 "
    2048 3 scene=hidden30 )
# a table change before each frame: the cached path makes the kept list again (vertex 0 hidden in the last frame)
cc_bench_mesh_smoke( tablechange
    "dynamic perframe path=Fallback ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=614 .*table cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=61[0-3] "
    2048 3 scene=hidden30 tablechange=1 )
# several materials draw from the cache, one call per run (#9); with the cache off they take the glBegin path
cc_bench_mesh_smoke( materials16
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=16 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 meshRuns=16 .*dynamic perframe path=Fallback ${CC_SMOKE_MS} meshDrawCalls=16 trianglesSent=2048 "
    2048 3 Texture scene=materials16 )
cc_bench_mesh_smoke( materialsAlt
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=2048 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 meshRuns=2048 .*dynamic perframe path=Fallback ${CC_SMOKE_MS} meshDrawCalls=2048 trianglesSent=2048 "
    2048 3 Texture scene=materialsAlt )
cc_bench_mesh_smoke( planes
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=100 trianglesSent=200 meshBlocksDrawn=100 meshBlocksTotal=100 meshRuns=100 .*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=100 trianglesSent=200 "
    2 3 scene=planes count=100 )
cc_bench_mesh_smoke( count4
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=4 trianglesSent=8192 meshBlocksDrawn=4 meshBlocksTotal=4 meshRuns=4 .*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=4 trianglesSent=8192 "
    2048 3 count=4 )
# the timed frame draws the mesh and the normal lines of its 257 x 5 = 1285 vertices (and the points of those vertices);
# the lines draw from the GPU buffers of the vertices cloud (#63)
cc_bench_mesh_smoke( normals
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 meshRuns=1 cloudDrawCalls=[1-9][0-9]* normalLinesSent=1285 layout=Indexed normalLinesFromCache=1285[^0-9].*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=0 meshBlocksTotal=0 meshRuns=0 cloudDrawCalls=[1-9][0-9]* normalLinesSent=1285 layout=Indexed normalLinesFromCache=1285[^0-9]"
    2048 3 normals=1 )
# the same with the cloud caches off (cloudcache=0): the normal lines draw from RAM, none from the GPU buffers of the clouds (#63)
cc_bench_mesh_smoke( normalsRam
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 .*normalLinesSent=1285 layout=Indexed normalLinesFromCache=0[^0-9].*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} .*normalLinesSent=1285 layout=Indexed normalLinesFromCache=0[^0-9]"
    2048 3 normals=1 cloudcache=0 )
# per-triangle normals shown, lit: the cache draws the Expanded layout (3 vertices per triangle)
cc_bench_mesh_smoke( trinormals
    "mode=TriNormals .*scene=trinormals .*static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 meshRuns=1 cloudDrawCalls=0 normalLinesSent=0 layout=Expanded.*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=0 meshBlocksTotal=0 meshRuns=0 cloudDrawCalls=0 normalLinesSent=0 layout=Expanded"
    2048 3 scene=trinormals )
# moving: the camera flags are set; at 2048 triangles no mesh is above the L.O.D. threshold (2,500,000)
cc_bench_mesh_smoke( moving
    "moving=1.*static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 .*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 moving=1 )
# moving with the setting "When moved, decimate meshes over" at 1000: both paths read it. The per-frame series
# decimate (step ceil(3 x 2048 / 1000) = 7: ceil(2048 / 7) = 293 triangles); the cached series send at most
# 1000 triangles (#198): step ceil(2048 / 1000) = 3, ceil(2048 / 3) = 683 triangles
cc_bench_mesh_smoke( movingOver
    "moving=1 over=1000 .*static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=683 .*static perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=[0-9]+ trianglesSent=293 .*dynamic cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=683 "
    2048 3 moving=1 over=1000 )
# a cloud of 300,000 points over the setting (100,000): the slow path is an LOD pass, the cached path a stride draw
cc_bench_mesh_smoke( cloud
    "scene=cloud points=300000 .*moving perframe path=Old ms=[0-9.]+ pointsSent=[1-9][0-9]* lodPasses=[1-9][0-9]*.*moving cached path=Cached ms=[0-9.]+ pointsSent=99998 lodPasses=0"
    300000 3 scene=cloud moving=1 over=100000 )
# decimate=0: the setting "Decimate ... on move" off. A moving frame over the setting draws every triangle on both paths
cc_bench_mesh_smoke( movingNoDecimate
    "moving=1 over=1000 decimate=0 lod=1 .*static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 .*static perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 moving=1 over=1000 decimate=0 )
# lod=0: the L.O.D. of the window off (no CC_LOD_ACTIVATED). The per-frame path then draws every triangle, as upstream does
# (the cached path over its limit: TestMeshMovingDraw::lodOffDrawsFull, #200)
cc_bench_mesh_smoke( movingNoLod
    "moving=1 over=1000 decimate=1 lod=0 .*static perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 moving=1 over=1000 lod=0 )
# a cloud over the setting with decimate=0 or lod=0: no LOD structure, no LOD pass, every point on both paths.
# Every cloud series warms up first (#204): its line ends with the warm-up words (see "An honest cloud bench" below)
set( CC_SMOKE_WARMUP "warmupFrames=[1-9][0-9]* warmupSettled=[01]" )
cc_bench_mesh_smoke( cloudNoDecimate
    "scene=cloud points=300000 .*decimate=0 lod=1.*moving perframe path=Old ms=[0-9.]+ pointsSent=300000 lodPasses=0 [^\n]*order=random ${CC_SMOKE_WARMUP}.*moving cached path=Cached ms=[0-9.]+ pointsSent=300000 lodPasses=0 [^\n]*order=random ${CC_SMOKE_WARMUP}"
    300000 3 scene=cloud moving=1 over=100000 decimate=0 )
cc_bench_mesh_smoke( cloudNoLod
    "scene=cloud points=300000 .*decimate=1 lod=0.*moving perframe path=Old ms=[0-9.]+ pointsSent=300000 lodPasses=0.*moving cached path=Cached ms=[0-9.]+ pointsSent=300000 lodPasses=0"
    300000 3 scene=cloud moving=1 over=100000 lod=0 )
cc_bench_mesh_smoke( zoom
    "zoom=4.*static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 .*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 zoom=4 )
cc_bench_mesh_smoke( culling0
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 .*dynamic perframe path=PerFrameShader ${CC_SMOKE_MS} meshDrawCalls=1 "
    2048 3 culling=0 full )
# culling=1 prints the share of skipped blocks first (#19). 65,536 triangles: 128 rows of 256 quads; blocks of 16,384 are
# 4 bands of 32 rows. Zoomed 16 times toward the centre, the view holds about 8 rows around the border of bands 2 and 3.
cc_bench_mesh_smoke( culling1Share
    "culling=1.*share blockTriangles=65536 zoom=16 blocksTotal=1 blocksSkipped=0 skippedShare=0.0000.*share blockTriangles=16384 zoom=16 blocksTotal=4 blocksSkipped=2 skippedShare=0.5000"
    65536 3 culling=1 zoom=16 )
# culling=1 draws the culled frames: 262,144 triangles are 4 blocks of 128 rows; zoomed 16 times, the view holds the rows
# around row 256, in blocks 1 and 2 (one range: one call). The per-frame series never cull. The dynamic series moves a
# vertex before each frame: the box table is never settled, so every block is drawn and no box is scanned (#19 M-4).
cc_bench_mesh_smoke( culling1Draw
    "static cached path=Cached culling=1 ms=[0-9.]+ meshDrawCalls=1 trianglesSent=131072 meshBlocksDrawn=2 meshBlocksTotal=4 meshRuns=1 .*static perframe path=PerFrameShader culling=1 ms=[0-9.]+ meshDrawCalls=[0-9]+ trianglesSent=262144 meshBlocksDrawn=0 meshBlocksTotal=0 .*dynamic cached path=Cached culling=1 ms=[0-9.]+ meshDrawCalls=1 trianglesSent=262144 meshBlocksDrawn=4 meshBlocksTotal=4 "
    262144 3 culling=1 zoom=16 )
# culling=0 at the same view: every block is drawn
cc_bench_mesh_smoke( culling0Zoom
    "static cached path=Cached ${CC_SMOKE_MS} meshDrawCalls=1 trianglesSent=262144 meshBlocksDrawn=4 meshBlocksTotal=4 meshRuns=1 "
    262144 3 culling=0 zoom=16 )
# a still frame never reads the setting (R3): over= without moving=1 is refused, so no run is labelled with it
cc_bench_mesh_smoke( overNeedsMoving "over= needs moving=1" 2048 3 over=10000000 )
cc_bench_mesh_smoke( decimateNeedsMoving "decimate= and lod= need moving=1" 2048 3 decimate=0 )
cc_bench_mesh_smoke( lodNeedsMoving "decimate= and lod= need moving=1" 2048 3 lod=1 )

# scenario= (#201): a real user action at 1920 x 1080 with the application defaults (GPU caches on, block culling on),
# two series per call (cached, perframe), the object centred. The calls are those of compare-with-upstream.sh, at tiny sizes.
# Grid of 2048 triangles: 4 rows of 256 quads, vertices x 0..256, y 0..4, z (7 i mod 5) 0..4: box centre (128, 2, 2),
# one block of ccMeshBlockTriangles (65,536). The whole object is on screen: every triangle is sent, one block of one.
set( CC_SMOKE_MS1 "culling=1 ms=[0-9.]+" )
set( CC_SMOKE_CENTRE_2048 "objectCentre=\\(128\\.000,2\\.000,2\\.000\\) viewCentre=\\(128\\.000,2\\.000,2\\.000\\)" )
cc_bench_mesh_smoke( scenarioViewGrid
    "view ${CC_SMOKE_CENTRE_2048}.*view cached path=Cached ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 .*view perframe path=PerFrameShader ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 full scene=grid scenario=view decimate=0 )
# the object centre and the view centre (read back from the GL matrices) are both the box centre of the fixture
cc_bench_mesh_smoke( scenarioCentre "${CC_SMOKE_CENTRE_2048}" 2048 3 full scene=grid scenario=view decimate=0 )
# orbit: the projection holds the bounding sphere, so the whole grid stays on screen in every frame
cc_bench_mesh_smoke( scenarioOrbitGrid
    "moving=1 .*orbit ${CC_SMOKE_CENTRE_2048}.*orbit cached path=Cached ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 meshBlocksDrawn=1 meshBlocksTotal=1 .*orbit perframe path=PerFrameShader ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 full scene=grid scenario=orbit decimate=0 moving=1 )
# zoom: 262,144 triangles are 512 rows of 256 quads (y 0..512, centre (128, 256, 2)), 4 blocks of 128 rows. The fit view
# holds the half size plus 5 % (the height decides: 256 x 1.05 = 268.8 > 128 x 1.05 / (1920 / 1080) = 75.6);
# zoomed 4 times, the view holds y 256 -+ 268.8 / 4 = 188.8 .. 323.2: blocks 1 and 2 (rows 128..383), one range.
# The per-frame series never cull; they send ccChunk::SIZE (65,536) triangles per call: 262,144 / 65,536 = 4 calls
cc_bench_mesh_smoke( scenarioZoomGrid
    "zoom=4 .*zoom objectCentre=\\(128\\.000,256\\.000,2\\.000\\) viewCentre=\\(128\\.000,256\\.000,2\\.000\\).*zoom cached path=Cached ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=131072 meshBlocksDrawn=2 meshBlocksTotal=4 .*zoom perframe path=PerFrameShader ${CC_SMOKE_MS1} meshDrawCalls=4 trianglesSent=262144 "
    262144 3 full scene=grid scenario=zoom decimate=0 )
# colors: the colors come from the scalar fields (mode SF); a switch of field does not change the work: every triangle
cc_bench_mesh_smoke( scenarioColorsGrid
    "mode=SF .*colors cached path=Cached ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 .*colors perframe path=PerFrameShader ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 "
    2048 3 full scene=grid scenario=colors decimate=0 )
# cut: the centre is x = 128. The last frame (frame 2, as frame 0) hides x < 128: the quads of columns 128..255 keep their
# 3 vertices, 128 quads x 4 rows x 2 = 1024 triangles (the other frame keeps columns 0..127: also 1024). Half of 2048.
# With a visibility table the cache off takes the glBegin path (as hidden30)
cc_bench_mesh_smoke( scenarioCutGrid
    "cut cached path=Cached ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=1024 .*cut perframe path=Fallback ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=1024 "
    2048 3 full scene=grid scenario=cut decimate=0 )
# Cloud of 4096 points: one block of ccChunk::SIZE (65,536), spread over the whole 10 x 10 square, so no view of the
# centre skips it. Every scenario sends every point on both paths, with no LOD pass (decimation off).
# Each line names the order of the points (scan for zoom, else random) and its warm-up (#204)
foreach( scenario view zoom colors )
    set( order random )
    if( scenario STREQUAL "zoom" )
        set( order scan )
    endif()
    cc_bench_mesh_smoke( scenario_${scenario}_Cloud
        "scene=cloud points=4096 .*${scenario} cached path=Cached ms=[0-9.]+ pointsSent=4096 lodPasses=0 [^\n]*order=${order} ${CC_SMOKE_WARMUP}.*${scenario} perframe path=Old ms=[0-9.]+ pointsSent=4096 lodPasses=0 [^\n]*order=${order} ${CC_SMOKE_WARMUP}"
        4096 3 full scene=cloud scenario=${scenario} decimate=0 )
endforeach()
cc_bench_mesh_smoke( scenarioOrbitCloud
    "scene=cloud points=4096 .*moving=1 .*orbit cached path=Cached ms=[0-9.]+ pointsSent=4096 lodPasses=0 [^\n]*order=random ${CC_SMOKE_WARMUP}.*orbit perframe path=Old ms=[0-9.]+ pointsSent=4096 lodPasses=0 [^\n]*order=random ${CC_SMOKE_WARMUP}"
    4096 3 full scene=cloud scenario=orbit decimate=0 moving=1 )
# cut on a cloud (#202): the cached series draws from the cloud cache and sends the visible points only (the element buffer
# of the visible points); the perframe series (cache off) sends every point with its visibility, and the shader drops the
# hidden ones. The last frame (f = 2) hides x < centre: CloudFixtures::MakeCloud(4096) has CC_CUT_CLOUD_KEPT_POINTS points
# with x >= centre, so that many sent. Derived from the generator of the fixture: x = float(10 * u), u the first of the 5
# values that each point draws (x, y, z, normal x, normal y: the same order with every compiler, #214);
# centre = (min x + max x) / 2 = 5.000033; no point at the centre.
# TestCloudFixtures counts the same value again from the generator alone, and on the cloud of the fixture
set( CC_CUT_CLOUD_KEPT_POINTS 2041 )
cc_bench_mesh_smoke( scenarioCutCloud
    "scene=cloud points=4096 .*cut cached path=Cached ms=[0-9.]+ pointsSent=${CC_CUT_CLOUD_KEPT_POINTS} lodPasses=0.*cut perframe path=Old ms=[0-9.]+ pointsSent=4096 lodPasses=0"
    4096 3 full scene=cloud scenario=cut decimate=0 )

# The clouds of CloudFixtures are the same with every compiler: each draw of the generator goes to a fixed coordinate (#214; no GL)
add_executable( TestCloudFixtures
    TestCloudFixtures.cpp
    CloudFixtures.h
    FixtureDraws.h
)

set_target_properties( TestCloudFixtures PROPERTIES AUTOMOC ON )

target_compile_definitions( TestCloudFixtures PRIVATE CC_CUT_CLOUD_KEPT_POINTS=${CC_CUT_CLOUD_KEPT_POINTS} )

target_link_libraries( TestCloudFixtures
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudFixtures COMMAND TestCloudFixtures )

# An honest cloud bench (#204). Every cloud series runs untimed warm-up frames first; its line says how many, and whether
# the frame time settled (a tiny frame need not settle: either value passes; the line must say it). 'order' names the
# order of the points
# (CC_SMOKE_WARMUP; the smokes cloudNoDecimate, scenario_<scenario>_Cloud and scenarioOrbitCloud check the warm-up words)
# colors on a cloud: frame 0 and frame 2 switch the field, frame 1 and frame 3 change nothing; the switch frames and the
# still frames are timed apart. The counters are those of the last frame. A switch sends the colors of every point again:
# 4096 points x 4 bytes = 16384 bytes (the cached path makes the color buffer again, the old path streams it).
# The old path streams the colors of a scalar field in every frame, switch or not: its counter does not tell the frames
# apart, so only the cached line shows the kind of the last frame. 3 frames: the last one is a switch
cc_bench_mesh_smoke( cloudColorsSwitchFrame
    "colors cached path=Cached [^\n]*bytesBufferBuilds=16384 bytesStreamUploads=0 [^\n]*msSwitch=[0-9.]+ msStill=[0-9.]+.*colors perframe path=Old [^\n]*bytesBufferBuilds=0 bytesStreamUploads=16384 [^\n]*msSwitch=[0-9.]+ msStill=[0-9.]+"
    4096 3 full scene=cloud scenario=colors decimate=0 )
# 4 frames: the last one is a still frame, the cached path sends nothing again
cc_bench_mesh_smoke( cloudColorsStillFrame
    "colors cached path=Cached [^\n]*bytesBufferBuilds=0 bytesStreamUploads=0 [^\n]*msSwitch=[0-9.]+ msStill=[0-9.]+.*colors perframe path=Old [^\n]*msSwitch=[0-9.]+ msStill=[0-9.]+"
    4096 4 full scene=cloud scenario=colors decimate=0 )
# range on a cloud (#227): every frame moves the start of the display range of the shown field, as a drag on the histogram.
# The values do not change: the cached path builds no buffer (the display program reads the range at the draw)
cc_bench_mesh_smoke( cloudRangeDrag
    "range cached path=Cached [^\n]*bytesBufferBuilds=0 bytesStreamUploads=0 .*range perframe path=Old "
    4096 3 full scene=cloud scenario=range decimate=0 )
# hold=1: no frame switches, so there is no switch time (n/a, never 0); series=pc: perframe first.
# frametimes=1: on stderr (before the result lines), the time of every warm-up frame and of every timed frame (4 here)
cc_bench_mesh_smoke( cloudColorsHold
    "series=pc hold=1.*colors perframe warmup_ms=([0-9.]+,)+[^0-9.,].*colors perframe frame_ms=[0-9.]+,[0-9.]+,[0-9.]+,[0-9.]+,[^0-9.,].*colors perframe path=Old [^\n]*msSwitch=n/a msStill=[0-9.]+.*colors cached path=Cached [^\n]*bytesBufferBuilds=0 bytesStreamUploads=0 [^\n]*msSwitch=n/a msStill=[0-9.]+"
    4096 4 full scene=cloud scenario=colors decimate=0 hold=1 series=pc frametimes=1 )
# switchevery=4 (#227): frames 0, 4, 8... switch, the 3 frames after each switch change nothing; the still frames are also
# timed by their position after the switch (msStill1..3). 3 frames: the last one (frame 2) is a still frame, the cached
# path sends nothing (the control: cloudColorsSwitchFrame, the same run without the option, sends 16384 bytes in frame 2);
# no frame is at position 3 (n/a). frametimes=1 adds one stderr line per position (still<k>_ms=)
cc_bench_mesh_smoke( cloudColorsSwitchEveryStillFrame
    "switchevery=4.*colors cached frame_ms=[0-9.]+,[0-9.]+,[0-9.]+,[^0-9.,].*colors cached still1_ms=[0-9.]+,[^0-9.,].*colors cached still2_ms=[0-9.]+,[^0-9.,].*colors cached still3_ms=[^0-9.,].*colors cached path=Cached [^\n]*bytesBufferBuilds=0 bytesStreamUploads=0 [^\n]*msSwitch=[0-9.]+ msStill=[0-9.]+ switchEvery=4 msStill1=[0-9.]+ msStill2=[0-9.]+ msStill3=n/a[^\n]*\n.*colors perframe path=Old [^\n]*switchEvery=4 msStill1=[0-9.]+ msStill2=[0-9.]+ msStill3=n/a"
    4096 3 full scene=cloud scenario=colors decimate=0 switchevery=4 frametimes=1 )
# 5 frames: the last one (frame 4) is the second switch, the cached path makes the color buffer again
cc_bench_mesh_smoke( cloudColorsSwitchEverySwitchFrame
    "colors cached path=Cached [^\n]*bytesBufferBuilds=16384 bytesStreamUploads=0 [^\n]*msSwitch=[0-9.]+ msStill=[0-9.]+ switchEvery=4 msStill1=[0-9.]+ msStill2=[0-9.]+ msStill3=[0-9.]+"
    4096 5 full scene=cloud scenario=colors decimate=0 switchevery=4 )
# switchevery= is an option of colors on a cloud, from 2 frames up; hold=1 leaves it no switch
cc_bench_mesh_smoke( switchEveryNeedsCloudColors "switchevery= needs scene=cloud with scenario=colors" 4096 3 scene=cloud scenario=view switchevery=4 )
cc_bench_mesh_smoke( switchEveryNeedsCloud "switchevery= needs scene=cloud with scenario=colors" 2048 3 scene=grid scenario=colors switchevery=4 )
cc_bench_mesh_smoke( switchEveryRefusesOne "switchevery= is a number of frames from 2 to 40" 4096 3 scene=cloud scenario=colors switchevery=1 )
cc_bench_mesh_smoke( switchEveryRefusesHold "switchevery= needs a run that switches \\(no hold=1\\)" 4096 3 scene=cloud scenario=colors switchevery=4 hold=1 )
# The scan-order cloud (order=scan; scenario=zoom takes it): the points follow a Z-order walk of a 1024 x 1024 grid over
# the 10 x 10 square, so a block of ccChunk::SIZE (65,536) points holds a compact part of the square.
# 1,048,576 points: one point per cell; 16 blocks, each a square of 256 x 256 cells (2.5 x 2.5), a 4 x 4 board.
# The zoomed view (the half sizes of the fit view, 5 x 1.05 = 5.25 high and 5.25 x 1920 / 1080 = 9.33 wide, divided by 4)
# holds x 5 -+ 2.33 and y 5 -+ 1.31: inside the 4 middle squares (2.5 .. 7.5), 0.17 (70 pixels) away from the others.
# The cached series draws those 4 blocks: 4 x 65,536 = 262,144 points. The old path never culls
cc_bench_mesh_smoke( cloudZoomScanOrder
    "zoom cached path=Cached ms=[0-9.]+ pointsSent=262144 [^\n]*blocksDrawn=4 blocksTotal=16 [^\n]*order=scan .*zoom perframe path=Old ms=[0-9.]+ pointsSent=1048576 [^\n]*order=scan "
    1048576 3 full scene=cloud scenario=zoom decimate=0 )
# the control: the same view of the cloud in random order skips no block (every block spreads over the whole square)
cc_bench_mesh_smoke( cloudZoomRandomOrder
    "zoom cached path=Cached ms=[0-9.]+ pointsSent=1048576 [^\n]*blocksDrawn=16 blocksTotal=16 [^\n]*order=random "
    1048576 3 full scene=cloud scenario=zoom decimate=0 order=random )
# order=scan with another scenario: the whole cloud is on screen, every block is drawn
cc_bench_mesh_smoke( cloudViewScanOrder
    "view cached path=Cached ms=[0-9.]+ pointsSent=1048576 [^\n]*blocksDrawn=16 blocksTotal=16 [^\n]*order=scan "
    1048576 3 full scene=cloud scenario=view decimate=0 order=scan )
# order= is an option of the cloud; another word than random or scan is refused
cc_bench_mesh_smoke( orderNeedsCloud "order= needs scene=cloud" 2048 3 order=scan )
cc_bench_mesh_smoke( orderRefusesWord "order= is random or scan" 4096 3 scene=cloud moving=1 order=grid )
# series= and hold= are options of a cloud scenario
cc_bench_mesh_smoke( seriesNeedsCloudScenario "series=, frametimes= and hold= need scene=cloud with scenario=" 2048 3 series=pc )
# the scenario sets the view, the culling and the caches: an option that would change them is refused; orbit is the only
# moving scenario; the scenarios have a grid and a cloud only
cc_bench_mesh_smoke( scenarioRefusesZoom "scenario= sets zoom=" 2048 3 scenario=view zoom=2 )
cc_bench_mesh_smoke( scenarioRefusesCulling "scenario= sets culling=" 2048 3 scenario=view culling=0 )
cc_bench_mesh_smoke( scenarioOrbitNeedsMoving "scenario=orbit needs moving=1" 2048 3 scenario=orbit decimate=0 )
cc_bench_mesh_smoke( scenarioStillRefusesMoving "scenario=cut needs a still camera" 2048 3 scenario=cut decimate=0 moving=1 )
cc_bench_mesh_smoke( scenarioScene "scenario= needs scene=grid or scene=cloud" 2048 3 scene=hidden30 scenario=view )
cc_bench_mesh_smoke( scenarioRefusesMode "scenario= sets the display mode" 2048 3 RGB scenario=view )
# with scenario=, decimate= and lod= need no moving=1 (a still camera with the settings of the window)
cc_bench_mesh_smoke( scenarioStillLod "view cached path=Cached ${CC_SMOKE_MS1} meshDrawCalls=1 trianglesSent=2048 " 2048 3 scenario=view decimate=0 lod=1 )

# Cloud draw statistics record (the draw counters need an OpenGL 2.1 compatibility context)
add_executable( TestCloudDrawStats
    TestCloudDrawStats.cpp
)

set_target_properties( TestCloudDrawStats PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudDrawStats
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudDrawStats COMMAND TestCloudDrawStats )

# The sink of the per-paint draw statistics lines: a file with buffered writes, or a memory ring for the tests (#275); no GL
add_executable( TestDrawStatsSink
    TestDrawStatsSink.cpp
)

set_target_properties( TestDrawStatsSink PROPERTIES AUTOMOC ON )

target_link_libraries( TestDrawStatsSink
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestDrawStatsSink COMMAND TestDrawStatsSink )

# A per-paint statistics line has no route to the log of the application (#275): the statistics module does not name
# ccLog, and no other product file has the mark of a line. The check reads the source text only
# (CheckDrawStatsLineRoute.cmake).
# The controls read look-alike product files, made in the build folder (in the source tree, the check itself would
# read them):
# - logInModule: a module that gives its line to the log, as the paint did before #275;
# - markElsewhere: a paint that makes a line of its own for the log;
# - twoMakers: a module with a second maker of a line;
# - noModule: a tree with no module, so the check shows that it fails when it reads another code than the one it was
#   written for
add_test( NAME TestDrawStatsLineHasNoRouteToTheLog
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckDrawStatsLineRoute.cmake
)

set( CC_DRAW_STATS_ROUTE_CONTROL_DIR "${CMAKE_CURRENT_BINARY_DIR}/TestDrawStatsLineHasNoRouteToTheLogControl" )
set( CC_DRAW_STATS_LOOK_HEADER "struct ccGLDrawStats\n{\n};\n" )
set( CC_DRAW_STATS_LOOK_SOURCE "void Write()\n{\n\tline += \"[DrawStats] paint=\";\n}\n" )
foreach( control logInModule markElsewhere twoMakers )
    file( WRITE "${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/${control}/libs/qCC_db/include/ccGLDrawStats.h" "${CC_DRAW_STATS_LOOK_HEADER}" )
endforeach()
file( WRITE "${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/logInModule/libs/qCC_db/src/ccGLDrawStats.cpp"
    "${CC_DRAW_STATS_LOOK_SOURCE}void Paint()\n{\n\tccLog::Print(line);\n}\n" )
file( WRITE "${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/markElsewhere/libs/qCC_db/src/ccGLDrawStats.cpp" "${CC_DRAW_STATS_LOOK_SOURCE}" )
file( WRITE "${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/markElsewhere/libs/look/src/LookAlikePaint.cpp"
    "void Paint()\n{\n\tccLog::Print(QString(\"[DrawStats] pointsSent=%1\").arg(stats.pointsSent));\n}\n" )
file( WRITE "${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/twoMakers/libs/qCC_db/src/ccGLDrawStats.cpp"
    "${CC_DRAW_STATS_LOOK_SOURCE}QString Text()\n{\n\treturn \"[DrawStats]\";\n}\n" )
file( WRITE "${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/noModule/libs/look/src/LookAlikePaint.cpp" "void Paint()\n{\n}\n" )

foreach( control logInModule markElsewhere twoMakers noModule )
    add_test( NAME TestDrawStatsLineHasNoRouteToTheLogControl_${control}
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CC_DRAW_STATS_ROUTE_CONTROL_DIR}/${control}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckDrawStatsLineRoute.cmake
    )
endforeach()

# (cmake breaks the long line of the message at a space)
set_tests_properties( TestDrawStatsLineHasNoRouteToTheLogControl_logInModule PROPERTIES
    PASS_REGULAR_EXPRESSION "names[ \r\n]+the[ \r\n]+log[ \r\n]+.ccLog.[ \r\n]+in[ \r\n]+libs/qCC_db/src/ccGLDrawStats.cpp"
)
set_tests_properties( TestDrawStatsLineHasNoRouteToTheLogControl_markElsewhere PROPERTIES
    PASS_REGULAR_EXPRESSION "have[ \r\n]+its[ \r\n]+mark:[ \r\n]+libs/look/src/LookAlikePaint.cpp"
)
set_tests_properties( TestDrawStatsLineHasNoRouteToTheLogControl_twoMakers PROPERTIES
    PASS_REGULAR_EXPRESSION "2[ \r\n]+times,[ \r\n]+not[ \r\n]+one[ \r\n]+time"
)
set_tests_properties( TestDrawStatsLineHasNoRouteToTheLogControl_noModule PROPERTIES
    PASS_REGULAR_EXPRESSION "of[ \r\n]+the[ \r\n]+statistics[ \r\n]+module[ \r\n]+is[ \r\n]+not[ \r\n]+there"
)

# The memory sink of the statistics lines, and the read of its lines, stay in test code (#275): no product file has
# their names, but the two files of the module. So no product code can read a line back and give it to the log.
# The control reads the look-alike product file of the tests of this kind
add_test( NAME TestOnlyNamesDrawStatsMemory
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        "-DNAME=OpenMemory|MemoryLines"
        -DALLOWED=libs/qCC_db/include/ccGLDrawStats.h,libs/qCC_db/src/ccGLDrawStats.cpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

add_test( NAME TestOnlyNamesDrawStatsMemoryControl
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_CURRENT_SOURCE_DIR}/TestOnlyNamesControl
        "-DNAME=OpenMemory|MemoryLines"
        -DALLOWED=libs/qCC_db/include/ccGLDrawStats.h,libs/qCC_db/src/ccGLDrawStats.cpp
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckTestOnlyNames.cmake
)

# (cmake breaks the line of the message at a space that depends on the length of the name)
set_tests_properties( TestOnlyNamesDrawStatsMemoryControl PROPERTIES
    PASS_REGULAR_EXPRESSION "product[ \r\n]+files[ \r\n]+have[ \r\n]+it:[ \r\n]+libs/ProductLookAlike.h"
)

# A record of draw statistics has no text form, and the statistics have no switch apart from the sink (#275):
# DrawStatsLineProbe.cpp has the routes of a paint that asks the record for the text of its line (the text went to
# the log), and of a caller that turns the statistics on with no sink, and the compiler must refuse each. The 'Kept'
# target gives the record to the sink: the compiler must accept it, so a refusal comes from the route only. The
# control asks for a refusal of the 'Kept' target, so it shows that the check can fail. No build makes these targets.
function( cc_add_draw_stats_probe_test name target route expect pattern )
    if( NOT TARGET ${target} )
        add_library( ${target} OBJECT EXCLUDE_FROM_ALL DrawStatsLineProbe.cpp )
        target_compile_definitions( ${target} PRIVATE CC_PROBE_ROUTE=${route} )
        target_link_libraries( ${target} PRIVATE QCC_DB_LIB )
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

cc_add_draw_stats_probe_test( TestDrawStatsRecordToTheSinkCompiles DrawStatsLineProbeKept 0 accepted "accepted" )
cc_add_draw_stats_probe_test( TestDrawStatsLineTextRefused DrawStatsLineProbeText 1 refused
    ".toLogLine.: is not a member of .ccGLDrawStats.|has no member named .toLogLine.|no member named .toLogLine." )
cc_add_draw_stats_probe_test( TestDrawStatsSwitchWithNoSinkRefused DrawStatsLineProbeSwitch 2 refused
    ".SetEnabled.: is not a member of .ccGLDrawStats.|has no member named .SetEnabled.|no member named .SetEnabled." )
cc_add_draw_stats_probe_test( TestDrawStatsLineRefusalControl DrawStatsLineProbeKept 0 refused "a diagnostic that the compiler never prints" )
set_tests_properties( TestDrawStatsLineRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# Cached draw of the octree display: each mode from GPU buffers, with the picture of the old path (#176; needs an OpenGL 2.1 compatibility context)
add_executable( TestOctreeCachedDraw
    TestOctreeCachedDraw.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
)

set_target_properties( TestOctreeCachedDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestOctreeCachedDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestOctreeCachedDraw COMMAND TestOctreeCachedDraw )

# Control (#273): the release of the list of before #273 does not reach the buffers of an octree
cc_add_control_test( TestOctreeCachedDrawReleaseMissesTheOctreeControl TestOctreeCachedDraw refreshGPUCacheFreesTheBuffersOfTheOctree
    release-misses-the-octree "the octree keeps [0-9]+ GPU bytes after the release" )
# Control (#273): a release whose owners include the octree frees its buffers ("Reset all VBOs" must not)
cc_add_control_test( TestOctreeCachedDrawResetReachesTheOctreeControl TestOctreeCachedDraw resetAllVBOsLeavesTheBuffersOfTheOctree
    reset-reaches-the-octree "freed [0-9]+ bytes of a cloud that holds only the buffers of its octree" )
# Control (#272): an old-path draw in the place of the takeover keeps the display list
cc_add_control_test( TestOctreeCachedDrawNoTakeoverControl TestOctreeCachedDraw cachedDrawFreesTheDisplayListOfTheOldPath
    no-takeover "the display list of the old path is still a GL list after the draw that followed it"
    DATA_TAG MEAN_POINTS )
# Control (#272): a shown cached draw in the place of the entity picking draw frees the display list
cc_add_control_test( TestOctreeCachedDrawPickingIsShownControl TestOctreeCachedDraw cachedPickingDrawKeepsTheDisplayList
    picking-draw-is-shown "the draw of the cached path freed the display list of the shown draw" )
# Control (#272): clear() with no current context leaves the display list in GL (as upstream)
cc_add_control_test( TestOctreeCachedDrawClearWithNoContextControl TestOctreeCachedDraw clearFreesTheDisplayListInItsContext
    clear-with-no-context "the display list is still a GL list after clear" )

# Mesh draw statistics: the mesh counters of the record on each draw path (needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshDrawStats
    TestMeshDrawStats.cpp
    MeshFixtures.h
)

set_target_properties( TestMeshDrawStats PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshDrawStats
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshDrawStats COMMAND TestMeshDrawStats )

# Asynchronous depth read (needs an OpenGL 2.1 compatibility context)
add_executable( TestGLAsyncDepthRead
    TestGLAsyncDepthRead.cpp
)

set_target_properties( TestGLAsyncDepthRead PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLAsyncDepthRead
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLAsyncDepthRead COMMAND TestGLAsyncDepthRead )
# heavy GPU draws, and a printed poll time (a measure): never in parallel with another test
set_tests_properties( TestGLAsyncDepthRead PROPERTIES RUN_SERIAL TRUE )

# A value that belongs to one OpenGL context: ccGLContextBound (#81) (needs an OpenGL 2.1 compatibility context)
add_executable( TestGLContextBound
    TestGLContextBound.cpp
)

set_target_properties( TestGLContextBound PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLContextBound
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLContextBound COMMAND TestGLContextBound )

# Controls (#274, for #81): a holder with no test of the current context gives its value with no current context,
# and in another context
cc_add_control_test( TestGLContextBoundNoContextControl TestGLContextBound noCurrentContextGivesNoValue
    holder-without-context-check "a value was given with no current context" )
cc_add_control_test( TestGLContextBoundOtherContextControl TestGLContextBound otherLiveContextGetsNoValue
    holder-without-context-check "the value of a context was given in another context" DATA_TAG "not shared" )

# A display list that belongs to one OpenGL context: ccGLContextDisplayList (#276)
# (needs an OpenGL 2.1 compatibility context)
add_executable( TestGLContextDisplayList
    TestGLContextDisplayList.cpp
    DisplayListNames.h
)

set_target_properties( TestGLContextDisplayList PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLContextDisplayList
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLContextDisplayList COMMAND TestGLContextDisplayList )

# Controls (#274, for #276): each test of the list runs on a look-alike with the fault that it names.
# A bare list name (the view code of before #276) replays and deletes the list of another owner in the next context,
# sends no picture in another live context, sends a picture with no context, and leaves its list at its end
cc_add_control_test( TestGLContextDisplayListStaleNameReplayedControl TestGLContextDisplayList nameOfAnEndedContextIsNotReplayed
    bare-list-name "the list of another owner was replayed: it has the name of the list of the ended context" )
cc_add_control_test( TestGLContextDisplayListStaleNameDeletedControl TestGLContextDisplayList nameOfAnEndedContextIsNotDeleted
    bare-list-name "a list of another owner was deleted: it has the name of the list of the ended context" )
cc_add_control_test( TestGLContextDisplayListOtherContextControl TestGLContextDisplayList otherLiveContextGetsThePictureWithNoList
    bare-list-name "the picture was not sent in another context than the one of the list" DATA_TAG "not shared" )
cc_add_control_test( TestGLContextDisplayListNoContextControl TestGLContextDisplayList noCurrentContextSendsNoPicture
    bare-list-name "the picture was sent with no current context" )
cc_add_control_test( TestGLContextDisplayListNoReleaseAtEndControl TestGLContextDisplayList endOfTheObjectDeletesItsListInItsContext
    bare-list-name "the list is still in GL after the end of its owner" )
# a release that drops the name with no delete leaves the list in GL
cc_add_control_test( TestGLContextDisplayListKeptAtFreeControl TestGLContextDisplayList freeDeletesTheListInItsContext
    list-kept-at-free "the list is still in GL after its release" )
# a list that compiles at each call is not replayed
cc_add_control_test( TestGLContextDisplayListCompiledEachCallControl TestGLContextDisplayList listIsCompiledOnceAndReplayedInItsContext
    list-compiled-at-each-call "the list was compiled again in its context" )

# Whole-cloud GPU cache of a point cloud, and the sliced upload of a buffer slot (needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudGLCache
    TestCloudGLCache.cpp
)

set_target_properties( TestCloudGLCache PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudGLCache
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudGLCache COMMAND TestCloudGLCache )

# Control (#274, for #130): a buffer with another usage hint among the buffers of the cache
cc_add_control_test( TestCloudGLCacheUsageControl TestCloudGLCache firstPrepareBuildsEachKind
    buffer-with-another-usage "a buffer does not have the usage hint of the caches" )
# Control (#274, for #87): an upload that does not see a GL error after its slices, in the place of the upload that meets one
cc_add_control_test( TestCloudGLCacheLateErrorControl TestCloudGLCache lateSliceErrorMarks
    slices-error-not-seen "a cache whose upload met a GL error after the slices did not fail" )

# The two write routes of ccGLBufferSlot::upload: mapped, and sliced when the mapping fails (needs an OpenGL 2.1 compatibility context)
add_executable( TestGLBufferUpload
    TestGLBufferUpload.cpp
)

set_target_properties( TestGLBufferUpload PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLBufferUpload
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLBufferUpload COMMAND TestGLBufferUpload )

# Control (#274, for #87): an upload that does not see a GL error after its slices, in the place of the upload that meets one
cc_add_control_test( TestGLBufferUploadLateErrorControl TestGLBufferUpload lateErrorAfterSlicesFailsUpload
    slices-error-not-seen "an upload whose slices met a GL error did not fail" DATA_TAG "no pointer one slice" )

# Point cloud draw from the whole-cloud GPU cache (needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudCachedDraw
    TestCloudCachedDraw.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
    StubDisplay.h
)

set_target_properties( TestCloudCachedDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudCachedDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudCachedDraw COMMAND TestCloudCachedDraw )

# Control (#274, for #245): a color scale that keeps the texture of an ended context draws no colour of the scale
cc_add_control_test( TestCloudCachedDrawStaleScaleControl TestCloudCachedDraw visibilityCachedEqualsOld
    scale-with-a-stale-texture "the scalar-field picture shows no colour of its scale" DATA_TAG "SF/1000" )

# Controls (#273): the release of the list of before #273 does not reach the chunk VBOs of a cloud; the release of
# the GPU memory of a cloud of #269, with its list by hand of two stores, misses another GPU store of the cloud
cc_add_control_test( TestCloudCachedDrawReleaseMissesTheVBOsControl TestCloudCachedDraw refreshGPUCacheFreesTheVBOsOfTheOldPath
    release-misses-the-vbos "the cloud keeps [0-9]+ VBO bytes after the release" )
cc_add_control_test( TestCloudCachedDrawHandListControl TestCloudCachedDraw resetAllVBOsReachesEachGPUStoreOfACloud
    release-by-hand-list "a GPU store of the cloud keeps 1000 bytes after the release of the cloud" )
# Control (#273): with no "Reset all VBOs", the failed state of the VBOs of a cloud stays
cc_add_control_test( TestCloudCachedDrawResetNotRunControl TestCloudCachedDraw resetAllVBOsEndsTheFailedStateOfTheVBOs
    reset-not-run "the failed state of the VBOs stays after .Reset all VBOs.: the cloud holds 0 VBO bytes after the next draw" )
# Control (#274, for #262): a share group that does not end keeps the chunk VBOs of its cloud
cc_add_control_test( TestCloudCachedDrawContextLivesControl TestCloudCachedDraw contextEndFreesTheVBOsOfTheOldPath
    context-does-not-end "the cloud keeps [0-9]+ VBO bytes after the end of its share group" )

# A result of the release of the GPU memory of clouds cannot be dropped (#269): the size that "Reset all VBOs" reports
# is the result of the release. Each probe target is FreedBytesResultProbe.cpp with one dropped result, built with the
# "dropped result" diagnostic as an error. No build makes these targets: each test builds its own, and the compiler
# must refuse it. The 'Kept' target drops nothing: the compiler must accept it, so a refusal comes from the dropped
# result only. The control asks for a refusal of the 'Kept' target, so it shows that the check can fail.
# The tests build in the build folder: one at a time (RESOURCE_LOCK).
# The flag and cc_add_compile_check_test: cmake/DroppedResultAsError.cmake
function( cc_add_freed_bytes_probe target drop )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL FreedBytesResultProbe.cpp )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_DROP=${drop} )
    target_compile_options( ${target} PRIVATE ${CC_DROPPED_RESULT_AS_ERROR} )
    target_link_libraries( ${target} PRIVATE QCC_DB_LIB )
endfunction()

cc_add_freed_bytes_probe( FreedBytesProbeKept 0 )
cc_add_freed_bytes_probe( FreedBytesProbeDropCloudRelease 1 )
cc_add_freed_bytes_probe( FreedBytesProbeDropTreeRelease 2 )
cc_add_freed_bytes_probe( FreedBytesProbeDropCount 3 )
cc_add_freed_bytes_probe( FreedBytesProbeDropMessages 4 )

cc_add_compile_check_test( TestFreedBytesKeptCompiles FreedBytesProbeKept accepted )
cc_add_compile_check_test( TestFreedBytesDroppedCloudReleaseRefused FreedBytesProbeDropCloudRelease refused )
cc_add_compile_check_test( TestFreedBytesDroppedTreeReleaseRefused FreedBytesProbeDropTreeRelease refused )
cc_add_compile_check_test( TestFreedBytesDroppedCountRefused FreedBytesProbeDropCount refused )
cc_add_compile_check_test( TestFreedBytesDroppedMessagesRefused FreedBytesProbeDropMessages refused )

cc_add_compile_check_test( TestFreedBytesRefusalControl FreedBytesProbeKept refused )
set_tests_properties( TestFreedBytesRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# A GL buffer of the fork is built only by a store of the list of the GPU stores (#273): a buffer slot and a
# ccGLListedBuffer take a seat, and only ccGLCacheList::Listed makes one. So the "Refresh GPU cache" command reaches
# every class that holds a GL buffer. Each probe target is SlotSeatProbe.cpp with one piece of code: no build makes
# these targets, each test builds its own. Case 0 (a store of the list) must compile, so a refusal comes from the
# fault of a case only. The control asks for a refusal of case 8: the class of case 1 with a look-alike of the slot
# of before #273 (SlotSeatLookAlike.h), which the compiler accepts. So it shows that the check can fail.
# cc_add_compile_check_test: cmake/DroppedResultAsError.cmake
function( cc_add_slot_seat_probe target case )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL SlotSeatProbe.cpp SlotSeatLookAlike.h )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( ${target} PRIVATE QCC_DB_LIB )
endfunction()

cc_add_slot_seat_probe( SlotSeatProbeStoreOfTheList 0 )
cc_add_slot_seat_probe( SlotSeatProbeSlotWithNoSeat 1 )
cc_add_slot_seat_probe( SlotSeatProbeSplitSlotWithNoSeat 2 )
cc_add_slot_seat_probe( SlotSeatProbeListedBufferWithNoSeat 3 )
cc_add_slot_seat_probe( SlotSeatProbeSeatByHand 4 )
cc_add_slot_seat_probe( SlotSeatProbeSeatByBraces 5 )
cc_add_slot_seat_probe( SlotSeatProbeStoreWithNoVirtualEnd 6 )
cc_add_slot_seat_probe( SlotSeatProbeStoreWithNoRelease 7 )
cc_add_slot_seat_probe( SlotSeatProbeSlotOfBefore273 8 )

# the diagnostics: no constructor without a seat (MSVC C2512: no default constructor; C2665: no constructor takes
# these arguments); the constructor of a seat is private (C2248)
set( CC_NO_SEAT_PATTERN "C2512|C2665|no matching (function|constructor)|no default constructor" )
set( CC_PRIVATE_SEAT_PATTERN "C2248|is private|private within" )

cc_add_compile_check_test( TestSlotSeatStoreOfTheListCompiles SlotSeatProbeStoreOfTheList accepted )
cc_add_compile_check_test( TestSlotSeatSlotWithNoSeatRefused SlotSeatProbeSlotWithNoSeat refused "${CC_NO_SEAT_PATTERN}" )
cc_add_compile_check_test( TestSlotSeatSplitSlotWithNoSeatRefused SlotSeatProbeSplitSlotWithNoSeat refused "${CC_NO_SEAT_PATTERN}" )
cc_add_compile_check_test( TestSlotSeatListedBufferWithNoSeatRefused SlotSeatProbeListedBufferWithNoSeat refused "${CC_NO_SEAT_PATTERN}" )
cc_add_compile_check_test( TestSlotSeatSeatByHandRefused SlotSeatProbeSeatByHand refused "${CC_PRIVATE_SEAT_PATTERN}" )
cc_add_compile_check_test( TestSlotSeatSeatByBracesRefused SlotSeatProbeSeatByBraces refused "${CC_PRIVATE_SEAT_PATTERN}" )
cc_add_compile_check_test( TestSlotSeatStoreWithNoVirtualEndRefused SlotSeatProbeStoreWithNoVirtualEnd refused
    "a store class of ccGLCacheList has a virtual destructor" )
cc_add_compile_check_test( TestSlotSeatStoreWithNoReleaseRefused SlotSeatProbeStoreWithNoRelease refused "releaseListed" )

cc_add_compile_check_test( TestSlotSeatRefusalControl SlotSeatProbeSlotOfBefore273 refused "${CC_NO_SEAT_PATTERN}" )
set_tests_properties( TestSlotSeatRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# The GPU memory residency finds its objects by a key of its own type (#267): only the residency makes a key
# (ccGLMemoryResidency::NewKey), each key is new, and a key has no copy. A number, or a unique ID, is no key: a holder,
# a read and a release by a number do not compile. Each probe target is ResidencyKeyProbe.cpp with one piece of code:
# no build makes these targets, each test builds its own. Case 0 (the allowed uses) must compile, so a refusal comes
# from the fault of a case only. The control asks for a refusal of case 11: case 1 with a look-alike of the holder of
# before #267 (ResidencyKeyLookAlike.h), which takes a number. The compiler accepts it, so the check can fail.
function( cc_add_residency_key_probe target case )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL ResidencyKeyProbe.cpp ResidencyKeyLookAlike.h )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( ${target} PRIVATE QCC_DB_LIB )
endfunction()

cc_add_residency_key_probe( ResidencyKeyProbeAllowedUses 0 )
cc_add_residency_key_probe( ResidencyKeyProbeHolderByNumber 1 )
cc_add_residency_key_probe( ResidencyKeyProbeHolderByUniqueID 2 )
cc_add_residency_key_probe( ResidencyKeyProbeReadByNumber 3 )
cc_add_residency_key_probe( ResidencyKeyProbeReleaseByUniqueID 4 )
cc_add_residency_key_probe( ResidencyKeyProbeRankByUniqueID 5 )
cc_add_residency_key_probe( ResidencyKeyProbeKeyByHand 6 )
cc_add_residency_key_probe( ResidencyKeyProbeKeyFromNumber 7 )
cc_add_residency_key_probe( ResidencyKeyProbeNameFromNumber 8 )
cc_add_residency_key_probe( ResidencyKeyProbeKeyCopy 9 )
cc_add_residency_key_probe( ResidencyKeyProbeHolderByName 10 )
cc_add_residency_key_probe( ResidencyKeyProbeHolderOfBefore267 11 )

# the diagnostics: no function takes a number in the place of a key (MSVC C2664: no conversion of the argument;
# C2665: no overload takes these arguments); the constructors of a key and of its name are private (C2248); a key has
# no copy (C2280: a deleted function)
set( CC_NUMBER_IS_NO_KEY_PATTERN "C2664|C2665|no matching (function|constructor)|cannot convert|no known conversion" )
set( CC_PRIVATE_KEY_PATTERN "C2248|is private|private within" )
set( CC_NO_KEY_COPY_PATTERN "C2280|deleted function|deleted constructor" )
# a key has no constructor for other code: none with no argument (C2512), and the one of the residency is private
set( CC_NO_KEY_BY_HAND_PATTERN "C2512|no default constructor|no matching (function|constructor)|${CC_PRIVATE_KEY_PATTERN}" )

cc_add_compile_check_test( TestResidencyKeyAllowedUsesCompile ResidencyKeyProbeAllowedUses accepted )
cc_add_compile_check_test( TestResidencyKeyHolderByNumberRefused ResidencyKeyProbeHolderByNumber refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyHolderByUniqueIDRefused ResidencyKeyProbeHolderByUniqueID refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyReadByNumberRefused ResidencyKeyProbeReadByNumber refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyReleaseByUniqueIDRefused ResidencyKeyProbeReleaseByUniqueID refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyRankByUniqueIDRefused ResidencyKeyProbeRankByUniqueID refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyKeyByHandRefused ResidencyKeyProbeKeyByHand refused "${CC_NO_KEY_BY_HAND_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyKeyFromNumberRefused ResidencyKeyProbeKeyFromNumber refused "${CC_NUMBER_IS_NO_KEY_PATTERN}|${CC_PRIVATE_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyNameFromNumberRefused ResidencyKeyProbeNameFromNumber refused "${CC_PRIVATE_KEY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyKeyCopyRefused ResidencyKeyProbeKeyCopy refused "${CC_NO_KEY_COPY_PATTERN}" )
cc_add_compile_check_test( TestResidencyKeyHolderByNameRefused ResidencyKeyProbeHolderByName refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )

cc_add_compile_check_test( TestResidencyKeyRefusalControl ResidencyKeyProbeHolderOfBefore267 refused "${CC_NUMBER_IS_NO_KEY_PATTERN}" )
set_tests_properties( TestResidencyKeyRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# A buffer of an optional kind of the mesh index cache (a Moving kind, B5 of #118) takes the room only (#168): the
# 'prepare' and the peak that can evict take ccMeshRequiredKinds, which no number and no Moving kind makes. The Moving
# kinds are built only from a ccMeshOptionalHold, which only ccMeshIndexCache::reserveOptional makes. Each probe target
# is OptionalKindProbe.cpp with one piece of code: no build makes these targets, each test builds its own. Case 0 (the
# allowed uses) must compile, so a refusal comes from the fault of a case only. The control asks for a refusal of case
# 12: case 1 with a look-alike of the index cache of before #168 (OptionalKindLookAlike.h), whose 'prepare' takes a
# mask. The compiler accepts it, so the check can fail.
function( cc_add_optional_kind_probe target case )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL OptionalKindProbe.cpp OptionalKindLookAlike.h )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( ${target} PRIVATE QCC_DB_LIB )
endfunction()

cc_add_optional_kind_probe( OptionalKindProbeAllowedUses 0 )
cc_add_optional_kind_probe( OptionalKindProbePrepareByMask 1 )
cc_add_optional_kind_probe( OptionalKindProbeRequiredByName 2 )
cc_add_optional_kind_probe( OptionalKindProbeRequiredFromNumber 3 )
cc_add_optional_kind_probe( OptionalKindProbePeakByMask 4 )
cc_add_optional_kind_probe( OptionalKindProbeOptionalAsRequired 5 )
cc_add_optional_kind_probe( OptionalKindProbeOptionalJoinsRequired 6 )
cc_add_optional_kind_probe( OptionalKindProbeRequiredOfMovingSequence 7 )
cc_add_optional_kind_probe( OptionalKindProbeStillSequenceByHand 8 )
cc_add_optional_kind_probe( OptionalKindProbeHoldByHand 9 )
cc_add_optional_kind_probe( OptionalKindProbeHoldCopy 10 )
cc_add_optional_kind_probe( OptionalKindProbeHoldNotGivenAway 11 )
cc_add_optional_kind_probe( OptionalKindProbePrepareOfBefore168 12 )

# the diagnostics: no function takes a mask, the optional kinds, the Moving sequence or a kept hold in the place of
# its parameter (MSVC C2664: no conversion of the argument; C2665: no overload takes these arguments); a Moving kind
# by name fails the static_assert of ccMeshRequiredKinds::Of; the constructors from a number are private (C2248);
# no operator joins the optional kinds to the required ones (C2676, C2678, C2679); a hold has no copy (C2280)
set( CC_NO_REQUIRED_KINDS_PATTERN "C2664|C2665|no matching (member )?function|cannot convert|no known conversion" )
set( CC_OPTIONAL_KIND_BY_NAME_PATTERN "an optional kind is not a required kind" )
set( CC_PRIVATE_KINDS_PATTERN "C2248|is private|private within" )
set( CC_NO_KINDS_JOIN_PATTERN "C2676|C2678|C2679|no match for .operator|invalid operands" )
set( CC_NO_HOLD_COPY_PATTERN "C2280|deleted function|deleted constructor" )

cc_add_compile_check_test( TestOptionalKindAllowedUsesCompile OptionalKindProbeAllowedUses accepted )
cc_add_compile_check_test( TestOptionalKindPrepareByMaskRefused OptionalKindProbePrepareByMask refused "${CC_NO_REQUIRED_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindRequiredByNameRefused OptionalKindProbeRequiredByName refused "${CC_OPTIONAL_KIND_BY_NAME_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindRequiredFromNumberRefused OptionalKindProbeRequiredFromNumber refused "${CC_PRIVATE_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindPeakByMaskRefused OptionalKindProbePeakByMask refused "${CC_NO_REQUIRED_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindOptionalAsRequiredRefused OptionalKindProbeOptionalAsRequired refused "${CC_NO_REQUIRED_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindOptionalJoinsRequiredRefused OptionalKindProbeOptionalJoinsRequired refused "${CC_NO_KINDS_JOIN_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindRequiredOfMovingSequenceRefused OptionalKindProbeRequiredOfMovingSequence refused "${CC_NO_REQUIRED_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindStillSequenceByHandRefused OptionalKindProbeStillSequenceByHand refused "${CC_PRIVATE_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindHoldByHandRefused OptionalKindProbeHoldByHand refused "${CC_PRIVATE_KINDS_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindHoldCopyRefused OptionalKindProbeHoldCopy refused "${CC_NO_HOLD_COPY_PATTERN}" )
cc_add_compile_check_test( TestOptionalKindHoldNotGivenAwayRefused OptionalKindProbeHoldNotGivenAway refused "${CC_NO_REQUIRED_KINDS_PATTERN}" )

cc_add_compile_check_test( TestOptionalKindRefusalControl OptionalKindProbePrepareOfBefore168 refused "${CC_NO_REQUIRED_KINDS_PATTERN}" )
set_tests_properties( TestOptionalKindRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# The state of the VBOs of a cloud leaves NEW only with the VBO store of the cloud (#273): a write of the state with
# no store does not compile (VBOStateProbe.cpp). MSVC C2679: no assignment takes the state value. The control asks
# for a refusal of case 0, which only reads the state.
foreach( case 0 1 )
    add_library( VBOStateProbe${case} OBJECT EXCLUDE_FROM_ALL VBOStateProbe.cpp )
    target_compile_definitions( VBOStateProbe${case} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( VBOStateProbe${case} PRIVATE QCC_DB_LIB )
endforeach()
set( CC_NO_STATE_WRITE_PATTERN "C2679|no viable overloaded|no match for .operator=" )
cc_add_compile_check_test( TestVBOStateReadCompiles VBOStateProbe0 accepted )
cc_add_compile_check_test( TestVBOStateWriteWithNoStoreRefused VBOStateProbe1 refused "${CC_NO_STATE_WRITE_PATTERN}" )
cc_add_compile_check_test( TestVBOStateRefusalControl VBOStateProbe0 refused "${CC_NO_STATE_WRITE_PATTERN}" )
set_tests_properties( TestVBOStateRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# Compile checks of the takeover of the display list of an octree (#272): a draw of ccOctreeGLCache with no
# ccGLDisplayListTakeover does not compile, and the name of a display list is private (DisplayListTakeoverProbe.cpp).
# MSVC C2660: the function does not take that many arguments; C2248: no access to a private member. The control asks
# for a refusal of the code that compiles, so it shows that the check can fail.
foreach( case 0 1 2 )
    add_library( DisplayListTakeoverProbe${case} OBJECT EXCLUDE_FROM_ALL DisplayListTakeoverProbe.cpp )
    target_compile_definitions( DisplayListTakeoverProbe${case} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( DisplayListTakeoverProbe${case} PRIVATE QCC_DB_LIB )
endforeach()
set( CC_NO_TAKEOVER_PATTERN "C2660|too few arguments|no matching function" )
set( CC_PRIVATE_LIST_NAME_PATTERN "C2248|is private|private member" )
cc_add_compile_check_test( TestDisplayListTakeoverNamedCompiles DisplayListTakeoverProbe0 accepted )
cc_add_compile_check_test( TestDisplayListTakeoverLeftOutRefused DisplayListTakeoverProbe1 refused "${CC_NO_TAKEOVER_PATTERN}" )
cc_add_compile_check_test( TestDisplayListNameByHandRefused DisplayListTakeoverProbe2 refused "${CC_PRIVATE_LIST_NAME_PATTERN}" )
cc_add_compile_check_test( TestDisplayListTakeoverRefusalControl DisplayListTakeoverProbe0 refused "${CC_NO_TAKEOVER_PATTERN}" )
set_tests_properties( TestDisplayListTakeoverRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# Compile checks of the display list of one context (#276): the name of the list of a ccGLContextDisplayList is
# private (ContextDisplayListProbe.cpp). MSVC C2248: no access to a private member. The control asks for a refusal
# of the code that compiles, so it shows that the check can fail.
foreach( case 0 1 )
    add_library( ContextDisplayListProbe${case} OBJECT EXCLUDE_FROM_ALL ContextDisplayListProbe.cpp )
    target_compile_definitions( ContextDisplayListProbe${case} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( ContextDisplayListProbe${case} PRIVATE QCC_DB_LIB )
endforeach()
cc_add_compile_check_test( TestContextDisplayListCallCompiles ContextDisplayListProbe0 accepted )
cc_add_compile_check_test( TestContextDisplayListNameByHandRefused ContextDisplayListProbe1 refused "${CC_PRIVATE_LIST_NAME_PATTERN}" )
cc_add_compile_check_test( TestContextDisplayListRefusalControl ContextDisplayListProbe0 refused "${CC_PRIVATE_LIST_NAME_PATTERN}" )
set_tests_properties( TestContextDisplayListRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# No product file makes a GL buffer outside the stores of the list of the GPU stores (#273): the support of the seat
# rule above for the code that the compiler does not see, a class that holds a QOpenGLBuffer itself or that makes a
# buffer with a GL call. The check reads the source text only (CheckGLBufferOwners.cmake, with what it does not read).
# The controls read look-alike product files, made in the build folder (in the source tree, the check itself would
# read them):
# - member, pointer, vector, glCall: a class that holds a QOpenGLBuffer (as the chunk VBOs of a cloud did before
#   #273), one that makes one with 'new', one that holds a vector of them, and one that calls glGenBuffers;
# - twoNames, temporary: two buffers in one declaration ("QOpenGLBuffer a, b;"), and a buffer made as a temporary
#   ("auto b = QOpenGLBuffer(type);");
# - otherFile: the line of the buffer of a slot, in a file that is not ccGLBufferSlot.h;
# - noSlot: a tree with no ccGLBufferSlot.h, so the check shows that it fails when it reads another code than the one
#   it was written for
add_test( NAME TestGLBuffersAreInStoresOfTheList
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckGLBufferOwners.cmake
)

set( CC_GL_BUFFER_OWNERS_CONTROL_DIR "${CMAKE_CURRENT_BINARY_DIR}/TestGLBuffersAreInStoresOfTheListControl" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/member/libs/look/include/LookAlikeCache.h"
    "class LookAlikeCache\n{\n\tQOpenGLBuffer vertexBuffer; //!< vertex buffer\n};\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/pointer/libs/look/src/LookAlikeCache.cpp"
    "void LookAlikeCache::build()\n{\n\tm_buffer = new QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);\n}\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/vector/libs/look/include/LookAlikeCache.h"
    "class LookAlikeCache\n{\n\tstd::vector<QOpenGLBuffer> m_buffers;\n};\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/glCall/libs/look/src/LookAlikeCache.cpp"
    "void LookAlikeCache::build()\n{\n\tgl->glGenBuffers(1, &m_id);\n}\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/otherFile/libs/look/include/LookAlikeCache.h"
    "class LookAlikeCache\n{\n\tQOpenGLBuffer m_buffer;\n};\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/twoNames/libs/look/include/LookAlikeCache.h"
    "class LookAlikeCache\n{\n\tQOpenGLBuffer vertices, colors;\n};\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/temporary/libs/look/src/LookAlikeCache.cpp"
    "void LookAlikeCache::build(QOpenGLBuffer::Type type)\n{\n\tauto buffer = QOpenGLBuffer(type);\n}\n" )
file( WRITE "${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/noSlot/libs/look/src/LookAlikeCache.cpp"
    "#include <QOpenGLBuffer>\nvoid LookAlikeCache::build(QOpenGLBuffer& buffer)\n{\n}\n" )

foreach( control member pointer vector glCall otherFile twoNames temporary noSlot )
    add_test( NAME TestGLBuffersAreInStoresOfTheListControl_${control}
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CC_GL_BUFFER_OWNERS_CONTROL_DIR}/${control}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckGLBufferOwners.cmake
    )
endforeach()

# (cmake breaks the long line of the message at a space)
set_tests_properties( TestGLBuffersAreInStoresOfTheListControl_member TestGLBuffersAreInStoresOfTheListControl_vector
    TestGLBuffersAreInStoresOfTheListControl_otherFile TestGLBuffersAreInStoresOfTheListControl_twoNames PROPERTIES
    PASS_REGULAR_EXPRESSION "make[ \r\n]+a[ \r\n]+GL[ \r\n]+buffer[ \r\n]+on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/look/include/LookAlikeCache.h"
)
set_tests_properties( TestGLBuffersAreInStoresOfTheListControl_pointer TestGLBuffersAreInStoresOfTheListControl_glCall
    TestGLBuffersAreInStoresOfTheListControl_temporary PROPERTIES
    PASS_REGULAR_EXPRESSION "make[ \r\n]+a[ \r\n]+GL[ \r\n]+buffer[ \r\n]+on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/look/src/LookAlikeCache.cpp"
)
set_tests_properties( TestGLBuffersAreInStoresOfTheListControl_noSlot PROPERTIES
    PASS_REGULAR_EXPRESSION "is[ \r\n]+not[ \r\n]+there[ \r\n]+one[ \r\n]+time"
)

# Level 0 of the LOD cycle of a cached cloud: stride draw while the camera moves, LOD pass when still (#65; needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudLODCachedDraw
    TestCloudLODCachedDraw.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
    StubDisplay.h
)

set_target_properties( TestCloudLODCachedDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudLODCachedDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudLODCachedDraw COMMAND TestCloudLODCachedDraw )

# Cloud residency through the GPU memory budget: bounded frames for a cloud that does not fit (#71; needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudBudget
    TestCloudBudget.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
    StubDisplay.h
    TestControl.h
    UnusedKindLookAlike.h
)

set_target_properties( TestCloudBudget PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudBudget
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudBudget COMMAND TestCloudBudget )

# Controls (#274, for #271): a cache look-alike that gives the residency no unused kind (UnusedKindLookAlike.h) in the
# place of the cloud whose colors no draw uses. As the more important cloud it keeps those colors and the other cloud
# goes; as the less important cloud it goes whole, with the positions that its draws use. One control per fact.
cc_add_control_test( TestCloudBudgetKeptColorsControl TestCloudBudget unusedColorsGiveRoomFirst
    cache-keeps-unused-kinds "the colors that no draw uses keep 1200000 bytes after the budget needed their room"
    DATA_TAG limit-more-important )
cc_add_control_test( TestCloudBudgetOtherCloudControl TestCloudBudget unusedColorsGiveRoomFirst
    cache-keeps-unused-kinds "the other cloud keeps 0 bytes, not 4800000 .it gave way before the unused colors."
    DATA_TAG asker-more-important )
cc_add_control_test( TestCloudBudgetWholeCloudControl TestCloudBudget unusedColorsGiveRoomFirst
    cache-keeps-unused-kinds "the cloud with the unused colors keeps 0 bytes of positions, not 3600000 .a buffer that its draws use went."
    DATA_TAG limit-less-important )

# Whole-cloud position buffer above 4 GiB (runs only with CC_TEST_LARGE_GL=1; needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudLargeBuffer
    TestCloudLargeBuffer.cpp
    CachedDrawTestHelpers.h
)

set_target_properties( TestCloudLargeBuffer PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudLargeBuffer
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudLargeBuffer COMMAND TestCloudLargeBuffer )

# Cloud above the count of one GL draw call: split draws from the GPU cache, with a small injected limit (#212; needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudSplitDraw
    TestCloudSplitDraw.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
)

set_target_properties( TestCloudSplitDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudSplitDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudSplitDraw COMMAND TestCloudSplitDraw )

# Median and 90th percentile of durations (LOD frame-rate test, #65)
add_executable( TestDurationSummary
    TestDurationSummary.cpp
)

set_target_properties( TestDurationSummary PROPERTIES AUTOMOC ON )

target_link_libraries( TestDurationSummary
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestDurationSummary COMMAND TestDurationSummary )

# Block bounding boxes, clip-space frustum test and range merge (#69)
add_executable( TestBlockBoxes
    TestBlockBoxes.cpp
)

set_target_properties( TestBlockBoxes PROPERTIES AUTOMOC ON )

target_link_libraries( TestBlockBoxes
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestBlockBoxes COMMAND TestBlockBoxes )

# Box table of the cloud GPU cache and the count of the blocks outside the view (#69; needs an OpenGL 2.1 compatibility context)
add_executable( TestCloudCulling
    TestCloudCulling.cpp
    CachedDrawTestHelpers.h
)

set_target_properties( TestCloudCulling PROPERTIES AUTOMOC ON )

target_link_libraries( TestCloudCulling
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestCloudCulling COMMAND TestCloudCulling )

# GPU memory budget and its automatic limit (the automatic limit needs an OpenGL 2.1 compatibility context)
add_executable( TestGLMemoryBudget
    TestGLMemoryBudget.cpp
)

set_target_properties( TestGLMemoryBudget PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLMemoryBudget
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLMemoryBudget COMMAND TestGLMemoryBudget )

# Exact stride of the moving draw (no GL)
add_executable( TestDecimStep
    TestDecimStep.cpp
)

set_target_properties( TestDecimStep PROPERTIES AUTOMOC ON )

target_link_libraries( TestDecimStep
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestDecimStep COMMAND TestDecimStep )

# Progress of a byte count on a fixed range, for files over 2 GB (#184; no GL)
add_executable( TestByteProgress
    TestByteProgress.cpp
)

set_target_properties( TestByteProgress PROPERTIES AUTOMOC ON )

target_link_libraries( TestByteProgress
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestByteProgress COMMAND TestByteProgress )

# UTF-8 text in place (lines, tokens, numbers, file encodings) against the Qt calls it replaces (#188; no GL)
add_executable( TestUtf8Text
    TestUtf8Text.cpp
)

set_target_properties( TestUtf8Text PROPERTIES AUTOMOC ON )

target_link_libraries( TestUtf8Text
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestUtf8Text COMMAND TestUtf8Text )

# The same tests with the Qt-only number path forced: the branch a library without floating-point
# std::from_chars (Apple libc++, older macOS targets) compiles must build and give the same values (#188)
add_executable( TestUtf8TextQtOnly
    TestUtf8Text.cpp
)

set_target_properties( TestUtf8TextQtOnly PROPERTIES AUTOMOC ON )

target_compile_definitions( TestUtf8TextQtOnly PRIVATE CC_UTF8_TEXT_FLOAT_FROM_CHARS=0 CC_TEST_QT_ONLY=1 )

target_link_libraries( TestUtf8TextQtOnly
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestUtf8TextQtOnly COMMAND TestUtf8TextQtOnly )

# A device read as QTextStream reads it, in blocks of whole lines, also when it fails or ends early (#188; no GL)
add_executable( TestUtf8Stream
    TestUtf8Stream.cpp
    FailingDevice.h
)

set_target_properties( TestUtf8Stream PROPERTIES AUTOMOC ON )

target_link_libraries( TestUtf8Stream
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestUtf8Stream COMMAND TestUtf8Stream )

# shrinkToFit of a mesh releases the unused capacity of its triangle tables (#194; no GL)
add_executable( TestMeshShrink
    TestMeshShrink.cpp
)

set_target_properties( TestMeshShrink PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshShrink
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshShrink COMMAND TestMeshShrink )

# Geometric growth of the triangle tables of a mesh (#190; no GL)
add_executable( TestMeshGrowth
    TestMeshGrowth.cpp
)

set_target_properties( TestMeshGrowth PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshGrowth
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshGrowth COMMAND TestMeshGrowth )

# MTL texture paths: absolute, relative, from another machine (#186; no GL)
add_executable( TestMaterialSetParse
    TestMaterialSetParse.cpp
)

set_target_properties( TestMaterialSetParse PROPERTIES AUTOMOC ON )

target_link_libraries( TestMaterialSetParse
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMaterialSetParse COMMAND TestMaterialSetParse )
set_tests_properties( TestMaterialSetParse PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" )

# Holder list of the GPU memory budget: eviction by priority level, then least recently drawn (#112; no GL)
add_executable( TestGLMemoryResidency
    TestGLMemoryResidency.cpp
    ResidencyTestKeys.h
    TestControl.h
)

set_target_properties( TestGLMemoryResidency PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLMemoryResidency
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLMemoryResidency COMMAND TestGLMemoryResidency )

# Controls (#274, for #267): two holders made with one key, and one object under two names. Each look-alike is one
# object of the residency, so it has the fault that its test names: one key for two.
cc_add_control_test( TestGLMemoryResidencyOneKeyControl TestGLMemoryResidency holdersWithTheirOwnKeysAreTwoObjects
    holders-of-one-key "two holders with no key of an object have one key" )
cc_add_control_test( TestGLMemoryResidencyOneObjectControl TestGLMemoryResidency objectsWithOneUniqueIDHaveTheirOwnKeys
    objects-are-one "two objects with one unique ID have one key of the residency" )
# Controls (#274, for #147): an ask whose hidden target is shown again in its paint ends as a whole. The look-alikes
# serve the request of the shown target as if the ask still stood; the request of the limit ends with the ask; the limit
# does not name again when the ask ends
cc_add_control_test( TestGLMemoryResidencyAskOutlivesHiddenTargetControl TestGLMemoryResidency
    targetNamedWithAHiddenObjectKeepsItsBytesWhenThatObjectIsShownAgain ask-outlives-its-hidden-target
    "a shown object lost its bytes for an ask that ended in the same paint" DATA_TAG BAC )
cc_add_control_test( TestGLMemoryResidencyAskOutlivesHiddenTargetBeforeAskControl TestGLMemoryResidency
    targetNamedWithAHiddenObjectKeepsItsBytesWhenThatObjectIsShownAgain ask-outlives-its-hidden-target
    "a shown object lost its bytes for an ask that ended in the same paint" DATA_TAG CBA )
cc_add_control_test( TestGLMemoryResidencyAskOutlivesHiddenTargetKindsControl TestGLMemoryResidency
    unusedKindsNamedWithAHiddenObjectStayWhenThatObjectIsShownAgain ask-outlives-its-hidden-target
    "a shown object lost its unused kinds for an ask that ended in the same paint" DATA_TAG BAC )
cc_add_control_test( TestGLMemoryResidencyLastingReasonEndsWithAskControl TestGLMemoryResidency
    requestOfTheLimitStaysWhenAnAskOnTheSameHolderEnds lasting-reason-ends-with-ask
    "the request of the limit ended with the ask" )
cc_add_control_test( TestGLMemoryResidencyLimitDoesNotNameAgainControl TestGLMemoryResidency
    limitNamesAgainWhenAnAskThatItCountedOnEnds limit-does-not-name-again
    "the limit did not name its targets again when an ask that it counted on ended" )
# #287: the end of one ask of an object ends the claim of that ask only
cc_add_control_test( TestGLMemoryResidencyAskEndEndsEveryClaimControl TestGLMemoryResidency
    claimOfAnAskThatDidNotEndStaysWhenAnotherAskOfTheObjectEnds ask-end-ends-every-claim-of-the-object
    "the claim of an ask that did not end ended with another ask of its object" )

# Place of an object in the GPU priority list: metadata 'gpuRank', saved in a BIN file (#112; no GL)
add_executable( TestGLObjectPriority
    TestGLObjectPriority.cpp
)

set_target_properties( TestGLObjectPriority PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLObjectPriority
    PRIVATE
        QCC_DB_LIB
        QCC_IO_LIB
        Qt6::Test
)

add_test( NAME TestGLObjectPriority COMMAND TestGLObjectPriority )

# The process residency outlives the static meshes of qCC_db, destroyed at exit (#112)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
add_executable( TestGLResidencyExit
    TestGLResidencyExit.cpp
)

set_target_properties( TestGLResidencyExit PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLResidencyExit
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLResidencyExit COMMAND TestGLResidencyExit )

# Clouds made and deleted on a worker thread while the GUI thread reads the holder list (#112; no GL)
add_executable( TestGLResidencyThreads
    TestGLResidencyThreads.cpp
)

set_target_properties( TestGLResidencyThreads PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLResidencyThreads
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLResidencyThreads COMMAND TestGLResidencyThreads )

# Per-frame cost of the residency with 1000 objects: the draw-time calls of a cloud, timed (#112; no GL);
# the holders that the calls for one object go through, counted (#116)
add_executable( TestGLResidencyCost
    TestGLResidencyCost.cpp
)

set_target_properties( TestGLResidencyCost PROPERTIES AUTOMOC ON )

target_link_libraries( TestGLResidencyCost
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestGLResidencyCost COMMAND TestGLResidencyCost )

# Control (#274, for #260): a search that scans a list of the holders grows with the number of holders
cc_add_control_test( TestGLResidencyCostScanSearchControl TestGLResidencyCost holderSearchDoesNotGrowWithTheHolders
    search-scans-the-list "the search of a holder grows with the number of holders" DATA_TAG "1000 meshes" )
# a timing: never in parallel with another test
set_tests_properties( TestGLResidencyCost PROPERTIES RUN_SERIAL TRUE )

# Textured and multi-material pictures, shader against glBegin, light off (#9; needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshMaterialDraw
    TestMeshMaterialDraw.cpp
    CachedDrawTestHelpers.h
    CloudFixtures.h
    FixtureDraws.h
    MeshFixtures.h
    StubDisplay.h
)

set_target_properties( TestMeshMaterialDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshMaterialDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshMaterialDraw COMMAND TestMeshMaterialDraw )

# Controls (#274, for #158): the picture checks of a one-material mesh see the texture and the diffuse colour.
# A material with no texture image under the colour of a textured row; a texture of the colour texel x diffuse (the
# picture of a draw that applies the diffuse colour), for the colour check and for the cached draw of the compare of the
# two paths; a cached draw of a white diffuse colour against the glBegin picture; a base state with the diffuse colour
# of the material under the lit colour (the GL state of a rule that applies the diffuse colour with the light on)
cc_add_control_test( TestMeshMaterialDrawNoTextureControl TestMeshMaterialDraw oneMaterialDrawsTheUpstreamShaderLook
    material-without-its-texture "a one-material mesh does not show the upstream shader colour" DATA_TAG "grey diffuse light off cached" )
cc_add_control_test( TestMeshMaterialDrawAppliedDiffuseControl TestMeshMaterialDraw oneMaterialDrawsTheUpstreamShaderLook
    texture-of-the-texel-times-the-diffuse "a one-material mesh does not show the upstream shader colour" DATA_TAG "grey diffuse light off cached" )
cc_add_control_test( TestMeshMaterialDrawCachedAppliedDiffuseControl TestMeshMaterialDraw oneMaterialCachedEqualsPerFrameShader
    cached-draw-of-the-texel-times-the-diffuse "the cached picture and the per-frame shader picture of a one-material mesh differ" DATA_TAG "grey diffuse light off" )
cc_add_control_test( TestMeshMaterialDrawLitBaseDiffuseControl TestMeshMaterialDraw oneMaterialTexturedLitDrawsTheUpstreamColour
    base-diffuse-of-the-material "a lit textured one-material mesh does not show the upstream colour" DATA_TAG "cached" )
cc_add_control_test( TestMeshMaterialDrawLitBaseDiffusePerFrameControl TestMeshMaterialDraw oneMaterialTexturedLitDrawsTheUpstreamColour
    base-diffuse-of-the-material "a lit textured one-material mesh does not show the upstream colour" DATA_TAG "per frame shader" )
cc_add_control_test( TestMeshMaterialDrawWhiteDiffuseControl TestMeshMaterialDraw oneMaterialWithHiddenVerticesDrawsTheGlBeginLook
    cached-draw-of-a-white-diffuse "is not the glBegin picture" DATA_TAG "grey diffuse" )

# One place sets the state of a material of a mesh, ccMeshMaterialState (#154, #158): no other product file calls
# ccMaterial::applyGL or ccMaterial::getTextureID for a material of a mesh, but the glBegin loop (the upstream immediate
# mode). The check reads the source text only (CheckMeshMaterialStateOwner.cmake).
# The controls read look-alike product files, made in the build folder (in the source tree, the check itself would
# read them):
# - own, texture: a draw that sets the material on its own, and one that asks the texture on its own, as the
#   per-frame path did;
# - otherFile: the call of the default material, in a file that is not one of the two that have it;
# - otherLine: a call on a variable with the name of the default material, in ccGenericMesh.cpp, that is not one of
#   its allowed lines;
# - spaces: a call with spaces around the arrow and before the bracket;
# - noOwner, oneGlBeginCall: a tree with no owner, and one whose glBegin loop has one call and not two, so the check
#   shows that it fails when it reads another code than the one it was written for
add_test( NAME TestMeshMaterialStateHasOneOwner
    COMMAND ${CMAKE_COMMAND}
        -DROOT=${CMAKE_SOURCE_DIR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckMeshMaterialStateOwner.cmake
)

set( CC_MESH_MATERIAL_OWNER_CONTROL_DIR "${CMAKE_CURRENT_BINARY_DIR}/TestMeshMaterialStateHasOneOwnerControl" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/own/libs/look/src/LookAlikeDraw.cpp"
    "void LookAlikeDraw()\n{\n\tmaterial->applyGL(context.qGLContext, lightIsEnabled, showTextures);\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/texture/libs/look/src/LookAlikeDraw.cpp"
    "void LookAlikeDraw()\n{\n\tGLuint texID = material->getTextureID();\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/noOwner/libs/look/src/LookAlikeDraw.cpp"
    "void LookAlikeDraw()\n{\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/otherFile/libs/look/src/LookAlikeDraw.cpp"
    "void LookAlikeDraw()\n{\n\tcontext.defaultMat->applyGL(context.qGLContext, lightIsEnabled, skipDiffuse);\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/otherLine/libs/qCC_db/src/ccGenericMesh.cpp"
    "void LookAlikeDraw()\n{\n\tauto defaultMat = materials->at(0);\n\tdefaultMat->applyGL(context.qGLContext, lightIsEnabled, showTextures);\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/spaces/libs/look/src/LookAlikeDraw.cpp"
    "void LookAlikeDraw()\n{\n\tmaterial -> applyGL (context.qGLContext, lightIsEnabled, showTextures);\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/oneGlBeginCall/libs/qCC_db/src/ccMeshMaterialState.cpp"
    "void LookAlikeOwner()\n{\n\tm->getTextureID();\n\tm->applyGL(c, l, s);\n}\n" )
file( WRITE "${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/oneGlBeginCall/libs/qCC_db/src/ccGenericMesh.cpp"
    "void LookAlikeDraw()\n{\n\tmaterials->at(newMatlIndex)->applyGL(context.qGLContext, lightIsEnabled, false);\n}\n" )

foreach( control own texture noOwner otherFile otherLine spaces oneGlBeginCall )
    add_test( NAME TestMeshMaterialStateHasOneOwnerControl_${control}
        COMMAND ${CMAKE_COMMAND}
            -DROOT=${CC_MESH_MATERIAL_OWNER_CONTROL_DIR}/${control}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/CheckMeshMaterialStateOwner.cmake
    )
endforeach()

# (cmake breaks the long line of the message at a space)
set_tests_properties( TestMeshMaterialStateHasOneOwnerControl_own TestMeshMaterialStateHasOneOwnerControl_texture
    TestMeshMaterialStateHasOneOwnerControl_otherFile TestMeshMaterialStateHasOneOwnerControl_spaces PROPERTIES
    PASS_REGULAR_EXPRESSION "set[ \r\n]+it[ \r\n]+on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/look/src/LookAlikeDraw.cpp"
)
set_tests_properties( TestMeshMaterialStateHasOneOwnerControl_otherLine PROPERTIES
    PASS_REGULAR_EXPRESSION "set[ \r\n]+it[ \r\n]+on[ \r\n]+their[ \r\n]+own:[ \r\n]+libs/qCC_db/src/ccGenericMesh.cpp"
)
set_tests_properties( TestMeshMaterialStateHasOneOwnerControl_oneGlBeginCall PROPERTIES
    PASS_REGULAR_EXPRESSION "is[ \r\n]+not[ \r\n]+there[ \r\n]+one[ \r\n]+time"
)
set_tests_properties( TestMeshMaterialStateHasOneOwnerControl_noOwner PROPERTIES
    PASS_REGULAR_EXPRESSION "has[ \r\n]+0[ \r\n]+calls[ \r\n]+of[ \r\n]+applyGL"
)

# A shader draw call of a mesh takes the proof of a set material state, and only ccMeshMaterialState::apply makes one
# (#154): MeshMaterialStateProbe.cpp has the routes of a draw that makes a proof of its own, or keeps a copy of one, and
# the compiler must refuse each. The 'Kept' target takes the proof from 'apply': the compiler must accept it, so a
# refusal comes from the route only. No build makes these targets.
# Controls (#274): each route is also built against a look-alike of the type with one fault
# (MeshMaterialStateLookAlike.h, LOOKALIKE <fault>). The compiler then accepts the route that it must refuse (a public
# constructor, a constructor with no body, a copy), or refuses the one that it must accept (a private 'apply'), and
# the check must report it. So each check is seen to fail for the fault that it names.
function( cc_add_mesh_material_probe_test name target route expect pattern )
    cmake_parse_arguments( ARG "" "LOOKALIKE" "" ${ARGN} )
    if( NOT TARGET ${target} )
        add_library( ${target} OBJECT EXCLUDE_FROM_ALL MeshMaterialStateProbe.cpp MeshMaterialStateLookAlike.h )
        target_compile_definitions( ${target} PRIVATE CC_PROBE_ROUTE=${route} )
        if( ARG_LOOKALIKE )
            target_compile_definitions( ${target} PRIVATE CC_PROBE_LOOKALIKE=${ARG_LOOKALIKE} )
        endif()
        target_link_libraries( ${target} PRIVATE QCC_DB_LIB )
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

cc_add_mesh_material_probe_test( TestMeshMaterialProofFromApplyCompiles MeshMaterialStateProbeKept 0 accepted "accepted" )
cc_add_mesh_material_probe_test( TestMeshMaterialProofOfADrawRefused MeshMaterialStateProbeOwnProof 1 refused
    "Applied::Applied.: cannot access private member|Applied::Applied.* is private" )
cc_add_mesh_material_probe_test( TestMeshMaterialProofWithBracesRefused MeshMaterialStateProbeBraces 2 refused
    "Applied::Applied.: cannot access private member|Applied::Applied.* is private" )
cc_add_mesh_material_probe_test( TestMeshMaterialProofCopyRefused MeshMaterialStateProbeCopy 3 refused
    "Applied::Applied.*: attempting to reference a deleted function|use of deleted function .*Applied::Applied" )

set( CC_MESH_PROOF_PRIVATE "Applied::Applied.: cannot access private member|Applied::Applied.* is private" )
set( CC_MESH_PROOF_DELETED "Applied::Applied.*: attempting to reference a deleted function|use of deleted function .*Applied::Applied" )
cc_add_mesh_material_probe_test( TestMeshMaterialProofOfADrawPublicConstructorControl MeshMaterialStateProbeOwnProofPublic 1 refused
    "${CC_MESH_PROOF_PRIVATE}" LOOKALIKE 1 )
cc_add_mesh_material_probe_test( TestMeshMaterialProofWithBracesPublicConstructorControl MeshMaterialStateProbeBracesPublic 2 refused
    "${CC_MESH_PROOF_PRIVATE}" LOOKALIKE 1 )
cc_add_mesh_material_probe_test( TestMeshMaterialProofWithBracesConstructorWithNoBodyControl MeshMaterialStateProbeBracesNoBody 2 refused
    "${CC_MESH_PROOF_PRIVATE}" LOOKALIKE 2 )
cc_add_mesh_material_probe_test( TestMeshMaterialProofCopyWithACopyControl MeshMaterialStateProbeCopyAllowed 3 refused
    "${CC_MESH_PROOF_DELETED}" LOOKALIKE 3 )
set_tests_properties(
    TestMeshMaterialProofOfADrawPublicConstructorControl
    TestMeshMaterialProofWithBracesPublicConstructorControl
    TestMeshMaterialProofWithBracesConstructorWithNoBodyControl
    TestMeshMaterialProofCopyWithACopyControl
    PROPERTIES PASS_REGULAR_EXPRESSION "but it must refuse it"
)
cc_add_mesh_material_probe_test( TestMeshMaterialProofFromApplyPrivateApplyControl MeshMaterialStateProbeKeptPrivateApply 0 accepted "accepted" LOOKALIKE 4 )
set_tests_properties( TestMeshMaterialProofFromApplyPrivateApplyControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must accept it"
)

# Frustum culling of the blocks of a cached mesh draw: culled pictures equal unculled ones (#19; needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshCulling
    TestMeshCulling.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
)

set_target_properties( TestMeshCulling PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshCulling
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshCulling COMMAND TestMeshCulling )

# The Moving sequence of a cached mesh draw: every N-th triangle while the camera moves (#118; needs an OpenGL 2.1 compatibility context)
add_executable( TestMeshMovingDraw
    TestMeshMovingDraw.cpp
    CachedDrawTestHelpers.h
    MeshFixtures.h
)

set_target_properties( TestMeshMovingDraw PROPERTIES AUTOMOC ON )

target_link_libraries( TestMeshMovingDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestMeshMovingDraw COMMAND TestMeshMovingDraw )
