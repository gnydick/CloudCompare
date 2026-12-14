project( QCC_DB_LIB )

add_library( ${PROJECT_NAME} SHARED )

add_subdirectory( include )
add_subdirectory( src )

add_subdirectory( extern/CCCoreLib EXCLUDE_FROM_ALL )

target_link_libraries( ${PROJECT_NAME}
	PUBLIC
    	CCCoreLib
		Qt6::Widgets
		Qt6::OpenGL
		CC_FBO_LIB
)

# Boost.MultiIndex (header only): the holder list of the GPU memory residency (src/ccGLMemoryResidency.cpp).
# PRIVATE: no header of qCC_db includes Boost, so a user of the library does not need it.
# 1.70: the first Boost that installs its CMake package (BoostConfig.cmake); the code needs 1.59 (ranked index)
find_package( Boost 1.70 REQUIRED CONFIG )

target_link_libraries( ${PROJECT_NAME}
	PRIVATE
		Boost::headers
)

target_compile_definitions( ${PROJECT_NAME} PRIVATE QCC_DB_LIBRARY_BUILD QT_NO_KEYWORDS )

set_target_properties( ${PROJECT_NAME} PROPERTIES
	CXX_VISIBILITY_PRESET hidden
)

if ( BUILD_TESTING )
	add_subdirectory( test )
endif()

InstallSharedLibrary( TARGET CCCoreLib )
InstallSharedLibrary( TARGET ${PROJECT_NAME} )

include( cmake/InstallCGALDependencies.cmake )
