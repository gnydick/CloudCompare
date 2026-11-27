# InstallSharedLibrary should be called once for each shared library in the libs directory.
# This function installs the shared library in the correct places for each platform.
#
# If INSTALL_DESTINATIONS is not empty, it will install to each of the destinations in the list.
# If INSTALL_DESTINATIONS is empty, this function does nothing.
#
# Arguments:
#	TARGET The name of the library target
function(InstallSharedLibrary)
	if(NOT INSTALL_DESTINATIONS)
		return()
	endif()

	cmake_parse_arguments(
			INSTALL_SHARED_LIB
			""
			"TARGET"
			""
			${ARGN}
	)

	# For readability
	set(shared_lib_target "${INSTALL_SHARED_LIB_TARGET}")
	message(STATUS "Install shared library: ${shared_lib_target}")

	foreach (destination ${INSTALL_DESTINATIONS})
		if(UNIX_INSTALL_SHARED_CC_LIB_DESTINATION)
			set(destination ${UNIX_INSTALL_SHARED_CC_LIB_DESTINATION})
		endif()

		_InstallSharedTarget(
				TARGET ${shared_lib_target}
				DEST_PATH ${destination}
		)
	endforeach ()
endfunction()

# InstallFiles should be called to install files that are not targets.
# This function installs the files in the correct places for each platform.
#
# If INSTALL_DESTINATIONS is not empty, it will install to each of the destinations in the list.
# If INSTALL_DESTINATIONS is empty, this function does nothing.
#
# Arguments:
#	FILES The name of the files to install
function( InstallFiles )
	if( NOT INSTALL_DESTINATIONS )
		return()
	endif()

	cmake_parse_arguments(
			INSTALL_FILES
			""
			""
			"FILES"
			${ARGN}
	)

	# For readability
	set( files "${INSTALL_FILES_FILES}" )

	if( NOT files )
		message( WARNING "InstallFiles: no files specified" )
		return()
	endif()

	message( STATUS "Install files: ${files} to ${INSTALL_DESTINATIONS}")

	foreach( destination ${INSTALL_DESTINATIONS} )
		_InstallFiles(
			FILES ${files}
			DEST_PATH ${destination}
		)
	endforeach()
endfunction()

