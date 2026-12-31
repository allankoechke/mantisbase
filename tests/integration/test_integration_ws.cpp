#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <drogon/WebSocketClient.h>
#include <trantor/net/EventLoopThread.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_config.h"
#include "../common/test_http_client.h"

class IntegrationWSTest : public MbServerFixture {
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
        TestHelpers::cleanupTestEntity(*client, "ws_test_items", adminToken);
        TestHelpers::cleanupTestEntity(*client, "ws_auth_items", adminToken);
        MbServerFixture::TearDown();
    }

    void createTestEntity() {
        if (adminToken.empty()) return;

        const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

        const nlohmann::json schema = {
            {"name", "ws_test_items"},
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
            {"name", "ws_auth_items"},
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

struct ScopedWebSocketClient {
    trantor::EventLoopThread loopThread;
    drogon::WebSocketClientPtr client;

    explicit ScopedWebSocketClient(const std::string& url) {
        loopThread.run();
        client = drogon::WebSocketClient::newWebSocketClient(url, loopThread.getLoop());
    }

    void shutdown() {
        if (!client) {
            return;
        }

        if (auto* loop = loopThread.getLoop()) {
            std::promise<void> done;
            auto doneFuture = done.get_future();
            loop->runInLoop([this, &done]() {
                client->setMessageHandler(
                    [](std::string&&, const drogon::WebSocketClientPtr&,
                       const drogon::WebSocketMessageType&) {});
                client->setConnectionClosedHandler(
                    [](const drogon::WebSocketClientPtr&) {});
                client->stop();
                client.reset();
                done.set_value();
            });
            doneFuture.wait();
        } else {
            client->stop();
            client.reset();
        }
    }

    ~ScopedWebSocketClient() { shutdown(); }
};

TEST_F(IntegrationWSTest, WebSocketGuestConnectReceivesClientId) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> welcomePromise;
    auto welcomeFuture = welcomePromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath("/api/v1/realtime/ws");

    wsClient->connectToServer(
        req,
        [&welcomePromise, &promiseSet](drogon::ReqResult result,
                              const drogon::HttpResponsePtr &,
                              const drogon::WebSocketClientPtr &wsPtr) {
            ASSERT_EQ(result, drogon::ReqResult::Ok);

            wsPtr->setMessageHandler(
                [&welcomePromise, &promiseSet](const std::string &msg,
                                     const drogon::WebSocketClientPtr &,
                                     const drogon::WebSocketMessageType &type) {
                    if (type == drogon::WebSocketMessageType::Text && !promiseSet) {
                        promiseSet = true;
                        welcomePromise.set_value(msg);
                    }
                });
        });

    ASSERT_EQ(welcomeFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);

    const auto parsed = nlohmann::json::parse(welcomeFuture.get());
    EXPECT_EQ(parsed["type"], "connected");
    EXPECT_TRUE(parsed["client_id"].get<std::string>().starts_with("rt_ws_"));
    EXPECT_TRUE(parsed["topics"].is_array());
}

TEST_F(IntegrationWSTest, WebSocketInvalidTokenConnectsAsGuest) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> welcomePromise;
    auto welcomeFuture = welcomePromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath("/api/v1/realtime/ws?token=invalid.token.here");

    wsClient->connectToServer(
        req,
        [&welcomePromise, &promiseSet](drogon::ReqResult result,
                              const drogon::HttpResponsePtr &,
                              const drogon::WebSocketClientPtr &wsPtr) {
            ASSERT_EQ(result, drogon::ReqResult::Ok);
            wsPtr->setMessageHandler(
                [&welcomePromise, &promiseSet](const std::string &msg,
                                     const drogon::WebSocketClientPtr &,
                                     const drogon::WebSocketMessageType &type) {
                    if (type == drogon::WebSocketMessageType::Text && !promiseSet) {
                        promiseSet = true;
                        welcomePromise.set_value(msg);
                    }
                });
        });

    ASSERT_EQ(welcomeFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    const auto parsed = nlohmann::json::parse(welcomeFuture.get());
    EXPECT_EQ(parsed["type"], "connected");
}

TEST_F(IntegrationWSTest, WebSocketGuestSubscribePublicTopic) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> subPromise;
    auto subFuture = subPromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath("/api/v1/realtime/ws");

    wsClient->setMessageHandler(
        [&subPromise, &promiseSet, wsClient](
            const std::string &msg,
            const drogon::WebSocketClientPtr &,
            const drogon::WebSocketMessageType &type) {
            if (type != drogon::WebSocketMessageType::Text)
                return;

            auto parsed = nlohmann::json::parse(msg);
            if (parsed["type"] == "connected") {
                nlohmann::json sub = {
                    {"type", "subscribe"},
                    {"topics", {"ws_test_items"}}
                };
                wsClient->getConnection()->send(sub.dump());
            } else if (parsed["type"] == "subscribed" && !promiseSet) {
                promiseSet = true;
                subPromise.set_value(msg);
            }
        });

    wsClient->connectToServer(
        req,
        [](drogon::ReqResult result,
           const drogon::HttpResponsePtr &,
           const drogon::WebSocketClientPtr &) {
            ASSERT_EQ(result, drogon::ReqResult::Ok);
        });

    ASSERT_EQ(subFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);

    const auto parsed = nlohmann::json::parse(subFuture.get());
    EXPECT_EQ(parsed["type"], "subscribed");
    ASSERT_TRUE(parsed["topics"].is_array());
    EXPECT_EQ(parsed["topics"].size(), 1u);
    EXPECT_TRUE(parsed["denied"].is_array());
}

