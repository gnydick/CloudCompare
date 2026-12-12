# Fails when a product source file makes a GL buffer object outside the stores of the list of the GPU stores (#273):
# a GL buffer of the fork is held by a ccGLBufferSlot or a ccGLListedBuffer. Both are built only with a seat of the
# list (ccGLCacheList::Seat), so the "Refresh GPU cache" command reaches them. The compiler holds that rule for the
# two classes (the tests TestSlotSeat...). This check supports it: the compiler does not see a class that holds a
# QOpenGLBuffer itself, or that makes a buffer with a GL call.
# Run: cmake -DROOT=<source root> -P CheckGLBufferOwners.cmake
# The files: the product C++ files of libs, qCC, ccViewer and plugins (SourceFiles.cmake).
# What the check reads: a line, in code or in a comment, that is no #include line and has
# - a QOpenGLBuffer object ("QOpenGLBuffer name" before ';', ',', '(', '{' or '='), a temporary or a base
#   ("QOpenGLBuffer(" or "QOpenGLBuffer{"), "new QOpenGLBuffer", or a QOpenGLBuffer as a template argument
#   ("<QOpenGLBuffer>", "<QOpenGLBuffer,");
# - a call of glGenBuffers or of glCreateBuffers.
# The lines that can have one are the lines of the list below, each in its one file, as the whole line (the spaces at
# its two ends apart), one time:
# - the buffer of a slot, in ccGLBufferSlot.h, and the line that makes it again in ccGLBufferSlot.cpp: the one buffer
#   that the list reaches. The base of ccGLListedBuffer, in ccGLBufferSlot.h: its constructor takes a seat;
# - the per-frame (stream) VBOs of the clouds and of the meshes, as they are in upstream: process statics of a fixed
#   size, written again at each draw. They are no store of an object, and ReleaseOpenGLRessources frees them;
# - the pixel buffer of the asynchronous depth read (4 bytes, bound to its context: ccGLContextBound);
# - the pixel buffer of the qPCV plugin, as it is in upstream (a context of its own).
# The check fails too when a line of the list is not there one time: then it reads another code than the one it was
# written for.
# What the check does not read: a buffer made through a macro, a typedef or an alias of QOpenGLBuffer, a declaration
# with a line break between the type and the name, a class that derives from QOpenGLBuffer, and the other kinds of
# GL objects (textures, display lists, frame buffers, programs).

if( NOT ROOT )
    message( FATAL_ERROR "CheckGLBufferOwners: ROOT is necessary" )
endif()

# a declaration (one name or more: "QOpenGLBuffer a_", "QOpenGLBuffer a, b_"), a temporary or a base
# ("QOpenGLBuffer(type)", "QOpenGLBuffer{}"), 'new', a container, and the GL calls
set( maker "QOpenGLBuffer[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*[_({=,]|QOpenGLBuffer[ \t]*[({]|new[ \t]+QOpenGLBuffer|<[ \t]*QOpenGLBuffer[ \t]*[>,]|gl(Gen|Create)Buffers" )

# the allowed lines: <file>|<line>. In a line, '_' is in the place of ';' (the check replaces the characters that a
# CMake list reads as its own, see below)
set( allowed
    "libs/qCC_db/include/ccGLBufferSlot.h|QOpenGLBuffer m_buffer_"
    "libs/qCC_db/include/ccGLBufferSlot.h|: QOpenGLBuffer(type)"
    "libs/qCC_db/src/ccGLBufferSlot.cpp|m_buffer = QOpenGLBuffer(type)_"
    "libs/qCC_db/src/ccPointCloud.cpp|static QOpenGLBuffer s_vboVertex_"
    "libs/qCC_db/src/ccPointCloud.cpp|static QOpenGLBuffer s_vboNormals_"
    "libs/qCC_db/src/ccPointCloud.cpp|static QOpenGLBuffer s_vboColor_"
    "libs/qCC_db/src/ccPointCloud.cpp|static QOpenGLBuffer s_vboSF_"
    "libs/qCC_db/src/ccPointCloud.cpp|static QOpenGLBuffer s_vboVisib_"
    "libs/qCC_db/src/ccGenericMesh.cpp|static QOpenGLBuffer s_vboVertex_"
    "libs/qCC_db/src/ccGenericMesh.cpp|static QOpenGLBuffer s_vboNormals_"
    "libs/qCC_db/src/ccGenericMesh.cpp|static QOpenGLBuffer s_vboColor_"
    "libs/qCC_db/src/ccGenericMesh.cpp|static QOpenGLBuffer s_vboTexCoords_"
    "libs/qCC_db/src/ccGLAsyncDepthRead.cpp|gl->glGenBuffers(1, &objects.pbo)_"
    "plugins/core/Standard/qPCV/src/PCVContext.cpp|m_pixBuffer = new QOpenGLBuffer(QOpenGLBuffer::PixelPackBuffer)_"
)

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" product files )

set( scanned 0 )
set( found "" )
set( offenders "" )
foreach( file IN LISTS files )
    math( EXPR scanned "${scanned} + 1" )
    # a file with no such text is not read line by line
    file( STRINGS "${ROOT}/${file}" any REGEX "QOpenGLBuffer|gl(Gen|Create)Buffers" LIMIT_COUNT 1 )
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
        if( NOT hit MATCHES "${maker}" OR hit MATCHES "^[ \t]*#[ \t]*include" )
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

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckGLBufferOwners: no product source file under ${ROOT}" )
endif()
if( offenders )
    list( REMOVE_DUPLICATES offenders )
    message( FATAL_ERROR "CheckGLBufferOwners: a GL buffer of the fork is held by a ccGLBufferSlot or a ccGLListedBuffer (a store of ccGLCacheList), but these product files make a GL buffer on their own: ${offenders}" )
endif()
foreach( entry IN LISTS allowed )
    set( count 0 )
    foreach( one IN LISTS found )
        if( one STREQUAL entry )
            math( EXPR count "${count} + 1" )
        endif()
    endforeach()
    if( NOT count EQUAL 1 )
        message( FATAL_ERROR "CheckGLBufferOwners: an allowed line is not there one time (${count} times), so the code is not the one this check was written for: ${entry}" )
    endif()
endforeach()
message( STATUS "CheckGLBufferOwners: no product file makes a GL buffer outside the stores of the list (${scanned} files read)" )
