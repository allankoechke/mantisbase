#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <thread>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"
#include "mantisbase/scripting/scripting_engine.h"
#include "mantisbase/core/database.h"
#include "mantisbase/core/models/entity.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"

#ifdef MB_SCRIPTING_ENABLED

namespace {
    nlohmann::json parseBody(const TestHttp::Response &res) {
        return nlohmann::json::parse(res.body);
    }

    void stopScriptWorkers(mb::MantisBase &app) {
        if (auto *engine = app.scripting(); engine != nullptr) {
            engine->stopWorkers();
        }
    }
} // namespace

class IntegrationScriptingTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
    }

    void TearDown() override {
        stopScriptWorkers(mantis());
        MbServerFixture::TearDown();
    }

    nlohmann::json getJson(const std::string &path) {
        const auto res = client->Get("/api/v1/test/scripting" + path, {}, 5.0);
        EXPECT_EQ(res->status, 200) << path << " " << res->body;
        return nlohmann::json::parse(res->body, nullptr, false);
    }

    std::future<std::unique_ptr<TestHttp::Response>> getAsync(const std::string &path) {
        return std::async(std::launch::async, [port = getPort(), path] {
            TestHttp::Client other("127.0.0.1", port);
            return other.Get("/api/v1/test/scripting" + path, {}, 20.0);
        });
    }

    mb::MbEntity ensureEntity(const std::string &name) {
        if (!mantis().hasEntity(name)) {
            mb::MbEntitySchema schema{mantis(), name, "base"};
            schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
            mb::MbEntitySchema::createTable(schema);
        }
        return mantis().entity(name);
    }

    // Start a route that blocks, check that another route answers meanwhile.
    template<typename Release>
    void expectOverlap(const std::string &mode, Release release) {
        auto blocked = getAsync("/concurrent/wait?mode=" + mode);
        bool overlapped = false;
        for (int i = 0; i < 100; ++i) {
            const auto state = getJson("/concurrent/state");
            if (!state.is_object() || blocked.wait_for(std::chrono::milliseconds(20)) == std::future_status::ready)
                break;
            if (state.value("waiting", false)) {
                overlapped = !state.value("done", true);
                break;
            }
        }
        release();
        EXPECT_TRUE(overlapped) << mode;
        const auto res = blocked.get();
        ASSERT_EQ(res->status, 200) << res->body;
        const auto body = parseBody(*res);
        EXPECT_EQ(body.value("marker", ""), mode);
        EXPECT_TRUE(body.value("caught", false));
        getJson("/concurrent/reset");
    }

    std::unique_ptr<TestHttp::Client> client;
};

TEST_F(IntegrationScriptingTest, PingRouteReturnsJson) {
    const auto res = client->Get("/api/v1/test/scripting/ping");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("pong", false));
    EXPECT_EQ(body.value("source", ""), "test-script");
}

TEST_F(IntegrationScriptingTest, DbQuerySingleRowShape) {
    const auto res = client->Get("/api/v1/test/scripting/settings-count");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.contains("settings_count"));
    EXPECT_TRUE(body["settings_count"].is_number());
}

TEST_F(IntegrationScriptingTest, JsMiddlewareAbortStopsHandler) {
    const auto res = client->Get("/api/v1/test/scripting/mw-abort");
    ASSERT_TRUE(res);
    EXPECT_NE(res->status, 200);
    EXPECT_EQ(res->body.find("\"reached\":true"), std::string::npos);
}

TEST_F(IntegrationScriptingTest, CppMiddlewareBlocksUnauthenticatedRequest) {
    const auto res = client->Get("/api/v1/test/scripting/protected");
    ASSERT_TRUE(res);
    EXPECT_NE(res->status, 200);
    EXPECT_EQ(res->body.find("\"protected\":true"), std::string::npos);
}

TEST_F(IntegrationScriptingTest, JsShorthandGetRouteReturnsJson) {
    const auto res = client->Get("/api/v1/test/scripting/shorthand-get");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("ok", false));
    EXPECT_EQ(body.value("method", ""), "get");
}

TEST_F(IntegrationScriptingTest, JsShorthandPostRouteReturnsJson) {
    const auto res = client->Post("/api/v1/test/scripting/shorthand-post", "{}", "application/json");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("ok", false));
    EXPECT_EQ(body.value("method", ""), "post");
}

