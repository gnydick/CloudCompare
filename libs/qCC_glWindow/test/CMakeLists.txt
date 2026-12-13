find_package(Qt6 REQUIRED COMPONENTS Test)

# a test folder of the fork: a dropped [[nodiscard]] result is an error in every target of this folder (#268),
# and ctest shows the QTest text of each test of the folder (#27)
cc_fork_test_folder( GLWindowTest )

# the controls of the tests (#274): cc_add_control_test, and CheckTestFailsAt.cmake (CC_CHECK_TEST_FAILS_AT)
include( ${CMAKE_CURRENT_SOURCE_DIR}/../../qCC_db/test/ControlTests.cmake )

# the tests of a test program on a machine with no desktop (#79): cc_add_no_desktop_tests
include( ${CMAKE_CURRENT_SOURCE_DIR}/../../qCC_db/test/NoDesktopTests.cmake )

# Auto-pick of the pivot through the asynchronous depth read of a 3D view (#73)
# (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
# text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
# The view is shown on the screen: the test needs real paints and buffer swaps.
add_executable( TestWindowAutoPick
    TestWindowAutoPick.cpp
    GLWindowTestAccess.h
    WindowTestHelpers.h
)

set_target_properties( TestWindowAutoPick PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowAutoPick
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowAutoPick
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowAutoPick COMMAND TestWindowAutoPick )
# with no desktop, the program is skipped with the text of the lack (#79)
cc_add_no_desktop_tests( TestWindowAutoPick )
# a window on the screen: never in parallel with another test
set_tests_properties( TestWindowAutoPick PROPERTIES RUN_SERIAL TRUE )

# Control (#274, for #83): a view whose poll at the start of a paint leaves the old 3D layer starts no request
cc_add_control_test( TestWindowAutoPickKeptLayerControl TestWindowAutoPick paintThatEndsTheRequestStartsTheNextOne
    poll-keeps-the-3d-layer "the paint that ended the request started no request of its own camera" SERIAL )

# Controls (#274, for #266): with no newer paint, the request of the first camera is the newest source and moves the
# pivot (the request of the test ends with a point); a paint of the view in the place of the capture is a newer source
cc_add_control_test( TestWindowAutoPickNoNewerPaintControl TestWindowAutoPick syncPaintNewerThanThePendingRequestKeepsItsPivot
    no-newer-paint "not at the centre point of the final camera" DATA_TAG "asynchronous read off" SERIAL )
cc_add_control_test( TestWindowAutoPickCaptureIsAPaintControl TestWindowAutoPick captureNewerThanThePendingRequestLeavesItsPivot
    capture-is-a-paint-of-the-view "did not give its point to the pivot" SERIAL )
# Control (#274, for #266): a paint with the background at the centre that gives a point of its own is the newest
# source (the look-alike of a rule that takes each paint with a read as a source, with or without a point)
cc_add_control_test( TestWindowAutoPickPaintGivesAPointControl TestWindowAutoPick syncPaintWithNoPointLeavesThePendingRequestItsPivot
    paint-with-the-background-gives-a-point "after a newer paint with the background at the centre" DATA_TAG "asynchronous read off" SERIAL )

# Only the function that chooses the read of a 3D pass builds the proof of the asynchronous read (#83, #274):
# AutoPickAsyncPassProbe.cpp is a view class with a second builder, and the compiler must refuse it. The 'Kept'
# target has no second builder: the compiler must accept it, so the refusal comes from the builder only. The control
# asks for a refusal of the 'Kept' target, so it shows that the check can fail. No build makes these targets.
function( cc_add_async_pass_probe target secondBuilder )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL AutoPickAsyncPassProbe.cpp )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_SECOND_BUILDER=${secondBuilder} )
    target_link_libraries( ${target} PRIVATE QCC_GL_LIB )
endfunction()

# The test <name>: the build of the probe target must be refused with the diagnostic <pattern>, or accepted
function( cc_add_compile_probe_test name target expect pattern )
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

function( cc_add_async_pass_probe_test name target expect )
    cc_add_compile_probe_test( ${name} ${target} ${expect}
        "AutoPickAsyncPass::AutoPickAsyncPass.: cannot access private member|AutoPickAsyncPass.* is private" )
endfunction()

