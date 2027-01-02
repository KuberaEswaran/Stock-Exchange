#include <stock_exchange/sequencer/sequencer.hpp>

#include <chrono>
#include <utility>

namespace stock_exchange::sequencer {

matching_core::Timestamp systemTimestamp() {
    /* Returns the current system wall-clock time in nanoseconds since epoch. */
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto nanoseconds =
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    return nanoseconds > 0
               ? static_cast<matching_core::Timestamp>(nanoseconds)
               : 0;
}

Sequencer::Sequencer(matching_core::SeqNo starting_sequence, Clock clock)
    : next_sequence_(starting_sequence),
      clock_(clock ? std::move(clock) : Clock{systemTimestamp}) {
    /* Initializes the next sequence number and falls back to the system clock if empty. */
}

CommandStamp Sequencer::nextStamp() {
    /* Assigns the next monotonic sequence number and reads the clock once. */
    const matching_core::SeqNo sequence = next_sequence_++;
    const matching_core::Timestamp timestamp = clock_();
    return CommandStamp{
        .sequence = sequence,
        .timestamp = timestamp,
    };
}

matching_core::SeqNo Sequencer::getNextSequence() const {
    /* Returns the sequence number that will be assigned to the next command. */
    return next_sequence_;
}

}  // namespace stock_exchange::sequencer
