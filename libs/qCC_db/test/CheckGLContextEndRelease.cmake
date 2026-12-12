# Fails when the statics of qCC_db that hold GL objects have more than one release (#262, for #179):
# ccGLProcessObjects::Release (libs/qCC_db/src/ccGLProcessObjects.cpp) is the one function that releases them, with the
# three functions of upstream. The quit of the application (ccApplicationBase.cpp) and the GL test harness
# (GLTestHarness.cpp) call it, and name no part of it. So the harness releases the statics as the application does.
# (The GPU stores of the fork need no call: the end of their share group releases them, ccGLCacheList.)
# Run: cmake -DROOT=<source root> -P CheckGLContextEndRelease.cmake
# ROOT is a full path. The files: the product C++ files of libs, qCC, ccViewer and plugins (SourceFiles.cmake), and
# GLTestHarness.cpp.
# What the check reads:
# - a line with the name of a release of the statics, with its class, before a bracket: the three functions
#   ("ccMaterial::ReleaseTextures(", "ccGenericMesh::ReleaseOpenGLRessources(", "ccPointCloud::ReleaseOpenGLRessources(")
#   and the two that they call ("ccPointCloud::ReleaseShaders(", "ccGLSL::ReleaseOpenGLRessources("), also with spaces
#   or tabs before the bracket, in code or in a comment. The lines that can have one: the lines of the owner, and
#   the lines of the list below (the first line of each definition, and the calls inside the three functions), each
#   in its one file, one time;
# - in the owner: each of the three names one time, in code (the text after "//" is not read);
# - in each of the two callers: one call or more of ccGLProcessObjects::Release, or its address
#   ("&ccGLProcessObjects::Release"), in code (the text after "//" is not read).
# What the check does not read: the other test files (a test can call one part, as its subject); a release that is
# called with no class name (inside its class), through a macro or through a pointer that is made elsewhere; a line
# break between the name and the bracket; a call in a block comment ("/* */") counts as a call; where in a caller
# the call is, and which signal runs it.

if( NOT ROOT )
    message( FATAL_ERROR "CheckGLContextEndRelease: ROOT is necessary" )
endif()

set( owner "libs/qCC_db/src/ccGLProcessObjects.cpp" )
set( callers "libs/CCAppCommon/src/ccApplicationBase.cpp" "libs/qCC_db/test/GLTestHarness.cpp" )
set( parts "ccMaterial::ReleaseTextures" "ccGenericMesh::ReleaseOpenGLRessources" "ccPointCloud::ReleaseOpenGLRessources" )
set( part "(ccMaterial::ReleaseTextures|ccGenericMesh::ReleaseOpenGLRessources|ccPointCloud::ReleaseOpenGLRessources|ccPointCloud::ReleaseShaders|ccGLSL::ReleaseOpenGLRessources)[ \t]*\\(" )
set( oneRelease "ccGLProcessObjects::Release([ \t]*\\(|[ \t]*[,)])" )

# the first line of each definition, and the calls inside the three functions: <file>|<line>. In a line, '_' is in
# the place of ';' (the check replaces the characters that a CMake list reads as its own, see below)
set( allowed
    "libs/qCC_db/src/ccMaterial.cpp|void ccMaterial::ReleaseTextures()"
    "libs/qCC_db/src/ccGenericMesh.cpp|void ccGenericMesh::ReleaseOpenGLRessources()"
    "libs/qCC_db/src/ccGenericMesh.cpp|ccGLSL::ReleaseOpenGLRessources()_"
    "libs/qCC_db/src/ccPointCloud.cpp|void ccPointCloud::ReleaseOpenGLRessources()"
    "libs/qCC_db/src/ccPointCloud.cpp|void ccPointCloud::ReleaseShaders()"
    "libs/qCC_db/src/ccPointCloud.cpp|ccPointCloud::ReleaseShaders()_"
    "libs/qCC_db/src/ccPointCloud.cpp|ccGLSL::ReleaseOpenGLRessources()_"
    "libs/qCC_db/src/ccGLSLHelper.cpp|void ccGLSL::ReleaseOpenGLRessources()"
)

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" product files )
if( NOT files )
    message( FATAL_ERROR "CheckGLContextEndRelease: no product source file under ${ROOT}" )
