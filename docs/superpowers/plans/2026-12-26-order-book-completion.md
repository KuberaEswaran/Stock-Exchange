# OrderBook Completion Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Complete `OrderBook` (`remaining_quantity` initialization, `bestOrder`, and `reduceRemainingQuantity`) with strict TDD coverage and clean, duplication-free C++23 code.

**Architecture:** Build directly on the uncommitted `order_book.hpp` interface (`RestingOrder`, `OrderNode::remaining_quantity`, `bestOrder`, and `reduceRemainingQuantity`). Keep `matching_core` pure with no external includes, no I/O, no threads, no clocks, and no exceptions. Use anonymous-namespace deduced templates in `order_book.cpp` to share bid/ask level manipulation without duplicating branches or leaking helpers into the public header.

**Tech Stack:** C++23, CMake, Ninja, GoogleTest 1.14.0, Linux/WSL2.

**Spec:** [tasks/plan.md](../../../tasks/plan.md) (Task 12), [.github/copilot-instructions.md](../../../.github/copilot-instructions.md), [.github/instructions/testing.instructions.md](../../../.github/instructions/testing.instructions.md), [.github/skills/implement-feature/SKILL.md](../../../.github/skills/implement-feature/SKILL.md).

## Global Constraints

- Platform: Linux (WSL2). Build and test inside WSL2; do not reuse a Windows CMake build directory.
- Backend files live under `backend/`; include public headers as `<stock_exchange/matching_core/...>`.
- `matching_core` has no I/O, no threads, no logging, no clock calls, no raw `new`/`delete`, and no exceptions in the hot path.
- `matching_core` never includes headers from other modules.
- Prices are integer ticks (`PriceTicks = std::int64_t`); quantities are unsigned (`Quantity = std::uint64_t`).
- Priority is price first (highest bid, lowest ask), then sequence number (FIFO insertion order under monotonic `SeqNo`).
- GoogleTest rules: one behavior per test, named `Subject_Condition_Expected`, deterministic (no sleeps, no clocks, explicit `sequence` values).
- Do not modify `matching_engine.cpp`, `order_book.hpp` (keep the existing uncommitted interface), protocol, gateway, or client files.
- No optimization without a benchmark number.
- Follow strict TDD: write failing tests first, confirm link + RED failure via stub definitions, then write minimal code to turn tests GREEN.

---

## File Structure

- **Inspect (already updated in working tree, do not modify):** `backend/include/stock_exchange/matching_core/order_book.hpp`
  - Confirms public contract: `RestingOrder`, `addOrder`, `removeOrder`, `bestOrder`, and `reduceRemainingQuantity`.
- **Modify:** `backend/src/matching_core/order_book.cpp`
  - Initialize `OrderNode::remaining_quantity` in `addOrder` and reject `order.quantity == 0`.
  - Implement `bestOrder(Side) const` and `reduceRemainingQuantity(OrderId, Quantity)`.
  - Deduplicate bid/ask price-level operations via anonymous-namespace template helpers (`append_order_to_level`, `unlink_order_from_level`, `best_order_from_levels`).
- **Modify:** `backend/tests/unit/matching_core/order_book_test.cpp`
  - Extend `makeOrder` with an optional `SeqNo sequence = 1` parameter.
  - Add focused, single-behavior `OrderBookTest` cases covering every invariant and edge case.

## Interfaces

Unchanged public interface in `backend/include/stock_exchange/matching_core/order_book.hpp`:

```cpp
struct RestingOrder {
    Order order{};
    Quantity remaining_quantity{};
};

class OrderBook {
public:
    bool addOrder(const Order& order);
    bool removeOrder(OrderId order_id);
    std::optional<RestingOrder> bestOrder(Side side) const;
    bool reduceRemainingQuantity(OrderId order_id, Quantity fill_quantity);
};
```

Invariants enforced by `OrderBook`:

