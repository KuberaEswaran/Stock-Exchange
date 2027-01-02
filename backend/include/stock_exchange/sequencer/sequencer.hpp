#pragma once

#include <functional>

#include <stock_exchange/matching_core/domain_types.hpp>

namespace stock_exchange::sequencer {

using Clock = std::function<matching_core::Timestamp()>;

// Default wall-clock timestamp source in nanoseconds since Unix epoch.
matching_core::Timestamp systemTimestamp();

// Sequence is the only ordering key; timestamp is captured once as data.
struct CommandStamp {
    matching_core::SeqNo sequence{};
    matching_core::Timestamp timestamp{};
};

// Assigns monotonic sequence numbers and captures arrival time once per command.
class Sequencer {
public:
    explicit Sequencer(matching_core::SeqNo starting_sequence = 1,
                       Clock clock = systemTimestamp);

    CommandStamp nextStamp();
    matching_core::SeqNo getNextSequence() const;

private:
    matching_core::SeqNo next_sequence_;
    Clock clock_;
};

}  // namespace stock_exchange::sequencer
