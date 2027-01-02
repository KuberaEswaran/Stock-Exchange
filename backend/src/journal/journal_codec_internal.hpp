#pragma once

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace stock_exchange::journal::detail {

template <typename... Handlers>
struct Overloaded : Handlers... {
    using Handlers::operator()...;
};

template <std::unsigned_integral T>
void appendBigEndian(std::vector<std::uint8_t>& out, T value) {
    /* Appends value in big-endian byte order using its exact width. */
    for (std::size_t index = 0; index < sizeof(T); ++index) {
        const std::size_t shift = (sizeof(T) - index - 1) * 8U;
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

template <std::unsigned_integral T>
T readBigEndian(std::span<const std::uint8_t> bytes, std::size_t offset) {
    /* Reads sizeof(T) big-endian bytes starting at offset into T. */
    T value = 0;
    for (std::size_t index = 0; index < sizeof(T); ++index) {
        value = static_cast<T>((value << 8U) | bytes[offset + index]);
    }
    return value;
}

// Sequential big-endian writer over a caller-owned byte buffer.
class BinaryWriter {
public:
    explicit BinaryWriter(std::vector<std::uint8_t>& buffer)
        : buffer_(buffer) {}

    template <std::unsigned_integral T>
    void write(T value) {
        appendBigEndian(buffer_, value);
    }

    void writeI64(std::int64_t value) {
        appendBigEndian(buffer_, std::bit_cast<std::uint64_t>(value));
    }

    void writeBytes(std::span<const std::uint8_t> bytes) {
        buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
    }

    // Overwrites an earlier slot (e.g., backfilling body_length at offset 0).
    template <std::unsigned_integral T>
    void writeAt(std::size_t offset, T value) {
        for (std::size_t index = 0; index < sizeof(T); ++index) {
            const std::size_t shift = (sizeof(T) - index - 1) * 8U;
            buffer_[offset + index] = static_cast<std::uint8_t>(value >> shift);
        }
    }

private:
    std::vector<std::uint8_t>& buffer_;
};

// Sequential big-endian cursor; callers validate total frame size before reading.
class BinaryReader {
public:
    explicit BinaryReader(std::span<const std::uint8_t> bytes)
        : bytes_(bytes) {}

    template <std::unsigned_integral T>
    T read() {
        const T value = readBigEndian<T>(bytes_, offset_);
        offset_ += sizeof(T);
        return value;
    }

    std::int64_t readI64() {
        return std::bit_cast<std::int64_t>(read<std::uint64_t>());
    }

    std::size_t offset() const { return offset_; }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t offset_{0};
};

}  // namespace stock_exchange::journal::detail