TEST_F(IntegrationWSTest, WebSocketGuestSubscribeAuthTopicDenied) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> subPromise;
    auto subFuture = subPromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath("/api/v1/realtime/ws");

    wsClient->setMessageHandler(
        [&subPromise, &promiseSet, wsClient](
            const std::string &msg,
            const drogon::WebSocketClientPtr &,
            const drogon::WebSocketMessageType &type) {
            if (type != drogon::WebSocketMessageType::Text)
                return;

            auto parsed = nlohmann::json::parse(msg);
            if (parsed["type"] == "connected") {
                nlohmann::json sub = {
                    {"type", "subscribe"},
                    {"topics", {"ws_auth_items"}}
                };
                wsClient->getConnection()->send(sub.dump());
            } else if (parsed["type"] == "subscribed" && !promiseSet) {
                promiseSet = true;
                subPromise.set_value(msg);
            }
        });

    wsClient->connectToServer(
        req,
        [](drogon::ReqResult result,
           const drogon::HttpResponsePtr &,
           const drogon::WebSocketClientPtr &) {
            ASSERT_EQ(result, drogon::ReqResult::Ok);
        });

    ASSERT_EQ(subFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);

    const auto parsed = nlohmann::json::parse(subFuture.get());
    EXPECT_EQ(parsed["type"], "subscribed");
    EXPECT_TRUE(parsed["topics"].empty());
    ASSERT_TRUE(parsed["denied"].is_array());
    EXPECT_EQ(parsed["denied"].size(), 1u);
}

TEST_F(IntegrationWSTest, WebSocketConnectsAndReceivesWelcome) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> welcomePromise;
    auto welcomeFuture = welcomePromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath(std::format("/api/v1/realtime/ws?token={}", adminToken));

    wsClient->connectToServer(
        req,
        [&welcomePromise, &promiseSet](drogon::ReqResult result,
                              const drogon::HttpResponsePtr &,
                              const drogon::WebSocketClientPtr &wsPtr) {
            if (result != drogon::ReqResult::Ok) {
                if (!promiseSet) {
                    promiseSet = true;
                    welcomePromise.set_value("");
                }
                return;
            }

            wsPtr->setMessageHandler(
                [&welcomePromise, &promiseSet](const std::string &msg,
                                     const drogon::WebSocketClientPtr &,
                                     const drogon::WebSocketMessageType &type) {
                    if (type == drogon::WebSocketMessageType::Text && !promiseSet) {
                        promiseSet = true;
                        welcomePromise.set_value(msg);
                    }
                });
        });

    ASSERT_EQ(welcomeFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);

    const auto welcomeMsg = welcomeFuture.get();
    ASSERT_FALSE(welcomeMsg.empty());

    const auto parsed = nlohmann::json::parse(welcomeMsg);
    EXPECT_EQ(parsed["type"], "connected");
    EXPECT_TRUE(parsed.contains("client_id"));
}

