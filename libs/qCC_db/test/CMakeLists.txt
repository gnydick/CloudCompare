find_package(Qt6 REQUIRED COMPONENTS Test)

# Smoke test
add_executable( TestQccDbSmoke
    TestQccDbSmoke.cpp
)

set_target_properties( TestQccDbSmoke PROPERTIES AUTOMOC ON )

target_link_libraries( TestQccDbSmoke
    PRIVATE
        QCC_DB_LIB
        Qt6::Test
)

add_test( NAME TestQccDbSmoke COMMAND TestQccDbSmoke )