cc_add_async_pass_probe( AutoPickAsyncPassProbeKept 0 )
cc_add_async_pass_probe( AutoPickAsyncPassProbeSecondBuilder 1 )

cc_add_async_pass_probe_test( TestAutoPickAsyncPassKeptCompiles AutoPickAsyncPassProbeKept accepted )
cc_add_async_pass_probe_test( TestAutoPickAsyncPassSecondBuilderRefused AutoPickAsyncPassProbeSecondBuilder refused )
cc_add_async_pass_probe_test( TestAutoPickAsyncPassRefusalControl AutoPickAsyncPassProbeKept refused )
set_tests_properties( TestAutoPickAsyncPassRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# A 3D pass starts a request only with the proof that none is pending, and only the asynchronous state says that a pass
# waits, after its own test of the pending request (#83, #266, #274): AutoPickNoRequestProbe.cpp is code with the access
# rights of a member function of the view (it defines the friend of the view). Each case but the first leaves the
# route of the view (claim, then start with the proof of claim), and the compiler must refuse it. (The SkipPass case
# shows only that the old function stays gone; the OwnRecord case holds the rule. See the file.) The 'Kept' target
# takes that route with the same names: the compiler must accept it, so each refusal comes from the case only. The
# control asks for a refusal of the 'Kept' target, so it shows that the check can fail. No build makes these targets.
function( cc_add_no_request_probe target case )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL AutoPickNoRequestProbe.cpp )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_NO_REQUEST=${case} )
    target_link_libraries( ${target} PRIVATE QCC_GL_LIB )
endfunction()

cc_add_no_request_probe( AutoPickNoRequestProbeKept 0 )
cc_add_no_request_probe( AutoPickNoRequestProbeStartWithPass 1 )
cc_add_no_request_probe( AutoPickNoRequestProbeOwnProof 2 )
cc_add_no_request_probe( AutoPickNoRequestProbeSkipPass 3 )
cc_add_no_request_probe( AutoPickNoRequestProbeOwnRecord 4 )

cc_add_compile_probe_test( TestAutoPickNoRequestKeptCompiles AutoPickNoRequestProbeKept accepted "none" )
cc_add_compile_probe_test( TestAutoPickNoRequestStartWithPassRefused AutoPickNoRequestProbeStartWithPass refused
    "cannot convert argument 1 from .const ccGLWindowInterface::AutoPickAsyncPass. to .ccGLWindowInterface::AutoPickNoRequest &&.|no known conversion from .*AutoPickAsyncPass.* to .*AutoPickNoRequest|cannot bind .*AutoPickNoRequest.* to .*AutoPickAsyncPass" )
cc_add_compile_probe_test( TestAutoPickNoRequestOwnProofRefused AutoPickNoRequestProbeOwnProof refused
    "AutoPickNoRequest::AutoPickNoRequest.: cannot access private member|AutoPickNoRequest.* is private" )
cc_add_compile_probe_test( TestAutoPickNoRequestSkipPassRefused AutoPickNoRequestProbeSkipPass refused
    ".skipPass.: is not a member of .ccGLWindowInterface::AutoPickAsync.|has no member named .skipPass.|no member named .skipPass." )
cc_add_compile_probe_test( TestAutoPickNoRequestOwnRecordRefused AutoPickNoRequestProbeOwnRecord refused
    "AutoPickAsync::m_request.: cannot access private member|m_request.* is private|m_request. is a private member" )
cc_add_compile_probe_test( TestAutoPickNoRequestRefusalControl AutoPickNoRequestProbeKept refused "none" )
set_tests_properties( TestAutoPickNoRequestRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it"
)

# Auto-pick of the pivot after a 3D view leaves its parent window, as the exclusive full screen does (#81)
# (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
# text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
# The view is shown on the screen: the test needs real paints.
add_executable( TestWindowLeavesParent
    TestWindowLeavesParent.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowLeavesParent PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowLeavesParent
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowLeavesParent
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowLeavesParent COMMAND TestWindowLeavesParent )
# with no desktop, the program is skipped with the text of the lack (#79)
cc_add_no_desktop_tests( TestWindowLeavesParent )
# windows on the screen: never in parallel with another test
set_tests_properties( TestWindowLeavesParent PROPERTIES RUN_SERIAL TRUE )

