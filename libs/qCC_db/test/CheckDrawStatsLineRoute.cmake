# Fails when a per-paint draw statistics line has a route to the log of the application (#275).
# The console of the application is the list of the lines of the log (ccLog), and it lays out each line again at each
# refresh: one line per paint slows a long run. The statistics module gives its lines to its sink only
# (ccGLDrawStatsSink: a file with buffered writes).
# Run: cmake -DROOT=<source root> -P CheckDrawStatsLineRoute.cmake
# The files: the product C++ files of libs, qCC, ccViewer and plugins (SourceFiles.cmake).
# What the check reads, in code or in a comment:
# - the two files of the statistics module have no text "ccLog": the module has no route to the log;
# - the source file of the module has the mark of a line ("[DrawStats]") one time: its one maker;
# - no other product file has the mark: no other code makes a statistics line.
# The check fails too when a file of the module is not there: then it reads another code than the one it was
# written for.
# What the check does not read: a line that another code makes with another mark, and a route to the log that does
# not name ccLog (a callback that the module is given). The record has no text form (DrawStatsLineProbe.cpp), so
# such a code has to format the fields on its own.

if( NOT ROOT )
    message( FATAL_ERROR "CheckDrawStatsLineRoute: ROOT is necessary" )
endif()

set( moduleSource "libs/qCC_db/src/ccGLDrawStats.cpp" )
set( module "libs/qCC_db/include/ccGLDrawStats.h" "${moduleSource}" )
set( mark "[[]DrawStats[]]" )

foreach( file IN LISTS module )
    if( NOT EXISTS "${ROOT}/${file}" )
        message( FATAL_ERROR "CheckDrawStatsLineRoute: the file ${file} of the statistics module is not there" )
    endif()
    file( STRINGS "${ROOT}/${file}" hits REGEX "ccLog" LIMIT_COUNT 1 )
    if( hits )
        message( FATAL_ERROR "CheckDrawStatsLineRoute: the statistics module names the log (ccLog) in ${file}: ${hits}" )
    endif()
endforeach()

file( STRINGS "${ROOT}/${moduleSource}" makers REGEX "${mark}" )
list( LENGTH makers makerCount )
if( NOT makerCount EQUAL 1 )
    message( FATAL_ERROR "CheckDrawStatsLineRoute: ${moduleSource} has the mark of a statistics line ${makerCount} times, not one time" )
endif()

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" product files )

set( scanned 0 )
set( offenders "" )
foreach( file IN LISTS files )
    if( file IN_LIST module )
        continue()
    endif()
    math( EXPR scanned "${scanned} + 1" )
    file( STRINGS "${ROOT}/${file}" hits REGEX "${mark}" LIMIT_COUNT 1 )
    if( hits )
        list( APPEND offenders "${file}" )
    endif()
endforeach()

if( offenders )
    message( FATAL_ERROR "CheckDrawStatsLineRoute: only the statistics module makes a statistics line, but these product files have its mark: ${offenders}" )
endif()
message( STATUS "CheckDrawStatsLineRoute: the statistics module does not name the log, and no other product file has the mark of a line (${scanned} other files read)" )