TEST_F(IntegrationScriptingTest, JsShorthandPatchRouteReturnsJson) {
    const auto res = client->Patch("/api/v1/test/scripting/shorthand-patch", {}, "{}", "application/json");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("ok", false));
    EXPECT_EQ(body.value("method", ""), "patch");
}

TEST_F(IntegrationScriptingTest, JsShorthandPutRouteReturnsJson) {
    const auto res = client->Put("/api/v1/test/scripting/shorthand-put", {}, "{}", "application/json");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("ok", false));
    EXPECT_EQ(body.value("method", ""), "put");
}

TEST_F(IntegrationScriptingTest, JsShorthandDeleteRouteReturnsJson) {
    const auto res = client->Delete("/api/v1/test/scripting/shorthand-delete");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200);

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("ok", false));
    EXPECT_EQ(body.value("method", ""), "delete");
}

TEST_F(IntegrationScriptingTest, JsRedirectDefaultsTo302WithLocation) {
    const auto res = client->Get("/api/v1/test/scripting/old-path");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 302);
    EXPECT_EQ(res->header("Location"), "/api/v1/test/scripting/shorthand-get");
}

TEST_F(IntegrationScriptingTest, JsRedirectSupportsPermanent301) {
    const auto res = client->Get("/api/v1/test/scripting/old-permanent");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 301);
    EXPECT_EQ(res->header("Location"), "/api/v1/test/scripting/shorthand-get");
}

TEST_F(IntegrationScriptingTest, DbSessionTransactionCommitsAndRollsBack) {
    const auto res = client->Get("/api/v1/test/scripting/db");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    EXPECT_TRUE(body.value("connected", false));
    EXPECT_EQ(body.value("backend", ""), mantis().dbType());
    EXPECT_TRUE(body.value("committed", false));
    EXPECT_TRUE(body.value("rolledBack", false));
    EXPECT_TRUE(body.value("lastQueryHasInsert", false));
}

TEST_F(IntegrationScriptingTest, HelperBindingsReturnValues) {
    const auto res = client->Get("/api/v1/test/scripting/helpers");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"timeId", "readable", "shortId", "env", "password", "extension",
                            "contentType", "flag", "filename", "logged"}) {
        EXPECT_TRUE(body.value(key, false)) << key;
    }
}

TEST_F(IntegrationScriptingTest, MailerBindingsUseObjects) {
    const auto res = client->Get("/api/v1/test/scripting/mailer");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"configured", "maskKept", "sent", "template", "allowed"}) {
        EXPECT_TRUE(body.value(key, false)) << key;
    }
    EXPECT_TRUE(body.value("appliedPort", false));
    EXPECT_FALSE(mantis().mailer().isConfigured());
}

TEST_F(IntegrationScriptingTest, AuthKeyAndOAuthBindingsUseObjects) {
    const auto res = client->Get("/api/v1/test/scripting/auth");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"tokenVerified", "timeout", "otpSent", "emailSent", "resetSent", "quiet",
                            "keyPrefix", "keyListed", "adminKey", "google", "providersArray"}) {
        EXPECT_TRUE(body.value(key, false)) << key;
    }
    EXPECT_FALSE(mantis().mailer().isConfigured());
}

TEST_F(IntegrationScriptingTest, FileBindingsAcceptObjects) {
    const auto res = client->Get("/api/v1/test/scripting/files");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"dir", "exists", "missing", "removed", "canonical", "custom"}) {
        EXPECT_TRUE(body.value(key, false)) << key;
    }
}

TEST_F(IntegrationScriptingTest, RealtimeHooksAndBroadcast) {
    const auto res = client->Get("/api/v1/test/scripting/realtime");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;
    EXPECT_TRUE(parseBody(*res).value("hooked", false));
}

TEST_F(IntegrationScriptingTest, EnvGateBlocksWhenVariableIsSet) {
    const auto res = client->Get("/api/v1/test/scripting/env-blocked");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 503);
    EXPECT_EQ(res->body.find("\"reached\":true"), std::string::npos);
}

TEST_F(IntegrationScriptingTest, EnvGateAllowsWhenVariableIsUnset) {
    const auto res = client->Get("/api/v1/test/scripting/env-open");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;
    EXPECT_TRUE(parseBody(*res).value("reached", false));
}

TEST_F(IntegrationScriptingTest, HttpClientFetchesFilesAndStreams) {
    const auto res = client->Get("/api/v1/test/scripting/http");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"fetched", "posted", "saved", "uploaded", "badUrl", "deleted", "socket", "stream"}) {
        EXPECT_TRUE(body.value(key, false)) << key << " " << res->body;
    }

    const auto saved = std::filesystem::path(mantis().dataDir()) / "script-http-health.txt";
    std::ifstream input(saved);
    std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    EXPECT_NE(text.find("OK"), std::string::npos) << text;
}