# Measures and console line of the LOD frame-rate test (#65); no GL
add_executable( TestLODFrameRateResult
    TestLODFrameRateResult.cpp
    SteppedClock.h
)

set_target_properties( TestLODFrameRateResult PROPERTIES AUTOMOC ON )

target_include_directories( TestLODFrameRateResult
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestLODFrameRateResult
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestLODFrameRateResult COMMAND TestLODFrameRateResult )

# Controls (#274, for #94): a test object with no exit for a hidden view runs on; a scene of the same values as the
# one of the start is no change
cc_add_control_test( TestLODFrameRateResultHiddenViewControl TestLODFrameRateResult hiddenViewEndsTheMovingPhase
    no-hidden-view-exit "a hidden view did not end the moving phase" )
cc_add_control_test( TestLODFrameRateResultSameSceneControl TestLODFrameRateResult sceneChangeFromOutsideEndsTheTest
    scene-with-the-same-values "another scene did not end the test" )

# The scene of the LOD frame-rate test has each data member of the classes of its objects (#264); no GL.
# The test reads the text of the headers of qCC_db (HeaderDataMembers.h)
add_executable( TestLODFrameRateSceneMembers
    TestLODFrameRateSceneMembers.cpp
)

set_target_properties( TestLODFrameRateSceneMembers PROPERTIES AUTOMOC ON )

