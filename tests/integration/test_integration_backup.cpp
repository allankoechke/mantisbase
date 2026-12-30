#include <gtest/gtest.h>

#include <cctype>
#include <nlohmann/json.hpp>

#include "../common/test_config.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"

class IntegrationBackupTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
    }

    void TearDown() override {
        if (!entityName.empty())
            TestHelpers::cleanupTestEntity(*client, entityName, adminToken);
        MbServerFixture::TearDown();
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    std::string entityName;
};

TEST_F(IntegrationBackupTest, NonAdminsCannotCreateBackups) {
    auto anonymous = client->Post("/api/v1/sys/backups", "{}", "application/json");
    ASSERT_TRUE(anonymous != nullptr);
    EXPECT_EQ(anonymous->status, 401);

    ASSERT_FALSE(adminToken.empty());
    auto suffix = mb::generateShortId(6);
    for (char &c: suffix)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    entityName = "bkuser_" + suffix;
    const auto &entity_name = entityName;
    nlohmann::json schema = {
        {"name", entity_name},
        {"type", "auth"},
        {"rules", {
            {"list", {{"mode", "auth"}}},
            {"get", {{"mode", "auth"}}},
            {"add", {{"mode", "public"}}},
            {"update", {{"mode", "auth"}}},
            {"delete", {{"mode", ""}}}
        }},
        {"fields", nlohmann::json::array({
            {{"name", "name"}, {"type", "string"}, {"required", true}},
            {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
            {{"name", "password"}, {"type", "string"}, {"required", true}}
        })}
    };
    const TestHttp::Headers admin = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/schemas", admin, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    const auto email = entity_name + "@example.com";
    nlohmann::json user = {
        {"name", "Backup User"},
        {"email", email},
        {"password", TestConfig::getTestPassword()}
    };
    auto user_row = client->Post("/api/v1/entities/" + entity_name, admin, user.dump(), "application/json");
    ASSERT_TRUE(user_row != nullptr);
    ASSERT_TRUE(user_row->status == 200 || user_row->status == 201) << user_row->body;

    const auto user_token = TestHelpers::loginUser(*client, entity_name, email, TestConfig::getTestPassword());
    ASSERT_FALSE(user_token.empty());
    const TestHttp::Headers user_headers = {{"Authorization", "Bearer " + user_token}};
    auto forbidden = client->Post("/api/v1/sys/backups", user_headers, "{}", "application/json");
    ASSERT_TRUE(forbidden != nullptr);
    EXPECT_EQ(forbidden->status, 403);

    auto allowed = client->Post("/api/v1/sys/backups", admin, "{\"include_files\":true}", "application/json");
    ASSERT_TRUE(allowed != nullptr);
    if (mantis().dbType() != "sqlite3") {
        // Online backup is SQLite-only; admins get past auth and see why.
        EXPECT_EQ(allowed->status, 400) << allowed->body;
        EXPECT_NE(allowed->body.find("SQLite"), std::string::npos) << allowed->body;
        return;
    }
    EXPECT_EQ(allowed->status, 201) << allowed->body;
    auto body = nlohmann::json::parse(allowed->body);
    EXPECT_EQ(body["data"]["state"].get<std::string>(), "completed");
    EXPECT_TRUE(fs::exists(body["data"]["path"].get<std::string>()));

    const auto id = body["data"]["id"].get<std::string>();
    auto fetched = client->Get("/api/v1/sys/backups/" + id, admin);
    ASSERT_TRUE(fetched != nullptr);
    EXPECT_EQ(fetched->status, 200) << fetched->body;
}
