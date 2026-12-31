#include <gtest/gtest.h>

#include <atomic>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <drogon/HttpResponse.h>
#include <trantor/net/AsyncStream.h>

#include "mantisbase/core/sse.h"

namespace {
    struct StreamStats {
        std::atomic<bool> closed{false};
        std::atomic<int> closes{0};
    };

    class FakeAsyncStream final : public trantor::AsyncStream {
    public:
        explicit FakeAsyncStream(std::shared_ptr<StreamStats> stats) : stats_(std::move(stats)) {}

        bool send(const char *, size_t) override { return !stats_->closed.load(); }

        void close() override {
            stats_->closed.store(true);
            stats_->closes.fetch_add(1);
        }

    private:
        std::shared_ptr<StreamStats> stats_;
    };
}

TEST(SSESession, ConcurrentCloseClosesTheStreamOnce) {
    auto stats = std::make_shared<StreamStats>();
    auto stream = std::make_unique<drogon::ResponseStream>(
        trantor::AsyncStreamPtr(new FakeAsyncStream(stats)));
    mb::MbSSESession session("sse-close", {"posts"}, std::move(stream));

    constexpr int kThreads = 8;
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int i = 0; i < kThreads; ++i) {
        threads.emplace_back([&session, i] {
            if (i % 2 == 0)
                (void) session.sendRaw("event: ping\ndata: {}\n\n");
            session.close();
        });
    }
    for (auto &thread : threads)
        thread.join();

    EXPECT_FALSE(session.isActive());
    EXPECT_FALSE(session.sendRaw("event: ping\ndata: {}\n\n"));
    EXPECT_EQ(stats->closes.load(), 1);
}
