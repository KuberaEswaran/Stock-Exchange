#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <random>
#include <utility>
#include <variant>
#include <vector>

#include <stock_exchange/matching_core/matching_engine.hpp>

#include "reference/reference_matcher.hpp"

namespace stock_exchange::matching_core {
namespace {

using reference::ReferenceMatcher;

constexpr std::array<SymbolId, 3> test_symbols{1, 2, 3};
constexpr std::array<TraderId, 5> test_traders{1, 2, 3, 4, 5};
constexpr std::array<std::uint64_t, 4> fixed_seeds{1001, 2026, 424242, 999999};
constexpr int commands_per_seed = 750;

void assertSameTrades(const std::vector<TradeEvent>& actual,
                      const std::vector<TradeEvent>& expected,
                      std::uint64_t seed,
                      SeqNo sequence) {
    ASSERT_EQ(actual.size(), expected.size())
        << "seed=" << seed << " seq=" << sequence;
    for (std::size_t index = 0; index < actual.size(); ++index) {
        EXPECT_EQ(actual[index].symbol, expected[index].symbol);
        EXPECT_EQ(actual[index].buyer_trader_id,
                  expected[index].buyer_trader_id);
        EXPECT_EQ(actual[index].buyer_order_id, expected[index].buyer_order_id);
        EXPECT_EQ(actual[index].seller_trader_id,
                  expected[index].seller_trader_id);
        EXPECT_EQ(actual[index].seller_order_id,
                  expected[index].seller_order_id);
        EXPECT_EQ(actual[index].price, expected[index].price);
        EXPECT_EQ(actual[index].quantity, expected[index].quantity);
        EXPECT_EQ(actual[index].sequence, expected[index].sequence);
        EXPECT_EQ(actual[index].timestamp, expected[index].timestamp);
    }
}

void assertSameAddResult(const AddOrderResult& actual,
                         const AddOrderResult& expected,
                         std::uint64_t seed,
                         SeqNo sequence) {
    ASSERT_EQ(actual.outcome.index(), expected.outcome.index())
        << "seed=" << seed << " seq=" << sequence;
    if (std::holds_alternative<AcceptedEvent>(actual.outcome)) {
        const auto& a = std::get<AcceptedEvent>(actual.outcome);
        const auto& e = std::get<AcceptedEvent>(expected.outcome);
        EXPECT_EQ(a.order_id, e.order_id);
        EXPECT_EQ(a.trader_id, e.trader_id);
        EXPECT_EQ(a.client_order_id, e.client_order_id);
        EXPECT_EQ(a.symbol, e.symbol);
        EXPECT_EQ(a.sequence, e.sequence);
        EXPECT_EQ(a.timestamp, e.timestamp);
    } else {
        const auto& a = std::get<RejectedEvent>(actual.outcome);
        const auto& e = std::get<RejectedEvent>(expected.outcome);
        EXPECT_EQ(a.trader_id, e.trader_id);
        EXPECT_EQ(a.client_order_id, e.client_order_id);
        EXPECT_EQ(a.reason, e.reason);
        EXPECT_EQ(a.sequence, e.sequence);
        EXPECT_EQ(a.timestamp, e.timestamp);
    }
    assertSameTrades(actual.trades, expected.trades, seed, sequence);
}

void assertSameCancelResult(const CancelOrderResult& actual,
                            const CancelOrderResult& expected,
                            std::uint64_t seed,
                            SeqNo sequence) {
    ASSERT_EQ(actual.outcome.index(), expected.outcome.index())
        << "seed=" << seed << " seq=" << sequence;
    if (std::holds_alternative<CancelledEvent>(actual.outcome)) {
        const auto& a = std::get<CancelledEvent>(actual.outcome);
        const auto& e = std::get<CancelledEvent>(expected.outcome);
        EXPECT_EQ(a.order_id, e.order_id);
        EXPECT_EQ(a.trader_id, e.trader_id);
        EXPECT_EQ(a.client_order_id, e.client_order_id);
        EXPECT_EQ(a.symbol, e.symbol);
        EXPECT_EQ(a.cancelled_quantity, e.cancelled_quantity);
        EXPECT_EQ(a.sequence, e.sequence);
        EXPECT_EQ(a.timestamp, e.timestamp);
    } else {
        const auto& a = std::get<CancelRejectedEvent>(actual.outcome);
        const auto& e = std::get<CancelRejectedEvent>(expected.outcome);
        EXPECT_EQ(a.trader_id, e.trader_id);
        EXPECT_EQ(a.order_id, e.order_id);
        EXPECT_EQ(a.reason, e.reason);
        EXPECT_EQ(a.sequence, e.sequence);
        EXPECT_EQ(a.timestamp, e.timestamp);
    }
}

void assertSameModifyResult(const ModifyOrderResult& actual,
                            const ModifyOrderResult& expected,
                            std::uint64_t seed,
                            SeqNo sequence) {
    ASSERT_EQ(actual.outcome.index(), expected.outcome.index())
        << "seed=" << seed << " seq=" << sequence;
    if (std::holds_alternative<ModifiedEvent>(actual.outcome)) {
        const auto& a = std::get<ModifiedEvent>(actual.outcome);
        const auto& e = std::get<ModifiedEvent>(expected.outcome);
        EXPECT_EQ(a.order_id, e.order_id);
        EXPECT_EQ(a.trader_id, e.trader_id);
        EXPECT_EQ(a.client_order_id, e.client_order_id);
        EXPECT_EQ(a.symbol, e.symbol);
        EXPECT_EQ(a.new_price, e.new_price);
        EXPECT_EQ(a.new_total_quantity, e.new_total_quantity);
        EXPECT_EQ(a.open_quantity, e.open_quantity);
        EXPECT_EQ(a.sequence, e.sequence);
        EXPECT_EQ(a.timestamp, e.timestamp);
    } else {
        const auto& a = std::get<ModifyRejectedEvent>(actual.outcome);
        const auto& e = std::get<ModifyRejectedEvent>(expected.outcome);
        EXPECT_EQ(a.trader_id, e.trader_id);
        EXPECT_EQ(a.order_id, e.order_id);
        EXPECT_EQ(a.reason, e.reason);
        EXPECT_EQ(a.sequence, e.sequence);
        EXPECT_EQ(a.timestamp, e.timestamp);
    }
    assertSameTrades(actual.trades, expected.trades, seed, sequence);
}

void assertSameRestingOrder(const std::optional<RestingOrder>& actual,
                            const std::optional<RestingOrder>& expected,
                            std::uint64_t seed,
                            SymbolId symbol,
                            Side side) {
    ASSERT_EQ(actual.has_value(), expected.has_value())
        << "seed=" << seed << " symbol=" << symbol
        << " side=" << (side == Side::buy ? "buy" : "sell");
    if (!actual.has_value()) {
        return;
    }
    EXPECT_EQ(actual->order.symbol, expected->order.symbol);
    EXPECT_EQ(actual->order.trader_id, expected->order.trader_id);
    EXPECT_EQ(actual->order.order_id, expected->order.order_id);
    EXPECT_EQ(actual->order.client_order_id, expected->order.client_order_id);
    EXPECT_EQ(actual->order.side, expected->order.side);
    EXPECT_EQ(actual->order.type, expected->order.type);
    EXPECT_EQ(actual->order.price, expected->order.price);
    EXPECT_EQ(actual->order.quantity, expected->order.quantity);
    EXPECT_EQ(actual->order.sequence, expected->order.sequence);
    EXPECT_EQ(actual->remaining_quantity, expected->remaining_quantity);
}

void assertBookNotCrossed(const MatchingState& state,
                          const ReferenceMatcher& reference,
                          SymbolId symbol,
                          std::uint64_t seed,
                          SeqNo sequence) {
    const auto engine_bid = state.bestOrder(symbol, Side::buy);
    const auto engine_ask = state.bestOrder(symbol, Side::sell);
    if (engine_bid.has_value() && engine_ask.has_value()) {
        EXPECT_LT(engine_bid->order.price, engine_ask->order.price)
            << "seed=" << seed << " seq=" << sequence;
    }
    assertSameRestingOrder(engine_bid, reference.bestOrder(symbol, Side::buy),
                           seed, symbol, Side::buy);
    assertSameRestingOrder(engine_ask, reference.bestOrder(symbol, Side::sell),
                           seed, symbol, Side::sell);
}

void assertOrderRecordReconciled(const MatchingState& state,
                                 const ReferenceMatcher& reference,
                                 OrderId order_id,
                                 std::uint64_t seed) {
    const auto actual = state.orderRecord(order_id);
    const auto expected = reference.orderRecord(order_id);
    ASSERT_EQ(actual.has_value(), expected.has_value())
        << "seed=" << seed << " order_id=" << order_id;
    if (!actual.has_value()) {
        return;
    }
    EXPECT_EQ(actual->order_id, expected->order_id);
    EXPECT_EQ(actual->trader_id, expected->trader_id);
    EXPECT_EQ(actual->client_order_id, expected->client_order_id);
    EXPECT_EQ(actual->symbol, expected->symbol);
    EXPECT_EQ(actual->side, expected->side);
    EXPECT_EQ(actual->price, expected->price);
    EXPECT_EQ(actual->total_quantity, expected->total_quantity);
    EXPECT_EQ(actual->filled_quantity, expected->filled_quantity);
    EXPECT_EQ(actual->open_quantity, expected->open_quantity);
    EXPECT_EQ(actual->cancelled_quantity, expected->cancelled_quantity);
    EXPECT_EQ(actual->status, expected->status);
    EXPECT_EQ(actual->total_quantity,
              actual->filled_quantity + actual->open_quantity +
                  actual->cancelled_quantity);
}

void assertDrainBooksMatch(MatchingState& state,
                           ReferenceMatcher& reference,
                           std::uint64_t seed,
                           SeqNo& next_sequence) {
    // Drains both books without copying OrderBook (which holds internal node pointers).
    for (const SymbolId symbol : test_symbols) {
        for (const Side side : {Side::buy, Side::sell}) {
            while (true) {
                const auto engine_best = state.bestOrder(symbol, side);
                const auto ref_best = reference.bestOrder(symbol, side);
                assertSameRestingOrder(engine_best, ref_best, seed, symbol,
                                       side);
                if (!engine_best.has_value()) {
                    break;
                }
                const CancelOrderCommand cancel{
                    .trader_id = engine_best->order.trader_id,
                    .order_id = engine_best->order.order_id,
                };
                const SeqNo sequence = next_sequence++;
                const auto engine_cancel =
                    MatchingEngine::cancelOrder(state, cancel, sequence, 9000);
                const auto ref_cancel =
                    reference.cancelOrder(cancel, sequence, 9000);
                assertSameCancelResult(engine_cancel, ref_cancel, seed,
                                       sequence);
            }
        }
    }
}

void runDifferentialSeed(std::uint64_t seed) {
    std::mt19937_64 rng{seed};
    std::uniform_int_distribution<int> action_dist{0, 99};
    std::uniform_int_distribution<std::size_t> symbol_dist{
        0, test_symbols.size() - 1};
    std::uniform_int_distribution<std::size_t> trader_dist{
        0, test_traders.size() - 1};
    std::uniform_int_distribution<int> side_dist{0, 1};
    // Narrow tick range forces frequent price collisions, FIFO ties, and multi-level fills.
    std::uniform_int_distribution<PriceTicks> price_dist{97, 103};
    std::uniform_int_distribution<Quantity> qty_dist{1, 12};
    // Deliberately jitter timestamps out of order to prove priority uses sequence only.
    std::uniform_int_distribution<Timestamp> ts_dist{1000, 9999};

    MatchingState state;
    ReferenceMatcher reference;
    for (const SymbolId symbol : test_symbols) {
        ASSERT_TRUE(state.addSymbol(symbol));
        ASSERT_TRUE(reference.addSymbol(symbol));
    }

    std::vector<std::pair<TraderId, OrderId>> seen_orders;
    std::vector<std::pair<TraderId, ClientOrderId>> used_client_keys;
    ClientOrderId next_client_order_id = 1;
    SeqNo next_sequence = 1;

    for (int step = 0; step < commands_per_seed; ++step) {
        const SeqNo sequence = next_sequence++;
        const Timestamp timestamp = ts_dist(rng);
        const int action = action_dist(rng);

        if (action < 50 || seen_orders.empty()) {
            // AddOrder (mostly valid, plus duplicates, unknown symbol, market, bad price/qty)
            TraderId trader_id = test_traders[trader_dist(rng)];
            ClientOrderId client_order_id = next_client_order_id++;
            SymbolId symbol = test_symbols[symbol_dist(rng)];
            const Side side = side_dist(rng) == 0 ? Side::buy : Side::sell;
            OrderType type = OrderType::limit;
            PriceTicks price = price_dist(rng);
            Quantity quantity = qty_dist(rng);

            const int fault = action_dist(rng);
            if (fault < 5 && !used_client_keys.empty()) {
                std::uniform_int_distribution<std::size_t> key_dist{
                    0, used_client_keys.size() - 1};
                const auto& existing = used_client_keys[key_dist(rng)];
                trader_id = existing.first;
                client_order_id = existing.second;
            } else if (fault < 8) {
                symbol = 99;
            } else if (fault < 10) {
                type = OrderType::market;
            } else if (fault < 12) {
                price = fault == 10 ? 0 : -3;
            } else if (fault < 14) {
                quantity = 0;
            }

            const AddOrderCommand command{
                .trader_id = trader_id,
                .client_order_id = client_order_id,
                .symbol = symbol,
                .side = side,
                .type = type,
                .price = price,
                .quantity = quantity,
            };
            const auto actual =
                MatchingEngine::addOrder(state, command, sequence, timestamp);
            const auto expected =
                reference.addOrder(command, sequence, timestamp);
            assertSameAddResult(actual, expected, seed, sequence);

            if (std::holds_alternative<AcceptedEvent>(actual.outcome)) {
                const auto& accepted = std::get<AcceptedEvent>(actual.outcome);
                seen_orders.emplace_back(accepted.trader_id, accepted.order_id);
                used_client_keys.emplace_back(accepted.trader_id,
                                              accepted.client_order_id);
                assertOrderRecordReconciled(state, reference, accepted.order_id,
                                            seed);
            }
            for (const auto& trade : actual.trades) {
                assertOrderRecordReconciled(state, reference,
                                            trade.buyer_order_id, seed);
                assertOrderRecordReconciled(state, reference,
                                            trade.seller_order_id, seed);
            }
        } else if (action < 72) {
            // CancelOrder (owner, wrong owner, unknown order, or already-closed order)
            std::uniform_int_distribution<std::size_t> order_dist{
                0, seen_orders.size() - 1};
            const auto& chosen = seen_orders[order_dist(rng)];
            const int fault = action_dist(rng);
            const TraderId trader_id =
                fault < 15 ? test_traders[trader_dist(rng)] : chosen.first;
            const OrderId order_id = fault >= 95 ? 999999 : chosen.second;

            const CancelOrderCommand command{
                .trader_id = trader_id,
                .order_id = order_id,
            };
            const auto actual = MatchingEngine::cancelOrder(
                state, command, sequence, timestamp);
            const auto expected =
                reference.cancelOrder(command, sequence, timestamp);
            assertSameCancelResult(actual, expected, seed, sequence);
            assertOrderRecordReconciled(state, reference, order_id, seed);
        } else {
            // ModifyOrder (shrink, no-op, grow, price change/cross, plus invalid changes)
            std::uniform_int_distribution<std::size_t> order_dist{
                0, seen_orders.size() - 1};
            const auto& chosen = seen_orders[order_dist(rng)];
            const auto record = reference.orderRecord(chosen.second);
            ASSERT_TRUE(record.has_value());

            const int fault = action_dist(rng);
            TraderId trader_id = chosen.first;
            OrderId order_id = chosen.second;
            SymbolId symbol = record->symbol;
            Side side = record->side;
            PriceTicks new_price = price_dist(rng);
            Quantity new_total_quantity = qty_dist(rng);

            if (fault < 25) {
                // Bias toward same price so in-place shrinks and same-level grows happen often.
                new_price = record->price;
            } else if (fault < 35) {
                trader_id = test_traders[trader_dist(rng)];
            } else if (fault < 40) {
                symbol = record->symbol == 1 ? 2 : 1;
            } else if (fault < 45) {
                side = record->side == Side::buy ? Side::sell : Side::buy;
            } else if (fault < 50) {
                new_price = fault == 45 ? 0 : -2;
            } else if (fault < 58) {
                new_total_quantity = record->filled_quantity;
            } else if (fault >= 96) {
                order_id = 999999;
            }

            const ModifyOrderCommand command{
                .trader_id = trader_id,
                .order_id = order_id,
                .symbol = symbol,
                .side = side,
                .new_price = new_price,
                .new_total_quantity = new_total_quantity,
            };
            const auto actual = MatchingEngine::modifyOrder(
                state, command, sequence, timestamp);
            const auto expected =
                reference.modifyOrder(command, sequence, timestamp);
            assertSameModifyResult(actual, expected, seed, sequence);
            assertOrderRecordReconciled(state, reference, order_id, seed);
            for (const auto& trade : actual.trades) {
                assertOrderRecordReconciled(state, reference,
                                            trade.buyer_order_id, seed);
                assertOrderRecordReconciled(state, reference,
                                            trade.seller_order_id, seed);
            }
        }

        for (const SymbolId symbol : test_symbols) {
            assertBookNotCrossed(state, reference, symbol, seed, sequence);
        }
    }

    assertDrainBooksMatch(state, reference, seed, next_sequence);
    for (const auto& [trader_id, order_id] : seen_orders) {
        (void)trader_id;
        assertOrderRecordReconciled(state, reference, order_id, seed);
    }
}

TEST(DifferentialMatchingTest, FixedSeeds_EngineMatchesReferenceAndReconciles) {
    for (const std::uint64_t seed : fixed_seeds) {
        SCOPED_TRACE(seed);
        runDifferentialSeed(seed);
    }
}

}  // namespace
}  // namespace stock_exchange::matching_core
