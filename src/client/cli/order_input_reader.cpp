#include <stock_exchange/client/cli/order_input_reader.hpp>

#include <iostream>
#include <stdexcept>
#include <string>

namespace stock_exchange::client {

OrderInputReader::OrderInputReader(std::istream& input_stream,
                                   std::ostream& output_stream)
    : input(input_stream), output(output_stream) {}

OrderRequest OrderInputReader::getInput() {
    output << "----------------------------------------\n";
    output << "            Stock Exchange\n";
    output << "----------------------------------------\n";
    output << "Enter an order using this format:\n";
    output << "  <side> <symbol> <price> <quantity> <client_order_id>\n\n";
    output << "side: buy or sell\n";
    output << "example: buy 1 100 10 42\n\n";
    output << "Order> ";

    std::string side_text;
    OrderRequest request{};

    if (!(input >> side_text >> request.symbol >> request.price >>
          request.quantity >> request.client_order_id)) {
        throw std::invalid_argument("invalid order input");
    }

    const auto side = parseSide(side_text);
    if (!side.has_value()) {
        throw std::invalid_argument("side must be buy or sell");
    }

    request.side = *side;
    return request;
}

}  // namespace stock_exchange::client
