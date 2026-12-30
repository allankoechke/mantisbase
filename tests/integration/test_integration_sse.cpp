#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <soci/soci.h>
#include <trantor/net/EventLoopThread.h>
#include <trantor/net/TcpClient.h>
#include <trantor/net/InetAddress.h>
#include <chrono>
#include <future>
#include <format>
#include <mutex>
#include <thread>
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_config.h"
#include "../common/test_http_client.h"

namespace {

std::optional<nlohmann::json> parseSseConnectedEvent(const std::string &buffer) {
    const auto eventPos = buffer.find("event: connected");
    if (eventPos == std::string::npos) {
        return std::nullopt;
    }

    const auto dataPos = buffer.find("data: ", eventPos);
    if (dataPos == std::string::npos) {
        return std::nullopt;
    }

    const auto lineEnd = buffer.find('\n', dataPos);
    if (lineEnd == std::string::npos) {
        return std::nullopt;
    }

    std::string jsonStr = buffer.substr(dataPos + 6, lineEnd - dataPos - 6);
    if (!jsonStr.empty() && jsonStr.back() == '\r') {
        jsonStr.pop_back();
    }

    try {
        return nlohmann::json::parse(jsonStr);
    } catch (const nlohmann::json::exception &) {
        return std::nullopt;
    }
}

class ScopedSseConnection {
public:
    ScopedSseConnection(int port, std::string path)
        : port_(port), path_(std::move(path)) {
        loopThread_.run();
        auto *loop = loopThread_.getLoop();

        trantor::InetAddress addr("127.0.0.1", static_cast<uint16_t>(port_));
        tcpClient_ = std::make_shared<trantor::TcpClient>(loop, addr, "sseIntegrationTest");

        tcpClient_->setConnectionCallback([this](const trantor::TcpConnectionPtr &conn) {
            if (conn->connected()) {
                const auto request = std::format(
                    "GET {} HTTP/1.1\r\n"
                    "Host: 127.0.0.1:{}\r\n"
                    "Accept: text/event-stream\r\n"
                    "Connection: keep-alive\r\n\r\n",
                    path_, port_);
                conn->send(request);
            } else {
                connection_.reset();
            }
        });

        tcpClient_->setMessageCallback([this](const trantor::TcpConnectionPtr &conn,
                                              trantor::MsgBuffer *buf) {
            std::lock_guard lock(bufferMutex_);
            buffer_.append(buf->peek(), buf->readableBytes());
            buf->retrieveAll();

            if (connected_.has_value()) {
                return;
            }

            if (buffer_.find("\r\n\r\n") == std::string::npos) {
                return;
            }

            if (auto parsed = parseSseConnectedEvent(buffer_); parsed.has_value() && parsed->contains("client_id")) {
                connected_ = std::move(*parsed);
                client_id_ = (*connected_)["client_id"].get<std::string>();
                readyPromise_.set_value();
            }

            if (buffer_.size() > 65536) {
                conn->shutdown();
            }
        });

        tcpClient_->connect();
        readyFuture_ = readyPromise_.get_future();
    }

    bool waitForConnected(std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
        return readyFuture_.wait_for(timeout) == std::future_status::ready;
    }

    [[nodiscard]] std::string snapshot() const {
        std::lock_guard lock(bufferMutex_);
        return buffer_;
    }

    bool waitUntilContains(const std::string &needle,
                           std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            if (snapshot().find(needle) != std::string::npos)
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return snapshot().find(needle) != std::string::npos;
    }

    [[nodiscard]] const std::string &clientId() const { return client_id_; }

    [[nodiscard]] const nlohmann::json &connectedPayload() const {
        if (connected_.has_value()) {
            return *connected_;
        }
        return empty_connected_;
    }

