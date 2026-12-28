#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_config.h"
#include "../common/test_http_client.h"

namespace {
    nlohmann::json parseBody(const TestHttp::Response &res) {
        return nlohmann::json::parse(res.body);
    }
}

class IntegrationApiKeyPermissionsTest : public MbServerFixture {
protected:
    static constexpr const char *kUsers = "perm_users";
    static constexpr const char *kPosts = "perm_posts";
    static constexpr const char *kEmail = "permuser@example.com";

    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());

        const TestHttp::Headers admin = {{"Authorization", "Bearer " + adminToken}};
        const nlohmann::json users = {
            {"name", kUsers},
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
        const nlohmann::json posts = {
            {"name", kPosts},
            {"type", "base"},
            {"rules", {
                {"list", {{"mode", "auth"}}},
                {"get", {{"mode", "auth"}}},
                {"add", {{"mode", "auth"}}},
                {"update", {{"mode", "auth"}}},
                {"delete", {{"mode", "auth"}}}
            }},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}}
            })}
        };
        ASSERT_EQ(client->Post("/api/v1/schemas", admin, users.dump(), "application/json")->status, 201);
        ASSERT_EQ(client->Post("/api/v1/schemas", admin, posts.dump(), "application/json")->status, 201);

        const nlohmann::json user = {
            {"name", "Perm User"},
            {"email", kEmail},
            {"password", TestConfig::getTestPassword()}
        };
        auto created = client->Post(std::string("/api/v1/entities/") + kUsers, admin, user.dump(), "application/json");
        ASSERT_TRUE(created);
        ASSERT_EQ(created->status, 201);
        userId = parseBody(*created)["data"]["id"].get<std::string>();
        userToken = TestHelpers::loginUser(*client, kUsers, kEmail, TestConfig::getTestPassword());
        ASSERT_FALSE(userToken.empty());

        auto post = client->Post(std::string("/api/v1/entities/") + kPosts, admin,
                                 R"({"title":"Hello"})", "application/json");
        ASSERT_TRUE(post);
        ASSERT_EQ(post->status, 201);
        postId = parseBody(*post)["data"]["id"].get<std::string>();
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, kPosts, adminToken);
        TestHelpers::cleanupTestEntity(*client, kUsers, adminToken);
        MbServerFixture::TearDown();
    }

    std::string createKey(const nlohmann::json &permissions) {
        const TestHttp::Headers headers = {{"Authorization", "Bearer " + userToken}};
        nlohmann::json body = {{"label", "perm key"}, {"permissions", permissions}};
        auto res = client->Post(std::string("/api/v1/auth/") + kUsers + "/api-keys", headers, body.dump(), "application/json");
        EXPECT_TRUE(res);
        EXPECT_EQ(res->status, 201) << res->body;
        return parseBody(*res)["data"]["key"].get<std::string>();
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    std::string userToken;
    std::string userId;
    std::string postId;
};

TEST_F(IntegrationApiKeyPermissionsTest, RejectsUnknownPermission) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + userToken}};
    auto res = client->Post(std::string("/api/v1/auth/") + kUsers + "/api-keys", headers,
                            R"({"label":"bad","permissions":["read"]})", "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 400);
}

TEST_F(IntegrationApiKeyPermissionsTest, RestrictedKeyCannotExceedItsPermissionsOrOwner) {
    const auto key = createKey(nlohmann::json::array({std::string("entities:") + kPosts + ":list"}));
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + key}};

    auto list = client->Get(std::string("/api/v1/entities/") + kPosts, headers);
    ASSERT_TRUE(list);
    EXPECT_EQ(list->status, 200);

    auto get = client->Get(std::string("/api/v1/entities/") + kPosts + "/" + postId, headers);
    ASSERT_TRUE(get);
    EXPECT_EQ(get->status, 403);

    auto schemas = client->Get("/api/v1/schemas", headers);
    ASSERT_TRUE(schemas);
    EXPECT_EQ(schemas->status, 403);
}

TEST_F(IntegrationApiKeyPermissionsTest, FullAccessKeyStillHonorsOwnerRules) {
    const auto key = createKey(nlohmann::json::array());
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + key}};
    auto schemas = client->Get("/api/v1/schemas", headers);
    ASSERT_TRUE(schemas);
    EXPECT_EQ(schemas->status, 403);

    auto list = client->Get(std::string("/api/v1/entities/") + kPosts, headers);
    ASSERT_TRUE(list);
    EXPECT_EQ(list->status, 200);
}

TEST_F(IntegrationApiKeyPermissionsTest, DeletedOwnerInvalidatesKey) {
    const auto key = createKey(nlohmann::json::array());
    const TestHttp::Headers admin = {{"Authorization", "Bearer " + adminToken}};
    auto deleted = client->Delete(std::string("/api/v1/entities/") + kUsers + "/" + userId, admin);
    ASSERT_TRUE(deleted);
    EXPECT_EQ(deleted->status, 204);

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + key}};
    auto list = client->Get(std::string("/api/v1/entities/") + kPosts, headers);
    ASSERT_TRUE(list);
    EXPECT_EQ(list->status, 401);
}
