# Script-mode test of _RuntimeDllPlan (cmake/Install.cmake), the filter and the
# report of the development install copy of the runtime DLLs.
#
# Usage: cmake -DTEST_WORK_DIR=<empty scratch dir> -P cmake/tests/RuntimeDllCopyTest.cmake
cmake_minimum_required( VERSION 3.17 )

if( NOT TEST_WORK_DIR )
	message( FATAL_ERROR "RuntimeDllCopyTest: TEST_WORK_DIR not set" )
endif()

include( "${CMAKE_CURRENT_LIST_DIR}/../Install.cmake" )

function( expect_equal what actual expected )
	if( NOT "${actual}" STREQUAL "${expected}" )
		message( SEND_ERROR "${what}\n  expected: [${expected}]\n  actual:   [${actual}]" )
	endif()
endfunction()

# Install layout: <dest>/plugins/b.dll, and a.dll in a dependency folder.
set( dest "${TEST_WORK_DIR}/CloudCompare" )
set( deps "${TEST_WORK_DIR}/deps/bin" )
file( REMOVE_RECURSE "${TEST_WORK_DIR}" )
file( MAKE_DIRECTORY "${dest}/plugins" "${deps}" )
file( WRITE "${deps}/a.dll" "" )
file( WRITE "${dest}/plugins/b.dll" "" )

# 1. a.dll loaded by two plugins: copied once, not reported missing.
# 2. plugins/b.dll, loaded from another plugin folder: not copied, not missing.
# 3. a system DLL under C:/Windows: never copied.
# A name no folder holds: reported once, with the file that needs it.
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	RESOLVED "${deps}/a.dll" "${deps}/a.dll" "${dest}/plugins/b.dll" "C:/Windows/System32/c.dll"
	MISSING "d.dll|${dest}/plugins/x.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "first run: copy list" "${copy}" "${deps}/a.dll" )
expect_equal( "first run: report"
	"${report}"
	"missing runtime DLL: d.dll (needed by x.dll);runtime DLLs copied: 1" )

# 4. A second install: a.dll is now next to the exe, so nothing is copied or missing.
file( COPY ${copy} DESTINATION "${dest}" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	RESOLVED "${deps}/a.dll" "${dest}/a.dll" "${dest}/plugins/b.dll" "C:/Windows/System32/c.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "second run: copy list" "${copy}" "" )
expect_equal( "second run: report" "${report}" "runtime DLLs copied: 0" )

file( REMOVE_RECURSE "${TEST_WORK_DIR}" )
