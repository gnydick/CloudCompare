# Fails when a 3D mouse source breaks one of three rules (ticket #53):
# - a core file (cc3DMouse* or ccNav*, not ccNavlib*) has an #include line that names
#   navlib, siapp, si.h or SpaceMouse: only the ccNavlib* adapter files include SDK headers;
# - a file of the folder has the text ccLog::Error: 3D mouse code logs through cc3DMouseLog
#   (print and warning levels only);
# - a file other than cc3DMouseLog.cpp calls ccLog outside a comment line: the log helper is the only route.
# Run: cmake -DSOURCE_DIR=<path to devices/3dConnexion> -P Check3DMouseSources.cmake

if( NOT DEFINED SOURCE_DIR )
	message( FATAL_ERROR "SOURCE_DIR is not set" )
endif()
if( NOT IS_DIRECTORY "${SOURCE_DIR}" )
	message( FATAL_ERROR "SOURCE_DIR is not a folder: ${SOURCE_DIR}" )
endif()

# The files of the folder itself (extern/ holds the hidapi submodule, not 3D mouse code)
file( GLOB SOURCE_FILES LIST_DIRECTORIES false "${SOURCE_DIR}/*" )

set( FAILED FALSE )
foreach( SOURCE_FILE ${SOURCE_FILES} )
	get_filename_component( FILE_NAME "${SOURCE_FILE}" NAME )
	file( READ "${SOURCE_FILE}" FILE_CONTENT )

	# The lines as a CMake list. A list element breaks on ";", and an unbalanced "[" or a "\" before ";"
	# glues the next lines into one element: these characters become safe ones before the split on newlines.
	string( REPLACE ";" "," SAFE_CONTENT "${FILE_CONTENT}" )
	string( REPLACE "[" "(" SAFE_CONTENT "${SAFE_CONTENT}" )
	string( REPLACE "]" ")" SAFE_CONTENT "${SAFE_CONTENT}" )
	string( REPLACE "\\" "/" SAFE_CONTENT "${SAFE_CONTENT}" )
	string( REPLACE "\n" ";" FILE_LINES "${SAFE_CONTENT}" )

	# Rule 1: SDK includes only in the adapter
	if( FILE_NAME MATCHES "^(cc3DMouse|ccNav)" AND NOT FILE_NAME MATCHES "^ccNavlib" )
		foreach( LINE IN LISTS FILE_LINES )
			if( LINE MATCHES "^[ \t]*#[ \t]*include" AND LINE MATCHES "(navlib|siapp|[</\"]si\\.h|SpaceMouse)" )
				message( SEND_ERROR "${FILE_NAME} includes an SDK header outside the ccNavlib* files: ${LINE}" )
				set( FAILED TRUE )
			endif()
		endforeach()
	endif()

	# Rule 3: no ccLog call outside the log helper (a line that starts with //, /* or * is a comment)
	if( NOT FILE_NAME STREQUAL "cc3DMouseLog.cpp" )
		foreach( LINE IN LISTS FILE_LINES )
			if( LINE MATCHES "ccLog::" AND NOT LINE MATCHES "^[ \t]*(//|/\\*|\\*)" )
				message( SEND_ERROR "${FILE_NAME} calls ccLog outside cc3DMouseLog.cpp: ${LINE}" )
				set( FAILED TRUE )
			endif()
		endforeach()
	endif()

	# Rule 2: no error-level log line (no file is skipped; it reads the raw content)
	string( FIND "${FILE_CONTENT}" "ccLog::Error" ERROR_FOUND )
	if( NOT ERROR_FOUND EQUAL -1 )
		message( SEND_ERROR "${FILE_NAME} has ccLog::Error: 3D mouse code logs through cc3DMouseLog (print and warning only)" )
		set( FAILED TRUE )
	endif()
endforeach()

if( FAILED )
	message( FATAL_ERROR "Check3DMouseSources failed" )
endif()
message( STATUS "Check3DMouseSources passed" )