    void close() {
        if (closed_) {
            return;
        }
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
    trantor::TcpConnectionPtr connection_;
    std::string buffer_;
    mutable std::mutex bufferMutex_;
    std::string client_id_;
    std::optional<nlohmann::json> connected_;
    nlohmann::json empty_connected_{nlohmann::json::object()};
    std::promise<void> readyPromise_;
    std::future<void> readyFuture_;
    bool closed_{false};
};

nlohmann::json parseApiData(const std::string &body) {
    const auto envelope = nlohmann::json::parse(body);
    return envelope.value("data", nlohmann::json::object());
}

} // namespace

class IntegrationSSETest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        port = getPort();
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        createTestEntity();
        createAuthOnlyEntity();
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "sse_test_items", adminToken);
        TestHelpers::cleanupTestEntity(*client, "sse_auth_items", adminToken);
        TestHelpers::cleanupTestEntity(*client, "hidden_notes", adminToken);
        TestHelpers::cleanupTestEntity(*client, "rebuild_rt_items", adminToken);
        TestHelpers::cleanupTestEntity(*client, "sse_json_docs", adminToken);
        TestHelpers::cleanupTestEntity(*client, "sse_bad_json", adminToken);
        TestHelpers::cleanupTestEntity(*client, "sse_owned", adminToken);
        TestHelpers::cleanupTestEntity(*client, "sse_owners", adminToken);
        MbServerFixture::TearDown();
    }

    void createTestEntity() {
        if (adminToken.empty()) return;

        const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

        const nlohmann::json schema = {
            {"name", "sse_test_items"},
            {"type", "base"},
            {"rules", TestHelpers::publicAccessRules()},
            {
                "fields", nlohmann::json::array({
                    {{"name", "title"}, {"type", "string"}, {"required", true}}
                })
            }
        };

        client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    }

    void createAuthOnlyEntity() {
        if (adminToken.empty()) return;

        const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
        const nlohmann::json rules = {
            {"list", {{"mode", "auth"}}},
            {"get", {{"mode", "auth"}}},
            {"add", {{"mode", "auth"}}},
            {"update", {{"mode", "auth"}}},
            {"delete", {{"mode", "auth"}}}
        };

        const nlohmann::json schema = {
            {"name", "sse_auth_items"},
            {"type", "base"},
            {"rules", rules},
            {
                "fields", nlohmann::json::array({
                    {{"name", "title"}, {"type", "string"}, {"required", true}}
                })
            }
        };

        client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    int port{0};
};

TEST_F(IntegrationSSETest, SSEEndpointRejects400OnInvalidTopic) {
    auto res = client->Get("/api/v1/realtime?topics=nonexistent_entity");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 400);
    EXPECT_NE(res->status, 503);
}

TEST_F(IntegrationSSETest, SSEGuestConnectReceivesRtSseClientId) {
    ScopedSseConnection sse(port, "/api/v1/realtime");
    ASSERT_TRUE(sse.waitForConnected());
    EXPECT_TRUE(sse.clientId().starts_with("rt_sse_"));
    EXPECT_TRUE(sse.connectedPayload()["topics"].is_array());
    EXPECT_TRUE(sse.connectedPayload()["topics"].empty());
}

TEST_F(IntegrationSSETest, SSEConnectWithPublicTopicsIncludesGrantedTopics) {
    ScopedSseConnection sse(port, "/api/v1/realtime?topics=sse_test_items");
    ASSERT_TRUE(sse.waitForConnected());
    EXPECT_TRUE(sse.clientId().starts_with("rt_sse_"));

    const auto &topics = sse.connectedPayload()["topics"];
    ASSERT_TRUE(topics.is_array());
    ASSERT_EQ(topics.size(), 1);
    EXPECT_EQ(topics[0].get<std::string>(), "sse_test_items");
}

