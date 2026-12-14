# InstallPluginRuntimeDlls should be called once for each application, after its plugins are installed,
# for a plugin whose third-party DLLs are in folders that the plugin's own options name.
# At install time, it copies next to the executable the DLLs that the installed plugin loads and that
# are in DIRECTORIES: the DLLs that the plugin imports, and the DLLs that these import.
# The DLL list is read from the files, so it follows the third-party library when its version changes.
# It does not need CC_RUNTIME_DLL_DIRS. The filter, the report and the exclusions (Windows DLLs, Qt DLLs)
# are those of InstallRuntimeDlls (cmake/Install.cmake).
#
# If the platform is not Windows, PLUGIN is not a plugin of this build, or DIRECTORIES is empty,
# this function does nothing.
#
# Arguments:
#	DEST_FOLDER The install folder of the executable; its plugins are in DEST_FOLDER/plugins.
#	PLUGIN The plugin target.
#	DIRECTORIES The folders that hold the third-party DLLs of the plugin.
function( InstallPluginRuntimeDlls )
	cmake_parse_arguments(
			INSTALL_PLUGIN_DLLS
			""
			"DEST_FOLDER;PLUGIN"
			"DIRECTORIES"
			${ARGN}
	)

	if( NOT INSTALL_PLUGIN_DLLS_DEST_FOLDER )
		message( FATAL_ERROR "InstallPluginRuntimeDlls: DEST_FOLDER not specified" )
	endif()
	if( NOT INSTALL_PLUGIN_DLLS_PLUGIN )
		message( FATAL_ERROR "InstallPluginRuntimeDlls: PLUGIN not specified" )
	endif()

	if( NOT WIN32 OR NOT INSTALL_PLUGIN_DLLS_DIRECTORIES )
		return()
	endif()
	if( NOT "${INSTALL_PLUGIN_DLLS_PLUGIN}" IN_LIST CC_PLUGIN_TARGET_LIST )
		return()
	endif()

	# file(GET_RUNTIME_DEPENDENCIES) needs 3.16, CMAKE_CURRENT_FUNCTION_LIST_DIR 3.17, file(COPY_FILE) 3.21
	if( CMAKE_VERSION VERSION_LESS "3.21" )
		message( WARNING "InstallPluginRuntimeDlls: needs CMake 3.21 or newer, the runtime DLLs of ${INSTALL_PLUGIN_DLLS_PLUGIN} are not copied" )
		return()
	endif()

	# The install folder of a multi-configuration generator depends on the configuration
	# (see _InstallSharedTarget); only the single-configuration layout is supported.
	if( CMAKE_CONFIGURATION_TYPES )
		message( WARNING "InstallPluginRuntimeDlls: multi-configuration generators are not supported, the runtime DLLs of ${INSTALL_PLUGIN_DLLS_PLUGIN} are not copied" )
		return()
	endif()

	message( STATUS "Install runtime DLLs of ${INSTALL_PLUGIN_DLLS_PLUGIN} in ${INSTALL_PLUGIN_DLLS_DEST_FOLDER} from: ${INSTALL_PLUGIN_DLLS_DIRECTORIES}" )

	set( directories "" )
	foreach( directory ${INSTALL_PLUGIN_DLLS_DIRECTORIES} )
		string( APPEND directories " \"${directory}\"" )
	endforeach()

	# The file name of the installed plugin. No generator expression: the project leaves CMP0087 unset,
	# so install(CODE) does not expand them.
	set( postfix "" )
	if( CMAKE_BUILD_TYPE )
		string( TOUPPER "${CMAKE_BUILD_TYPE}" configuration )
		get_target_property( postfix ${INSTALL_PLUGIN_DLLS_PLUGIN} ${configuration}_POSTFIX )
		if( NOT postfix )
			set( postfix "" )
		endif()
	endif()
	set( plugin_file "${CMAKE_SHARED_LIBRARY_PREFIX}${INSTALL_PLUGIN_DLLS_PLUGIN}${postfix}${CMAKE_SHARED_LIBRARY_SUFFIX}" )

	# CMP0207: see InstallRuntimeDlls.
	install( CODE "
		if( POLICY CMP0207 )
			cmake_policy( SET CMP0207 NEW )
		endif()
		include( \"${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Install.cmake\" )
		include( \"${CMAKE_CURRENT_FUNCTION_LIST_FILE}\" )
		_InstallPluginRuntimeDllsNow(
			DEST_FOLDER \"\${CMAKE_INSTALL_PREFIX}/${INSTALL_PLUGIN_DLLS_DEST_FOLDER}\"
			PLUGIN_FILE \"${plugin_file}\"
			DIRECTORIES ${directories}
		)
	" )
endfunction()

# InstallQStepRuntimeDlls should be called once for each application, after its plugins are installed.
# The qSTEP plugin copies the OpenCascade toolkits that it links (its own list). This step adds the
# DLLs that those toolkits load: more toolkits, and the third-party DLLs of OpenCascade (freetype, TBB, ...).
# They are searched in the DLL folders of the plugin's options.
#
# Arguments:
#	DEST_FOLDER The install folder of the executable.
function( InstallQStepRuntimeDlls )
	InstallPluginRuntimeDlls(
		PLUGIN QSTEP_IO_PLUGIN
		DIRECTORIES ${OPENCASCADE_DLL_DIR} ${OPENCASCADE_TBB_DLL_DIR}
		${ARGN}
	)
endfunction()

# _InstallPluginRuntimeDllsNow runs at install time only (see InstallPluginRuntimeDlls).
#
# Arguments:
#	DEST_FOLDER The absolute install folder of the executable.
#	PLUGIN_FILE The file name of the plugin in DEST_FOLDER/plugins.
#	DIRECTORIES The folders that hold the third-party DLLs of the plugin.
function( _InstallPluginRuntimeDllsNow )
	cmake_parse_arguments(
			PLUGIN_DLLS
			""
			"DEST_FOLDER;PLUGIN_FILE"
			"DIRECTORIES"
			${ARGN}
	)

	set( dest "${PLUGIN_DLLS_DEST_FOLDER}" )
	set( file "${dest}/plugins/${PLUGIN_DLLS_PLUGIN_FILE}" )
	# This application does not install the plugin (its type is not one of the application's types)
	if( NOT EXISTS "${file}" )
		return()
	endif()

	# Windows looks for each DLL in the folder of the file that imports it, then in DIRECTORIES,
	# then next to the executable (the application's own libraries)
	_RuntimeDllSystemRegex( system_regex )
	unset( conflicts_FILENAMES )
	file( GET_RUNTIME_DEPENDENCIES
		RESOLVED_DEPENDENCIES_VAR file_resolved
		UNRESOLVED_DEPENDENCIES_VAR file_unresolved
		CONFLICTING_DEPENDENCIES_PREFIX conflicts
		MODULES "${file}"
		DIRECTORIES ${PLUGIN_DLLS_DIRECTORIES} "${dest}"
		PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-" "^Qt6"
		POST_EXCLUDE_REGEXES "${system_regex}"
	)

	set( resolved "" )
	set( missing "" )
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

	_RuntimeDllPlan(
		DEST_FOLDER "${dest}"
		DIRECTORIES ${PLUGIN_DLLS_DIRECTORIES}
		RESOLVED ${resolved}
		MISSING ${missing}
		COPY_VAR copy
		REPORT_VAR report
	)

	foreach( line ${report} )
		message( STATUS "${PLUGIN_DLLS_PLUGIN_FILE}: ${line}" )
	endforeach()

	# _RuntimeDllPlan lists only absent or changed DLLs, so each copy is a real one
	foreach( entry ${copy} )
		string( REGEX MATCH "^([^|]+)\\|(.+)$" pair "${entry}" )
		file( COPY_FILE "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}" )
	endforeach()
endfunction()
