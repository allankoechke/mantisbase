#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <drogon/WebSocketClient.h>
#include <trantor/net/EventLoopThread.h>
#include <trantor/net/TcpClient.h>
#include <trantor/net/InetAddress.h>
#include <atomic>
#include <chrono>
#include <format>
#include <future>
#include <mutex>
#include <thread>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

namespace {

nlohmann::json parseData(const std::string &body) {
    return nlohmann::json::parse(body).value("data", nlohmann::json::object());
}

class ScopedSse {
public:
    ScopedSse(int port, std::string path) : port_(port), path_(std::move(path)) {
        loop_.run();
        auto *loop = loop_.getLoop();
        trantor::InetAddress addr("127.0.0.1", static_cast<uint16_t>(port_));
        client_ = std::make_shared<trantor::TcpClient>(loop, addr, "channelSse");
        client_->setConnectionCallback([this](const trantor::TcpConnectionPtr &conn) {
            if (!conn->connected()) {
                return;
            }
            conn_ = conn;
            const auto request = std::format(
                "GET {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nAccept: text/event-stream\r\nConnection: keep-alive\r\n\r\n",
                path_, port_);
            conn->send(request);
        });
        client_->setMessageCallback([this](const trantor::TcpConnectionPtr &, trantor::MsgBuffer *buf) {
            std::lock_guard lock(mutex_);
            if (pause_reads_) {
                return;
            }
            buffer_.append(buf->peek(), buf->readableBytes());
            buf->retrieveAll();
            if (!ready_ && buffer_.find("event: connected") != std::string::npos) {
                ready_ = true;
                readyPromise_.set_value();
            }
        });
        client_->connect();
        readyFuture_ = readyPromise_.get_future();
    }

    bool waitForConnected(std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
        return readyFuture_.wait_for(timeout) == std::future_status::ready;
    }

    bool waitUntilContains(const std::string &needle,
                           std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            if (snapshot().find(needle) != std::string::npos) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        return snapshot().find(needle) != std::string::npos;
    }

    std::string snapshot() const {
        std::lock_guard lock(mutex_);
        return buffer_;
    }

    void pauseReads() { pause_reads_ = true; }

    void close() {
        if (closed_) return;
        closed_ = true;
        if (auto *loop = loop_.getLoop()) {
            std::promise<void> done;
            auto fut = done.get_future();
            loop->runInLoop([this, &done] {
                if (client_) {
                    client_->disconnect();
                    client_.reset();
                }
                done.set_value();
            });
            fut.wait_for(std::chrono::seconds(2));
        }
    }

    ~ScopedSse() { close(); }

private:
    int port_;
    std::string path_;
    trantor::EventLoopThread loop_;
    std::shared_ptr<trantor::TcpClient> client_;
    trantor::TcpConnectionPtr conn_;
    mutable std::mutex mutex_;
    std::string buffer_;
    std::promise<void> readyPromise_;
    std::future<void> readyFuture_;
    bool ready_{false};
    bool closed_{false};
    std::atomic<bool> pause_reads_{false};
};

struct ScopedWs {
    trantor::EventLoopThread loop;
    drogon::WebSocketClientPtr client;
    explicit ScopedWs(int port) {
        loop.run();
        client = drogon::WebSocketClient::newWebSocketClient(
            std::format("ws://127.0.0.1:{}", port), loop.getLoop());
    }
    ~ScopedWs() {
        if (!client) return;
        if (auto *lp = loop.getLoop()) {
            std::promise<void> done;
            auto fut = done.get_future();
            lp->runInLoop([this, &done] {
                client->setMessageHandler([](std::string &&, const drogon::WebSocketClientPtr &,
                                             const drogon::WebSocketMessageType &) {});
                client->stop();
                client.reset();
                done.set_value();
            });
            fut.wait();
        }
    }
};

} // namespace

class IntegrationChannelTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        port = getPort();
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    int port{0};
};