1. Every resting order has `remaining_quantity > 0`.
2. `order_lookup` contains the exact set of resting `OrderId`s.
3. No empty `PriceLevel` remains in `bid_levels` or `ask_levels`.
4. `bid_levels.begin()` is the highest bid; `ask_levels.begin()` is the lowest ask.
5. Within a `PriceLevel`, `first_order` is the earliest inserted order and links form a valid doubly-linked list ending at `last_order`.
6. Reducing an order's remaining quantity preserves its FIFO position; reducing to `0` removes it from the book completely.

---

### Task 1: Add Failing Baseline for `bestOrder` and `addOrder` Invariants

**Files:**
- Modify: `backend/src/matching_core/order_book.cpp:1-98` (temporary stubs for `bestOrder` and `reduceRemainingQuantity` so the test binary links)
- Modify: `backend/tests/unit/matching_core/order_book_test.cpp:1-46`

**Interfaces:**
- Consumes: `OrderBook::addOrder`, `OrderBook::bestOrder`, `RestingOrder`.
- Produces: Linking test target with RED assertions for `remaining_quantity` initialization, zero-quantity rejection, duplicate-`OrderId` rejection, price priority, and FIFO order.

- [ ] **Step 1: Update `makeOrder` and add `addOrder` / `bestOrder` tests**

In `backend/tests/unit/matching_core/order_book_test.cpp`, update `makeOrder` to accept `SeqNo sequence = 1` (keeping existing tests source-compatible) and add:

```cpp
Order makeOrder(OrderId order_id,
                TraderId trader_id,
                ClientOrderId client_order_id,
                Side side = Side::buy,
                PriceTicks price = 100,
                Quantity quantity = 10,
                SeqNo sequence = 1) {
    return Order{
        .symbol = 1,
        .trader_id = trader_id,
        .order_id = order_id,
        .client_order_id = client_order_id,
        .side = side,
        .type = OrderType::limit,
        .price = price,
        .quantity = quantity,
        .sequence = sequence,
    };
}

TEST(OrderBookTest, AddOrder_DuplicateOrderId_ReturnsFalse) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 42, Side::buy, 100, 10, 1)));

    EXPECT_FALSE(order_book.addOrder(makeOrder(1, 8, 43, Side::sell, 101, 5, 2)));
}

TEST(OrderBookTest, AddOrder_ZeroQuantity_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.addOrder(makeOrder(1, 7, 42, Side::buy, 100, 0, 1)));
    EXPECT_FALSE(order_book.bestOrder(Side::buy).has_value());
}

TEST(OrderBookTest, AddOrder_NewOrder_InitializesRemainingQuantity) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 42, Side::buy, 100, 25, 1)));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.quantity, 25);
    EXPECT_EQ(best->remaining_quantity, 25);
}

TEST(OrderBookTest, BestOrder_EmptyBook_ReturnsNullopt) {
    const OrderBook order_book;

    EXPECT_FALSE(order_book.bestOrder(Side::buy).has_value());
    EXPECT_FALSE(order_book.bestOrder(Side::sell).has_value());
}

TEST(OrderBookTest, BestOrder_MultipleBidLevels_ReturnsHighestPrice) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 99, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::buy, 101, 5, 2)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::buy, 100, 7, 3)));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 101);
}

TEST(OrderBookTest, BestOrder_MultipleAskLevels_ReturnsLowestPrice) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 102, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 99, 5, 2)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::sell, 100, 7, 3)));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 99);
}

TEST(OrderBookTest, BestOrder_SamePriceLevel_ReturnsEarliestOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 5, 2)));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.sequence, 1);
}
```

- [ ] **Step 2: Add temporary linking stubs in `backend/src/matching_core/order_book.cpp`**

Append temporary definitions at the end of `namespace stock_exchange::matching_core`:

```cpp
std::optional<RestingOrder> OrderBook::bestOrder(Side /*side*/) const {
    return std::nullopt;
}

bool OrderBook::reduceRemainingQuantity(OrderId /*order_id*/,
                                        Quantity /*fill_quantity*/) {
    return false;
}
```

- [ ] **Step 3: Build and run `OrderBookTest` in WSL2 to verify RED failure**

