cmake_minimum_required(VERSION 3.23)

project(stock_exchange LANGUAGES CXX)

if (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Stock Exchange supports Linux only")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
find_package(Threads REQUIRED)

FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(googletest)

add_library(matching_core
    src/matching_core/order_book.cpp
    src/matching_core/matching_engine.cpp
)

target_include_directories(matching_core
    PUBLIC
        include
)

add_library(client_request
    src/client/application/client_application.cpp
    src/client/application/client_order_pipeline.cpp
    src/client/cli/order_input_reader.cpp
    src/client/protocol/order_request.cpp
    src/client/protocol/binary_frame_encoder.cpp
    src/client/transport/tcp_client.cpp
)

target_include_directories(client_request
    PUBLIC
        include
)

target_link_libraries(client_request
    PUBLIC
        matching_core
)

add_executable(stock_exchange_client
    src/client/client_main.cpp
)

target_link_libraries(stock_exchange_client
    PRIVATE
        client_request
)

enable_testing()

add_executable(order_book_test
    tests/unit/order_book_test.cpp
)

target_link_libraries(order_book_test
    PRIVATE
        matching_core
        GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(order_book_test)

add_executable(client_order_request_test
    tests/unit/client/protocol/client_order_request_test.cpp
)

target_link_libraries(client_order_request_test
    PRIVATE
        client_request
        GTest::gtest_main
)

gtest_discover_tests(client_order_request_test)

add_executable(order_input_reader_test
    tests/unit/client/cli/order_input_reader_test.cpp
)

target_link_libraries(order_input_reader_test
    PRIVATE
        client_request
        GTest::gtest_main
)

gtest_discover_tests(order_input_reader_test)

add_executable(binary_frame_encoder_test
    tests/unit/client/protocol/binary_frame_encoder_test.cpp
)

target_link_libraries(binary_frame_encoder_test
    PRIVATE
        client_request
        GTest::gtest_main
)

gtest_discover_tests(binary_frame_encoder_test)

add_executable(client_order_pipeline_test
    tests/unit/client/application/client_order_pipeline_test.cpp
)

target_link_libraries(client_order_pipeline_test
    PRIVATE
        client_request
        GTest::gtest_main
)

gtest_discover_tests(client_order_pipeline_test)

add_executable(client_application_test
    tests/unit/client/application/client_application_test.cpp
)

target_link_libraries(client_application_test
    PRIVATE
        client_request
        GTest::gtest_main
)

gtest_discover_tests(client_application_test)

add_executable(tcp_client_test
    tests/unit/client/transport/tcp_client_test.cpp
)

target_link_libraries(tcp_client_test
    PRIVATE
        client_request
        GTest::gtest_main
        Threads::Threads
)

gtest_discover_tests(tcp_client_test)
