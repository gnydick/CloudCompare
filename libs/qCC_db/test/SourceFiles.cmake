# The C++ source files of the project, for the source checks that run as tests (cmake -P).
# cc_source_files( <source root> <product|test> <out variable> )
# - the files of libs, qCC, ccViewer and plugins, as paths from the root;
# - test: the files in a 'test' folder; product: all the others.

function( cc_source_files root kind out )
    if( NOT kind STREQUAL "product" AND NOT kind STREQUAL "test" )
        message( FATAL_ERROR "cc_source_files: the kind is 'product' or 'test', not '${kind}'" )
    endif()
    set( result "" )
    foreach( top libs qCC ccViewer plugins )
        file( GLOB_RECURSE files RELATIVE "${root}"
            "${root}/${top}/*.h" "${root}/${top}/*.hpp" "${root}/${top}/*.inl"
            "${root}/${top}/*.cpp" "${root}/${top}/*.cc" "${root}/${top}/*.cxx" )
        foreach( file IN LISTS files )
            if( file MATCHES "(^|/)test/" )
                if( kind STREQUAL "test" )
                    list( APPEND result "${file}" )
                endif()
            elseif( kind STREQUAL "product" )
                list( APPEND result "${file}" )
            endif()
        endforeach()
    endforeach()
    set( ${out} "${result}" PARENT_SCOPE )
endfunction()
