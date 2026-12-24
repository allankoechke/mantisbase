#include <gtest/gtest.h>

#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

#include "mantisbase/utils/snowflake.hpp"

TEST(Snowflake, ConcurrentNextIdIsUnique) {
    Snowflake<1534832906275L> ids;
    ids.init(1, 1);

    constexpr int thread_count = 4;
    constexpr int ids_per_thread = 5000;
    std::mutex mu;
    std::unordered_set<int64_t> seen;
    std::vector<std::thread> threads;
    seen.reserve(static_cast<size_t>(thread_count * ids_per_thread));

    for (int t = 0; t < thread_count; ++t) {
        threads.emplace_back([&]() {
            for (int i = 0; i < ids_per_thread; ++i) {
                const auto id = ids.nextID();
                std::lock_guard lock(mu);
                EXPECT_TRUE(seen.insert(id).second) << "duplicate snowflake id " << id;
            }
        });
    }

    for (auto &thread : threads) {
        thread.join();
    }

    EXPECT_EQ(seen.size(), static_cast<size_t>(thread_count * ids_per_thread));
}
