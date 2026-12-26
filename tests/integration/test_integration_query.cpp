#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <set>
#include <string>
#include <vector>

#include "../common/test_config.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

class IntegrationQueryTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        createSchemas();
        seedRecords();
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "query_posts", adminToken);
        TestHelpers::cleanupTestEntity(*client, "query_users", adminToken);
        MbServerFixture::TearDown();
    }

    TestHttp::Headers adminHeaders() const {
        return {{"Authorization", "Bearer " + adminToken}};
    }

    void createSchemas() {
        const auto headers = adminHeaders();
        const nlohmann::json posts = {
            {"name", "query_posts"},
            {"type", "base"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "price"}, {"type", "double"}, {"required", true}},
                {{"name", "status"}, {"type", "string"}}
            })}
        };
        auto postsRes = client->Post("/api/v1/schemas", headers, posts.dump(), "application/json");
        ASSERT_TRUE(postsRes != nullptr);
        ASSERT_EQ(postsRes->status, 201) << postsRes->body;

        const nlohmann::json users = {
            {"name", "query_users"},
            {"type", "auth"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
                {{"name", "password"}, {"type", "password"}, {"required", true}}
            })}
        };
        auto usersRes = client->Post("/api/v1/schemas", headers, users.dump(), "application/json");
        ASSERT_TRUE(usersRes != nullptr);
        ASSERT_EQ(usersRes->status, 201) << usersRes->body;
    }

    std::string createPost(const std::string &title, double price, const std::string &status) {
        nlohmann::json body = {{"title", title}, {"price", price}, {"status", status}};
        auto res = client->Post("/api/v1/entities/query_posts", adminHeaders(), body.dump(), "application/json");
        EXPECT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 201) << (res ? res->body : "null");
        return nlohmann::json::parse(res->body)["data"]["id"].get<std::string>();
    }

    void seedRecords() {
        for (int i = 0; i < 5; ++i) {
            postIds.push_back(createPost("Post " + std::to_string(i), 10.0 + i, i % 2 == 0 ? "open" : "closed"));
        }

        nlohmann::json user = {
            {"name", "Query User"},
            {"email", "query-user@test.com"},
            {"password", TestConfig::getTestPassword()}
        };
        auto res = client->Post("/api/v1/entities/query_users", adminHeaders(), user.dump(), "application/json");
        ASSERT_TRUE(res != nullptr);
        ASSERT_EQ(res->status, 201) << res->body;
        userId = nlohmann::json::parse(res->body)["data"]["id"].get<std::string>();
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    std::vector<std::string> postIds;
    std::string userId;
};

TEST_F(IntegrationQueryTest, SortCreatedDescPagesWithoutGapsOrDuplicates) {
    auto allRes = client->Get("/api/v1/entities/query_posts?sort=created:desc&limit=50");
    ASSERT_TRUE(allRes != nullptr);
    ASSERT_EQ(allRes->status, 200) << allRes->body;
    auto allBody = nlohmann::json::parse(allRes->body);
    ASSERT_EQ(allBody["data"]["items"].size(), postIds.size());

    std::vector<std::string> expected;
    for (const auto &item : allBody["data"]["items"]) {
        expected.push_back(item["id"].get<std::string>());
    }

    std::vector<std::string> paged;
    std::string after;
    for (int page = 0; page < 4; ++page) {
        std::string path = "/api/v1/entities/query_posts?sort=created:desc&limit=2";
        if (!after.empty()) {
            path += "&after=" + after;
        }
        auto res = client->Get(path);
        ASSERT_TRUE(res != nullptr);
        ASSERT_EQ(res->status, 200) << res->body;
        auto body = nlohmann::json::parse(res->body);
        for (const auto &item : body["data"]["items"]) {
            paged.push_back(item["id"].get<std::string>());
        }
        after = body["data"]["cursor"].get<std::string>();
        if (!body["data"]["has_more"].get<bool>()) {
            break;
        }
    }

    EXPECT_EQ(paged, expected);
    const std::set<std::string> unique(paged.begin(), paged.end());
    EXPECT_EQ(unique.size(), paged.size());
    EXPECT_EQ(paged.size(), postIds.size());
}