target_include_directories( TestLODFrameRateSceneMembers
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_compile_definitions( TestLODFrameRateSceneMembers
    PRIVATE
        CC_QCC_DB_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/libs/qCC_db/include"
        CC_QCC_GLWINDOW_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/libs/qCC_glWindow/include"
)

target_link_libraries( TestLODFrameRateSceneMembers
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestLODFrameRateSceneMembers COMMAND TestLODFrameRateSceneMembers )

# Controls (#274, for #264):
# - a look-alike of ccDrawableObject with one more display flag fails the scan of the header text (the flag keeps the
#   size of the class: the compile checks of the list do not see it);
cc_add_control_test( TestLODFrameRateSceneMembersOneMoreFlagControl TestLODFrameRateSceneMembers eachDataMemberOfAClassIsInItsList
    one-more-flag "data member.s. of ccDrawableObject with no entry in the list of the scene of the LOD frame-rate test .ccLODFrameRateTestObjectState.cpp.: m_oneMoreFlag" DATA_TAG "ccDrawableObject" )

# - (#280, #288) a look-alike of a class of a mesh, of a polyline, of a label, of the view, of a coordinate system or
#   of a planar entity, with one more member, fails the scan of the header text of its row;
foreach( listedClass ccGenericMesh ccMesh ccPolyline cc2DLabel ccGLWindowInterface ccCoordinateSystem ccPlanarEntityInterface )
    cc_add_control_test( TestLODFrameRateSceneMembersOneMoreMember_${listedClass}_Control TestLODFrameRateSceneMembers eachDataMemberOfAClassIsInItsList
        one-more-member "data member.s. of ${listedClass} with no entry in the list of the scene of the LOD frame-rate test .[A-Za-z.]+.: m_oneMoreMember" DATA_TAG "${listedClass}" )
endforeach()
# - a class with no list of the scene (a sub-mesh) fails the test of its row;
cc_add_control_test( TestLODFrameRateSceneMembersClassWithNoListControl TestLODFrameRateSceneMembers eachDataMemberOfAClassIsInItsList
    class-with-no-list "the scene of the LOD frame-rate test has no list of data members for ccSubMesh" DATA_TAG "ccSubMesh" )
# - a read of the scene that touches a change stamp gives another scene at the second read;
cc_add_control_test( TestLODFrameRateSceneMembersTouchingReadControl TestLODFrameRateSceneMembers sameStateGivesTheSameScene
    read-that-touches-a-stamp "a second read of the same state gives another scene" )
# - a header text with one more member than the expected names fails the test of the scan
cc_add_control_test( TestLODFrameRateSceneMembersScanControl TestLODFrameRateSceneMembers scanGivesTheDataMembersOfAClass
    text-with-one-more-member "the scan of .Sample. gives other names than the data members of the text: m_a, m_oneMore, m_b" )

# The compile checks of a data member list (ccDataMemberList.h, #264): DataMemberListProbe.cpp is a look-alike of
# ccDrawableObject with its list. The compiler must refuse a class with one more member, a list with another type,
# and a list with a member that the class does not have. The 'Kept' target has the full list: the compiler must
# accept it, so each refusal comes from the case only. A flag in bytes that the class did not use is accepted: the
# test of it pins the limit of the compile checks (the scan test above covers it). The control asks for a refusal of
# the 'Kept' target, so it shows that the check can fail. No build makes these targets.
function( cc_add_data_member_list_probe target case )
    add_library( ${target} OBJECT EXCLUDE_FROM_ALL DataMemberListProbe.cpp )
    target_compile_definitions( ${target} PRIVATE CC_PROBE_CASE=${case} )
    target_link_libraries( ${target} PRIVATE QCC_GL_LIB )
endfunction()

cc_add_data_member_list_probe( DataMemberListProbeKept 0 )
cc_add_data_member_list_probe( DataMemberListProbeOneMoreMember 1 )
cc_add_data_member_list_probe( DataMemberListProbeOtherType 2 )
cc_add_data_member_list_probe( DataMemberListProbeNoSuchMember 3 )
cc_add_data_member_list_probe( DataMemberListProbeFlagInUnusedBytes 4 )

cc_add_compile_probe_test( TestDataMemberListKeptCompiles DataMemberListProbeKept accepted "none" )
cc_add_compile_probe_test( TestDataMemberListOneMoreMemberRefused DataMemberListProbeOneMoreMember refused
    "data member list: the list of LookAlike does not have each data member of the class" )
cc_add_compile_probe_test( TestDataMemberListOtherTypeRefused DataMemberListProbeOtherType refused
    "data member list: the class has another type for .m_selected." )
cc_add_compile_probe_test( TestDataMemberListNoSuchMemberRefused DataMemberListProbeNoSuchMember refused
    ".m_selected.: undeclared identifier|.m_selected. was not declared|undeclared identifier .m_selected." )
cc_add_compile_probe_test( TestDataMemberListFlagInUnusedBytesCompiles DataMemberListProbeFlagInUnusedBytes accepted "none" )
cc_add_compile_probe_test( TestDataMemberListRefusalControl DataMemberListProbeKept refused "none" )
set_tests_properties( TestDataMemberListRefusalControl PROPERTIES
    PASS_REGULAR_EXPRESSION "but it must refuse it" )

# LOD frame-rate test of a 3D view: LOD stays on, no mouse needed (#65)
# (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
# text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
# The view is shown on the screen: the test needs real paints and buffer swaps.
add_executable( TestWindowLODFrameRate
    TestWindowLODFrameRate.cpp
    GLWindowTestAccess.h
    SteppedClock.h
    WindowTestHelpers.h
)

set_target_properties( TestWindowLODFrameRate PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowLODFrameRate
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowLODFrameRate
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowLODFrameRate COMMAND TestWindowLODFrameRate )
# with no desktop, the program is skipped with the text of the lack (#79)
cc_add_no_desktop_tests( TestWindowLODFrameRate )
# frame times and a window on the screen: never in parallel with another test
set_tests_properties( TestWindowLODFrameRate PROPERTIES RUN_SERIAL TRUE )

# Control (#274, for #94): a change of a state that the scene of the view does not hold (the name of an object)
# leaves the test running
cc_add_control_test( TestWindowLODFrameRateStateOutsideControl TestWindowLODFrameRate lodTestCancelsOnSceneChangeFromOutside
    state-outside-the-scene "the test still runs after a change of the scene from outside" DATA_TAG "state outside the scene" SERIAL )

# From the GPU memory budget setting of clouds to the limit of the process budget (#71)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
add_executable( TestCloudBudgetSetting
    TestCloudBudgetSetting.cpp
)

set_target_properties( TestCloudBudgetSetting PROPERTIES AUTOMOC ON )

target_include_directories( TestCloudBudgetSetting
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestCloudBudgetSetting
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestCloudBudgetSetting COMMAND TestCloudBudgetSetting )

# Level 0 of a cached cloud while the camera moves, and the frame after it stops (#65)
# (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
# text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
# The view is shown on the screen: the test needs real paints and mouse events.
add_executable( TestWindowCloudLOD
    TestWindowCloudLOD.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowCloudLOD PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowCloudLOD
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowCloudLOD
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowCloudLOD COMMAND TestWindowCloudLOD )
# with no desktop, the program is skipped with the text of the lack (#79)
cc_add_no_desktop_tests( TestWindowCloudLOD )
# a window on the screen: never in parallel with another test
set_tests_properties( TestWindowCloudLOD PROPERTIES RUN_SERIAL TRUE )

# The frame of the GPU memory residency is one paint of one view: two views in turn, and stereo (#112)
# (needs a desktop and an OpenGL 2.1 compatibility context: on a machine with none, the test is skipped with the
# text of the lack; set CC_TEST_REQUIRE_GL=1 to fail there. #79)
# The views are shown on the screen: the test needs real paints.
add_executable( TestWindowGPUResidency
    TestWindowGPUResidency.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowGPUResidency PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowGPUResidency
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowGPUResidency
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowGPUResidency COMMAND TestWindowGPUResidency )
# with no desktop, the program is skipped with the text of the lack (#79)
cc_add_no_desktop_tests( TestWindowGPUResidency )
# windows on the screen: never in parallel with another test
set_tests_properties( TestWindowGPUResidency PROPERTIES RUN_SERIAL TRUE )

# Control of the first wait of the "priority change" cases (#268): with room for both objects the waited residency never
# comes, and the test must fail at the wait, with the message of the wait. A wait with a dropped result does not.
cc_add_control_test( TestWindowGPUResidencySettleWaitControl TestWindowGPUResidency priorityChangeSettlesWithoutInput
    room-for-both-objects "the first residency did not come in [0-9]+ ms" SERIAL )
# Controls of the user path of #147 (#274): the look-alike gives back the bytes of C at the end of the paint when the
# ask of B named C, as the old residency did (the request of C outlived the ask)
cc_add_control_test( TestWindowGPUResidencyAskOutlivesHiddenTargetControl TestWindowGPUResidency
    shownCloudKeepsItsBytesWhenAHiddenTargetIsShownAgain ask-outlives-its-hidden-target
    "a shown cloud lost its bytes for an ask that ended in the same paint" DATA_TAG BAC SERIAL )
cc_add_control_test( TestWindowGPUResidencyAskOutlivesHiddenTargetBeforeAskControl TestWindowGPUResidency
    shownCloudKeepsItsBytesWhenAHiddenTargetIsShownAgain ask-outlives-its-hidden-target
    "a shown cloud lost its bytes for an ask that ended in the same paint" DATA_TAG CBA SERIAL )

# Controls of CheckTestFailsAt.cmake: it refuses a function that passes (no test reads the control 'none'), and a
# failure with another message (cmake breaks the line of the message at a space that depends on the length of the names).
# A skipped test: TestCheckTestFailsAtSkippedFunction and TestCheckTestFailsAtSkippedProgram (libs/qCC_db/test)
cc_add_control_test( TestCheckTestFailsAtPassControl TestWindowGPUResidency priorityChangeSettlesWithoutInput
    none "the first residency did not come in [0-9]+ ms" SERIAL
    SCRIPT_TEXT "passed,[ \r\n]+but[ \r\n]+it[ \r\n]+must[ \r\n]+fail" )
cc_add_control_test( TestCheckTestFailsAtMessageControl TestWindowGPUResidency priorityChangeSettlesWithoutInput
    room-for-both-objects "a message that the test never prints" SERIAL
    SCRIPT_TEXT "failed,[ \r\n]+but[ \r\n]+not[ \r\n]+with[ \r\n]+the[ \r\n]+expected[ \r\n]+message" )

# View volume from the projection matrix, and the fov and focal conversions (no GL context)
add_executable( TestViewVolume
    TestViewVolume.cpp
)

set_target_properties( TestViewVolume PROPERTIES AUTOMOC ON )

target_link_libraries( TestViewVolume
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestViewVolume COMMAND TestViewVolume )

# Locked rotation angles from a view matrix: the inverse of ccGLUtils::GenerateViewMat (no GL context)
add_executable( TestLockedAngles
    TestLockedAngles.cpp
)

set_target_properties( TestLockedAngles PROPERTIES AUTOMOC ON )

target_link_libraries( TestLockedAngles
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestLockedAngles COMMAND TestLockedAngles )

# Ray fit, pixel, depth window, hit acceptance and cursor pixel of the painted frame (no GL context)
add_executable( TestPaintedFrameHit
    TestPaintedFrameHit.cpp
)

set_target_properties( TestPaintedFrameHit PROPERTIES AUTOMOC ON )

target_link_libraries( TestPaintedFrameHit
    PRIVATE
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestPaintedFrameHit COMMAND TestPaintedFrameHit )

# Hit test of the last painted frame, view volume and cursor position of a 3D view
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowHit
    TestWindowHit.cpp
    GLWindowTestAccess.h
    WindowTestHelpers.h
)