TEST_F(IntegrationScriptingTest, RequireLoadsScriptsAndNodeModules) {
    const auto res = client->Get("/api/v1/test/scripting/require");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"called", "klass", "greet", "cached", "missing"}) {
        EXPECT_TRUE(body.value(key, false)) << key << " " << res->body;
    }
}

TEST_F(IntegrationScriptingTest, WorkerRunsScriptAndReportsErrors) {
    const auto res = client->Get("/api/v1/test/scripting/worker");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"joined", "failed", "missing", "outside", "stopping", "path"}) {
        EXPECT_TRUE(body.value(key, false)) << key << " " << res->body;
    }
}

TEST_F(IntegrationScriptingTest, WorkerLoopIsStoppedOnShutdown) {
    const auto started = client->Get("/api/v1/test/scripting/worker-loop");
    ASSERT_TRUE(started);
    ASSERT_EQ(started->status, 200) << started->body;
    EXPECT_TRUE(parseBody(*started).value("started", false));

    const auto ping = client->Get("/api/v1/test/scripting/ping");
    ASSERT_TRUE(ping);
    ASSERT_EQ(ping->status, 200);

    // stopWorkers() is the same join path used on process shutdown. Run it
    // here so the looping health client cannot follow later tests.
    stopScriptWorkers(mantis());

    const auto ping_after_stop = client->Get("/api/v1/test/scripting/ping");
    ASSERT_TRUE(ping_after_stop);
    ASSERT_EQ(ping_after_stop->status, 200);
}

TEST_F(IntegrationScriptingTest, RateLimitBindingLetsDisabledHarnessThrough) {
    const auto res = client->Get("/api/v1/test/scripting/rate-limit");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;
    EXPECT_TRUE(parseBody(*res).value("reached", false));
}

