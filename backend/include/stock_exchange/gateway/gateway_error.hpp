#pragma once

#include <string>

namespace stock_exchange::gateway {

struct GatewayError {
    std::string operation;
    int system_error{};
    std::string message;
};

}  // namespace stock_exchange::gateway