set_target_properties( TestWindowHit PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowHit
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowHit
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowHit COMMAND TestWindowHit )

# Control (#274, for #263): a read of the pivot with no wait for the end of the auto-pick request, as the test did
# before #263, gets the old pivot when the GPU is behind over a paint
cc_add_control_test( TestWindowHitPivotReadBeforeTheEndControl TestWindowHit autoPickPivotStillReadsTheDepth
    pivot-read-before-the-end "z = -5" DATA_TAG "the GPU is behind over a paint" )

# The sphere of the pivot symbol draws from GPU buffers; the display list is its backup (#210)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowPivotSymbol
    TestWindowPivotSymbol.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowPivotSymbol PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowPivotSymbol
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowPivotSymbol
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowPivotSymbol COMMAND TestWindowPivotSymbol )

# The GL names that the fork added to a 3D view, after the end of the OpenGL context of the view (#276)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowContextEnd
    TestWindowContextEnd.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowContextEnd PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowContextEnd
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowContextEnd
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowContextEnd COMMAND TestWindowContextEnd )

# Controls (#274, for #276):
# - a look-alike view that holds the name of its sphere list as a bare number (the view code of before #276) deletes
#   the list of another owner in its second context;
cc_add_control_test( TestWindowContextEndBareNameControl TestWindowContextEnd sphereListOfAnEndedContextIsNotUsedAgain
    view-with-a-bare-list-name "The view deleted a display list that it did not make" )