TEST_F(IntegrationChannelTest, GuestCreateIsUnauthorized) {
    auto res = client->Post("/api/v1/realtime/channels",
                            nlohmann::json{{"name", "room"}}.dump(),
                            "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 401);
}

TEST_F(IntegrationChannelTest, PublishReachesSseAndWebsocketAndIsolatesChannels) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/realtime/channels", headers,
                                nlohmann::json{{"name", "room"}, {"publish", "auth"}, {"subscribe", "public"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created);
    ASSERT_EQ(created->status, 201) << created->body;

    auto other = client->Post("/api/v1/realtime/channels", headers,
                              nlohmann::json{{"name", "other"}, {"publish", "auth"}, {"subscribe", "public"}}.dump(),
                              "application/json");
    ASSERT_TRUE(other);
    ASSERT_EQ(other->status, 201) << other->body;

    ScopedSse sse(port, "/api/v1/realtime?topics=ch:room");
    ScopedSse sseOther(port, "/api/v1/realtime?topics=ch:other");
    ASSERT_TRUE(sse.waitForConnected());
    ASSERT_TRUE(sseOther.waitForConnected());

    ScopedWs ws(port);
    std::promise<std::string> wsMsg;
    auto wsFuture = wsMsg.get_future();
    std::atomic<bool> subscribed{false};
    bool got = false;
    auto req = drogon::HttpRequest::newHttpRequest();
    req->setPath("/api/v1/realtime/ws");
    ws.client->setMessageHandler([&](const std::string &msg, const drogon::WebSocketClientPtr &,
                                     const drogon::WebSocketMessageType &type) {
        if (type != drogon::WebSocketMessageType::Text) return;
        auto parsed = nlohmann::json::parse(msg);
        if (parsed["type"] == "connected") {
            nlohmann::json sub = {{"type", "subscribe"}, {"topics", {"ch:room"}}};
            ws.client->getConnection()->send(sub.dump());
        } else if (parsed["type"] == "subscribed") {
            subscribed.store(true);
        } else if (parsed.value("type", "") == "channel.message" && !got) {
            got = true;
            wsMsg.set_value(msg);
        }
    });
    ws.client->connectToServer(req, [](drogon::ReqResult result, const drogon::HttpResponsePtr &,
                                       const drogon::WebSocketClientPtr &) {
        ASSERT_EQ(result, drogon::ReqResult::Ok);
    });

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline && !subscribed.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_TRUE(subscribed.load());

    auto published = client->Post("/api/v1/realtime/channels/room", headers,
                                  nlohmann::json{{"data", {{"text", "hello-channel"}}}}.dump(),
                                  "application/json");
    ASSERT_TRUE(published);
    ASSERT_EQ(published->status, 200) << published->body;

    ASSERT_TRUE(sse.waitUntilContains("hello-channel")) << sse.snapshot();
    ASSERT_EQ(wsFuture.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    EXPECT_NE(wsFuture.get().find("hello-channel"), std::string::npos);
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    EXPECT_EQ(sseOther.snapshot().find("hello-channel"), std::string::npos) << sseOther.snapshot();

    auto deleted = client->Delete("/api/v1/realtime/channels/room", headers);
    ASSERT_TRUE(deleted);
    EXPECT_EQ(deleted->status, 200);
    ASSERT_TRUE(sse.waitUntilContains("closed")) << sse.snapshot();

    client->Delete("/api/v1/realtime/channels/other", headers);
}

TEST_F(IntegrationChannelTest, UnauthorizedPublishAndSubscribeAreDenied) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/realtime/channels", headers,
                                nlohmann::json{{"name", "private"}, {"publish", "owner"}, {"subscribe", "owner"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created);
    ASSERT_EQ(created->status, 201) << created->body;

    auto guestPub = client->Post("/api/v1/realtime/channels/private",
                                 nlohmann::json{{"data", {{"text", "nope"}}}}.dump(),
                                 "application/json");
    ASSERT_TRUE(guestPub);
    EXPECT_EQ(guestPub->status, 401);

    ScopedSse guest(port, "/api/v1/realtime?topics=ch:private");
    ASSERT_TRUE(guest.waitForConnected());
    EXPECT_NE(guest.snapshot().find("denied"), std::string::npos) << guest.snapshot();

    client->Delete("/api/v1/realtime/channels/private", headers);
}

TEST_F(IntegrationChannelTest, DisconnectRemovesSessionAndOwnerDisconnectClosesChannel) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    std::string clientId;
    {
        ScopedSse owner(port, std::format("/api/v1/realtime?token={}", adminToken));
        ASSERT_TRUE(owner.waitForConnected());
        const auto pos = owner.snapshot().find("rt_sse_");
        ASSERT_NE(pos, std::string::npos);
        clientId = owner.snapshot().substr(pos, owner.snapshot().find('"', pos) - pos);

        auto created = client->Post("/api/v1/realtime/channels", headers,
                                    nlohmann::json{{"name", "owned"}, {"subscribe", "public"}}.dump(),
                                    "application/json");
        ASSERT_TRUE(created);
        ASSERT_EQ(created->status, 201) << created->body;
    }

    int missingStatus = 0;
    for (int i = 0; i < 30; ++i) {
        nlohmann::json body = {{"client_id", clientId}, {"topics", nlohmann::json::array()}};
        auto missing = client->Post("/api/v1/realtime", body.dump(), "application/json");
        ASSERT_TRUE(missing);
        missingStatus = missing->status;
        if (missingStatus == 404) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    EXPECT_EQ(missingStatus, 404);

    auto publish = client->Post("/api/v1/realtime/channels/owned", headers,
                                nlohmann::json{{"data", {{"text", "gone"}}}}.dump(),
                                "application/json");
    ASSERT_TRUE(publish);
    EXPECT_EQ(publish->status, 404);
}

TEST_F(IntegrationChannelTest, SlowSubscriberDoesNotBlockOthers) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto patch = client->Patch("/api/v1/sys/settings/config", headers,
                               nlohmann::json{{"realtimeMaxOutboundMessages", 2}}.dump(),
                               "application/json");
    ASSERT_TRUE(patch);
    ASSERT_EQ(patch->status, 200);

    auto created = client->Post("/api/v1/realtime/channels", headers,
                                nlohmann::json{{"name", "burst"}, {"subscribe", "public"}, {"publish", "auth"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created);
    ASSERT_EQ(created->status, 201) << created->body;

    ScopedSse slow(port, "/api/v1/realtime?topics=ch:burst");
    ScopedSse fast(port, "/api/v1/realtime?topics=ch:burst");
    ASSERT_TRUE(slow.waitForConnected());
    ASSERT_TRUE(fast.waitForConnected());
    slow.pauseReads();

    for (int i = 0; i < 40; ++i) {
        auto published = client->Post("/api/v1/realtime/channels/burst", headers,
                                      nlohmann::json{{"data", {{"n", i}, {"text", "burst-msg"}}}}.dump(),
                                      "application/json");
        ASSERT_TRUE(published);
        ASSERT_EQ(published->status, 200) << published->body;
    }

    ASSERT_TRUE(fast.waitUntilContains("burst-msg")) << fast.snapshot();

    client->Patch("/api/v1/sys/settings/config", headers,
                  nlohmann::json{{"realtimeMaxOutboundMessages", 256}}.dump(),
                  "application/json");
    client->Delete("/api/v1/realtime/channels/burst", headers);
}

TEST_F(IntegrationChannelTest, AdminListsAndControlsUserChannels) {
    const TestHttp::Headers adminHeaders = {{"Authorization", "Bearer " + adminToken}};
    const std::string entity = "channel_users";
    ASSERT_TRUE(TestHelpers::createTestEntity(*client, entity, "auth", adminToken));

    const auto makeUser = [&](const char *prefix) {
        const auto user = TestHelpers::generateTestUser(prefix);
        auto res = client->Post("/api/v1/entities/" + entity, adminHeaders, user.dump(), "application/json");
        EXPECT_TRUE(res && res->status == 201);
        return TestHelpers::loginUser(*client, entity, user["email"].get<std::string>(),
                                      user["password"].get<std::string>());
    };
    const auto ownerToken = makeUser("owner");
    const auto otherToken = makeUser("other");
    ASSERT_FALSE(ownerToken.empty());
    ASSERT_FALSE(otherToken.empty());
    const TestHttp::Headers ownerHeaders = {{"Authorization", "Bearer " + ownerToken}};
    const TestHttp::Headers otherHeaders = {{"Authorization", "Bearer " + otherToken}};

    auto created = client->Post("/api/v1/realtime/channels", ownerHeaders,
                                nlohmann::json{{"name", "userroom"}, {"publish", "owner"}, {"subscribe", "owner"}}.dump(),
                                "application/json");
    ASSERT_TRUE(created);
    ASSERT_EQ(created->status, 201) << created->body;

    auto guestList = client->Get("/api/v1/realtime/channels");
    ASSERT_TRUE(guestList);
    EXPECT_EQ(guestList->status, 401);
    auto userList = client->Get("/api/v1/realtime/channels", ownerHeaders);
    ASSERT_TRUE(userList);
    EXPECT_EQ(userList->status, 403);

    const auto payload = nlohmann::json{{"data", {{"text", "admin-hello"}}}}.dump();
    auto otherPub = client->Post("/api/v1/realtime/channels/userroom", otherHeaders, payload, "application/json");
    ASSERT_TRUE(otherPub);
    EXPECT_EQ(otherPub->status, 403);
    auto otherDelete = client->Delete("/api/v1/realtime/channels/userroom", otherHeaders);
    ASSERT_TRUE(otherDelete);
    EXPECT_EQ(otherDelete->status, 403);

    ScopedSse adminSse(port, std::format("/api/v1/realtime?topics=ch:userroom&token={}", adminToken));
    ASSERT_TRUE(adminSse.waitForConnected());
    EXPECT_EQ(adminSse.snapshot().find("denied"), std::string::npos) << adminSse.snapshot();

    auto adminPub = client->Post("/api/v1/realtime/channels/userroom", adminHeaders, payload, "application/json");
    ASSERT_TRUE(adminPub);
    ASSERT_EQ(adminPub->status, 200) << adminPub->body;
    ASSERT_TRUE(adminSse.waitUntilContains("admin-hello")) << adminSse.snapshot();

    auto list = client->Get("/api/v1/realtime/channels", adminHeaders);
    ASSERT_TRUE(list);
    ASSERT_EQ(list->status, 200) << list->body;
    const auto channels = parseData(list->body);
    ASSERT_TRUE(channels.is_array());
    bool found = false;
    for (const auto &channel: channels) {
        if (channel["name"] != "userroom") continue;
        found = true;
        EXPECT_EQ(channel["topic"], "ch:userroom");
        EXPECT_EQ(channel["owner_entity"], entity);
        EXPECT_FALSE(channel["owner_id"].get<std::string>().empty());
        EXPECT_EQ(channel["publish"], "owner");
        EXPECT_EQ(channel["subscribe"], "owner");
        EXPECT_EQ(channel["subscribers"], 1);
    }
    EXPECT_TRUE(found);

    auto adminDelete = client->Delete("/api/v1/realtime/channels/userroom", adminHeaders);
    ASSERT_TRUE(adminDelete);
    EXPECT_EQ(adminDelete->status, 200) << adminDelete->body;
    ASSERT_TRUE(adminSse.waitUntilContains("closed")) << adminSse.snapshot();

    adminSse.close();
    TestHelpers::cleanupTestEntity(*client, entity, adminToken);
}
