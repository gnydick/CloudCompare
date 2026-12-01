# Timing tools of the upstream baseline (branch upstream-timing): the same benches as the fork, on upstream's library.
# docs/perf/compare-with-upstream.md (on the fork) holds the process and the rules.
find_package(Qt6 REQUIRED COMPONENTS Test)

# Offscreen GL harness of the benches
add_library( GLTestHarness STATIC
    GLTestHarness.cpp
    GLTestHarness.h
)

target_link_libraries( GLTestHarness
    PUBLIC
        QCC_DB_LIB
        Qt6::Test
)

# The shader folder of this source tree: GLTestHarness::create gives it to qCC_db (ccPointCloud::SetShaderPath)
get_filename_component( CC_TEST_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../qCC/shaders" ABSOLUTE )
if( NOT EXISTS "${CC_TEST_SHADER_DIR}/DrawNormals/DrawNormals.vs" )
    message( FATAL_ERROR "GLTestHarness: no DrawNormals shader in '${CC_TEST_SHADER_DIR}'" )
endif()
target_compile_definitions( GLTestHarness PRIVATE CC_TEST_SHADER_DIR="${CC_TEST_SHADER_DIR}" )

# Draw-time benchmark of a mesh or a cloud (a program, not a test: run it by hand on an idle machine)
add_executable( BenchMeshDraw
    BenchMeshDraw.cpp
    CloudFixtures.h
    MeshFixtures.h
    StubDisplay.h
)

target_link_libraries( BenchMeshDraw
    PRIVATE
        GLTestHarness
        QCC_DB_LIB
        Qt6::Test
)
