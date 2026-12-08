# Fails when a test source file shows a window by another route than ShownTestWindow (#255).
# Run: cmake -DROOT=<source root> -DALLOWED=<file of ShownTestWindow, from the root> -P CheckTestWindowShow.cmake
# A test source file is a C++ file of libs, qCC, ccViewer or plugins in a 'test' folder (SourceFiles.cmake).
# A 'contrib' folder holds the code of other projects: the check does not read it.
# What the check reads: a call of show, showNormal, showMaximized, showMinimized or showFullScreen on an object,
# with no argument (after '.' or '->'), on one line. A comment with such a call fails too.
# A function of a test with one of these names and no argument fails too: give it another name.
# What the check does not read: setVisible( true ), QDialog::exec and QDialog::open, a call through a pointer to
# member or through the meta-object system, a call that has a line break inside.

if( NOT ROOT OR NOT ALLOWED )
    message( FATAL_ERROR "CheckTestWindowShow: ROOT and ALLOWED are necessary" )
endif()

include( "${CMAKE_CURRENT_LIST_DIR}/SourceFiles.cmake" )
cc_source_files( "${ROOT}" test files )

set( scanned 0 )
set( offenders "" )
foreach( file IN LISTS files )
    if( file STREQUAL ALLOWED OR file MATCHES "(^|/)contrib/" )
        continue()
    endif()
    math( EXPR scanned "${scanned} + 1" )
    file( STRINGS "${ROOT}/${file}" hits REGEX "([.]|->)[ \t]*show(Normal|Maximized|Minimized|FullScreen)?[ \t]*[(][ \t]*[)]" LIMIT_COUNT 1 )
    if( hits )
        list( APPEND offenders "${file}" )
    endif()
endforeach()

if( scanned EQUAL 0 )
    message( FATAL_ERROR "CheckTestWindowShow: no test source file under ${ROOT}" )
endif()
if( offenders )
    message( FATAL_ERROR "CheckTestWindowShow: QWidget::show is for ShownTestWindow only (${ALLOWED}), but these test files call it: ${offenders}" )
endif()
message( STATUS "CheckTestWindowShow: no test file calls QWidget::show (${scanned} files read)" )