TEST_F(IntegrationWSTest, WebSocketPingPong) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> pongPromise;
    auto pongFuture = pongPromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath(std::format("/api/v1/realtime/ws?token={}", adminToken));

    wsClient->connectToServer(
        req,
        [&pongPromise, &promiseSet](drogon::ReqResult result,
                              const drogon::HttpResponsePtr &,
                              const drogon::WebSocketClientPtr &wsPtr) {
            if (result != drogon::ReqResult::Ok) {
                if (!promiseSet) {
                    promiseSet = true;
                    pongPromise.set_value("");
                }
                return;
            }

            wsPtr->setMessageHandler(
                [&pongPromise, &promiseSet, wsPtr](
                    const std::string &msg,
                    const drogon::WebSocketClientPtr &,
                    const drogon::WebSocketMessageType &type) {
                    if (type != drogon::WebSocketMessageType::Text)
                        return;

                    auto parsed = nlohmann::json::parse(msg);
                    if (parsed["type"] == "connected") {
                        nlohmann::json ping = {{"type", "ping"}};
                        wsPtr->getConnection()->send(ping.dump());
                    } else if (parsed["type"] == "pong" && !promiseSet) {
                        promiseSet = true;
                        pongPromise.set_value(msg);
                    }
                });
        });

    ASSERT_EQ(pongFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    ASSERT_FALSE(pongFuture.get().empty());
}

TEST_F(IntegrationWSTest, WebSocketSubscribeAck) {
    ScopedWebSocketClient ws(std::format("ws://127.0.0.1:{}", port));
    auto& wsClient = ws.client;

    std::promise<std::string> subPromise;
    auto subFuture = subPromise.get_future();
    bool promiseSet = false;

    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath(std::format("/api/v1/realtime/ws?token={}", adminToken));

    wsClient->connectToServer(
        req,
        [&subPromise, &promiseSet](drogon::ReqResult result,
                              const drogon::HttpResponsePtr &,
                              const drogon::WebSocketClientPtr &wsPtr) {
            if (result != drogon::ReqResult::Ok) {
                if (!promiseSet) {
                    promiseSet = true;
                    subPromise.set_value("");
                }
                return;
            }

            wsPtr->setMessageHandler(
                [&subPromise, &promiseSet, wsPtr](
                    const std::string &msg,
                    const drogon::WebSocketClientPtr &,
                    const drogon::WebSocketMessageType &type) {
                    if (type != drogon::WebSocketMessageType::Text)
                        return;

                    auto parsed = nlohmann::json::parse(msg);
                    if (parsed["type"] == "connected") {
                        nlohmann::json sub = {
                            {"type", "subscribe"},
                            {"topics", {"ws_test_items"}}
                        };
                        wsPtr->getConnection()->send(sub.dump());
                    } else if (parsed["type"] == "subscribed" && !promiseSet) {
                        promiseSet = true;
                        subPromise.set_value(msg);
                    }
                });
        });

    ASSERT_EQ(subFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);

    const auto parsed = nlohmann::json::parse(subFuture.get());
    EXPECT_EQ(parsed["type"], "subscribed");
    EXPECT_TRUE(parsed["topics"].is_array());
}

