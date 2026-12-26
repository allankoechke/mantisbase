#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

class IntegrationBatchTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        createSchemas();
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "batch_posts", adminToken);
        TestHelpers::cleanupTestEntity(*client, "batch_locked", adminToken);
        TestHelpers::cleanupTestEntity(*client, "batch_custom", adminToken);
        MbServerFixture::TearDown();
    }

    TestHttp::Headers adminHeaders() const {
        return {{"Authorization", "Bearer " + adminToken}};
    }

    void createSchemas() {
        const auto headers = adminHeaders();
        const nlohmann::json posts = {
            {"name", "batch_posts"},
            {"type", "base"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}}
            })}
        };
        auto postsRes = client->Post("/api/v1/schemas", headers, posts.dump(), "application/json");
        ASSERT_TRUE(postsRes != nullptr);
        ASSERT_EQ(postsRes->status, 201) << postsRes->body;

        const nlohmann::json locked = {
            {"name", "batch_locked"},
            {"type", "base"},
            {"rules", {
                {"list", {{"mode", "public"}}},
                {"get", {{"mode", "public"}}},
                {"add", {{"mode", "auth"}}},
                {"update", {{"mode", "auth"}}},
                {"delete", {{"mode", ""}}}
            }},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}}
            })}
        };
        auto lockedRes = client->Post("/api/v1/schemas", headers, locked.dump(), "application/json");
        ASSERT_TRUE(lockedRes != nullptr);
        ASSERT_EQ(lockedRes->status, 201) << lockedRes->body;

        const nlohmann::json custom = {
            {"name", "batch_custom"},
            {"type", "base"},
            {"rules", {
                {"list", {{"mode", "public"}}},
                {"get", {{"mode", "public"}}},
                {"add", {{"mode", "custom"}, {"expr", "@req.body.title != \"deny\""}}},
                {"update", {{"mode", "public"}}},
                {"delete", {{"mode", "public"}}}
            }},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}}
            })}
        };
        auto customRes = client->Post("/api/v1/schemas", headers, custom.dump(), "application/json");
        ASSERT_TRUE(customRes != nullptr);
        ASSERT_EQ(customRes->status, 201) << customRes->body;
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
};

TEST_F(IntegrationBatchTest, CreateUpdateAndDeleteRecords) {
    const nlohmann::json createBody = nlohmann::json::array({
        {{"title", "One"}},
        {{"title", "Two"}}
    });
    auto created = client->Post("/api/v1/batch/entities/batch_posts", createBody.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    auto createdBody = nlohmann::json::parse(created->body);
    ASSERT_EQ(createdBody["data"]["ok"].get<int>(), 2);
    ASSERT_EQ(createdBody["data"]["items"].size(), 2u);
    const auto id1 = createdBody["data"]["items"][0]["data"]["id"].get<std::string>();
    const auto id2 = createdBody["data"]["items"][1]["data"]["id"].get<std::string>();

    const nlohmann::json patchBody = nlohmann::json::array({
        {{"id", id1}, {"title", "One updated"}},
        {{"id", id2}, {"title", "Two updated"}}
    });
    auto patched = client->Patch("/api/v1/batch/entities/batch_posts", {}, patchBody.dump(), "application/json");
    ASSERT_TRUE(patched != nullptr);
    ASSERT_EQ(patched->status, 200) << patched->body;
    auto patchedBody = nlohmann::json::parse(patched->body);
    EXPECT_EQ(patchedBody["data"]["items"][0]["data"]["title"], "One updated");
    EXPECT_EQ(patchedBody["data"]["items"][1]["data"]["title"], "Two updated");

    const nlohmann::json deleteBody = nlohmann::json::array({id1, id2});
    auto deleted = client->Delete("/api/v1/batch/entities/batch_posts", deleteBody.dump(), "application/json");
    ASSERT_TRUE(deleted != nullptr);
    ASSERT_EQ(deleted->status, 200) << deleted->body;
    EXPECT_EQ(nlohmann::json::parse(deleted->body)["data"]["ok"].get<int>(), 2);

    auto gone = client->Get("/api/v1/entities/batch_posts/" + id1);
    ASSERT_TRUE(gone != nullptr);
    EXPECT_EQ(gone->status, 404);
}

TEST_F(IntegrationBatchTest, RejectsEmptyAndOversizedBodies) {
    auto empty = client->Post("/api/v1/batch/entities/batch_posts", "[]", "application/json");
    ASSERT_TRUE(empty != nullptr);
    EXPECT_EQ(empty->status, 400) << empty->body;

    nlohmann::json tooMany = nlohmann::json::array();
    for (int i = 0; i < 101; ++i) {
        tooMany.push_back({{"title", "n" + std::to_string(i)}});
    }
    auto oversized = client->Post("/api/v1/batch/entities/batch_posts", tooMany.dump(), "application/json");
    ASSERT_TRUE(oversized != nullptr);
    EXPECT_EQ(oversized->status, 400) << oversized->body;
}

TEST_F(IntegrationBatchTest, AuthAddRuleBlocksGuests) {
    const nlohmann::json body = nlohmann::json::array({{{"title", "Nope"}}});
    auto guest = client->Post("/api/v1/batch/entities/batch_locked", body.dump(), "application/json");
    ASSERT_TRUE(guest != nullptr);
    EXPECT_EQ(guest->status, 401) << guest->body;

    auto admin = client->Post("/api/v1/batch/entities/batch_locked", adminHeaders(), body.dump(), "application/json");
    ASSERT_TRUE(admin != nullptr);
    EXPECT_EQ(admin->status, 201) << admin->body;
}

TEST_F(IntegrationBatchTest, CustomAddRuleEvaluatesEachItem) {
    const nlohmann::json allowed = nlohmann::json::array({{{"title", "ok"}}});
    auto ok = client->Post("/api/v1/batch/entities/batch_custom", allowed.dump(), "application/json");
    ASSERT_TRUE(ok != nullptr);
    EXPECT_EQ(ok->status, 201) << ok->body;

    const nlohmann::json mixed = nlohmann::json::array({
        {{"title", "ok"}},
        {{"title", "deny"}}
    });
    auto denied = client->Post("/api/v1/batch/entities/batch_custom", mixed.dump(), "application/json");
    ASSERT_TRUE(denied != nullptr);
    EXPECT_EQ(denied->status, 403) << denied->body;

    auto listed = client->Get("/api/v1/entities/batch_custom?filter={\"title\":\"deny\"}");
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    EXPECT_EQ(nlohmann::json::parse(listed->body)["data"]["items_count"].get<int>(), 0);
}