Run:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target order_book_test -j"$(nproc)"
ctest --test-dir build -R OrderBookTest --output-on-failure
```

Expected: `order_book_test` compiles and links cleanly; `AddOrder_ZeroQuantity_ReturnsFalse`, `AddOrder_NewOrder_InitializesRemainingQuantity`, `BestOrder_MultipleBidLevels_ReturnsHighestPrice`, `BestOrder_MultipleAskLevels_ReturnsLowestPrice`, and `BestOrder_SamePriceLevel_ReturnsEarliestOrder` FAIL because the stubs and zero-quantity check are not yet implemented.

- [ ] **Step 4: Implement `bestOrder`, initialize `remaining_quantity`, and reject zero quantity**

Replace `backend/src/matching_core/order_book.cpp` `addOrder` and `bestOrder` using clean anonymous-namespace helpers (eliminating bid/ask duplication):

```cpp
namespace {

template <typename Levels, typename Node>
void append_order_to_level(Levels& levels, Node& new_order) {
    auto& price_level = levels[new_order.order.price];
    if (price_level.last_order == nullptr) {
        price_level.first_order = &new_order;
    } else {
        price_level.last_order->next = &new_order;
        new_order.previous = price_level.last_order;
    }
    price_level.last_order = &new_order;
}

template <typename Levels>
std::optional<RestingOrder> best_order_from_levels(const Levels& levels) {
    if (levels.empty()) {
        return std::nullopt;
    }
    const auto* node = levels.begin()->second.first_order;
    if (node == nullptr) {
        return std::nullopt;
    }
    return RestingOrder{
        .order = node->order,
        .remaining_quantity = node->remaining_quantity,
    };
}

}  // namespace

bool OrderBook::addOrder(const Order& order) {
    if (order.quantity == 0 || order_lookup.contains(order.order_id)) {
        return false;
    }

    order_nodes.push_back(OrderNode{
        .order = order,
        .remaining_quantity = order.quantity,
    });
    const auto order_iterator = std::prev(order_nodes.end());
    OrderNode& new_order = *order_iterator;

    if (order.side == Side::buy) {
        append_order_to_level(bid_levels, new_order);
    } else {
        append_order_to_level(ask_levels, new_order);
    }

    order_lookup.emplace(order.order_id, order_iterator);
    return true;
}

std::optional<RestingOrder> OrderBook::bestOrder(Side side) const {
    return side == Side::buy ? best_order_from_levels(bid_levels)
                             : best_order_from_levels(ask_levels);
}
```

- [ ] **Step 5: Run `OrderBookTest` in WSL2 to verify GREEN**

Run:

```bash
cmake --build build --target order_book_test -j"$(nproc)"
ctest --test-dir build -R OrderBookTest --output-on-failure
```

Expected: All Task 1 tests pass with zero warnings/errors.

---

### Task 2: Verify `removeOrder` Behavior and Deduplicate Unlink Logic

**Files:**
- Modify: `backend/tests/unit/matching_core/order_book_test.cpp`
- Modify: `backend/src/matching_core/order_book.cpp`

**Interfaces:**
- Consumes: `OrderBook::addOrder`, `OrderBook::removeOrder`, `OrderBook::bestOrder`.
- Produces: Verified price-level promotion and FIFO preservation after removal, with shared `unlink_order_from_level`.

- [ ] **Step 1: Add focused `removeOrder` tests**

```cpp
TEST(OrderBookTest, RemoveOrder_MissingOrderId_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.removeOrder(999));
}

TEST(OrderBookTest, RemoveOrder_HeadOrderAtLevel_AdvancesBestOrderInFifoOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 100, 5, 2)));

    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->remaining_quantity, 5);
}

TEST(OrderBookTest, RemoveOrder_OnlyOrderAtLevel_AdvancesBestOrderToNextLevel) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 101, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::buy, 100, 5, 2)));

    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 100);
}

TEST(OrderBookTest, RemoveOrder_MiddleOrderAtLevel_PreservesRemainingFifoOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 100, 5, 2)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::sell, 100, 8, 3)));

    ASSERT_TRUE(order_book.removeOrder(2));
    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 3);
    EXPECT_EQ(best->remaining_quantity, 8);
}