TEST_F(IntegrationWSTest, WebSocketReceivesChangeOnlyForMatchingTopic) {
    ScopedWebSocketClient matching(std::format("ws://127.0.0.1:{}", port));
    ScopedWebSocketClient other(std::format("ws://127.0.0.1:{}", port));

    std::promise<std::string> changePromise;
    auto changeFuture = changePromise.get_future();
    std::atomic<bool> matchingReady{false};
    std::atomic<bool> otherReady{false};
    std::atomic<bool> otherGotChange{false};
    bool changeSet = false;

    auto reqMatch = drogon::HttpRequest::newHttpRequest();
    reqMatch->setPath("/api/v1/realtime/ws");
    matching.client->setMessageHandler(
        [&](const std::string &msg, const drogon::WebSocketClientPtr &,
            const drogon::WebSocketMessageType &type) {
            if (type != drogon::WebSocketMessageType::Text) return;
            auto parsed = nlohmann::json::parse(msg);
            if (parsed["type"] == "connected") {
                nlohmann::json sub = {{"type", "subscribe"}, {"topics", {"ws_test_items"}}};
                matching.client->getConnection()->send(sub.dump());
            } else if (parsed["type"] == "subscribed") {
                matchingReady.store(true);
            } else if (parsed.value("action", "") == "insert" && !changeSet) {
                changeSet = true;
                changePromise.set_value(msg);
            }
        });
    matching.client->connectToServer(reqMatch, [](drogon::ReqResult result, const drogon::HttpResponsePtr &,
                                                  const drogon::WebSocketClientPtr &) {
        ASSERT_EQ(result, drogon::ReqResult::Ok);
    });

    auto reqOther = drogon::HttpRequest::newHttpRequest();
    reqOther->setPath("/api/v1/realtime/ws");
    other.client->setMessageHandler(
        [&](const std::string &msg, const drogon::WebSocketClientPtr &,
            const drogon::WebSocketMessageType &type) {
            if (type != drogon::WebSocketMessageType::Text) return;
            auto parsed = nlohmann::json::parse(msg);
            if (parsed["type"] == "connected") {
                nlohmann::json sub = {{"type", "subscribe"}, {"topics", {"ws_auth_items"}}};
                other.client->getConnection()->send(sub.dump());
            } else if (parsed["type"] == "subscribed") {
                otherReady.store(true);
            } else if (parsed.value("action", "") == "insert") {
                otherGotChange.store(true);
            }
        });
    other.client->connectToServer(reqOther, [](drogon::ReqResult result, const drogon::HttpResponsePtr &,
                                               const drogon::WebSocketClientPtr &) {
        ASSERT_EQ(result, drogon::ReqResult::Ok);
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline && (!matchingReady.load() || !otherReady.load())) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_TRUE(matchingReady.load());
    ASSERT_TRUE(otherReady.load());

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/entities/ws_test_items", headers,
                                nlohmann::json{{"title", "ws-isolated-title"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_EQ(changeFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    const auto change = nlohmann::json::parse(changeFuture.get());
    EXPECT_EQ(change.value("entity", ""), "ws_test_items");
    EXPECT_EQ(change["data"]["title"].get<std::string>(), "ws-isolated-title");

    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    EXPECT_FALSE(otherGotChange.load());
}

namespace {
    /** In-process connection that exposes the server side of a WebSocket session. */
    class FakeWsConnection : public drogon::WebSocketConnection {
    public:
        void send(const char *msg, uint64_t len, drogon::WebSocketMessageType) override {
            std::lock_guard lock(mutex_);
            sent_.emplace_back(msg, static_cast<size_t>(len));
        }
        void send(std::string_view msg, drogon::WebSocketMessageType type) override {
            send(msg.data(), msg.size(), type);
        }
        void sendJson(const Json::Value &, drogon::WebSocketMessageType) override {}
        const trantor::InetAddress &localAddr() const override { return addr_; }
        const trantor::InetAddress &peerAddr() const override { return addr_; }
        bool connected() const override { return open_.load(); }
        bool disconnected() const override { return !open_.load(); }
        void shutdown(drogon::CloseCode, const std::string &reason) override {
            std::lock_guard lock(mutex_);
            closeReason_ = reason;
            open_.store(false);
        }
        void forceClose() override { open_.store(false); }
        void setPingMessage(const std::string &, const std::chrono::duration<double> &) override {}
        void disablePing() override {}

        std::vector<nlohmann::json> messages() {
            std::lock_guard lock(mutex_);
            std::vector<nlohmann::json> out;
            for (const auto &msg : sent_) out.push_back(nlohmann::json::parse(msg));
            return out;
        }
        std::string lastType() {
            const auto all = messages();
            return all.empty() ? "" : all.back().value("type", "");
        }
        bool received(const std::string &type) {
            for (const auto &msg : messages()) {
                if (msg.value("type", "") == type) return true;
            }
            return false;
        }
        std::string closeReason() {
            std::lock_guard lock(mutex_);
            return closeReason_;
        }

    private:
        std::mutex mutex_;
        std::vector<std::string> sent_;
        std::string closeReason_;
        std::atomic<bool> open_{true};
        trantor::InetAddress addr_{"127.0.0.1", 50000};
    };

    class FakeWsClient {
    public:
        explicit FakeWsClient(mb::MantisBase &app, const std::string &token = "")
            : conn(std::make_shared<FakeWsConnection>()), app_(app), controller_(app) {
            auto req = drogon::HttpRequest::newHttpRequest();
            req->setPath("/api/v1/realtime/ws");
            if (!token.empty()) req->addHeader("Authorization", "Bearer " + token);
            controller_.handleNewConnection(req, conn);
        }
        ~FakeWsClient() { controller_.handleConnectionClosed(conn); }

        std::string send(const nlohmann::json &msg) {
            sendFrame(msg.dump(), drogon::WebSocketMessageType::Text);
            return conn->lastType();
        }
        void sendFrame(std::string payload, drogon::WebSocketMessageType type) {
            controller_.handleNewMessage(conn, std::move(payload), type);
        }
        void subscribe(const std::vector<std::string> &topics) {
            ASSERT_EQ(send({{"type", "subscribe"}, {"topics", topics}}), "subscribed");
            ASSERT_EQ(session().topics.size(), topics.size());
        }

        mb::RealtimeWsSession session() { return mgr().getSession(conn).value(); }

        /**
         * Backdate the stored timestamps. The background cleanup loop leaves the
         * session alone, because survivesCleanup() looks further ahead.
         */
        void age() {
            auto stored = session();
            stored.connected_at -= kAge;
            stored.last_activity -= kAge;
            mgr().updateSession(conn, stored);
        }

        /** Run cleanup at a time when an aged session is past the idle window. */
        bool survivesCleanup() {
            mgr().cleanupStaleConnections(app_, std::chrono::steady_clock::now() + kLookahead);
            return mgr().getSession(conn).has_value() && conn->connected();
        }

        mb::MbWSMgr &mgr() { return app_.router().sseMgr().wsMgr(); }

        std::shared_ptr<FakeWsConnection> conn;

    private:
        static constexpr std::chrono::minutes kAge{8};
        static constexpr std::chrono::minutes kLookahead{mb::kRealtimeIdleTimeoutMinutes - 6};

        mb::MantisBase &app_;
        mb::MbRealtimeWSController controller_;
    };
}

TEST_F(IntegrationWSTest, WebSocketIdleSessionIsClosed) {
    FakeWsClient ws(mantis());
    ASSERT_NO_FATAL_FAILURE(ws.subscribe({"ws_test_items"}));

    EXPECT_TRUE(ws.survivesCleanup());

    ws.age();
    EXPECT_FALSE(ws.survivesCleanup());
    EXPECT_EQ(ws.conn->closeReason(), "idle_timeout");
}

TEST_F(IntegrationWSTest, WebSocketClientMessagesKeepSessionOpen) {
    FakeWsClient ws(mantis(), adminToken);
    ASSERT_NO_FATAL_FAILURE(ws.subscribe({"ws_test_items"}));

    const std::vector<std::pair<nlohmann::json, std::string>> steps = {
        {{{"type", "ping"}}, "pong"},
        {{{"type", "subscribe"}, {"topics", {"ws_test_items", "ws_auth_items"}}}, "subscribed"},
        {{{"type", "auth"}, {"token", adminToken}, {"topics", {"ws_test_items", "ws_auth_items"}}}, "subscribed"},
        {{{"type", "unsubscribe"}, {"topics", {"ws_auth_items"}}}, "unsubscribed"},
        {{{"type", "channel.create"}, {"name", "ws_idle_room"}}, "channel.created"},
        {{{"type", "channel.publish"}, {"topic", "ch:ws_idle_room"}, {"data", {{"n", 1}}}}, "channel.published"},
        {{{"type", "channel.delete"}, {"topic", "ch:ws_idle_room"}}, "channel.deleted"},
    };

    for (const auto &[msg, reply] : steps) {
        SCOPED_TRACE(msg.dump());
        ws.age();
        EXPECT_EQ(ws.send(msg), reply);
        ASSERT_TRUE(ws.survivesCleanup());
        EXPECT_GE(ws.session().last_activity, std::chrono::steady_clock::now() - std::chrono::minutes{1});
    }
}

TEST_F(IntegrationWSTest, WebSocketDeliveredEventsKeepSessionOpen) {
    FakeWsClient ws(mantis());
    FakeWsClient quiet(mantis(), adminToken);
    auto &hub = mantis().router().sseMgr().hub();
    const auto owner = hub.callerAuth({{"owner_entity", "inprocess"}, {"owner_id", "ws-idle-test"}});
    ASSERT_TRUE(hub.createChannel(owner, {{"name", "ws_idle_feed"}, {"subscribe", "public"}}).ok);

    ASSERT_NO_FATAL_FAILURE(ws.subscribe({"ws_test_items", "ch:ws_idle_feed"}));
    ASSERT_NO_FATAL_FAILURE(quiet.subscribe({"ws_auth_items"}));

    ws.age();
    quiet.age();

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/entities/ws_test_items", headers,
                                nlohmann::json{{"title", "keeps-alive"}}.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!ws.conn->received("change") && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_TRUE(ws.conn->received("change"));
    ASSERT_TRUE(ws.survivesCleanup());
    EXPECT_FALSE(quiet.conn->connected());
    EXPECT_EQ(quiet.conn->closeReason(), "idle_timeout");

    ws.age();
    ASSERT_TRUE(hub.publishChannel(owner, "ws_idle_feed", {{"n", 1}}).ok);
    ASSERT_TRUE(ws.conn->received("channel.message"));
    EXPECT_TRUE(ws.survivesCleanup());

    hub.deleteChannel(owner, "ws_idle_feed");
}

TEST_F(IntegrationWSTest, WebSocketPingFrameKeepsSessionOpen) {
    FakeWsClient ws(mantis());
    ASSERT_NO_FATAL_FAILURE(ws.subscribe({"ws_test_items"}));
    const auto sent = ws.conn->messages().size();

    ws.age();
    ws.sendFrame("", drogon::WebSocketMessageType::Ping);
    EXPECT_TRUE(ws.survivesCleanup());
    EXPECT_EQ(ws.conn->messages().size(), sent);
}

TEST_F(IntegrationWSTest, WebSocketPongFrameDoesNotResetIdleTimer) {
    FakeWsClient ws(mantis());
    ASSERT_NO_FATAL_FAILURE(ws.subscribe({"ws_test_items"}));

    ws.age();
    ws.sendFrame("", drogon::WebSocketMessageType::Pong);
    EXPECT_FALSE(ws.survivesCleanup());
    EXPECT_EQ(ws.conn->closeReason(), "idle_timeout");
}