TEST_F(IntegrationScriptingTest, EntityCrudQueryAndBatch) {
    mb::MbEntitySchema schema{mantis(), "js_entity_notes", "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    mb::MbEntitySchema::createTable(schema);

    const auto res = client->Get("/api/v1/test/scripting/entity-crud");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    for (const auto &key : {"created", "listed", "page", "read", "updated", "batched", "patched", "removed", "missing",
                            "has"}) {
        EXPECT_TRUE(body.value(key, false)) << key << " " << res->body;
    }
}

TEST_F(IntegrationScriptingTest, RequestJsonAndChannelHelpers) {
    const auto admin = TestHelpers::createTestAdminToken(*client, mantis());
    ASSERT_FALSE(admin.empty());

    const auto jsonRes = client->Post("/api/v1/test/scripting/request-helpers",
                                      {{"Authorization", "Bearer " + admin}},
                                      R"({"title":"hello"})", "application/json");
    ASSERT_TRUE(jsonRes);
    ASSERT_EQ(jsonRes->status, 200) << jsonRes->body;
    const auto jsonBody = parseBody(*jsonRes);
    EXPECT_EQ(jsonBody.value("title", ""), "hello");
    EXPECT_TRUE(jsonBody.value("bearer", false));

    const auto guest = client->Post("/api/v1/test/scripting/channels", R"({})", "application/json");
    ASSERT_TRUE(guest);
    ASSERT_EQ(guest->status, 500) << guest->body;

    const auto channels = client->Post("/api/v1/test/scripting/channels",
                                       {{"Authorization", "Bearer " + admin}},
                                       R"({})", "application/json");
    ASSERT_TRUE(channels);
    ASSERT_EQ(channels->status, 200) << channels->body;
    const auto channelBody = parseBody(*channels);
    for (const auto &key : {"created", "published", "deleted"}) {
        EXPECT_TRUE(channelBody.value(key, false)) << key << " " << channels->body;
    }
}

TEST_F(IntegrationScriptingTest, NameSqidUtilsRoundTrip) {
    const auto res = client->Get("/api/v1/test/scripting/name-sqid");
    ASSERT_TRUE(res);
    ASSERT_EQ(res->status, 200) << res->body;

    const auto body = parseBody(*res);
    EXPECT_EQ(body.value("encoded", ""), "LKhpnGH1wbrJ77S");
    EXPECT_EQ(body.value("decoded", ""), "posts");
    EXPECT_TRUE(body.contains("invalid"));
    EXPECT_TRUE(body["invalid"].is_null());
    EXPECT_TRUE(body.value("min_length", false));
}

TEST_F(IntegrationScriptingTest, ScriptedRouteCanCallAnotherScriptedRoute) {
    const auto body = getJson("/concurrent/self");
    EXPECT_EQ(body.value("status", 0), 200) << body.dump();
}

TEST_F(IntegrationScriptingTest, BlockedCallsDoNotBlockOtherRoutes) {
    (void) ensureEntity("js_concurrent").create({{"title", "seed"}});
    getJson("/concurrent/reset");

    for (const std::string mode : {"query", "entity"}) {
        const auto sql = mantis().db().session();
        if (mantis().dbType() == "postgresql") {
            *sql << "BEGIN";
            *sql << "LOCK TABLE js_concurrent IN ACCESS EXCLUSIVE MODE";
        } else {
            *sql << "BEGIN IMMEDIATE";
        }
        expectOverlap(mode, [&] { *sql << "ROLLBACK"; });
    }
    expectOverlap("worker", [&] { getJson("/concurrent/release"); });
}

TEST_F(IntegrationScriptingTest, ErrorAfterReleasedCallIsContained) {
    const auto res = client->Get("/api/v1/test/scripting/concurrent/throw");
    ASSERT_TRUE(res);
    EXPECT_TRUE(getJson("/ping").value("pong", false));
}

TEST_F(IntegrationScriptingTest, RecordHooksRunQueuedAfterCommit) {
    auto notes = ensureEntity("js_hook_notes");
    auto *engine = mantis().scripting();
    ASSERT_TRUE(engine->flushRecordHooks());
    getJson("/hooks/hold");

    // The first hook blocks until released, so these writes return before it ends.
    const auto id = notes.create({{"title", "throw"}}).at("id").get<std::string>();
    (void) notes.update(id, {{"title", "changed"}});
    EXPECT_FALSE(engine->flushRecordHooks(std::chrono::milliseconds(100)));

    // The blocked hook holds neither the write lock nor the pool.
    {
        const auto first = mantis().db().session();
        const auto second = mantis().db().session();
        if (mantis().dbType() == "postgresql") {
            *first << "BEGIN";
            *first << "LOCK TABLE js_hook_notes IN ACCESS EXCLUSIVE MODE NOWAIT";
        } else {
            *first << "BEGIN IMMEDIATE";
        }
        *first << "ROLLBACK";
    }

    getJson("/concurrent/release");
    ASSERT_TRUE(engine->flushRecordHooks());
    getJson("/concurrent/reset");

    const auto stored = notes.read(id);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->value("title", ""), "changed");

    const auto events = getJson("/hooks")["events"];
    ASSERT_EQ(events.size(), 2u) << events.dump();
    EXPECT_EQ(events[0].value("kind", ""), "created");
    EXPECT_EQ(events[0].value("id", ""), id);
    EXPECT_EQ(events[1].value("kind", ""), "updated");
    EXPECT_EQ(events[1].value("id", ""), id);
}

TEST_F(IntegrationScriptingTest, EntityHandleSurvivesTheRequestThatCreatedIt) {
    (void) ensureEntity("js_keep_notes");
    const auto stored = getJson("/entity-keep");
    EXPECT_EQ(stored.value("name", ""), "js_keep_notes");

    const auto kept = getJson("/entity-kept");
    EXPECT_EQ(kept.value("name", ""), "js_keep_notes");
    EXPECT_FALSE(kept.value("id", "").empty());
}

TEST_F(IntegrationScriptingTest, ThrowingHookKeepsCommittedRecord) {
    auto notes = ensureEntity("js_hook_notes");
    const auto id = notes.create({{"title", "throw"}}).at("id").get<std::string>();
    ASSERT_TRUE(mantis().scripting()->flushRecordHooks());

    const auto stored = notes.read(id);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored->value("title", ""), "throw");

    const auto events = getJson("/hooks")["events"];
    ASSERT_FALSE(events.empty());
    EXPECT_EQ(events.back().value("id", ""), id);
    EXPECT_EQ(events.back().value("title", ""), "throw");
}

#else

TEST(ScriptingDisabledAtCompileTime, Skipped) {
    GTEST_SKIP() << "MB_SCRIPTING_ENABLED=OFF — scripting integration tests not built";
}

#endif // MB_SCRIPTING_ENABLED
