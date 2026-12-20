#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <format>
#include <future>
#include <string>

#include <trantor/net/EventLoopThread.h>
#include <trantor/net/InetAddress.h>
#include <trantor/net/TcpClient.h>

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

long long sampleLine(const std::string &body, const std::string &sample) {
    const auto pos = body.find(sample);
    if (pos == std::string::npos)
        return -1;
    auto start = pos + sample.size();
    if (start < body.size() && body[start] == ' ')
        ++start;
    return std::stoll(body.substr(start));
}

long long gaugeValue(const std::string &body, const std::string &name) {
    const std::string needle = "\n" + name + " ";
    const auto pos = body.find(needle);
    if (pos == std::string::npos)
        return -1;
    return std::stoll(body.substr(pos + needle.size()));
}

class ScopedSseConnection {
public:
    ScopedSseConnection(int port, std::string path)
        : port_(port), path_(std::move(path)) {
        loopThread_.run();
        auto *loop = loopThread_.getLoop();
        trantor::InetAddress addr("127.0.0.1", static_cast<uint16_t>(port_));
        tcpClient_ = std::make_shared<trantor::TcpClient>(loop, addr, "metricsSse");

        tcpClient_->setConnectionCallback([this](const trantor::TcpConnectionPtr &conn) {
            if (!conn->connected())
                return;
            conn->send(std::format(
                "GET {} HTTP/1.1\r\n"
                "Host: 127.0.0.1:{}\r\n"
                "Accept: text/event-stream\r\n"
                "Connection: keep-alive\r\n\r\n",
                path_, port_));
        });

        tcpClient_->setMessageCallback([this](const trantor::TcpConnectionPtr &, trantor::MsgBuffer *buf) {
            buffer_.append(buf->peek(), buf->readableBytes());
            buf->retrieveAll();
            if (ready_.load())
                return;
            if (buffer_.find("event: connected") != std::string::npos) {
                ready_.store(true);
                readyPromise_.set_value();
            }
        });

        tcpClient_->connect();
        readyFuture_ = readyPromise_.get_future();
    }

    bool waitForConnected(std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
        return readyFuture_.wait_for(timeout) == std::future_status::ready;
    }

    void close() {
        if (closed_)
            return;
        closed_ = true;
        if (auto *loop = loopThread_.getLoop()) {
            std::promise<void> done;
            auto doneFuture = done.get_future();
            loop->runInLoop([this, &done]() {
                if (tcpClient_) {
                    tcpClient_->disconnect();
                    tcpClient_.reset();
                }
                done.set_value();
            });
            doneFuture.wait_for(std::chrono::seconds(2));
        }
    }

    ~ScopedSseConnection() { close(); }

private:
    int port_{0};
    std::string path_;
    trantor::EventLoopThread loopThread_;
    std::shared_ptr<trantor::TcpClient> tcpClient_;
    std::string buffer_;
    std::promise<void> readyPromise_;
    std::future<void> readyFuture_;
    std::atomic<bool> ready_{false};
    bool closed_{false};
};

class IntegrationMetricsTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
    }

    void TearDown() override {
        client.reset();
        MbServerFixture::TearDown();
    }

    std::unique_ptr<TestHttp::Client> client;
};

} // namespace

TEST_F(IntegrationMetricsTest, DisabledRouteIsNotFound) {
    EnvGuard env("MB_METRICS");
    env.unset();

    auto missing = client->Get("/api/v1/metrics");
    ASSERT_TRUE(missing != nullptr);
    EXPECT_EQ(missing->status, 404);
    EXPECT_NE(missing->body.find("Not found"), std::string::npos);

    env.set("0");
    auto off = client->Get("/api/v1/metrics");
    ASSERT_TRUE(off != nullptr);
    EXPECT_EQ(off->status, 404);
}