# InstallPlugins should be called once for each application.
# This function installs the plugin types that are requested in TYPES to the path specified by DEST_FOLDER.
# If it is a gl plugin or a standard with shaders, install the shaders to SHADER_DEST_FOLDER.
#
# Arguments:
#	DEST_FOLDER The name of the directory to install the plugins in.
#	DEST_PATH Path to DEST_FOLDER - note that on Windows we will modify this depending on CONFIGURATIONS
#	SHADER_DEST_FOLDER The name of the directory to install the shaders for the plugins.
#	SHADER_DEST_PATH Path to SHADER_DEST_FOLDER - note that on Windows we will modify this depending on CONFIGURATIONS
#	TYPES Semicolon-separated list of plugin types to install (valid: gl, io, standard). If not specified, install all.
function( InstallPlugins )
	cmake_parse_arguments(
			INSTALL_PLUGINS
			""
			"DEST_FOLDER;DEST_PATH;SHADER_DEST_FOLDER;SHADER_DEST_PATH"
			"TYPES"
			${ARGN}
	)

	# Check the types we need to install
	set( VALID_TYPES "gl" "io" "standard" )

	# If TYPES was not specified, use all of them
	if( NOT INSTALL_PLUGINS_TYPES )
		set( INSTALL_PLUGINS_TYPES "${VALID_TYPES}" )
	else()
		foreach( type ${INSTALL_PLUGINS_TYPES} )
			if( NOT "${type}" IN_LIST VALID_TYPES )
				# In cmake 3.12:
				# list( JOIN VALID_TYPES ", " VALID_TYPES_STR )
				string( REPLACE ";" ", " VALID_TYPES_STR "${VALID_TYPES}" )

				message( FATAL_ERROR "InstallPlugins: Did not find proper TYPES. Valid values are: ${VALID_TYPES_STR}" )
			endif()
		endforeach()
	endif()

	message( STATUS "Install plugins" )
	message( STATUS " Types: ${INSTALL_PLUGINS_TYPES}" )

	# Check our destination path is valid
	if( NOT INSTALL_PLUGINS_DEST_PATH )
		message( FATAL_ERROR "InstallPlugins: DEST_PATH not specified" )
	endif()

	message( STATUS " Destination: ${INSTALL_PLUGINS_DEST_PATH}/${INSTALL_PLUGINS_DEST_FOLDER}" )

	# If we have gl or standard plugins, check that our shader destination folder is valid
	if( NOT "io" IN_LIST INSTALL_PLUGINS_TYPE )
		if( NOT INSTALL_PLUGINS_SHADER_DEST_PATH )
			message( FATAL_ERROR "InstallPlugins: SHADER_DEST_PATH not specified" )
		endif()

		message( STATUS " Shader Destination: ${INSTALL_PLUGINS_SHADER_DEST_PATH}/${INSTALL_PLUGINS_SHADER_DEST_FOLDER}" )
	endif()

	# Make CloudCompare/ccViewer depend on the plugins
	# so that when building CloudCompare/ccViewer the plugins also get built
	# instead of waiting for the `install` target to be ran for the plugins to get built
	if (CC_PLUGIN_TARGET_LIST)
		add_dependencies(${PROJECT_NAME} ${CC_PLUGIN_TARGET_LIST})
	endif()

	# Install the requested plugins in the DEST_FOLDER
	foreach( plugin_target ${CC_PLUGIN_TARGET_LIST} )
		get_target_property( plugin_type ${plugin_target} PLUGIN_TYPE )

		if( "${plugin_type}" IN_LIST INSTALL_PLUGINS_TYPES )
			message( STATUS " Install ${plugin_target} (${plugin_type})" )

			_InstallSharedTarget(
				TARGET ${plugin_target}
				DEST_PATH ${INSTALL_PLUGINS_DEST_PATH}
				DEST_FOLDER ${INSTALL_PLUGINS_DEST_FOLDER}
			)

			if( "${plugin_type}" STREQUAL "gl" OR "${plugin_type}" STREQUAL "standard")
				get_target_property( SHADER_FOLDER_NAME ${plugin_target} SHADER_FOLDER_NAME )
				get_target_property( SHADER_FOLDER_PATH ${plugin_target} SHADER_FOLDER_PATH )

				if( EXISTS "${SHADER_FOLDER_PATH}" )
					message( STATUS "  + shader: ${SHADER_FOLDER_NAME} (${SHADER_FOLDER_PATH})" )

					get_target_property( shader_files ${plugin_target} SOURCES )
					list( FILTER shader_files INCLUDE REGEX ".*\.vert|frag" )

					_InstallFiles(
						FILES ${shader_files}
						DEST_PATH ${INSTALL_PLUGINS_SHADER_DEST_PATH}
						DEST_FOLDER ${INSTALL_PLUGINS_SHADER_DEST_FOLDER}/${SHADER_FOLDER_NAME}
					)
				endif()
			endif()
		endif()
	endforeach()
endfunction()