TEST_F(IntegrationSSETest, SSEPostUpdateReturns404ForUnknownSession) {
    nlohmann::json body = {
        {"client_id", "nonexistent_session_id"},
        {"topics", nlohmann::json::array({"sse_test_items"})}
    };

    auto res = client->Post("/api/v1/realtime",
                            TestHttp::Headers{{"Authorization", "Bearer " + adminToken}},
                            body.dump(), "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 404);
}

TEST_F(IntegrationSSETest, SSEPostSubscribeUpgradesGuestAuth) {
    ScopedSseConnection sse(port, "/api/v1/realtime");
    ASSERT_TRUE(sse.waitForConnected());
    ASSERT_FALSE(sse.clientId().empty());

    nlohmann::json body = {
        {"client_id", sse.clientId()},
        {"topics", nlohmann::json::array({"sse_test_items"})}
    };

    auto res = client->Post("/api/v1/realtime",
                            TestHttp::Headers{{"Authorization", "Bearer " + adminToken}},
                            body.dump(), "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);

    const auto data = parseApiData(res->body);
    EXPECT_EQ(data["client_id"].get<std::string>(), sse.clientId());
    ASSERT_TRUE(data["topics"].is_array());
    ASSERT_EQ(data["topics"].size(), 1);
    EXPECT_EQ(data["topics"][0].get<std::string>(), "sse_test_items");
}

TEST_F(IntegrationSSETest, SSEPostMixedTopicsReturnsDeniedForGuest) {
    ScopedSseConnection sse(port, "/api/v1/realtime");
    ASSERT_TRUE(sse.waitForConnected());

    nlohmann::json body = {
        {"client_id", sse.clientId()},
        {"topics", nlohmann::json::array({"sse_test_items", "sse_auth_items"})}
    };

    auto res = client->Post("/api/v1/realtime", TestHttp::Headers{}, body.dump(), "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);

    const auto data = parseApiData(res->body);
    ASSERT_TRUE(data["topics"].is_array());
    ASSERT_EQ(data["topics"].size(), 1);
    EXPECT_EQ(data["topics"][0].get<std::string>(), "sse_test_items");

    ASSERT_TRUE(data["denied"].is_array());
    ASSERT_EQ(data["denied"].size(), 1);
    EXPECT_EQ(data["denied"][0]["topic"].get<std::string>(), "sse_auth_items");
}

TEST_F(IntegrationSSETest, SSEPostAuthSwitchReturns403) {
    ScopedSseConnection sse(port, std::format("/api/v1/realtime?token={}", adminToken));
    ASSERT_TRUE(sse.waitForConnected());

    nlohmann::json claims;
    claims["id"] = "other-admin-id";
    claims["entity"] = "mb_admins";
    const auto otherToken = mantis().auth().createToken(claims, 30 * 60);

    nlohmann::json body = {
        {"client_id", sse.clientId()},
        {"topics", nlohmann::json::array({"sse_test_items"})},
        {"token", otherToken}
    };

    auto res = client->Post("/api/v1/realtime", TestHttp::Headers{}, body.dump(), "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 403);
}

TEST_F(IntegrationSSETest, HiddenFieldIsAbsentFromChangePayload) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "hidden_notes"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "secret"}, {"type", "string"}, {"hidden", true}}
        })}
    };
    auto schemaRes = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(schemaRes != nullptr);
    ASSERT_EQ(schemaRes->status, 201) << schemaRes->body;

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=hidden_notes");
    ASSERT_TRUE(sse.waitForConnected());

    const nlohmann::json record = {{"title", "sse-hidden-title"}, {"secret", "sse-hidden-token"}};
    auto created = client->Post("/api/v1/entities/hidden_notes", headers, record.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_TRUE(sse.waitUntilContains("sse-hidden-title")) << sse.snapshot();
    EXPECT_EQ(sse.snapshot().find("sse-hidden-token"), std::string::npos) << sse.snapshot();
}