TEST_F(IntegrationMetricsTest, LocalhostScrapeShowsSseConnections) {
    EnvGuard env("MB_METRICS");
    env.set("1");

    auto before = client->Get("/api/v1/metrics");
    ASSERT_TRUE(before != nullptr);
    ASSERT_EQ(before->status, 200) << before->body;
    EXPECT_NE(before->header("content-type").find("text/plain"), std::string::npos);
    EXPECT_NE(before->body.find("sse_connections"), std::string::npos);
    const auto before_count = gaugeValue(before->body, "mantisbase_sse_connections");
    ASSERT_GE(before_count, 0);

    ScopedSseConnection sse(getPort(), "/api/v1/realtime");
    ASSERT_TRUE(sse.waitForConnected()) << "SSE client did not receive the connected event";

    auto after = client->Get("/api/v1/metrics");
    ASSERT_TRUE(after != nullptr);
    ASSERT_EQ(after->status, 200) << after->body;
    const auto after_count = gaugeValue(after->body, "mantisbase_sse_connections");
    EXPECT_GT(after_count, before_count);

    sse.close();
}

TEST_F(IntegrationMetricsTest, HttpRequestsRecordStatusAndDuration) {
    EnvGuard env("MB_METRICS");
    env.set("1");

    auto listed = client->Get("/api/v1/metrics");
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    EXPECT_NE(listed->body.find("mantisbase_http_requests_total"), std::string::npos);
    EXPECT_NE(listed->body.find("mantisbase_http_request_duration_seconds"), std::string::npos);
    EXPECT_EQ(listed->body.find("route=\"/api/v1/metrics\""), std::string::npos);

    const auto admin = TestHelpers::createTestAdminToken(*client, mantis());
    ASSERT_FALSE(admin.empty());
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + admin}};
    const nlohmann::json schema = {
        {"name", "metrics_items"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })}
    };
    auto created_schema = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created_schema != nullptr);
    ASSERT_EQ(created_schema->status, 201) << created_schema->body;

    auto created = client->Post("/api/v1/entities/metrics_items", headers,
                                nlohmann::json{{"title", "measured"}}.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    const auto id = nlohmann::json::parse(created->body)["data"]["id"].get<std::string>();

    const std::string route = "/api/v1/entities/:entity_name/:id";
    const std::string ok = "mantisbase_http_requests_total{method=\"GET\",status=\"200\",route=\"" + route + "\"}";
    const std::string missing = "mantisbase_http_requests_total{method=\"GET\",status=\"404\",route=\"" + route + "\"}";
    const std::string hist = "mantisbase_http_request_duration_seconds_count{method=\"GET\",route=\"" + route + "\"}";

    auto before = client->Get("/api/v1/metrics");
    ASSERT_TRUE(before != nullptr);
    ASSERT_EQ(before->status, 200) << before->body;
    const auto ok_before = sampleLine(before->body, ok);
    const auto missing_before = sampleLine(before->body, missing);
    const auto hist_before = sampleLine(before->body, hist);

    auto read = client->Get("/api/v1/entities/metrics_items/" + id, headers);
    ASSERT_TRUE(read != nullptr);
    ASSERT_EQ(read->status, 200) << read->body;
    auto absent = client->Get("/api/v1/entities/metrics_items/missing-row", headers);
    ASSERT_TRUE(absent != nullptr);
    ASSERT_EQ(absent->status, 404) << absent->body;

    auto after = client->Get("/api/v1/metrics");
    ASSERT_TRUE(after != nullptr);
    ASSERT_EQ(after->status, 200) << after->body;
    EXPECT_EQ(sampleLine(after->body, ok), (ok_before < 0 ? 0 : ok_before) + 1);
    EXPECT_EQ(sampleLine(after->body, missing), (missing_before < 0 ? 0 : missing_before) + 1);
    EXPECT_EQ(sampleLine(after->body, hist), (hist_before < 0 ? 0 : hist_before) + 2);
    EXPECT_EQ(after->body.find(id), std::string::npos);
    EXPECT_EQ(after->body.find("route=\"/api/v1/metrics\""), std::string::npos);

    client->Delete("/api/v1/schemas/metrics_items", headers);
}