TEST(OrderBookTest, RemoveOrder_TailOrderAtLevel_PreservesHeadAndAllowsSubsequentAppend) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 7, 2, Side::sell, 100, 5, 2)));

    ASSERT_TRUE(order_book.removeOrder(2));
    ASSERT_TRUE(order_book.addOrder(makeOrder(3, 7, 3, Side::sell, 100, 7, 3)));
    ASSERT_TRUE(order_book.removeOrder(1));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 3);
    EXPECT_EQ(best->remaining_quantity, 7);
}
```

- [ ] **Step 2: Run tests to verify current `removeOrder` behavior**

Run:

```bash
cmake --build build --target order_book_test -j"$(nproc)"
ctest --test-dir build -R OrderBookTest --output-on-failure
```

Expected: All Task 1 and Task 2 tests pass (pinning the existing doubly-linked list unlink invariants before refactoring).

- [ ] **Step 3: Extract `unlink_order_from_level` in `backend/src/matching_core/order_book.cpp`**

Add inside the anonymous namespace:

```cpp
template <typename Levels, typename Node>
bool unlink_order_from_level(Levels& levels, Node& order_node) {
    const auto level_iterator = levels.find(order_node.order.price);
    if (level_iterator == levels.end()) {
        return false;
    }

    auto& price_level = level_iterator->second;
    if (order_node.previous == nullptr) {
        price_level.first_order = order_node.next;
    } else {
        order_node.previous->next = order_node.next;
    }
    if (order_node.next == nullptr) {
        price_level.last_order = order_node.previous;
    } else {
        order_node.next->previous = order_node.previous;
    }
    if (price_level.first_order == nullptr) {
        levels.erase(level_iterator);
    }
    return true;
}
```

And simplify `OrderBook::removeOrder`:

```cpp
bool OrderBook::removeOrder(OrderId order_id) {
    const auto order_iterator = order_lookup.find(order_id);
    if (order_iterator == order_lookup.end()) {
        return false;
    }

    OrderNode& order_node = *order_iterator->second;
    const bool unlinked = order_node.order.side == Side::buy
                              ? unlink_order_from_level(bid_levels, order_node)
                              : unlink_order_from_level(ask_levels, order_node);
    if (!unlinked) {
        return false;
    }

    order_nodes.erase(order_iterator->second);
    order_lookup.erase(order_iterator);
    return true;
}
```

- [ ] **Step 4: Re-run `OrderBookTest` to confirm refactor stays GREEN**

Run:

```bash
cmake --build build --target order_book_test -j"$(nproc)"
ctest --test-dir build -R OrderBookTest --output-on-failure
```

Expected: All Task 1 and Task 2 tests pass.

---

### Task 3: Implement `reduceRemainingQuantity` with TDD

**Files:**
- Modify: `backend/tests/unit/matching_core/order_book_test.cpp`
- Modify: `backend/src/matching_core/order_book.cpp`

**Interfaces:**
- Consumes: `OrderBook::addOrder`, `OrderBook::removeOrder`, `OrderBook::bestOrder`, `OrderBook::reduceRemainingQuantity`.
- Produces: Safe partial and full fill updates with no overfill, no zero-fill, no unsigned underflow, and preserved FIFO priority.

- [ ] **Step 1: Add failing `reduceRemainingQuantity` tests**

Include `<limits>` at the top of `backend/tests/unit/matching_core/order_book_test.cpp` and add:

```cpp
TEST(OrderBookTest, ReduceRemainingQuantity_PartialFill_DecrementsQuantityAndKeepsPosition) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 5, 2)));

    EXPECT_TRUE(order_book.reduceRemainingQuantity(1, 4));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 1);
    EXPECT_EQ(best->order.quantity, 10);
    EXPECT_EQ(best->remaining_quantity, 6);
}

TEST(OrderBookTest, ReduceRemainingQuantity_FullFill_RemovesOrderAndAdvancesBestOrder) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, 10, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 5, 2)));

    EXPECT_TRUE(order_book.reduceRemainingQuantity(1, 10));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->remaining_quantity, 5);
    EXPECT_FALSE(order_book.removeOrder(1));
}