# - one more list in the context of the view fails the count of the lists that the release leaves
cc_add_control_test( TestWindowContextEndListLeftControl TestWindowContextEnd sphereListIsDeletedInItsContext
    list-left-in-the-context "1 display list.s. left in the context of the view after the release of its GL state" )

# The fork holds no GL name of the 3D view as a bare number (#276); no GL.
# The test reads the text of the product files of the view (libs/qCC_glWindow/include and src)
add_executable( TestViewGLNames
    TestViewGLNames.cpp
)

set_target_properties( TestViewGLNames PROPERTIES AUTOMOC ON )

target_include_directories( TestViewGLNames
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_compile_definitions( TestViewGLNames
    PRIVATE
        CC_GL_WINDOW_DIR="${CMAKE_SOURCE_DIR}/libs/qCC_glWindow"
)

target_link_libraries( TestViewGLNames
    PRIVATE
        Qt6::Test
)

add_test( NAME TestViewGLNames COMMAND TestViewGLNames )

# Controls (#274, for #276), each on a copy of the files of the view with one fault:
# - a bare GLuint member in the header of the view;
cc_add_control_test( TestViewGLNamesBareMemberControl TestViewGLNames forkHoldsNoBareGLNameInTheView
    bare-member "GL name.s. of the 3D view that no type binds to a context .*include/ccGLWindowInterface.h:[0-9]+: GLuint m_queryOfTheFork;" )
# - a GL call that makes a name, in a new source file of the view;
cc_add_control_test( TestViewGLNamesNewFileControl TestViewGLNames forkHoldsNoBareGLNameInTheView
    gl-call-in-a-new-file "GL name.s. of the 3D view that no type binds to a context .*src/ccForkHelper.cpp:3: gl->glGenQueries.1, &id.;" )
# - a second line with the text of an upstream line;
cc_add_control_test( TestViewGLNamesSecondUseControl TestViewGLNames forkHoldsNoBareGLNameInTheView
    second-use-of-an-upstream-line "GL name.s. of the 3D view that no type binds to a context .*src/ccGLWindowInterface.cpp:[0-9]+: glFunc->glCallList.m_pivotGLList.;" )
# - an entry of the list of the upstream names with no line in the view;
cc_add_control_test( TestViewGLNamesUnusedEntryControl TestViewGLNames forkHoldsNoBareGLNameInTheView
    entry-with-no-line "has an entry that the view does not have:.*include/ccGLWindowInterface.h: GLuint m_trihedronGLList;" )
# - a sample text with one more GL name than the expected lines fails the test of the scan
cc_add_control_test( TestViewGLNamesScanControl TestViewGLNames scanGivesTheLinesThatNameAGLObject
    sample-with-one-more-name "the scan of the sample gives other lines than its GL names: .*7: GLsync m_count;" )

# The per-paint draw statistics line of a 3D view goes to the statistics sink, never to the log (#275)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The view is not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowDrawStatsSink
    TestWindowDrawStatsSink.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowDrawStatsSink PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowDrawStatsSink
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowDrawStatsSink
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowDrawStatsSink COMMAND TestWindowDrawStatsSink )

