# Test tiers (.claude/machinery/config.json, scripts/tests/tier.mjs).
# A test with no label runs at each commit (fast tier, the touched components only).
# LABELS merge: a test over about 1 s (qCC_db: over 0.7 s); it runs at each push to master (the whole suite).
# Exception (owner decision, 2026-12-02): TestGLBufferUpload (qCC_db, 0.72 to 0.76 s) stays in the fast tier.
# LABELS heavy: on request or in hosted CI.
# Owner decisions, 2026-12-02: commit wait at most 30 s, push wait at most 5 min.
# Times measured on 2026-12-02 (RTX 4090, ctest --preset win-release, 131 tests, 145.8 s).
# A new test over about 1 s goes in this list, in the block of its folder.

if( NOT BUILD_TESTING )
	return()
endif()

# set_tests_properties( ... DIRECTORY ... ) needs CMake 3.28
if( CMAKE_VERSION VERSION_LESS 3.28 )
	message( STATUS "Test tiers: CMake ${CMAKE_VERSION} is older than 3.28, so no test gets the label merge (every test is in the fast tier)" )
	return()
endif()

# The source folders that are part of this configuration: the top folder and every folder added under it
# (add_subdirectory). An option that is off leaves its folders out, and get_property( DIRECTORY ) stops on those.
set( CC_ADDED_DIRECTORIES "" )
set( cc_directories_to_visit ${CMAKE_SOURCE_DIR} )
while( cc_directories_to_visit )
	list( GET cc_directories_to_visit 0 cc_directory )
	list( REMOVE_AT cc_directories_to_visit 0 )
	list( APPEND CC_ADDED_DIRECTORIES ${cc_directory} )
	get_property( cc_children DIRECTORY ${cc_directory} PROPERTY SUBDIRECTORIES )
	list( APPEND cc_directories_to_visit ${cc_children} )
endwhile()

# Sets LABELS merge on the tests of one source folder that exist in this configuration
function( cc_tests_in_merge_tier directory )
	if( NOT directory IN_LIST CC_ADDED_DIRECTORIES )
		message( STATUS "Test tiers: ${directory} is not part of this configuration, so its tests get no label" )
		return()
	endif()
	get_property( known DIRECTORY ${directory} PROPERTY TESTS )
	foreach( test_name IN LISTS ARGN )
		if( test_name IN_LIST known )
			set_tests_properties( ${test_name} DIRECTORY ${directory} PROPERTIES LABELS merge )
		endif()
	endforeach()
endfunction()

cc_tests_in_merge_tier( ${CMAKE_SOURCE_DIR}/libs/qCC_db/test
	TestUtf8Text              # 17.3 s
	TestUtf8TextQtOnly        # 14.3 s
	TestMeshCachedDraw        # 8.8 s
	TestGLResidencyCost       # 7.3 s
	TestCloudCachedDraw       # 7.0 s
	TestCloudBudget           # 5.0 s
	TestMeshCacheFreshness    # 4.3 s
	TestCloudLODCachedDraw    # 3.3 s
	TestSubMeshCachedDraw     # 2.4 s
	TestMeshMaterialDraw      # 2.2 s
	TestMeshGLCache           # 2.0 s
	TestMeshCulling           # 1.9 s
	TestCloudCulling          # 1.8 s
	TestCloudGLCache          # 1.5 s
	TestMeshDrawPaths         # 1.5 s
	TestCloudSplitDraw        # 1.1 s
	TestMeshMovingDraw        # 1.1 s
	TestMeshDrawStats         # 1.0 s
	# 0.7 to 1.0 s: the fast tier of qCC_db took 29.7 s with them (limit 30 s), so they leave it
	TestNormalLines           # 0.9 s
	TestCloudDrawStats        # 0.9 s
	TestMeshBufferLife        # 0.9 s
	TestGLAsyncDepthRead      # 0.8 s
)

cc_tests_in_merge_tier( ${CMAKE_SOURCE_DIR}/libs/qCC_glWindow/test
	TestWindowGPUResidency    # 10.1 s
	TestWindowLODFrameRate    # 7.7 s
	TestWindowCloudLOD        # 1.9 s
	TestWindowAutoPick        # 1.2 s
)

cc_tests_in_merge_tier( ${CMAKE_SOURCE_DIR}/libs/qCC_io/test
	TestAsciiOpenDlg          # 6.7 s
)

cc_tests_in_merge_tier( ${CMAKE_SOURCE_DIR}/libs/CCAppCommon/test
	Test3DMouseSelection      # 1.7 s
)

cc_tests_in_merge_tier( ${CMAKE_SOURCE_DIR}/plugins/core/IO/qCoreIO/test
	TestObjReadFailure        # 1.9 s
)
