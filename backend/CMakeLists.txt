add_library(matching_core
    src/matching_core/order_book.cpp
    src/matching_core/matching_engine.cpp
)

target_include_directories(matching_core
    PUBLIC
        include
)

add_library(gateway
    src/gateway/frame_reader.cpp
    src/gateway/gateway.cpp
    src/gateway/socket_utils.cpp
)

target_include_directories(gateway
    PUBLIC
        include
)

add_library(wire_protocol
    src/protocol/frame_decoder.cpp
    src/protocol/frame_encoder.cpp
)

target_include_directories(wire_protocol
    PUBLIC
        include
)

add_library(sequencer
    src/sequencer/sequencer.cpp
)

target_include_directories(sequencer
    PUBLIC
        include
)

target_link_libraries(sequencer
    PUBLIC
        matching_core
)

add_library(journal
    src/journal/journal_record.cpp
    src/journal/command_journal.cpp
    src/journal/journal_recovery.cpp
)

target_include_directories(journal
    PUBLIC
        include
)

target_link_libraries(journal
    PUBLIC
        matching_core
)

add_library(exchange_app
    src/app/symbol_table.cpp
    src/app/exchange_pipeline.cpp
    src/app/session_router.cpp
    src/app/exchange_server.cpp
)

target_include_directories(exchange_app
    PUBLIC
        include
)

target_link_libraries(exchange_app
    PUBLIC
        gateway
        wire_protocol
        sequencer
        journal
        matching_core
)

add_executable(stock_exchange_server
    src/server_main.cpp
)

target_link_libraries(stock_exchange_server
    PRIVATE
        exchange_app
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

add_executable(matching_engine_test
    tests/unit/matching_core/matching_engine_test.cpp
)

target_link_libraries(matching_engine_test
    PRIVATE
        matching_core
        GTest::gtest_main
)

gtest_discover_tests(matching_engine_test)

add_executable(differential_matching_test
    tests/reference/reference_matcher.cpp
    tests/unit/matching_core/differential_matching_test.cpp
)

target_include_directories(differential_matching_test
    PRIVATE
        tests
)

target_link_libraries(differential_matching_test
    PRIVATE
        matching_core
        GTest::gtest_main
)

gtest_discover_tests(differential_matching_test)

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

add_executable(frame_decoder_test
    tests/unit/protocol/frame_decoder_test.cpp
)

target_link_libraries(frame_decoder_test
    PRIVATE
        wire_protocol
        GTest::gtest_main
)

gtest_discover_tests(frame_decoder_test)

add_executable(frame_encoder_test
    tests/unit/protocol/frame_encoder_test.cpp
)

target_link_libraries(frame_encoder_test
    PRIVATE
        wire_protocol
        GTest::gtest_main
)

gtest_discover_tests(frame_encoder_test)

add_executable(sequencer_test
    tests/unit/sequencer/sequencer_test.cpp
)

target_link_libraries(sequencer_test
    PRIVATE
        sequencer
        matching_core
        GTest::gtest_main
)

gtest_discover_tests(sequencer_test)

add_executable(journal_test
    tests/unit/journal/journal_test.cpp
)

target_link_libraries(journal_test
    PRIVATE
        journal
        sequencer
        matching_core
        GTest::gtest_main
)

gtest_discover_tests(journal_test)

add_executable(recovery_test
    tests/unit/journal/recovery_test.cpp
)

target_link_libraries(recovery_test
    PRIVATE
        journal
        sequencer
        matching_core
        GTest::gtest_main
)

gtest_discover_tests(recovery_test)

add_executable(exchange_pipeline_test
    tests/unit/app/exchange_pipeline_test.cpp
)

target_link_libraries(exchange_pipeline_test
    PRIVATE
        exchange_app
        GTest::gtest_main
)

gtest_discover_tests(exchange_pipeline_test)

add_executable(exchange_server_test
    tests/unit/app/exchange_server_test.cpp
)

target_link_libraries(exchange_server_test
    PRIVATE
        exchange_app
        GTest::gtest_main
)

gtest_discover_tests(exchange_server_test)

add_executable(exchange_benchmark
    benchmarks/exchange_benchmark.cpp
)

target_link_libraries(exchange_benchmark
    PRIVATE
        exchange_app
)
