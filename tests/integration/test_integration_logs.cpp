#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_config.h"
#include "../common/test_http_client.h"
#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/core/logger/log_database.h"

#include <gtest/gtest.h>
#include <soci/soci.h>
#include <soci/sqlite3/soci-sqlite3.h>

namespace {
    nlohmann::json parseBody(const TestHttp::Response &res) {
        return nlohmann::json::parse(res.body);
    }

    class IntegrationLogsTest : public MbServerFixture {
    protected:
        void SetUp() override {
            MbServerFixture::SetUp();
            client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
            adminToken = TestHelpers::createTestAdminToken(*client, mantis());
            ASSERT_FALSE(adminToken.empty());
        }

        nlohmann::json fetchLogs(const std::string &query) const {
            const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
            const auto res = client->Get("/api/v1/sys/logs?" + query, headers);
            EXPECT_TRUE(res != nullptr);
            EXPECT_EQ(res->status, 200);
            if (!res || res->status != 200)
                return nlohmann::json::object();
            return parseBody(*res);
        }

        std::unique_ptr<TestHttp::Client> client;
        std::string adminToken;
    };
}

TEST_F(IntegrationLogsTest, RequestInfoIsStored) {
    const auto marker = "log_probe_" + mb::generateShortId(10);
    const auto res = client->Get("/api/v1/" + marker);
    ASSERT_TRUE(res != nullptr);

    ASSERT_TRUE(mantis().logger().flush());
    const auto body = fetchLogs("level=info&search=" + marker);
    ASSERT_TRUE(body.contains("data"));
    ASSERT_GE(body["data"]["items"].size(), 1u);
    EXPECT_EQ(body["data"]["items"][0]["level"].get<std::string>(), "info");
    EXPECT_NE(body["data"]["items"][0]["message"].get<std::string>().find(marker), std::string::npos);
}

TEST_F(IntegrationLogsTest, WarnAndCriticalAreStored) {
    const auto warn_marker = "persist-warn-" + mb::generateShortId(10);
    const auto critical_marker = "persist-critical-" + mb::generateShortId(10);
    mantis().logger().warn("Test", warn_marker, "warn details");
    mantis().logger().critical("Test", critical_marker, "critical details");
    ASSERT_TRUE(mantis().logger().flush());

    const auto warn_body = fetchLogs("level=warn&search=" + warn_marker);
    ASSERT_TRUE(warn_body.contains("data"));
    ASSERT_GE(warn_body["data"]["items"].size(), 1u);
    EXPECT_EQ(warn_body["data"]["items"][0]["level"].get<std::string>(), "warn");
    EXPECT_EQ(warn_body["data"]["items"][0]["message"].get<std::string>(), warn_marker);

    const auto critical_body = fetchLogs("level=critical&search=" + critical_marker);
    ASSERT_TRUE(critical_body.contains("data"));
    ASSERT_GE(critical_body["data"]["items"].size(), 1u);
    EXPECT_EQ(critical_body["data"]["items"][0]["level"].get<std::string>(), "critical");
    EXPECT_EQ(critical_body["data"]["items"][0]["message"].get<std::string>(), critical_marker);
}

TEST_F(IntegrationLogsTest, DatabaseDebugLogsSettingPersistsDebug) {
    struct RestoreFlag {
        TestHttp::Client *http = nullptr;
        std::string token;

        ~RestoreFlag() {
            mb::MbLogger::setDatabaseDebugLogs(false);
            if (!http)
                return;
            const TestHttp::Headers headers = {{"Authorization", "Bearer " + token}};
            http->Patch("/api/v1/sys/settings/config", headers,
                        nlohmann::json{{"databaseDebugLogs", false}}.dump(),
                        "application/json");
        }
    } restore{client.get(), adminToken};

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const auto enable = client->Patch("/api/v1/sys/settings/config", headers,
                                      nlohmann::json{{"databaseDebugLogs", true}}.dump(),
                                      "application/json");
    ASSERT_TRUE(enable != nullptr);
    ASSERT_EQ(enable->status, 200);
    EXPECT_TRUE(parseBody(*enable)["data"]["databaseDebugLogs"].get<bool>());

    const auto marker = "persist-debug-" + mb::generateShortId(10);
    mantis().logger().debug("Test", marker, "debug details");
    ASSERT_TRUE(mantis().logger().flush());

    const auto stored = fetchLogs("level=debug&search=" + marker);
    ASSERT_TRUE(stored.contains("data"));
    ASSERT_GE(stored["data"]["items"].size(), 1u);
    EXPECT_EQ(stored["data"]["items"][0]["message"].get<std::string>(), marker);

    const auto disable = client->Patch("/api/v1/sys/settings/config", headers,
                                       nlohmann::json{{"databaseDebugLogs", false}}.dump(),
                                       "application/json");
    ASSERT_TRUE(disable != nullptr);
    ASSERT_EQ(disable->status, 200);

    const auto info_marker = "persist-info-" + mb::generateShortId(10);
    const auto skipped = "skip-debug-" + mb::generateShortId(10);
    mantis().logger().info("Test", info_marker, "info stays stored");
    mantis().logger().debug("Test", skipped, "should stay off the log database");
    ASSERT_TRUE(mantis().logger().flush());

    const auto info_body = fetchLogs("level=info&search=" + info_marker);
    ASSERT_TRUE(info_body.contains("data"));
    ASSERT_GE(info_body["data"]["items"].size(), 1u);
    EXPECT_EQ(info_body["data"]["items"][0]["message"].get<std::string>(), info_marker);

    const auto absent = fetchLogs("search=" + skipped);
    ASSERT_TRUE(absent.contains("data"));
    EXPECT_EQ(absent["data"]["items"].size(), 0u);
}