TEST(OrderBookTest, ReduceRemainingQuantity_FullFillOfLastOrderAtLevel_AdvancesToNextPriceLevel) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 99, 5, 1)));
    ASSERT_TRUE(order_book.addOrder(makeOrder(2, 8, 2, Side::sell, 100, 10, 2)));

    EXPECT_TRUE(order_book.reduceRemainingQuantity(1, 5));

    const auto best = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->order.order_id, 2);
    EXPECT_EQ(best->order.price, 100);
}

TEST(OrderBookTest, ReduceRemainingQuantity_FillExceedsRemaining_ReturnsFalseAndLeavesOrderUnchanged) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1)));

    EXPECT_FALSE(order_book.reduceRemainingQuantity(1, 11));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->remaining_quantity, 10);
}

TEST(OrderBookTest, ReduceRemainingQuantity_ZeroFill_ReturnsFalseAndLeavesOrderUnchanged) {
    OrderBook order_book;
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::buy, 100, 10, 1)));

    EXPECT_FALSE(order_book.reduceRemainingQuantity(1, 0));

    const auto best = order_book.bestOrder(Side::buy);
    ASSERT_TRUE(best.has_value());
    EXPECT_EQ(best->remaining_quantity, 10);
}

TEST(OrderBookTest, ReduceRemainingQuantity_MissingOrderId_ReturnsFalse) {
    OrderBook order_book;

    EXPECT_FALSE(order_book.reduceRemainingQuantity(999, 1));
}

TEST(OrderBookTest, ReduceRemainingQuantity_MaxQuantity_SupportsPartialAndExactFill) {
    OrderBook order_book;
    constexpr Quantity max_qty = std::numeric_limits<Quantity>::max();
    ASSERT_TRUE(order_book.addOrder(makeOrder(1, 7, 1, Side::sell, 100, max_qty, 1)));

    EXPECT_TRUE(order_book.reduceRemainingQuantity(1, 1));
    const auto best_after_partial = order_book.bestOrder(Side::sell);
    ASSERT_TRUE(best_after_partial.has_value());
    EXPECT_EQ(best_after_partial->remaining_quantity, max_qty - 1);

    EXPECT_FALSE(order_book.reduceRemainingQuantity(1, max_qty));
    EXPECT_TRUE(order_book.reduceRemainingQuantity(1, max_qty - 1));
    EXPECT_FALSE(order_book.bestOrder(Side::sell).has_value());
}
```

- [ ] **Step 2: Run `OrderBookTest` in WSL2 to verify RED failure**

Run:

```bash
cmake --build build --target order_book_test -j"$(nproc)"
ctest --test-dir build -R OrderBookTest --output-on-failure
```

Expected: `PartialFill`, `FullFill`, `FullFillOfLastOrderAtLevel`, and `MaxQuantity` FAIL because the stub returns `false`.

- [ ] **Step 3: Implement `OrderBook::reduceRemainingQuantity`**

Replace the stub in `backend/src/matching_core/order_book.cpp`:

```cpp
bool OrderBook::reduceRemainingQuantity(OrderId order_id,
                                        Quantity fill_quantity) {
    const auto order_iterator = order_lookup.find(order_id);
    if (order_iterator == order_lookup.end()) {
        return false;
    }

    OrderNode& order_node = *order_iterator->second;
    if (fill_quantity == 0 || fill_quantity > order_node.remaining_quantity) {
        return false;
    }

    order_node.remaining_quantity -= fill_quantity;
    if (order_node.remaining_quantity == 0) {
        return removeOrder(order_id);
    }
    return true;
}
```

*Note:* Calling `removeOrder(order_id)` reuses the single removal path cleanly without modifying `order_book.hpp`. Avoiding the second hash lookup is a micro-optimization that waits until Task 24 benchmarks justify it.

- [ ] **Step 4: Run `OrderBookTest` in WSL2 to verify GREEN**

Run:

```bash
cmake --build build --target order_book_test -j"$(nproc)"
ctest --test-dir build -R OrderBookTest --output-on-failure
```

Expected: All `OrderBookTest` cases pass.

---

### Task 4: Full Verification, Layering Check, and Commit

**Files:**
- Inspect: `backend/src/matching_core/order_book.cpp`
- Inspect: `backend/tests/unit/matching_core/order_book_test.cpp`
- Inspect: `backend/include/stock_exchange/matching_core/order_book.hpp`

- [ ] **Step 1: Verify the full build and test suite in WSL2**

Run:

```bash
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
```

Expected: All backend and client targets build cleanly and all CTest suites pass.

- [ ] **Step 2: Run `order_book_test` under ASan/UBSan**

Run in a separate temporary build directory so the default `build/` directory is untouched:

```bash
cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer"
cmake --build build-asan --target order_book_test -j"$(nproc)"
ctest --test-dir build-asan -R OrderBookTest --output-on-failure
```

Expected: All `OrderBookTest` cases pass with zero sanitizer errors.

- [ ] **Step 3: Review diff, purity, and layering**

Run:

```bash
git diff --check
git status --short
git diff -- backend/include/stock_exchange/matching_core/order_book.hpp \
            backend/src/matching_core/order_book.cpp \
            backend/tests/unit/matching_core/order_book_test.cpp
