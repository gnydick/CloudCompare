# ------------------------------------------------------------------------------
# Quick & dirty Cork+GMP/MPIR+CMake support for CloudCompare
# ------------------------------------------------------------------------------

# Cork library (CC fork) https://github.com/cloudcompare/cork
set( CORK_INCLUDE_DIR "" CACHE PATH "Cork include directory" )
set( CORK_RELEASE_LIBRARY_FILE "" CACHE FILEPATH "Cork library file (release mode)" )
if (WIN32)
	set( CORK_DEBUG_LIBRARY_FILE "" CACHE FILEPATH "Cork library file (debug mode)" )
endif()

if ( NOT CORK_INCLUDE_DIR )
	message( SEND_ERROR "No Cork include dir specified (CORK_INCLUDE_DIR)" )
else()
	target_include_directories( ${PROJECT_NAME}
		PRIVATE
		    ${CORK_INCLUDE_DIR}
	)
endif()

# Multiprecision library: GMP (gmp + gmpxx, e.g. a vcpkg Cork port built with GMP)
# or MPIR (one library). Cork must have been built against the same one.
set( GMP_INCLUDE_DIR "" CACHE PATH "GMP include directory" )
set( GMP_RELEASE_LIBRARY_FILE "" CACHE FILEPATH "GMP library file (release mode)" )
set( GMPXX_RELEASE_LIBRARY_FILE "" CACHE FILEPATH "GMP C++ library file (release mode)" )
if (WIN32)
	set( GMP_DEBUG_LIBRARY_FILE "" CACHE FILEPATH "GMP library file (debug mode)" )
	set( GMPXX_DEBUG_LIBRARY_FILE "" CACHE FILEPATH "GMP C++ library file (debug mode)" )
endif()

set( MPIR_INCLUDE_DIR "" CACHE PATH "MPIR include directory" )
set( MPIR_RELEASE_LIBRARY_FILE "" CACHE FILEPATH "MPIR library file (release mode)" )
if (WIN32)
	set( MPIR_DEBUG_LIBRARY_FILE "" CACHE FILEPATH "MPIR library file (debug mode)" )
endif()

# The only place that picks the library: GMP when its variables are set, else MPIR.
# target_link_cork reads only the CORK_MP_* values set here.
unset( CORK_MP_RELEASE_LIBRARIES )
unset( CORK_MP_DEBUG_LIBRARIES )
if ( GMP_INCLUDE_DIR OR GMP_RELEASE_LIBRARY_FILE OR GMPXX_RELEASE_LIBRARY_FILE )
	set( CORK_MP_NAME "GMP" )
	set( CORK_MP_INCLUDE_DIR ${GMP_INCLUDE_DIR} )
	set( CORK_MP_INCLUDE_VAR "GMP_INCLUDE_DIR" )
	set( CORK_MP_RELEASE_VARS "GMP_RELEASE_LIBRARY_FILE / GMPXX_RELEASE_LIBRARY_FILE" )
	if ( GMP_RELEASE_LIBRARY_FILE AND GMPXX_RELEASE_LIBRARY_FILE )
		# gmpxx depends on gmp: gmpxx first
		set( CORK_MP_RELEASE_LIBRARIES ${GMPXX_RELEASE_LIBRARY_FILE} ${GMP_RELEASE_LIBRARY_FILE} )
	endif()
	if ( GMP_DEBUG_LIBRARY_FILE AND GMPXX_DEBUG_LIBRARY_FILE )
		set( CORK_MP_DEBUG_LIBRARIES ${GMPXX_DEBUG_LIBRARY_FILE} ${GMP_DEBUG_LIBRARY_FILE} )
	endif()
else()
	set( CORK_MP_NAME "MPIR" )
	set( CORK_MP_INCLUDE_DIR ${MPIR_INCLUDE_DIR} )
	set( CORK_MP_INCLUDE_VAR "MPIR_INCLUDE_DIR" )
	set( CORK_MP_RELEASE_VARS "MPIR_RELEASE_LIBRARY_FILE" )
	if ( MPIR_RELEASE_LIBRARY_FILE )
		set( CORK_MP_RELEASE_LIBRARIES ${MPIR_RELEASE_LIBRARY_FILE} )
	endif()
	if ( MPIR_DEBUG_LIBRARY_FILE )
		set( CORK_MP_DEBUG_LIBRARIES ${MPIR_DEBUG_LIBRARY_FILE} )
	endif()
endif()

if ( NOT CORK_MP_INCLUDE_DIR )
	message( SEND_ERROR "No ${CORK_MP_NAME} include dir specified (${CORK_MP_INCLUDE_VAR})" )
else()
	target_include_directories( ${PROJECT_NAME}
		PRIVATE
		    ${CORK_MP_INCLUDE_DIR}
	)
endif()

# Link project with Cork + GMP/MPIR library
function( target_link_cork ) # 1 argument: ARGV0 = project name
	if( CORK_RELEASE_LIBRARY_FILE AND CORK_MP_RELEASE_LIBRARIES )
		#Release mode only by default
		target_link_libraries( ${ARGV0} optimized ${CORK_RELEASE_LIBRARY_FILE} ${CORK_MP_RELEASE_LIBRARIES} )

		#optional: debug mode
		if ( CORK_DEBUG_LIBRARY_FILE AND CORK_MP_DEBUG_LIBRARIES )
			target_link_libraries( ${ARGV0} debug ${CORK_DEBUG_LIBRARY_FILE} ${CORK_MP_DEBUG_LIBRARIES} )
		endif()
	else()
		message( SEND_ERROR "No Cork or ${CORK_MP_NAME} release library files specified (CORK_RELEASE_LIBRARY_FILE / ${CORK_MP_RELEASE_VARS})" )
	endif()
endfunction()