TEST_F(IntegrationQueryTest, RangeAndInFiltersReturnMatchingRows) {
    auto rangeRes = client->Get(R"(/api/v1/entities/query_posts?filter={"price":{"gte":12,"lt":14}})");
    ASSERT_TRUE(rangeRes != nullptr);
    ASSERT_EQ(rangeRes->status, 200) << rangeRes->body;
    auto rangeBody = nlohmann::json::parse(rangeRes->body);
    ASSERT_EQ(rangeBody["data"]["items_count"].get<int>(), 2);
    for (const auto &item : rangeBody["data"]["items"]) {
        const auto price = item["price"].get<double>();
        EXPECT_GE(price, 12.0);
        EXPECT_LT(price, 14.0);
    }

    auto inRes = client->Get(R"(/api/v1/entities/query_posts?filter={"status":{"in":["closed"]}})");
    ASSERT_TRUE(inRes != nullptr);
    ASSERT_EQ(inRes->status, 200) << inRes->body;
    auto inBody = nlohmann::json::parse(inRes->body);
    ASSERT_EQ(inBody["data"]["items_count"].get<int>(), 2);
    for (const auto &item : inBody["data"]["items"]) {
        EXPECT_EQ(item["status"], "closed");
    }
}

TEST_F(IntegrationQueryTest, UnknownFilterFieldOrOperatorReturns400) {
    auto fieldRes = client->Get(R"(/api/v1/entities/query_posts?filter={"missing":"x"})");
    ASSERT_TRUE(fieldRes != nullptr);
    EXPECT_EQ(fieldRes->status, 400) << fieldRes->body;

    auto opRes = client->Get(R"(/api/v1/entities/query_posts?filter={"title":{"contains":"Post"}})");
    ASSERT_TRUE(opRes != nullptr);
    EXPECT_EQ(opRes->status, 400) << opRes->body;
}

TEST_F(IntegrationQueryTest, FieldsProjectionOmitsOtherColumnsAndPassword) {
    auto listRes = client->Get("/api/v1/entities/query_posts?fields=id,title");
    ASSERT_TRUE(listRes != nullptr);
    ASSERT_EQ(listRes->status, 200) << listRes->body;
    auto listBody = nlohmann::json::parse(listRes->body);
    ASSERT_FALSE(listBody["data"]["items"].empty());
    const auto &item = listBody["data"]["items"][0];
    EXPECT_TRUE(item.contains("id"));
    EXPECT_TRUE(item.contains("title"));
    EXPECT_FALSE(item.contains("price"));
    EXPECT_FALSE(item.contains("status"));
    EXPECT_FALSE(item.contains("created"));

    auto userRes = client->Get("/api/v1/entities/query_users/" + userId + "?fields=id,name");
    ASSERT_TRUE(userRes != nullptr);
    ASSERT_EQ(userRes->status, 200) << userRes->body;
    auto userBody = nlohmann::json::parse(userRes->body);
    EXPECT_EQ(userBody["data"]["name"], "Query User");
    EXPECT_FALSE(userBody["data"].contains("password"));
    EXPECT_FALSE(userBody["data"].contains("email"));
}

TEST_F(IntegrationQueryTest, EqualityFilterStillWorks) {
    auto res = client->Get(R"(/api/v1/entities/query_posts?filter={"title":"Post 1"})");
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;
    auto body = nlohmann::json::parse(res->body);
    ASSERT_EQ(body["data"]["items_count"].get<int>(), 1);
    EXPECT_EQ(body["data"]["items"][0]["title"], "Post 1");
}

TEST_F(IntegrationQueryTest, DateFilterAcceptsDateOnlyAndZulu) {
    auto listed = client->Get("/api/v1/entities/query_posts?limit=1");
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    const auto created = nlohmann::json::parse(listed->body)["data"]["items"][0]["created"].get<std::string>();
    ASSERT_GE(created.size(), 10u);
    const auto day = created.substr(0, 10);

    auto dateOnly = client->Get("/api/v1/entities/query_posts?filter={\"created\":{\"gte\":\"" + day + "\"}}");
    ASSERT_TRUE(dateOnly != nullptr);
    ASSERT_EQ(dateOnly->status, 200) << dateOnly->body;
    EXPECT_GE(nlohmann::json::parse(dateOnly->body)["data"]["items_count"].get<int>(), 1);

    auto zulu = client->Get("/api/v1/entities/query_posts?filter={\"created\":{\"gte\":\"" + day + "T00:00:00Z\"}}");
    ASSERT_TRUE(zulu != nullptr);
    ASSERT_EQ(zulu->status, 200) << zulu->body;
    EXPECT_GE(nlohmann::json::parse(zulu->body)["data"]["items_count"].get<int>(), 1);
}
