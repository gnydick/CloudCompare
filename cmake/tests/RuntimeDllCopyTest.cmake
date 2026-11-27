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

# Fixed system root, so that the result does not depend on the machine; restored at the end
set( saved_systemroot "$ENV{SystemRoot}" )
set( saved_windir "$ENV{windir}" )
set( ENV{SystemRoot} "C:\\Windows" )

# Install layout: <dest>/plugins/b.dll, and a.dll in a dependency folder.
set( dest "${TEST_WORK_DIR}/CloudCompare" )
set( deps "${TEST_WORK_DIR}/deps/bin" )
file( REMOVE_RECURSE "${TEST_WORK_DIR}" )
file( MAKE_DIRECTORY "${dest}/plugins" "${deps}" )
file( WRITE "${deps}/a.dll" "a" )
file( WRITE "${dest}/plugins/b.dll" "b" )

# Resolved entries are "<path>|<file that needs it>"; copy entries are "<source>|<target>".
# 1. a.dll loaded by two plugins: copied once, not reported missing.
# 3. a system DLL under SystemRoot: never copied.
# A name no folder holds: reported once, with the file that needs it.
set( x "${dest}/plugins/x.dll" )
set( y "${dest}/plugins/y.dll" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${deps}/a.dll|${x}" "${deps}/a.dll|${y}" "C:/Windows/System32/c.dll|${x}"
	MISSING "d.dll|${x}"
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
	RESOLVED "${deps}/a.dll|${x}" "${dest}/a.dll|${y}" "C:/Windows/System32/c.dll|${x}"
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
	RESOLVED "${dest}/s.dll|${x}" "${deps}/s.dll|${y}" "${deps}/a.dll|${x}"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "stale DLL: copy list" "${copy}" "${deps}/s.dll|${dest}/s.dll" )
expect_equal( "stale DLL: report" "${report}" "runtime DLLs copied: 1" )

# Qt loads a plugin with LoadLibrary(full path): its dependencies are searched next to the exe,
# never in the plugin's own folder. A dependency resolved in DEST/plugins is therefore not found.
# 2. A dependency present in plugins/ and in a deps dir: copied next to the exe.
# 6. A dependency present only in plugins/: reported missing, not copied.
file( WRITE "${dest}/plugins/q.dll" "q" )
file( WRITE "${deps}/q.dll" "q" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "${dest}/plugins/q.dll|${x}" "${dest}/plugins/b.dll|${y}"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "plugins-only dependency: copy list" "${copy}" "${deps}/q.dll|${dest}/q.dll" )
expect_equal( "plugins-only dependency: report"
	"${report}"
	"missing runtime DLL: b.dll (needed by y.dll);runtime DLLs copied: 1" )

# 7. A folder named Windows that is not SystemRoot: copied.
# 8. Under SystemRoot, any case and any separator: excluded.
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps}"
	RESOLVED "M:/Windows/vcpkg/bin/z.dll|${x}" "c:\\windows\\SysWOW64\\e.dll|${x}" "C:/WINDOWS/system32/f.dll|${x}" "C:/WindowsApps/g.dll|${x}"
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
	RESOLVED "${dest}/e1.dll|${x}" "${dest}/e2.dll|${x}" "${dest}/own.dll|${x}"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "install-resolved DLLs: copy list" "${copy}" "${deps}/e1.dll|${dest}/e1.dll" )
expect_equal( "install-resolved DLLs: report" "${report}" "runtime DLLs copied: 1" )

# 13. The twin is the first match in DIRECTORIES order.
# 14. A DLL resolved from DEST/plugins with a changed twin: copied next to the exe, not refreshed in plugins/.
set( deps2 "${TEST_WORK_DIR}/deps2/bin" )
file( WRITE "${deps2}/e3.dll" "v2" )
file( WRITE "${deps}/e3.dll" "v1" )
file( WRITE "${dest}/e3.dll" "v1" )
file( WRITE "${dest}/plugins/p.dll" "old" )
file( WRITE "${deps}/p.dll" "new" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps2}" "${deps}"
	RESOLVED "${dest}/e3.dll|${x}" "${dest}/plugins/p.dll|${x}"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "twin order and plugins twin: copy list"
	"${copy}"
	"${deps2}/e3.dll|${dest}/e3.dll;${deps}/p.dll|${dest}/p.dll" )

# 15. A DLL resolved outside CC_RUNTIME_DLL_DIRS (for example from PATH): copied and reported with its source.
# 16. A DLL from a CC_RUNTIME_DLL_DIRS folder written in other case, with a trailing separator: not reported.
set( elsewhere "${TEST_WORK_DIR}/elsewhere" )
file( WRITE "${elsewhere}/o.dll" "o" )
file( WRITE "${deps}/i.dll" "i" )
string( TOUPPER "${deps}/" deps_spelled )
_RuntimeDllPlan(
	DEST_FOLDER "${dest}"
	DIRECTORIES "${deps_spelled}"
	RESOLVED "${deps}/i.dll|${x}" "${elsewhere}/o.dll|${x}"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "outside DLL: copy list" "${copy}" "${deps}/i.dll|${dest}/i.dll;${elsewhere}/o.dll|${dest}/o.dll" )
expect_equal( "outside DLL: report"
	"${report}"
	"runtime DLL from outside CC_RUNTIME_DLL_DIRS: o.dll (${elsewhere}/o.dll);runtime DLLs copied: 2" )

# 17. Windows paths on any host: the regex and the folder keys do not depend on file(TO_CMAKE_PATH),
#	which splits on ':' outside Windows.
string( REPLACE "/" "\\" dest_native "${dest}" )
_RuntimeDllPlan(
	DEST_FOLDER "${dest_native}\\"
	DIRECTORIES "${deps}"
	RESOLVED "${dest}/own.dll|${x}" "C:\\Windows\\System32\\h.dll|${x}"
	COPY_VAR copy
	REPORT_VAR report
)
expect_equal( "native separators: copy list" "${copy}" "" )
expect_equal( "native separators: report" "${report}" "runtime DLLs copied: 0" )

# 9. Neither SystemRoot nor windir: the path-segment regex is the fallback.
unset( ENV{SystemRoot} )
unset( ENV{windir} )
_RuntimeDllSystemRegex( fallback_regex )
expect_equal( "fallback regex" "${fallback_regex}" "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]" )
set( ENV{SystemRoot} "${saved_systemroot}" )
set( ENV{windir} "${saved_windir}" )

file( REMOVE_RECURSE "${TEST_WORK_DIR}" )