TEST_F(IntegrationSSETest, RealtimeInsertAfterSqliteConstraintRebuild) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "rebuild_rt_items"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "code"}, {"type", "string"}}
        })}
    };
    auto schemaRes = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(schemaRes != nullptr);
    ASSERT_EQ(schemaRes->status, 201) << schemaRes->body;

    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_rt_items", headers,
                           nlohmann::json{{"title", "before"}, {"code", "one"}}.dump(),
                           "application/json")->status, 201);

    auto current = client->Get("/api/v1/schemas/rebuild_rt_items", headers);
    ASSERT_TRUE(current != nullptr);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto current_body = nlohmann::json::parse(current->body);
    std::string code_id;
    for (const auto &field: current_body["data"]["schema"]["fields"]) {
        if (field.value("name", "") == "code")
            code_id = field.at("id").get<std::string>();
    }
    ASSERT_FALSE(code_id.empty()) << current->body;

    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({
            {{"id", code_id}, {"unique", true}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/rebuild_rt_items", headers, patch.dump(), "application/json");
    ASSERT_TRUE(updated != nullptr);
    ASSERT_EQ(updated->status, 200) << updated->body;

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=rebuild_rt_items");
    ASSERT_TRUE(sse.waitForConnected());

    auto created = client->Post("/api/v1/entities/rebuild_rt_items", headers,
                                nlohmann::json{{"title", "after-rebuild"}, {"code", "two"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    ASSERT_TRUE(sse.waitUntilContains("after-rebuild")) << sse.snapshot();
}

TEST_F(IntegrationSSETest, SubscriberReceivesHydratedJsonPayload) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "sse_json_docs"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "payload"}, {"type", "json"}}
        })}
    };
    auto schemaRes = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(schemaRes != nullptr);
    ASSERT_EQ(schemaRes->status, 201) << schemaRes->body;

    const std::string marker = "sse-hydrated-json-marker-41c2";
    const std::string blob = marker + std::string(4096, 'y');

    {
        auto created = client->Post("/api/v1/entities/sse_json_docs", headers,
                                    nlohmann::json{{"title", "no-listener"}, {"payload", {{"blob", blob}}}}.dump(),
                                    "application/json");
        ASSERT_TRUE(created != nullptr);
        ASSERT_EQ(created->status, 201) << created->body;
        const auto id = nlohmann::json::parse(created->body)["data"]["id"].get<std::string>();

        if (mantis().dbType() == "sqlite3") {
            const auto sql = mantis().db().session();
            std::string logged;
            *sql << "SELECT COALESCE(old_data, '') || COALESCE(new_data, '') || COALESCE(changed_cols, '') "
                    "FROM mb_change_log WHERE entity = 'sse_json_docs' AND row_id = :id "
                    "ORDER BY id DESC LIMIT 1",
                    soci::use(id), soci::into(logged);
            EXPECT_FALSE(logged.empty());
            EXPECT_EQ(logged.find(marker), std::string::npos) << logged;
            EXPECT_LT(logged.size(), blob.size());
        }
    }

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=sse_json_docs");
    ASSERT_TRUE(sse.waitForConnected());

    auto created = client->Post("/api/v1/entities/sse_json_docs", headers,
                                nlohmann::json{{"title", "with-listener"}, {"payload", {{"blob", blob}}}}.dump(),
                                "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_TRUE(sse.waitUntilContains(marker)) << sse.snapshot();
    EXPECT_NE(sse.snapshot().find("with-listener"), std::string::npos) << sse.snapshot();
}

