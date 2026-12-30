#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <string>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

namespace {

/// Enables the rate limiter for one scope. The limiter keeps its counters for
/// the life of the process, so each test speaks for its own forwarded address.
class ScopedRateLimit {
public:
    ScopedRateLimit() {
        TestHelpers::setEnvVar("MB_DISABLE_RATE_LIMIT");
        TestHelpers::setEnvVar("MB_TRUSTED_PROXIES", "127.0.0.1");
    }

    ~ScopedRateLimit() {
        TestHelpers::setEnvVar("MB_TRUSTED_PROXIES");
        TestHelpers::setEnvVar("MB_DISABLE_RATE_LIMIT", "1");
    }

    ScopedRateLimit(const ScopedRateLimit &) = delete;
    ScopedRateLimit &operator=(const ScopedRateLimit &) = delete;
};

} // namespace

class IntegrationRateLimitTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
    }

    std::unique_ptr<TestHttp::Response> login(const std::string &ip) {
        const nlohmann::json body = {{"identity", "nobody@ratelimit.test"}, {"password", "wrong-password"}};
        return client->Post("/api/v1/sys/admins/login", {{"X-Forwarded-For", ip}}, body.dump(), "application/json");
    }

    std::unique_ptr<TestHttp::Client> client;
};

TEST_F(IntegrationRateLimitTest, SixthLoginInAWindowReturns429) {
    const std::string ip = "203.0.113.10";
    {
        ScopedRateLimit enabled;
        ASSERT_EQ(mb::getEnvOrDefault("MB_DISABLE_RATE_LIMIT", ""), "");

        for (int i = 0; i < 5; ++i) {
            const auto res = login(ip);
            ASSERT_TRUE(res && *res);
            EXPECT_NE(res->status, 429) << res->body;
            EXPECT_EQ(res->header("X-RateLimit-Limit"), "5");
            EXPECT_EQ(res->header("X-RateLimit-Remaining"), std::to_string(4 - i));
        }

        const auto limited = login(ip);
        ASSERT_TRUE(limited && *limited);
        EXPECT_EQ(limited->status, 429) << limited->body;
        EXPECT_EQ(limited->header("X-RateLimit-Limit"), "5");
        EXPECT_EQ(limited->header("X-RateLimit-Remaining"), "0");
        EXPECT_FALSE(limited->header("X-RateLimit-Reset").empty());
        ASSERT_FALSE(limited->header("Retry-After").empty());
        const int retry_after = std::stoi(limited->header("Retry-After"));
        EXPECT_GT(retry_after, 0);
        EXPECT_LE(retry_after, 61);

        const auto body = nlohmann::json::parse(limited->body);
        EXPECT_EQ(body["status"], 429);
        EXPECT_NE(body.value("error", "").find("Rate limit exceeded"), std::string::npos);

        // Another client keeps its own budget.
        const auto other = login("203.0.113.11");
        ASSERT_TRUE(other && *other);
        EXPECT_NE(other->status, 429) << other->body;
        EXPECT_EQ(other->header("X-RateLimit-Remaining"), "4");
    }

    const auto bypassed = login(ip);
    ASSERT_TRUE(bypassed && *bypassed);
    EXPECT_NE(bypassed->status, 429) << bypassed->body;
    EXPECT_TRUE(bypassed->header("X-RateLimit-Limit").empty());
}
