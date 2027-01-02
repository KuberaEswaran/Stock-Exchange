#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <variant>

#include <stock_exchange/matching_core/matching_engine.hpp>
#include <stock_exchange/sequencer/sequencer.hpp>

namespace stock_exchange::sequencer {
namespace {

TEST(SequencerTest, NextStampAssignsMonotonicSequencesStartingAtOne) {
    int clock_calls = 0;
    Sequencer sequencer{1, [&clock_calls]() {
        ++clock_calls;
        return static_cast<matching_core::Timestamp>(1000 + clock_calls);
    }};

    const CommandStamp first = sequencer.nextStamp();
    const CommandStamp second = sequencer.nextStamp();
    const CommandStamp third = sequencer.nextStamp();

    EXPECT_EQ(first.sequence, 1);
    EXPECT_EQ(first.timestamp, 1001);
    EXPECT_EQ(second.sequence, 2);
    EXPECT_EQ(second.timestamp, 1002);
    EXPECT_EQ(third.sequence, 3);
    EXPECT_EQ(third.timestamp, 1003);
    EXPECT_EQ(clock_calls, 3);
    EXPECT_EQ(sequencer.getNextSequence(), 4);
}

TEST(SequencerTest, NextStampContinuesFromRecoveredStartingSequence) {
    Sequencer sequencer{42, []() { return 5000; }};

    const CommandStamp first = sequencer.nextStamp();
    const CommandStamp second = sequencer.nextStamp();

    EXPECT_EQ(first.sequence, 42);
    EXPECT_EQ(second.sequence, 43);
    EXPECT_EQ(sequencer.getNextSequence(), 44);
}

TEST(SequencerTest, NextStampPreservesTiedAndBackwardTimestampsAsData) {
    const std::array<matching_core::Timestamp, 3> timestamps{3000, 3000, 2000};
    std::size_t index = 0;
    Sequencer sequencer{1, [&timestamps, &index]() {
        return timestamps[index++];
    }};

    const CommandStamp first = sequencer.nextStamp();
    const CommandStamp second = sequencer.nextStamp();
    const CommandStamp third = sequencer.nextStamp();

    EXPECT_EQ(first.sequence, 1);
    EXPECT_EQ(first.timestamp, 3000);
    EXPECT_EQ(second.sequence, 2);
    EXPECT_EQ(second.timestamp, 3000);
    EXPECT_EQ(third.sequence, 3);
    EXPECT_EQ(third.timestamp, 2000);
}

TEST(SequencerTest, DefaultClockReturnsPositiveTimestamp) {
    Sequencer sequencer;

    const CommandStamp stamp = sequencer.nextStamp();

    EXPECT_EQ(stamp.sequence, 1);
    EXPECT_GT(stamp.timestamp, 0);
}

TEST(SequencerTest, EmptyClockFallsBackToSystemTimestamp) {
    Sequencer sequencer{10, Clock{}};

    const CommandStamp stamp = sequencer.nextStamp();

    EXPECT_EQ(stamp.sequence, 10);
    EXPECT_GT(stamp.timestamp, 0);
}

TEST(SequencerTest, ReplayingSameStampProducesIdenticalMatchingEvents) {
    Sequencer sequencer{1, []() { return 123456; }};
    const CommandStamp stamp = sequencer.nextStamp();

    const matching_core::AddOrderCommand command{
        .trader_id = 7,
        .client_order_id = 99,
        .symbol = 1,
        .side = matching_core::Side::buy,
        .type = matching_core::OrderType::limit,
        .price = 100,
        .quantity = 5,
    };

    matching_core::MatchingState live_state;
    matching_core::MatchingState replay_state;
    ASSERT_TRUE(live_state.addSymbol(1));
    ASSERT_TRUE(replay_state.addSymbol(1));

    const auto live_result = matching_core::MatchingEngine::addOrder(
        live_state, command, stamp.sequence, stamp.timestamp);
    const auto replay_result = matching_core::MatchingEngine::addOrder(
        replay_state, command, stamp.sequence, stamp.timestamp);

    ASSERT_TRUE(std::holds_alternative<matching_core::AcceptedEvent>(
        live_result.outcome));
    ASSERT_TRUE(std::holds_alternative<matching_core::AcceptedEvent>(
        replay_result.outcome));

    const auto& live_accepted =
        std::get<matching_core::AcceptedEvent>(live_result.outcome);
    const auto& replay_accepted =
        std::get<matching_core::AcceptedEvent>(replay_result.outcome);

    EXPECT_EQ(live_accepted.order_id, replay_accepted.order_id);
    EXPECT_EQ(live_accepted.sequence, stamp.sequence);
    EXPECT_EQ(replay_accepted.sequence, stamp.sequence);
    EXPECT_EQ(live_accepted.timestamp, stamp.timestamp);
    EXPECT_EQ(replay_accepted.timestamp, stamp.timestamp);
}

}  // namespace
}  // namespace stock_exchange::sequencer
