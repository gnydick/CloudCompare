# Script-mode test of _RuntimeDllPlan and _RuntimeDllSystemRegex (cmake/Install.cmake),
# the filter and the report of the development install copy of the runtime DLLs.
#
# Usage: cmake -DTEST_WORK_DIR=<scratch dir named RuntimeDllCopyTest> -P cmake/tests/RuntimeDllCopyTest.cmake
cmake_minimum_required( VERSION 3.21 )

if( NOT TEST_WORK_DIR )
	message( FATAL_ERROR "RuntimeDllCopyTest: TEST_WORK_DIR not set" )
endif()
# The test deletes TEST_WORK_DIR: refuse any folder that is not its own
if( NOT TEST_WORK_DIR MATCHES "RuntimeDllCopyTest" )
	message( FATAL_ERROR "RuntimeDllCopyTest: TEST_WORK_DIR must contain 'RuntimeDllCopyTest': ${TEST_WORK_DIR}" )
endif()

include( "${CMAKE_CURRENT_LIST_DIR}/../Install.cmake" )

function( expect_equal what actual expected )
	if( NOT "${actual}" STREQUAL "${expected}" )
		message( SEND_ERROR "${what}\n  expected: [${expected}]\n  actual:   [${actual}]" )
	endif()
endfunction()

# Fixed system root, so that the result does not depend on the machine
set( ENV{SystemRoot} "C:\\Windows" )

# Install layout: <dest>/plugins/b.dll, and a.dll in a dependency folder.
set( dest "${TEST_WORK_DIR}/CloudCompare" )
set( deps "${TEST_WORK_DIR}/deps/bin" )
file( REMOVE_RECURSE "${TEST_WORK_DIR}" )
file( MAKE_DIRECTORY "${dest}/plugins" "${deps}" )
file( WRITE "${deps}/a.dll" "a" )
file( WRITE "${dest}/plugins/b.dll" "b" )

# Copy entries are "<source>|<target>".
# 1. a.dll loaded by two plugins: copied once, not reported missing.
# 2. plugins/b.dll, loaded from another plugin folder (no twin in deps): not copied, not missing.
# 3. a system DLL under SystemRoot: never copied.
# A name no folder holds: reported once, with the file that needs it.
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${deps}/a.dll" "${deps}/a.dll" "${dest}/plugins/b.dll" "C:/Windows/System32/c.dll"
	MISSING "d.dll|${dest}/plugins/x.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "first run: copy list" "${copy}" "${deps}/a.dll|${dest}/a.dll" )
expect_equal( "first run: report"
	"${report}"
	"missing runtime DLL: d.dll (needed by x.dll);runtime DLLs copied: 1" )

# 4. A second install: the a.dll next to the exe is identical, so nothing is copied or missing.
file( COPY "${deps}/a.dll" DESTINATION "${dest}" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${deps}/a.dll" "${dest}/a.dll" "${dest}/plugins/b.dll" "C:/Windows/System32/c.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "second run: copy list" "${copy}" "" )
expect_equal( "second run: report" "${report}" "runtime DLLs copied: 0" )

# 5. A stale DLL next to the exe (other content than the dependency folder): copied once and counted.
file( WRITE "${deps}/s.dll" "new" )
file( WRITE "${dest}/s.dll" "old" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${dest}/s.dll" "${deps}/s.dll" "${deps}/a.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "stale DLL: copy list" "${copy}" "${deps}/s.dll|${dest}/s.dll" )
expect_equal( "stale DLL: report" "${report}" "runtime DLLs copied: 1" )

# 6. A DLL resolved from DEST/plugins with no twin in deps: part of the install, not touched.
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${dest}/plugins/b.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "plugins DLL without twin: copy list" "${copy}" "" )
expect_equal( "plugins DLL without twin: report" "${report}" "runtime DLLs copied: 0" )

# 7. A folder named Windows that is not SystemRoot: copied.
# 8. Under SystemRoot, any case and any separator: excluded.
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "M:/Windows/vcpkg/bin/z.dll" "c:\\windows\\SysWOW64\\e.dll" "C:/WINDOWS/system32/f.dll" "C:/WindowsApps/g.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "Windows-named folders: copy list"
	"${copy}"
	"M:/Windows/vcpkg/bin/z.dll|${dest}/z.dll;C:/WindowsApps/g.dll|${dest}/g.dll" )

# 10. An exe-only import resolved in DEST, with a changed twin in deps: refreshed and counted.
# 11. The same with an identical twin: not copied, not counted.
# 12. A DEST DLL with no twin in deps: not touched.
file( WRITE "${dest}/e1.dll" "old" )
file( WRITE "${deps}/e1.dll" "new" )
file( WRITE "${dest}/e2.dll" "same" )
file( WRITE "${deps}/e2.dll" "same" )
file( WRITE "${dest}/own.dll" "own" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${dest}/e1.dll" "${dest}/e2.dll" "${dest}/own.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "install-resolved DLLs: copy list" "${copy}" "${deps}/e1.dll|${dest}/e1.dll" )
expect_equal( "install-resolved DLLs: report" "${report}" "runtime DLLs copied: 1" )

# 13. The twin is the first match in DIRECTORIES order.
# 14. A DLL resolved from DEST/plugins with a changed twin: refreshed in DEST/plugins.
set( deps2 "${TEST_WORK_DIR}/deps2/bin" )
file( WRITE "${deps2}/e3.dll" "v2" )
file( WRITE "${deps}/e3.dll" "v1" )
file( WRITE "${dest}/e3.dll" "v1" )
file( WRITE "${dest}/plugins/p.dll" "old" )
file( WRITE "${deps}/p.dll" "new" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps2}" "${deps}"
	RESOLVED "${dest}/e3.dll" "${dest}/plugins/p.dll"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "twin order and plugins twin: copy list"
	"${copy}"
	"${deps2}/e3.dll|${dest}/e3.dll;${deps}/p.dll|${dest}/plugins/p.dll" )

# 9. Neither SystemRoot nor windir: the path-segment regex is the fallback.
set( saved_windir "$ENV{windir}" )
unset( ENV{SystemRoot} )
unset( ENV{windir} )
_RuntimeDllSystemRegex( fallback_regex )
expect_equal( "fallback regex" "${fallback_regex}" "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]" )
set( ENV{windir} "${saved_windir}" )

file( REMOVE_RECURSE "${TEST_WORK_DIR}" )
