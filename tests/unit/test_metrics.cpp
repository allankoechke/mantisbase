#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "mantisbase/core/database.h"
#include "mantisbase/core/metrics.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"

namespace {

class EnvGuard {
public:
    explicit EnvGuard(const char *key)
        : key_(key), previous_(mb::getEnvOrDefault(key, "")) {}

    ~EnvGuard() {
        if (previous_.empty())
            TestHelpers::setEnvVar(key_.c_str());
        else
            TestHelpers::setEnvVar(key_.c_str(), previous_);
    }

    void set(const std::string &value) const { TestHelpers::setEnvVar(key_.c_str(), value); }
    void unset() const { TestHelpers::setEnvVar(key_.c_str()); }

private:
    std::string key_;
    std::string previous_;
};

class SqlQueryCapture {
public:
    SqlQueryCapture() { mb::detail::setSqlQueryCapture(&queries_); }
    ~SqlQueryCapture() { mb::detail::setSqlQueryCapture(nullptr); }

    SqlQueryCapture(const SqlQueryCapture &) = delete;
    SqlQueryCapture &operator=(const SqlQueryCapture &) = delete;

    [[nodiscard]] bool anyQueryContains(const std::string &needle) const {
        for (const auto &query: queries_) {
            if (query.find(needle) != std::string::npos)
                return true;
        }
        return false;
    }

    [[nodiscard]] bool empty() const { return queries_.empty(); }

private:
    std::vector<std::string> queries_;
};

std::string sampleToken(const std::string &body, const std::string &name) {
    const std::string needle = "\n" + name + " ";
    const auto pos = body.find(needle);
    if (pos == std::string::npos)
        return {};
    const auto start = pos + needle.size();
    const auto end = body.find('\n', start);
    return body.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

} // namespace

TEST(MetricsPeer, LoopbackAddresses) {
    EXPECT_TRUE(mb::metricsPeerIsLoopback("127.0.0.1"));
    EXPECT_TRUE(mb::metricsPeerIsLoopback("127.1.2.3"));
    EXPECT_TRUE(mb::metricsPeerIsLoopback("::1"));
    EXPECT_TRUE(mb::metricsPeerIsLoopback("::ffff:127.0.0.1"));
    EXPECT_FALSE(mb::metricsPeerIsLoopback("10.0.0.8"));
    EXPECT_FALSE(mb::metricsPeerIsLoopback("192.168.1.1"));
    EXPECT_FALSE(mb::metricsPeerIsLoopback(""));
}

TEST_F(MbAppFixture, MetricsOffUnlessEnabled) {
    EnvGuard env("MB_METRICS");
    env.unset();
    EXPECT_FALSE(mantis().metricsEnabled());
    EXPECT_FALSE(mb::metricsEnabled(mantis()));

    env.set("1");
    EXPECT_TRUE(mb::metricsEnabled(mantis()));

    env.set("off");
    EXPECT_FALSE(mb::metricsEnabled(mantis()));
}

TEST_F(MbAppFixture, RenderMetricsDoesNotQueryTheDatabase) {
    SqlQueryCapture capture;
    const auto body = mb::renderMetrics(mantis());

    EXPECT_TRUE(capture.empty());
    EXPECT_FALSE(capture.anyQueryContains("SELECT"));
    EXPECT_FALSE(capture.anyQueryContains("PRAGMA"));
    EXPECT_NE(body.find("sse_connections"), std::string::npos);
    EXPECT_EQ(sampleToken(body, "mantisbase_pool_size"), std::to_string(mantis().poolSize()));
    EXPECT_NE(body.find("mantisbase_database_info{type=\"" + mantis().dbType() + "\"} 1"), std::string::npos);
    EXPECT_NE(body.find("mantisbase_pool_checkout_wait_seconds"), std::string::npos);
    EXPECT_NE(body.find("mantisbase_change_log_rows"), std::string::npos);

    const auto bcrypt_before = sampleToken(body, "mantisbase_bcrypt_seconds");
    mb::metricsAddBcrypt(1'000'000'000);
    const auto after = mb::renderMetrics(mantis());
    EXPECT_NE(sampleToken(after, "mantisbase_bcrypt_seconds"), bcrypt_before);

    const auto checkouts_before = sampleToken(body, "mantisbase_pool_checkouts");
    mb::metricsAddPoolCheckout(0);
    const auto checkouts = mb::renderMetrics(mantis());
    EXPECT_NE(sampleToken(checkouts, "mantisbase_pool_checkouts"), checkouts_before);
}