TEST_F(IntegrationLogsTest, DatabaseDebugLogsRejectsNonBoolean) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const auto res = client->Patch("/api/v1/sys/settings/config", headers,
                                   nlohmann::json{{"databaseDebugLogs", "yes"}}.dump(),
                                   "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 400);
}

TEST_F(IntegrationLogsTest, MessageColumnIsNotIndexed) {
    const auto path = (std::filesystem::path(mantis().dataDir()) / "mantis_logs.db").string();
    soci::session sql(soci::sqlite3, std::format("db={} timeout=5", path));

    int message_idx = 0;
    int level_idx = 0;
    sql << "SELECT COUNT(*) FROM sqlite_master WHERE type='index' AND name='idx_mb_logs_message'",
            soci::into(message_idx);
    sql << "SELECT COUNT(*) FROM sqlite_master WHERE type='index' AND name='idx_mb_logs_level'",
            soci::into(level_idx);

    EXPECT_EQ(message_idx, 0);
    EXPECT_EQ(level_idx, 1);
}

TEST_F(IntegrationLogsTest, AdminRequestFilterHidesAndIsolatesAdminTraffic) {
    const auto public_marker = "public_log_" + mb::generateShortId(10);
    const auto admin_marker = "admin_log_" + mb::generateShortId(10);

    ASSERT_TRUE(client->Get("/api/v1/" + public_marker) != nullptr);
    ASSERT_TRUE(client->Get("/mb/" + admin_marker) != nullptr);

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    ASSERT_TRUE(client->Get("/api/v1/schemas", headers) != nullptr);
    ASSERT_TRUE(mantis().logger().flush());

    const auto contains_path = [](const nlohmann::json &body, const std::string &needle) {
        if (!body.contains("data") || !body["data"].contains("items"))
            return false;
        for (const auto &item: body["data"]["items"]) {
            if (item.contains("message") && item["message"].is_string() &&
                item["message"].get<std::string>().find(needle) != std::string::npos) {
                return true;
            }
        }
        return false;
    };

    const auto hidden = fetchLogs("admin=hide&limit=200");
    ASSERT_TRUE(hidden.contains("data"));
    EXPECT_TRUE(contains_path(hidden, "/api/v1/" + public_marker));
    EXPECT_FALSE(contains_path(hidden, "/mb/" + admin_marker));
    EXPECT_FALSE(contains_path(hidden, "GET /api/v1/schemas "));

    const auto only = fetchLogs("admin=only&limit=200");
    ASSERT_TRUE(only.contains("data"));
    EXPECT_FALSE(contains_path(only, "/api/v1/" + public_marker));
    EXPECT_TRUE(contains_path(only, "/mb/" + admin_marker));
    EXPECT_TRUE(contains_path(only, "GET /api/v1/schemas "));
    for (const auto &item: only["data"]["items"]) {
        ASSERT_TRUE(item.contains("data"));
        if (item["data"].is_object() && item["data"].contains("admin")) {
            EXPECT_TRUE(item["data"]["admin"].get<bool>());
        }
    }
}

TEST_F(IntegrationLogsTest, RetentionDeletesOnlyExpiredLogs) {
    const auto marker = "retain-" + mb::generateShortId(10);
    mantis().logger().warn("Test", marker + "-old", "details");
    mantis().logger().warn("Test", marker + "-new", "details");
    ASSERT_TRUE(mantis().logger().flush());

    {
        const auto path = (std::filesystem::path(mantis().dataDir()) / "mantis_logs.db").string();
        soci::session sql(soci::sqlite3, std::format("db={} timeout=5", path));
        const std::string old_message = marker + "-old";
        sql << "UPDATE mb_logs SET created_at = created_at - 3 * 86400 WHERE message = :m", soci::use(old_message);
    }

    mantis().logger().logsDb().deleteOldLogs(5);
    EXPECT_EQ(fetchLogs("level=warn&search=" + marker)["data"]["items"].size(), 2u);

    mantis().logger().logsDb().deleteOldLogs(2);
    const auto items = fetchLogs("level=warn&search=" + marker)["data"]["items"];
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0]["message"], marker + "-new");
}
