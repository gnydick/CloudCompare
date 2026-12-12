# Fails when a product source file sets the GL state of a material of a mesh on its own (#154, #158):
# ccMeshMaterialState (libs/qCC_db/src/ccMeshMaterialState.cpp) is the one place that sets the material and the texture
# of a shader draw of a mesh. The cached draw and the per-frame shader draw both take their state from it, so they
# cannot draw one mesh with two looks.
# Run: cmake -DROOT=<source root> -P CheckMeshMaterialStateOwner.cmake
# The files: the product C++ files of libs, qCC, ccViewer and plugins (SourceFiles.cmake).
# What the check reads: a line with a call of ccMaterial::applyGL or of ccMaterial::getTextureID on an object
# ("->applyGL(", ".applyGL(", "->getTextureID(", ".getTextureID(", also with spaces or tabs around the arrow or the
# point and before the bracket), in code or in a comment.
# The lines that can have one:
# - the lines of the owner, ccMeshMaterialState.cpp, and of the class of the two functions, ccMaterial.h and ccMaterial.cpp;
# - the lines of the list below, each in its one file, as the whole line (the spaces at its two ends apart), one time:
#   - the calls on the default material of the draw context, in ccGenericMesh.cpp and in ccOctree.cpp: the default
#     material is the base state of a draw, not the state of a material of a mesh;
#   - the two calls of the glBegin loop of ccGenericMesh.cpp, as they are in upstream: the loop is the upstream
#     immediate mode, and the reference of the picture tests.
# The check fails too when a line of the list is not there one time, or when the owner has no such call: then it
# reads another code than the one it was written for.
# What the check does not read: a material state that is set with no call of these two functions (glMaterialfv with
# the colours of the material), a call through a macro or a pointer to a member function, a call with a line break
# between the object and the name or between the name and the bracket, and the name of a function with its class
# ("ccMaterial::applyGL()": a text about the function, not a call).

if( NOT ROOT )
    message( FATAL_ERROR "CheckMeshMaterialStateOwner: ROOT is necessary" )
endif()

set( owner "libs/qCC_db/src/ccMeshMaterialState.cpp" )
set( definitions "libs/qCC_db/include/ccMaterial.h" "libs/qCC_db/src/ccMaterial.cpp" )
set( call "(->|\\.)[ \t]*(applyGL|getTextureID)[ \t]*\\(" )

# the allowed lines: <file>|<line>. In a line, '_' is in the place of ';' (the check replaces the characters that a
# CMake list reads as its own, see below)
set( allowed
    "libs/qCC_db/src/ccGenericMesh.cpp|context.defaultMat->applyGL(context.qGLContext, lightIsEnabled, skipDiffuse)_"
    "libs/qCC_db/src/ccGenericMesh.cpp|GLuint newTexID = materials->at(newMatlIndex)->getTextureID()_"
    "libs/qCC_db/src/ccGenericMesh.cpp|materials->at(newMatlIndex)->applyGL(context.qGLContext, lightIsEnabled, false)_"
    "libs/qCC_db/src/ccGenericMesh.cpp|context.defaultMat->applyGL(context.qGLContext, lightIsEnabled, false)_"
    "libs/qCC_db/src/ccOctree.cpp|context.defaultMat->applyGL(context.qGLContext, lit, colored)_"
)

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" product files )

set( scanned 0 )
set( ownerCalls 0 )
set( found "" )
set( offenders "" )
foreach( file IN LISTS files )
    if( file IN_LIST definitions )
        continue()
    endif()
    math( EXPR scanned "${scanned} + 1" )
    # a file with no call is not read line by line
    file( STRINGS "${ROOT}/${file}" any REGEX "${call}" LIMIT_COUNT 1 )
    if( NOT any )
        continue()
    endif()
    # the lines as a list: the characters that a CMake list reads as its own are replaced first (';' ends an entry,
    # and a '[' with no ']' joins the entries that follow it), so one line is one entry
    file( READ "${ROOT}/${file}" text )
    string( REGEX REPLACE "[][;]" "_" text "${text}" )
    string( REPLACE "\\" "_" text "${text}" )
    string( REPLACE "\r" "" text "${text}" )
    string( REPLACE "\n" ";" lines "${text}" )
    foreach( hit IN LISTS lines )
        if( NOT hit MATCHES "${call}" )
            continue()
        endif()
        string( STRIP "${hit}" line )
        if( file STREQUAL owner )
            math( EXPR ownerCalls "${ownerCalls} + 1" )
        elseif( "${file}|${line}" IN_LIST allowed )
            list( APPEND found "${file}|${line}" )
        else()
            list( APPEND offenders "${file}" )
        endif()
    endforeach()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckMeshMaterialStateOwner: no product source file under ${ROOT}" )
endif()
if( offenders )
    list( REMOVE_DUPLICATES offenders )
    message( FATAL_ERROR "CheckMeshMaterialStateOwner: ccMeshMaterialState is the one place that sets the state of a material of a mesh, but these product files set it on their own: ${offenders}" )
endif()
if( ownerCalls LESS 2 )
    message( FATAL_ERROR "CheckMeshMaterialStateOwner: the owner ${owner} has ${ownerCalls} calls of applyGL and getTextureID, not the 2 or more of the code this check was written for" )
endif()
foreach( entry IN LISTS allowed )
    set( count 0 )
    foreach( one IN LISTS found )
        if( one STREQUAL entry )
            math( EXPR count "${count} + 1" )
        endif()
    endforeach()
    if( NOT count EQUAL 1 )
        message( FATAL_ERROR "CheckMeshMaterialStateOwner: an allowed line is not there one time (${count} times), so the code is not the one this check was written for: ${entry}" )
    endif()
endforeach()
message( STATUS "CheckMeshMaterialStateOwner: no product file sets the state of a material of a mesh on its own (${scanned} files read)" )
