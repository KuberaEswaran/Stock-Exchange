add_library(matching_core
    src/matching_core/order_book.cpp
    src/matching_core/matching_engine.cpp
)

target_include_directories(matching_core
    PUBLIC
        include
)

add_library(gateway
    src/gateway/gateway.cpp
)

target_include_directories(gateway
    PUBLIC
        include
)

add_executable(order_book_test
    tests/unit/matching_core/order_book_test.cpp
)

target_link_libraries(order_book_test
    PRIVATE
        matching_core
        GTest::gtest_main
)

gtest_discover_tests(order_book_test)

add_executable(gateway_config_test
    tests/unit/gateway/gateway_config_test.cpp
)

target_link_libraries(gateway_config_test
    PRIVATE
        GTest::gtest_main
)

target_include_directories(gateway_config_test
    PRIVATE
        include
)

gtest_discover_tests(gateway_config_test)

add_executable(gateway_test
    tests/unit/gateway/gateway_test.cpp
)

target_link_libraries(gateway_test
    PRIVATE
        gateway
        GTest::gtest_main
)

gtest_discover_tests(gateway_test)
