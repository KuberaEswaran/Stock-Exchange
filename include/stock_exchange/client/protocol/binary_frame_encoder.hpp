#pragma once

#include <cstdint>
#include <vector>

#include <stock_exchange/client/protocol/order_request.hpp>

namespace stock_exchange::client {

using BinaryFrame = std::vector<std::uint8_t>;

class BinaryFrameEncoder {
public:
    BinaryFrame encode(const OrderRequest& order_request) const;
};

}  // namespace stock_exchange::client