# InstallRuntimeDlls should be called once for each application, after its plugins are installed.
# At install time, it copies next to the executable the third-party DLLs that the executable
# and the DLLs in its plugins folder load, found in the folders of CC_RUNTIME_DLL_DIRS.
# Windows DLLs and Qt DLLs (copied by DeployQt) are not copied. A DLL whose content differs
# from the copy next to the executable replaces it.
# The plugins folder is scanned for plugin DLLs, never searched for their dependencies: Qt loads
# a plugin with LoadLibrary(full path), and Windows then looks next to the executable, not in the
# plugin's folder. A dependency found only in the plugins folder is reported missing.
# Not found: DLLs loaded at run time with LoadLibrary, or delay-loaded, are not import-table entries.
#
# If CC_RUNTIME_DLL_DIRS is empty, or the platform is not Windows, this function does nothing.
#
# Arguments:
#	DEST_FOLDER The install folder of the executable ${PROJECT_NAME}; its plugins are in DEST_FOLDER/plugins.
function( InstallRuntimeDlls )
	if( NOT WIN32 OR NOT CC_RUNTIME_DLL_DIRS )
		return()
	endif()

	cmake_parse_arguments(
			INSTALL_RUNTIME_DLLS
			""
			"DEST_FOLDER"
			""
			${ARGN}
	)

	if( NOT INSTALL_RUNTIME_DLLS_DEST_FOLDER )
		message( FATAL_ERROR "InstallRuntimeDlls: DEST_FOLDER not specified" )
	endif()

	# file(GET_RUNTIME_DEPENDENCIES) needs 3.16, CMAKE_CURRENT_FUNCTION_LIST_FILE 3.17, file(COPY_FILE) 3.21
	if( CMAKE_VERSION VERSION_LESS "3.21" )
		message( FATAL_ERROR "InstallRuntimeDlls: CC_RUNTIME_DLL_DIRS needs CMake 3.21 or newer" )
	endif()

	# The install folder of a multi-configuration generator depends on the configuration
	# (see _InstallSharedTarget); only the single-configuration layout is supported.
	if( CMAKE_CONFIGURATION_TYPES )
		message( WARNING "InstallRuntimeDlls: multi-configuration generators are not supported, runtime DLLs are not copied" )
		return()
	endif()

	message( STATUS "Install runtime DLLs from: ${CC_RUNTIME_DLL_DIRS}" )

	set( directories "" )
	foreach( directory ${CC_RUNTIME_DLL_DIRS} )
		string( APPEND directories " \"${directory}\"" )
	endforeach()

	# No generator expression: the project leaves CMP0087 unset, so install(CODE) does not expand them
	get_target_property( executable_name ${PROJECT_NAME} NAME )

	# CMP0207: file(GET_RUNTIME_DEPENDENCIES) normalizes the paths before the exclude regexes
	# (the system regex accepts both separators either way). Set before the include, because
	# a function keeps the policies of the place where it is defined.
	install( CODE "
		if( POLICY CMP0207 )
			cmake_policy( SET CMP0207 NEW )
		endif()
		include( \"${CMAKE_CURRENT_FUNCTION_LIST_FILE}\" )
		_InstallRuntimeDllsNow(
			DEST_FOLDER \"\${CMAKE_INSTALL_PREFIX}/${INSTALL_RUNTIME_DLLS_DEST_FOLDER}\"
			EXECUTABLE \"${executable_name}${CMAKE_EXECUTABLE_SUFFIX}\"
			DIRECTORIES ${directories}
		)
	" )
endfunction()

# _RuntimeDllSystemRegex returns the regex of the paths of the Windows DLLs, which are never copied:
# the paths under %SystemRoot% (else %windir%), in any case and with either separator.
# If neither is set, it warns and falls back to any path with a folder named Windows.
function( _RuntimeDllSystemRegex out_var )
	set( root "$ENV{SystemRoot}" )
	if( root STREQUAL "" )
		set( root "$ENV{windir}" )
	endif()
	if( root STREQUAL "" )
		message( WARNING "InstallRuntimeDlls: neither SystemRoot nor windir is set; any folder named Windows is treated as the system folder" )
		set( ${out_var} "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]" PARENT_SCOPE )
		return()
	endif()

	_RuntimeDllPathKey( root "${root}" )

	set( regex "^" )
	string( LENGTH "${root}" length )
	if( length GREATER 0 )
		math( EXPR last "${length} - 1" )
		foreach( index RANGE 0 ${last} )
			string( SUBSTRING "${root}" ${index} 1 char )
			if( char MATCHES "^[A-Za-z]$" )
				string( TOUPPER "${char}" upper )
				string( TOLOWER "${char}" lower )
				string( APPEND regex "[${upper}${lower}]" )
			elseif( char STREQUAL "/" )
				string( APPEND regex "[/\\\\]" )
			elseif( char MATCHES "^[.^$*+?(){}|]$" OR char STREQUAL "[" OR char STREQUAL "]" )
				string( APPEND regex "\\${char}" )
			else()
				string( APPEND regex "${char}" )
			endif()
		endforeach()
	endif()
	string( APPEND regex "[/\\\\]" )

	set( ${out_var} "${regex}" PARENT_SCOPE )
endfunction()

# _InstallRuntimeDllsNow runs at install time only (see InstallRuntimeDlls).
#
# Arguments:
#	DEST_FOLDER The absolute install folder of the executable.
#	EXECUTABLE The file name of the executable in DEST_FOLDER.
#	DIRECTORIES The folders that hold the third-party DLLs.
function( _InstallRuntimeDllsNow )
	cmake_parse_arguments(
			RUNTIME_DLLS
			""
			"DEST_FOLDER;EXECUTABLE"
			"DIRECTORIES"
			${ARGN}
	)

	set( dest "${RUNTIME_DLLS_DEST_FOLDER}" )
	_RuntimeDllSystemRegex( system_regex )
	file( GLOB plugin_dlls "${dest}/plugins/*.dll" )

	set( resolved "" )
	set( missing "" )
	# One call per file, so that each unresolved DLL names the file that needs it.
	# "Needed by" is that scanned file (the exe or a plugin DLL), also for a DLL that one of
	# its dependencies imports.
	foreach( file "${dest}/${RUNTIME_DLLS_EXECUTABLE}" ${plugin_dlls} )
		if( file IN_LIST plugin_dlls )
			set( kind MODULES )
		else()
			set( kind EXECUTABLES )
		endif()

		unset( conflicts_FILENAMES )
		file( GET_RUNTIME_DEPENDENCIES
			RESOLVED_DEPENDENCIES_VAR file_resolved
			UNRESOLVED_DEPENDENCIES_VAR file_unresolved
			CONFLICTING_DEPENDENCIES_PREFIX conflicts
			${kind} "${file}"
			DIRECTORIES ${RUNTIME_DLLS_DIRECTORIES} "${dest}"
			PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^Qt6"
			POST_EXCLUDE_REGEXES "${system_regex}"
		)

		foreach( path ${file_resolved} )
			list( APPEND resolved "${path}|${file}" )
		endforeach()
		foreach( name ${conflicts_FILENAMES} )
			foreach( path ${conflicts_${name}} )
				list( APPEND resolved "${path}|${file}" )
			endforeach()
		endforeach()
		foreach( name ${file_unresolved} )
			list( APPEND missing "${name}|${file}" )
		endforeach()
	endforeach()

	if( NOT resolved )
		message( WARNING "InstallRuntimeDlls: no runtime DLL resolved in ${dest}; check CC_RUNTIME_DLL_DIRS" )
	endif()

	_RuntimeDllPlan(
		DEST_FOLDER "${dest}"
		DIRECTORIES ${RUNTIME_DLLS_DIRECTORIES}
		RESOLVED ${resolved}
		MISSING ${missing}
		COPY_VAR copy
		REPORT_VAR report
	)

	foreach( line ${report} )
		message( STATUS "${line}" )
	endforeach()

	# _RuntimeDllPlan lists only absent or changed DLLs, so each copy is a real one
	foreach( entry ${copy} )
		string( REGEX MATCH "^([^|]+)\\|(.+)$" pair "${entry}" )
		file( COPY_FILE "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}" )
	endforeach()
endfunction()

# _RuntimeDllPlan is the filter and the report of _InstallRuntimeDllsNow.
# It only reads files, so cmake/tests/RuntimeDllCopyTest.cmake calls it on fixed lists.
#
# Arguments:
#	DEST_FOLDER The absolute install folder of the executable.
#	DIRECTORIES The folders that hold the third-party DLLs (CC_RUNTIME_DLL_DIRS), in search order.
#	RESOLVED One "<path of the resolved DLL>|<path of the file that needs it>" entry per resolved DLL,
#		in any order, with repeats.
#	MISSING One "<DLL name>|<path of the file that needs it>" entry per unresolved DLL.
#	COPY_VAR Receives one "<source>|<target>" entry per target file whose content differs from
#		its source, or that does not exist:
#		- a path outside the install: source = that path, target = DEST_FOLDER/<name>;
#		- a path inside DEST_FOLDER with a twin in DIRECTORIES: source = the first twin, target = that path;
#		- a path inside DEST_FOLDER/plugins with a twin: source = the first twin, target = DEST_FOLDER/<name>;
#		- nothing for a path under the system folder, or inside DEST_FOLDER without a twin.
#		A path inside DEST_FOLDER/plugins without a twin is not found by the Windows loader: it is
#		reported missing, like a MISSING entry.
#	REPORT_VAR Receives the report lines: one per missing entry, one per copied DLL whose source folder
#		is not in DIRECTORIES (it still is copied), then the copied count.
function( _RuntimeDllPlan )
	cmake_parse_arguments(
			PLAN
			""
			"DEST_FOLDER;COPY_VAR;REPORT_VAR"
			"DIRECTORIES;RESOLVED;MISSING"
			${ARGN}
	)

	_RuntimeDllSystemRegex( system_regex )

	_RuntimeDllPathKey( dest_key "${PLAN_DEST_FOLDER}" )
	set( directory_keys "" )
	foreach( directory ${PLAN_DIRECTORIES} )
		_RuntimeDllPathKey( directory_key "${directory}" )
		list( APPEND directory_keys "${directory_key}" )
	endforeach()

	set( copy "" )
	set( seen "" )
	set( outside "" )
	set( missing ${PLAN_MISSING} )
	foreach( entry ${PLAN_RESOLVED} )
		if( NOT entry MATCHES "^(.+)\\|([^|]+)$" )
			message( FATAL_ERROR "_RuntimeDllPlan: RESOLVED entry is not <path>|<file>: ${entry}" )
		endif()
		set( path "${CMAKE_MATCH_1}" )
		set( needed_by "${CMAKE_MATCH_2}" )
		if( path MATCHES "${system_regex}" )
			continue()
		endif()

		get_filename_component( name "${path}" NAME )
		get_filename_component( folder "${path}" DIRECTORY )
		_RuntimeDllPathKey( folder "${folder}" )

		if( folder STREQUAL dest_key OR folder STREQUAL "${dest_key}/plugins" )
			# Resolved inside the install: its twin is the first same-named file in DIRECTORIES.
			set( source "" )
			foreach( directory ${PLAN_DIRECTORIES} )
				if( EXISTS "${directory}/${name}" )
					set( source "${directory}/${name}" )
					break()
				endif()
			endforeach()
			if( folder STREQUAL dest_key )
				# Next to the exe: refreshed from its twin. No twin: it belongs to the install
				# (CC libraries, Qt, copy_files outputs) and is not touched.
				if( source STREQUAL "" )
					continue()
				endif()
				set( target "${path}" )
			else()
				# In plugins/: the loader does not look there, so the twin goes next to the exe.
				# No twin: not found.
				if( source STREQUAL "" )
					list( APPEND missing "${name}|${needed_by}" )
					continue()
				endif()
				set( target "${PLAN_DEST_FOLDER}/${name}" )
			endif()
		else()
			set( source "${path}" )
			set( target "${PLAN_DEST_FOLDER}/${name}" )
		endif()

		_RuntimeDllPathKey( key "${target}" )
		if( key IN_LIST seen )
			continue()
		endif()
		list( APPEND seen "${key}" )

		# Same content at the target: nothing to copy
		if( EXISTS "${target}" )
			file( SIZE "${source}" source_size )
			file( SIZE "${target}" target_size )
			if( source_size EQUAL target_size )
				file( SHA256 "${source}" source_hash )
				file( SHA256 "${target}" target_hash )
				if( source_hash STREQUAL target_hash )
					continue()
				endif()
			endif()
		endif()
		list( APPEND copy "${source}|${target}" )

		# Not from CC_RUNTIME_DLL_DIRS: the build machine's PATH (or another search folder) gave it
		get_filename_component( source_folder "${source}" DIRECTORY )
		_RuntimeDllPathKey( source_folder "${source_folder}" )
		if( NOT source_folder IN_LIST directory_keys )
			list( APPEND outside "runtime DLL from outside CC_RUNTIME_DLL_DIRS: ${name} (${source})" )
		endif()
	endforeach()

	set( report "" )
	if( missing )
		list( REMOVE_DUPLICATES missing )
	endif()
	foreach( entry ${missing} )
		if( NOT entry MATCHES "^([^|]+)\\|(.+)$" )
			message( FATAL_ERROR "_RuntimeDllPlan: MISSING entry is not <name>|<file>: ${entry}" )
		endif()
		set( name "${CMAKE_MATCH_1}" )
		get_filename_component( needed_by "${CMAKE_MATCH_2}" NAME )
		list( APPEND report "missing runtime DLL: ${name} (needed by ${needed_by})" )
	endforeach()
	list( APPEND report ${outside} )

	list( LENGTH copy copied )
	list( APPEND report "runtime DLLs copied: ${copied}" )

	set( ${PLAN_COPY_VAR} "${copy}" PARENT_SCOPE )
	set( ${PLAN_REPORT_VAR} "${report}" PARENT_SCOPE )
endfunction()

# _RuntimeDllPathKey returns the comparison key of a Windows path: '/' separators, no trailing
# separator, lower case. Text only, so that the result does not depend on the host
# (file(TO_CMAKE_PATH) splits on ':' outside Windows).
function( _RuntimeDllPathKey out_var path )
	string( REPLACE "\\" "/" key "${path}" )
	string( REGEX REPLACE "/+$" "" key "${key}" )
	string( TOLOWER "${key}" key )
	set( ${out_var} "${key}" PARENT_SCOPE )
endfunction()

# _InstallSharedTarget should only be called by one of the functions above.
# It was factored out to provide cmake < 3.13 a way to install shared libs.
#
# Arguments:
#	DEST_FOLDER The name of the directory to install the shared lib in.
#	DEST_PATH Path to DEST_FOLDER - note that on Windows we will modify this depending on CONFIGURATIONS
#	TARGET The name of the shared lib target
function( _InstallSharedTarget )
	cmake_parse_arguments(
			INSTALL_SHARED_TARGET
			""
			"DEST_FOLDER;DEST_PATH;TARGET"
			""
			${ARGN}
	)

	# For readability
	set( shared_target "${INSTALL_SHARED_TARGET_TARGET}" )
	set( full_path "${INSTALL_SHARED_TARGET_DEST_PATH}/${INSTALL_SHARED_TARGET_DEST_FOLDER}" )

	# Before CMake 3.13, install(TARGETS) would only accept targets created in the same directory scope
	# This makes it difficult to work with submodules.
	# This can be cleaned up when we move to a minimum CMake of 3.13 or higher
	# https://gitlab.kitware.com/cmake/cmake/-/merge_requests/2152
	if ( ${CMAKE_VERSION} VERSION_LESS "3.13.0" )
		# Basic hack: construct the name of the dynamic library ("target_shared_lib") and install using
		# install(FILES) instead of install(TARGETS)

		if ( APPLE OR UNIX )
			set( lib_prefix "lib" )
		endif()

		if ( CMAKE_BUILD_TYPE STREQUAL "Debug" )
			get_target_property( lib_postfix ${shared_target} DEBUG_POSTFIX)
		endif()

		get_target_property( target_bin_dir ${shared_target} BINARY_DIR )

		set( target_shared_lib "${target_bin_dir}/${lib_prefix}${shared_target}${lib_postfix}${CMAKE_SHARED_LIBRARY_SUFFIX}" )

		copy_files( "${target_shared_lib}" "${full_path}" 1 )

	else()
		if( WIN32 )
			if( NOT CMAKE_CONFIGURATION_TYPES )
				install(
					TARGETS ${shared_target}
					RUNTIME DESTINATION ${full_path}
				)
			else()
				install(
					TARGETS ${shared_target}
					CONFIGURATIONS Debug
					RUNTIME DESTINATION ${INSTALL_SHARED_TARGET_DEST_PATH}_debug/${INSTALL_SHARED_TARGET_DEST_FOLDER}
				)

				install(
					TARGETS ${shared_target}
					CONFIGURATIONS Release
					RUNTIME DESTINATION ${full_path}
				)

				install(
					TARGETS ${shared_target}
					CONFIGURATIONS RelWithDebInfo
					RUNTIME DESTINATION ${INSTALL_SHARED_TARGET_DEST_PATH}_withDebInfo/${INSTALL_SHARED_TARGET_DEST_FOLDER}
				)
			endif()
		else()
			install( TARGETS ${shared_target}
				LIBRARY DESTINATION ${full_path}
				COMPONENT Runtime
			)
		endif()
	endif()
endfunction()

# _InstallFiles should only be called by one of the functions above.
#
# Arguments:
#	DEST_FOLDER The name of the directory to install the files in.
#	DEST_PATH Path to DEST_FOLDER - note that on Windows we will modify this depending on CONFIGURATIONS
#	FILES The name of the files to install
function( _InstallFiles )
	cmake_parse_arguments(
			INSTALL_FILES
			""
			"DEST_FOLDER;DEST_PATH"
			"FILES"
			${ARGN}
	)

	# For readability
	set( files "${INSTALL_FILES_FILES}" )
	set( full_path "${INSTALL_FILES_DEST_PATH}/${INSTALL_FILES_DEST_FOLDER}" )
	cmake_path(SET full_path NORMALIZE "${INSTALL_FILES_DEST_PATH}/${INSTALL_FILES_DEST_FOLDER}" )

	if( WIN32 )
		if( NOT CMAKE_CONFIGURATION_TYPES )
			install(
				FILES ${files}
				DESTINATION "${full_path}"
			)
		else()
			install(
				FILES ${files}
				CONFIGURATIONS Debug
				DESTINATION "${INSTALL_FILES_DEST_PATH}_debug/${INSTALL_FILES_DEST_FOLDER}"
			)

			install(
				FILES ${files}
				CONFIGURATIONS Release
				RUNTIME DESTINATION ${full_path}
			)

			install(
				FILES ${files}
				CONFIGURATIONS RelWithDebInfo
				RUNTIME DESTINATION "${INSTALL_FILES_DEST_PATH}_withDebInfo/${INSTALL_FILES_DEST_FOLDER}"
			)
		endif()
	else()
		install(
			FILES ${files}
			DESTINATION "${full_path}"
		)
	endif()
endfunction()