# Controls (#274, for #275): a paint that gives its statistics line to the log, as before #275, is seen by the count of
# the lines of the log; paints with no sink are seen by the count of the lines of the sink
cc_add_control_test( TestWindowDrawStatsSinkLineThroughTheLogControl TestWindowDrawStatsSink statisticsLinesGoToTheSinkOnly
    statistics-line-through-the-log "the log got 25 statistics lines from 25 paints" )
cc_add_control_test( TestWindowDrawStatsSinkNoSinkControl TestWindowDrawStatsSink statisticsLinesGoToTheSinkOnly
    paint-with-no-sink "the sink got 0 lines from 25 paints" )

# The "Refresh GPU cache" command reaches the GPU caches of the objects of every DB, of the views and of the process helpers (#33)
# (needs an OpenGL 2.1 compatibility context; set CC_TEST_REQUIRE_GL=1 to fail without one)
# The views are not on the screen (Qt::WA_DontShowOnScreen). GLTestHarness gives the rule for the context.
add_executable( TestWindowRefreshGPUCache
    TestWindowRefreshGPUCache.cpp
    WindowTestHelpers.h
)

set_target_properties( TestWindowRefreshGPUCache PROPERTIES AUTOMOC ON )

target_include_directories( TestWindowRefreshGPUCache
    PRIVATE
        $<TARGET_PROPERTY:GLTestHarness,SOURCE_DIR>
)

target_link_libraries( TestWindowRefreshGPUCache
    PRIVATE
        GLTestHarness
        QCC_GL_LIB
        Qt6::Test
)

add_test( NAME TestWindowRefreshGPUCache COMMAND TestWindowRefreshGPUCache )

# Controls (#274, for #33): a release that walks the DB trees, as the command did before #33, misses a mesh in no DB;
# a helper that builds its buffer twice after the command is seen by the count of the builds
cc_add_control_test( TestWindowRefreshGPUCacheTreeWalkControl TestWindowRefreshGPUCache meshInNoDBAndNoViewIsReleased
    release-walks-the-trees "the mesh in no DB and no view keeps GPU data after the command" )
cc_add_control_test( TestWindowRefreshGPUCacheBuiltTwiceControl TestWindowRefreshGPUCache staticHelperMeshIsReleased
    helper-builds-twice "buffer builds in the paint after the command" )
# Controls (#274, for #284): the close of a view of before #284 released hand lists of stores (the VBOs and the cache
# of a cloud, the caches of a mesh): the octree of a cloud and a store of another class keep their bytes. A close that
# releases every store of the process takes the bytes of an object of another view
cc_add_control_test( TestWindowCloseOctreeHandListControl TestWindowRefreshGPUCache
    closingAViewFreesTheGPUBuffersOfACloudAndItsOctree view-close-of-before-284
    "the cloud of a closed view keeps [0-9]+ GPU bytes" )
cc_add_control_test( TestWindowCloseNewStoreHandListControl TestWindowRefreshGPUCache
    closingAViewFreesAGPUStoreOfAnyClassOfItsObjects view-close-of-before-284
    "a store of an object of a closed view keeps [0-9]+ GPU bytes" )
cc_add_control_test( TestWindowCloseReleasesAllControl TestWindowRefreshGPUCache
    closingAViewLeavesTheGPUBuffersOfAnotherView view-close-releases-all
    "the cloud of an open view holds [0-9]+ GPU bytes after the close of another view" )