TEST_F(IntegrationSSETest, MalformedChangeLogJsonDoesNotStallWorker) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "sse_bad_json"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })}
    };
    auto schemaRes = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(schemaRes != nullptr);
    ASSERT_EQ(schemaRes->status, 201) << schemaRes->body;

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=sse_bad_json");
    ASSERT_TRUE(sse.waitForConnected());

    {
        const auto sql = mantis().db().session();
        if (mantis().dbType() == "postgresql")
            *sql << "NOTIFY mb_db_changes, '{not-json'";
        else
            *sql << "INSERT INTO mb_change_log(type, entity, row_id, new_data) "
                    "VALUES ('INSERT', 'sse_bad_json', 'bad-row', '{not-json')";
    }
    mantis().rt().notifyChange();

    auto created = client->Post("/api/v1/entities/sse_bad_json", headers,
                                nlohmann::json{{"title", "after-bad-json"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_TRUE(sse.waitUntilContains("after-bad-json")) << sse.snapshot();
}

TEST_F(IntegrationSSETest, StopWorkerJoinsWithinShortBound) {
    const auto started = std::chrono::steady_clock::now();
    mantis().rt().stopWorker();
    const auto elapsed = std::chrono::steady_clock::now() - started;
    EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 2000);

    mantis().rt().restartWorker();

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=sse_test_items");
    ASSERT_TRUE(sse.waitForConnected());
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/entities/sse_test_items", headers,
                                nlohmann::json{{"title", "after-worker-restart"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    ASSERT_TRUE(sse.waitUntilContains("after-worker-restart")) << sse.snapshot();
}

TEST_F(IntegrationSSETest, EntityChangeIsIsolatedToMatchingTopic) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "sse_other_items"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })}
    };
    auto schemaRes = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(schemaRes != nullptr);
    ASSERT_EQ(schemaRes->status, 201) << schemaRes->body;

    ScopedSseConnection matching(port, "/api/v1/realtime?topics=sse_test_items");
    ScopedSseConnection other(port, "/api/v1/realtime?topics=sse_other_items");
    ASSERT_TRUE(matching.waitForConnected());
    ASSERT_TRUE(other.waitForConnected());

    auto created = client->Post("/api/v1/entities/sse_test_items", headers,
                                nlohmann::json{{"title", "sse-isolated-title"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_TRUE(matching.waitUntilContains("sse-isolated-title")) << matching.snapshot();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    EXPECT_EQ(other.snapshot().find("sse-isolated-title"), std::string::npos) << other.snapshot();

    TestHelpers::cleanupTestEntity(*client, "sse_other_items", adminToken);
}

TEST_F(IntegrationSSETest, RecordRulesFilterEachChange) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const auto post = [&](const std::string &path, const nlohmann::json &body) {
        const auto res = client->Post(path, headers, body.dump(), "application/json");
        EXPECT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 201) << res->body;
        return nlohmann::json::parse(res->body)["data"]["id"].get<std::string>();
    };
    post("/api/v1/schemas", {
        {"name", "sse_owners"}, {"type", "auth"}, {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "name"}, {"type", "string"}, {"required", true}},
            {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
            {{"name", "password"}, {"type", "password"}, {"required", true}}
        })}
    });
    auto rules = TestHelpers::publicAccessRules();
    rules["list"] = rules["get"] = {{"mode", "custom"}, {"expr", "@auth.id == @record.owner_id"}};
    post("/api/v1/schemas", {
        {"name", "sse_owned"}, {"type", "base"}, {"rules", rules},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "owner_id"}, {"type", "string"}}
        })}
    });
    const auto user = [&](const std::string &email) {
        const auto password = TestConfig::getTestPassword();
        const auto id = post("/api/v1/entities/sse_owners", {{"name", email}, {"email", email}, {"password", password}});
        return std::pair{id, TestHelpers::loginUser(*client, "sse_owners", email, password)};
    };
    const auto [alice_id, alice] = user("alice@sse.test");
    const auto [bob_id, bob] = user("bob@sse.test");
    const auto row = post("/api/v1/entities/sse_owned", {{"title", "seed"}, {"owner_id", alice_id}});

    // Refused topics are reported in the `connected` event.
    const auto refused = [&](const std::string &query) {
        ScopedSseConnection sse(port, "/api/v1/realtime?topics=" + query);
        EXPECT_TRUE(sse.waitForConnected());
        const auto payload = sse.connectedPayload();
        EXPECT_TRUE(payload.value("topics", nlohmann::json::array()).empty()) << payload;
        const auto denied = payload.value("denied", nlohmann::json::array());
        return denied.size() == 1 ? denied[0].value("status", 0) : 0;
    };
    EXPECT_EQ(refused("sse_owned"), 401);
    EXPECT_EQ(refused("sse_owned:" + row), 401);
    EXPECT_EQ(refused("sse_owned:" + row + "&token=" + bob), 403);

    ScopedSseConnection list_a(port, "/api/v1/realtime?topics=sse_owned&token=" + alice);
    ScopedSseConnection list_b(port, "/api/v1/realtime?topics=sse_owned&token=" + bob);
    ScopedSseConnection row_a(port, "/api/v1/realtime?topics=sse_owned:" + row + "&token=" + alice);
    ASSERT_TRUE(list_a.waitForConnected());
    ASSERT_TRUE(list_b.waitForConnected());
    ASSERT_TRUE(row_a.waitForConnected());

    const auto rename = [&](const nlohmann::json &body) {
        const auto res = client->Patch("/api/v1/entities/sse_owned/" + row, headers, body.dump(), "application/json");
        ASSERT_TRUE(res != nullptr);
        ASSERT_EQ(res->status, 200) << res->body;
    };
    rename({{"title", "for-alice"}});
    ASSERT_TRUE(list_a.waitUntilContains("for-alice")) << list_a.snapshot();
    ASSERT_TRUE(row_a.waitUntilContains("for-alice")) << row_a.snapshot();

    // The row topic stops delivering once the row belongs to someone else.
    rename({{"title", "for-bob"}, {"owner_id", bob_id}});
    ASSERT_TRUE(list_b.waitUntilContains("for-bob")) << list_b.snapshot();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    EXPECT_EQ(list_b.snapshot().find("for-alice"), std::string::npos) << list_b.snapshot();
    EXPECT_EQ(list_a.snapshot().find("for-bob"), std::string::npos) << list_a.snapshot();
    EXPECT_EQ(row_a.snapshot().find("for-bob"), std::string::npos) << row_a.snapshot();
}