endif()
list( APPEND files "libs/qCC_db/test/GLTestHarness.cpp" )

# The lines of a file as a list: the characters that a CMake list reads as its own are replaced first (';' ends an
# entry, and a '[' with no ']' joins the entries that follow it), so one line is one entry
function( read_lines file out )
    file( READ "${ROOT}/${file}" text )
    string( REGEX REPLACE "[][;]" "_" text "${text}" )
    string( REPLACE "\\" "_" text "${text}" )
    string( REPLACE "\r" "" text "${text}" )
    string( REPLACE "\n" ";" lines "${text}" )
    set( ${out} "${lines}" PARENT_SCOPE )
endfunction()

# The number of lines of a file that have 'regex' in their code (the text after "//" is not read)
function( count_code_lines file regex out )
    set( count 0 )
    if( EXISTS "${ROOT}/${file}" )
        read_lines( "${file}" lines )
        foreach( line IN LISTS lines )
            string( REGEX REPLACE "//.*$" "" code "${line}" )
            if( code MATCHES "${regex}" )
                math( EXPR count "${count} + 1" )
            endif()
        endforeach()
    endif()
    set( ${out} ${count} PARENT_SCOPE )
endfunction()

set( found "" )
set( offenders "" )
foreach( file IN LISTS files )
    if( file STREQUAL owner OR NOT EXISTS "${ROOT}/${file}" )
        continue()
    endif()
    # a file with no name of a part is not read line by line
    file( STRINGS "${ROOT}/${file}" any REGEX "${part}" LIMIT_COUNT 1 )
    if( NOT any )
        continue()
    endif()
    read_lines( "${file}" lines )
    foreach( hit IN LISTS lines )
        if( NOT hit MATCHES "${part}" )
            continue()
        endif()
        string( STRIP "${hit}" line )
        if( "${file}|${line}" IN_LIST allowed )
            list( APPEND found "${file}|${line}" )
        else()
            list( APPEND offenders "${file}" )
        endif()
    endforeach()
endforeach()

if( offenders )
    list( REMOVE_DUPLICATES offenders )
    message( FATAL_ERROR "CheckGLContextEndRelease: ccGLProcessObjects::Release is the one release of the statics of qCC_db, but these files name a release of the statics on their own: ${offenders}" )
endif()
foreach( entry IN LISTS allowed )
    set( count 0 )
    foreach( one IN LISTS found )
        if( one STREQUAL entry )
            math( EXPR count "${count} + 1" )
        endif()
    endforeach()
    if( NOT count EQUAL 1 )
        message( FATAL_ERROR "CheckGLContextEndRelease: an allowed line is not there one time (${count} times), so the code is not the one this check was written for: ${entry}" )
    endif()
endforeach()

if( NOT EXISTS "${ROOT}/${owner}" )
    message( FATAL_ERROR "CheckGLContextEndRelease: no owner ${owner}, so the code is not the one this check was written for" )
endif()
foreach( name IN LISTS parts )
    count_code_lines( "${owner}" "${name}[ \t]*\\(" count )
    if( NOT count EQUAL 1 )
        message( FATAL_ERROR "CheckGLContextEndRelease: the owner ${owner} calls ${name} ${count} times, not one time" )
    endif()
endforeach()

foreach( caller IN LISTS callers )
    count_code_lines( "${caller}" "${oneRelease}" count )
    if( count EQUAL 0 )
        message( FATAL_ERROR "CheckGLContextEndRelease: ${caller} releases the statics of qCC_db, but it has no call of ccGLProcessObjects::Release" )
    endif()
endforeach()

list( LENGTH files scanned )
message( STATUS "CheckGLContextEndRelease: the application quit and the GL test harness call the one release, and no file names a part of it (${scanned} files read)" )
