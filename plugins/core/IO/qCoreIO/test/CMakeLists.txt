find_package(Qt6 REQUIRED COMPONENTS Test)

# the plugin is a shared library that exports nothing: the tests and the bench build the sources they need, once, here
add_library( QCoreIOFilterSources STATIC )

target_sources( QCoreIOFilterSources
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/../src/ObjFilter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../src/OFFFilter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../src/PTXFilter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../src/SimpleBinFilter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../src/STLFilter.cpp
        ${CMAKE_CURRENT_LIST_DIR}/../src/VTKFilter.cpp
)

target_include_directories( QCoreIOFilterSources
    PUBLIC
        ${CMAKE_CURRENT_LIST_DIR}/../include
)

target_link_libraries( QCoreIOFilterSources
    PUBLIC
        QCC_DB_LIB
        QCC_IO_LIB
)

add_executable( TestCoreIOFilters )

target_sources( TestCoreIOFilters
    PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/TestCoreIOFilters.cpp
)

target_link_libraries( TestCoreIOFilters
    PRIVATE
        QCoreIOFilterSources
        Qt6::Test
)

add_test( NAME TestCoreIOFilters COMMAND TestCoreIOFilters )

# a test folder of the fork: a dropped [[nodiscard]] result is an error in every target below this line (#268),
# and ctest shows the QTest text of each test of the folder (#27)
# (the two targets above the line have upstream code)
cc_fork_test_folder( QCoreIOTest )

# the upstream test above the call keeps the upstream output: it has no switch of cc_fork_test_folder (#27)
cc_add_qtest_switch_check( TestCoreIOFiltersKeepsUpstreamOutput TestCoreIOFilters )
set_tests_properties( TestCoreIOFiltersKeepsUpstreamOutput PROPERTIES
    PASS_REGULAR_EXPRESSION "the[ \r\n]+test[ \r\n]+'TestCoreIOFilters'[ \r\n]+has[ \r\n]+no[ \r\n]+QT_FORCE_STDERR_LOGGING=1"
)

# Load-time benchmark of the OBJ filter (a program, not a test: run it by hand on an idle machine) (#188)
add_executable( BenchObjLoad
    ${CMAKE_CURRENT_LIST_DIR}/BenchObjLoad.cpp
)

target_link_libraries( BenchObjLoad
    PRIVATE
        QCoreIOFilterSources
)

# Smoke run of BenchObjLoad: a 1 MB file, 1 run; it checks the result lines (not a measurement)
add_test( NAME BenchObjLoadSmoke COMMAND BenchObjLoad ${CMAKE_CURRENT_BINARY_DIR}/bench-smoke.obj 1 1 )
set_tests_properties( BenchObjLoadSmoke PROPERTIES
    PASS_REGULAR_EXPRESSION "file bytes=[0-9]+ generated=[01].*read runs=1 ms=[0-9]+ MBps=[0-9.]+.*scan_qt runs=1 ms=[0-9]+.*scan_bytes runs=1 ms=[0-9]+.*load runs=1 ms=[0-9]+ result=0 points=[1-9][0-9]* triangles=[1-9][0-9]*.*build ms=-?[0-9]+"
    TIMEOUT 120
)

# Golden equivalence of the OBJ reader: each row's result must equal its snapshot in golden/obj-reader (#188)
add_executable( TestObjGolden
    ${CMAKE_CURRENT_LIST_DIR}/TestObjGolden.cpp
)

target_compile_definitions( TestObjGolden PRIVATE OBJ_GOLDEN_DIR="${CMAKE_CURRENT_LIST_DIR}/golden/obj-reader" )

target_link_libraries( TestObjGolden
    PRIVATE
        QCoreIOFilterSources
        Qt6::Test
)

add_test( NAME TestObjGolden COMMAND TestObjGolden )

# The OBJ loader when its file fails or gets shorter during the load: a partial load, no crash (#188, M1)
add_executable( TestObjReadFailure
    ${CMAKE_CURRENT_LIST_DIR}/TestObjReadFailure.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../../../../../libs/qCC_db/test/FailingDevice.h
)

set_target_properties( TestObjReadFailure PROPERTIES AUTOMOC ON )

# FailingDevice.h: the failing test device of the qCC_db text reader tests
target_include_directories( TestObjReadFailure PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../../../../libs/qCC_db/test )

target_link_libraries( TestObjReadFailure
    PRIVATE
        QCoreIOFilterSources
        Qt6::Test
)

add_test( NAME TestObjReadFailure COMMAND TestObjReadFailure )

# The work of the OBJ reader per line: lines read as text (every platform), heap allocations (Windows) (#188)
add_executable( TestObjParseWork
    ${CMAKE_CURRENT_LIST_DIR}/TestObjParseWork.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../../../../../libs/qCC_db/test/TestHeapCount.h
)

set_target_properties( TestObjParseWork PROPERTIES AUTOMOC ON )

# TestHeapCount.h: the heap allocation counter of the tests (Windows)
target_include_directories( TestObjParseWork PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../../../../libs/qCC_db/test )

target_link_libraries( TestObjParseWork
    PRIVATE
        QCoreIOFilterSources
        Qt6::Test
)

add_test( NAME TestObjParseWork COMMAND TestObjParseWork )

# The growth of the mesh tables during an OBJ load: growth steps (every platform), large heap allocations (Windows) (#190)
add_executable( TestObjMeshGrowth
    ${CMAKE_CURRENT_LIST_DIR}/TestObjMeshGrowth.cpp
    ${CMAKE_CURRENT_LIST_DIR}/../../../../../libs/qCC_db/test/TestHeapCount.h
)

set_target_properties( TestObjMeshGrowth PROPERTIES AUTOMOC ON )

# TestHeapCount.h: the heap allocation counter of the tests (Windows)
target_include_directories( TestObjMeshGrowth PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../../../../../libs/qCC_db/test )

target_link_libraries( TestObjMeshGrowth
    PRIVATE
        QCoreIOFilterSources
        Qt6::Test
)

add_test( NAME TestObjMeshGrowth COMMAND TestObjMeshGrowth )
