#pragma once

#include <string>

namespace stock_exchange::client {

struct TcpError {
    std::string operation;
    int system_error{};
    std::string message;
};

}  // namespace stock_exchange::client