TEST_F(IntegrationSSETest, SSEConnectionCapReturns503) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));

    auto patch = client->Patch("/api/v1/sys/settings/config", headers,
                               nlohmann::json{{"realtimeMaxSseConnections", 1}}.dump(),
                               "application/json");
    ASSERT_TRUE(patch != nullptr);
    ASSERT_EQ(patch->status, 200) << patch->body;

    ScopedSseConnection first(port, "/api/v1/realtime");
    ASSERT_TRUE(first.waitForConnected());

    auto second = client->Get("/api/v1/realtime");
    ASSERT_TRUE(second != nullptr);
    EXPECT_EQ(second->status, 503);

    auto restore = client->Patch("/api/v1/sys/settings/config", headers,
                                 nlohmann::json{{"realtimeMaxSseConnections", 1024}}.dump(),
                                 "application/json");
    ASSERT_TRUE(restore != nullptr);
    EXPECT_EQ(restore->status, 200);
}

namespace {
void rawSql(mb::MantisBase &app, const std::string &statement) {
    const auto sql = app.db().session();
    *sql << statement;
}

/// Backend pid of the realtime worker's LISTEN connection, or 0.
int pgListenerPid(mb::MantisBase &app) {
    const auto sql = app.db().session();
    int pid = 0;
    *sql << "SELECT COALESCE(MAX(pid), 0) FROM pg_stat_activity WHERE datname = current_database() "
            "AND pid <> pg_backend_pid() AND (query = 'SELECT COUNT(*) FROM mb_change_log' "
            "OR query = 'LISTEN mb_db_changes')", soci::into(pid);
    return pid;
}
} // namespace

TEST_F(IntegrationSSETest, PostgresNotifyDeliversWritesFromOutsideTheApi) {
    if (mantis().dbType() != "postgresql")
        GTEST_SKIP() << "LISTEN/NOTIFY is PostgreSQL only.";

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=sse_test_items");
    ASSERT_TRUE(sse.waitForConnected());

    // Raw SQL never calls notifyChange(), so only NOTIFY can deliver these.
    rawSql(mantis(), "INSERT INTO sse_test_items (id, title, created, updated) "
                     "VALUES ('pg-row', 'pg-inserted', now(), now())");
    ASSERT_TRUE(sse.waitUntilContains("pg-inserted")) << sse.snapshot();
    rawSql(mantis(), "UPDATE sse_test_items SET title = 'pg-updated' WHERE id = 'pg-row'");
    ASSERT_TRUE(sse.waitUntilContains("pg-updated")) << sse.snapshot();
    rawSql(mantis(), "DELETE FROM sse_test_items WHERE id = 'pg-row'");
    ASSERT_TRUE(sse.waitUntilContains("delete")) << sse.snapshot();

    // Larger than the 8000-byte NOTIFY limit.
    rawSql(mantis(), "INSERT INTO sse_test_items (id, title, created, updated) "
                     "VALUES ('pg-big', repeat('z', 12000) || 'pg-oversized-tail', now(), now())");
    ASSERT_TRUE(sse.waitUntilContains("pg-oversized-tail")) << sse.snapshot().substr(0, 500);
}

TEST_F(IntegrationSSETest, PostgresWorkerReconnectsAfterConnectionLoss) {
    if (mantis().dbType() != "postgresql")
        GTEST_SKIP() << "LISTEN/NOTIFY is PostgreSQL only.";

    ScopedSseConnection sse(port, "/api/v1/realtime?topics=sse_test_items");
    ASSERT_TRUE(sse.waitForConnected());

    const int before = pgListenerPid(mantis());
    ASSERT_GT(before, 0);
    rawSql(mantis(), std::format("SELECT pg_terminate_backend({})", before));

    int after = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        after = pgListenerPid(mantis());
        if (after > 0 && after != before)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    ASSERT_GT(after, 0);
    ASSERT_NE(after, before);

    rawSql(mantis(), "INSERT INTO sse_test_items (id, title, created, updated) "
                     "VALUES ('pg-again', 'pg-after-reconnect', now(), now())");
    ASSERT_TRUE(sse.waitUntilContains("pg-after-reconnect")) << sse.snapshot();
}
