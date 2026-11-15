#pragma once

#include <iosfwd>

#include <stock_exchange/client/order_request.hpp>

namespace stock_exchange::client {

class OrderInputReader {
public:
    OrderInputReader(std::istream& input, std::ostream& output);

    OrderRequest getInput();

private:
    std::istream& input;
    std::ostream& output;
};

}  // namespace stock_exchange::client