```

Confirm:
- `order_book.cpp` includes only `<stock_exchange/matching_core/order_book.hpp>` and `<iterator>`.
- No I/O, clocks, threads, logging, raw `new`/`delete`, or exceptions.
- No unrelated files changed.

- [ ] **Step 4: Commit Task 12**

```bash
git add backend/include/stock_exchange/matching_core/order_book.hpp \
        backend/src/matching_core/order_book.cpp \
        backend/tests/unit/matching_core/order_book_test.cpp
git commit -m "feat: complete order book best order and partial fill handling"
```

*(Keep Task 12 commit scoped strictly to the three `order_book` files; do not bundle unrelated uncommitted changes in `matching_engine.*`, `docs/`, or `tasks/`.)*

---

## Trade-offs & Design Notes

- **Choice:** Retain `std::map<PriceTicks, PriceLevel>` + `std::list<OrderNode>` + `std::unordered_map<OrderId, OrderNodes::iterator>`, and return `std::optional<RestingOrder>` by value from `bestOrder`.
  - **Reason:** Pointer/iterator stability guarantees O(1) arbitrary removal and safe in-place partial fills; returning by value prevents dangling references and accidental mutation of book links.
  - **Trade-off:** Node heap allocations and pointer chasing; acceptable until Task 24 benchmarks show otherwise.
- **Alternative:** Flat sorted price arrays with `std::deque` levels and tombstones. Better cache locality, but adds compaction complexity and stale-entry bugs before correctness is proven.
- **Choice:** Reject `order.quantity == 0` in `OrderBook::addOrder`.
  - **Reason:** Protects the structural invariant that no zero-quantity order ever sits at the head of a price level.
  - **Trade-off:** Duplicates a check that `MatchingEngine` will also perform in Task 13 for semantic error reporting; cheap insurance against direct `OrderBook` misuse.
- **Choice:** Anonymous-namespace deduced template helpers inside `order_book.cpp`.
  - **Reason:** Removes bid/ask duplication without leaking private helpers into `order_book.hpp`.
  - **Trade-off:** Slightly less explicit parameter types (`Levels`, `Node`) than member helpers, though trivially readable in a ~110-line file.

## Self-Review Check

- **Spec coverage:** `bestOrder`, `reduceRemainingQuantity`, `remaining_quantity` init, zero-qty guard, FIFO priority, price priority, level cleanup, duplicate ID, overfill/zero-fill/missing-ID, and `uint64_t` max quantity are all covered.
- **Placeholders:** None; all helper code, test cases, and commands are complete and runnable.
- **Type consistency:** Uses exact names from `order_book.hpp` (`OrderBook`, `RestingOrder`, `OrderNode`, `PriceLevel`, `OrderId`, `PriceTicks`, `Quantity`, `SeqNo`, `Side::buy`, `Side::sell`, `bestOrder`, `reduceRemainingQuantity`, `addOrder`, `removeOrder`).
