#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "mantisbase/core/database.h"
#include "mantisbase/core/models/access_rules.h"
#include "mantisbase/core/models/entity_expand.h"
#include "../common/test_config.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

namespace {

class SqlQueryCapture {
public:
    SqlQueryCapture() { mb::detail::setSqlQueryCapture(&queries_); }
    ~SqlQueryCapture() { mb::detail::setSqlQueryCapture(nullptr); }

    SqlQueryCapture(const SqlQueryCapture &) = delete;
    SqlQueryCapture &operator=(const SqlQueryCapture &) = delete;

    [[nodiscard]] int countQueryContains(const std::string &needle) const {
        return static_cast<int>(std::count_if(queries_.begin(), queries_.end(), [&](const std::string &q) {
            return q.find(needle) != std::string::npos;
        }));
    }

private:
    std::vector<std::string> queries_;
};

nlohmann::json publicRules() {
    return {
        {"list", {{"mode", "public"}}},
        {"get", {{"mode", "public"}}},
        {"add", {{"mode", "public"}}},
        {"update", {{"mode", "auth"}}},
        {"delete", {{"mode", ""}}}
    };
}

nlohmann::json adminOnlyReadRules() {
    return {
        {"list", {{"mode", ""}}},
        {"get", {{"mode", ""}}},
        {"add", {{"mode", "public"}}},
        {"update", {{"mode", "auth"}}},
        {"delete", {{"mode", ""}}}
    };
}

nlohmann::json listLockedGetPublicRules() {
    return {
        {"list", {{"mode", ""}}},
        {"get", {{"mode", "public"}}},
        {"add", {{"mode", "public"}}},
        {"update", {{"mode", "auth"}}},
        {"delete", {{"mode", ""}}}
    };
}

} // namespace

class IntegrationExpandTest : public MbServerFixture {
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
        TestHelpers::cleanupTestEntity(*client, "expand_posts", adminToken);
        TestHelpers::cleanupTestEntity(*client, "expand_posts_locked", adminToken);
        TestHelpers::cleanupTestEntity(*client, "expand_posts_listlock", adminToken);
        TestHelpers::cleanupTestEntity(*client, "expand_authors", adminToken);
        TestHelpers::cleanupTestEntity(*client, "expand_authors_locked", adminToken);
        TestHelpers::cleanupTestEntity(*client, "expand_authors_listlock", adminToken);
        MbServerFixture::TearDown();
    }

    TestHttp::Headers adminHeaders() const {
        return {{"Authorization", "Bearer " + adminToken}};
    }

    void createSchemas() {
        const auto headers = adminHeaders();

        const nlohmann::json authors = {
            {"name", "expand_authors"},
            {"type", "auth"},
            {"rules", publicRules()},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
                {{"name", "password"}, {"type", "password"}, {"required", true}},
                {{"name", "internal_note"}, {"type", "string"}, {"hidden", true}}
            })}
        };
        auto authorsRes = client->Post("/api/v1/schemas", headers, authors.dump(), "application/json");
        ASSERT_TRUE(authorsRes != nullptr);
        ASSERT_EQ(authorsRes->status, 201) << authorsRes->body;

        const nlohmann::json posts = {
            {"name", "expand_posts"},
            {"type", "base"},
            {"rules", publicRules()},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "author"}, {"type", "string"},
                 {"foreign_key", {{"entity", "expand_authors"}, {"field", "id"}}}}
            })}
        };
        auto postsRes = client->Post("/api/v1/schemas", headers, posts.dump(), "application/json");
        ASSERT_TRUE(postsRes != nullptr);
        ASSERT_EQ(postsRes->status, 201) << postsRes->body;

        const nlohmann::json lockedAuthors = {
            {"name", "expand_authors_locked"},
            {"type", "auth"},
            {"rules", adminOnlyReadRules()},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
                {{"name", "password"}, {"type", "password"}, {"required", true}}
            })}
        };
        auto lockedAuthorsRes = client->Post("/api/v1/schemas", headers, lockedAuthors.dump(), "application/json");
        ASSERT_TRUE(lockedAuthorsRes != nullptr);
        ASSERT_EQ(lockedAuthorsRes->status, 201) << lockedAuthorsRes->body;

        const nlohmann::json lockedPosts = {
            {"name", "expand_posts_locked"},
            {"type", "base"},
            {"rules", publicRules()},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "author"}, {"type", "string"},
                 {"foreign_key", {{"entity", "expand_authors_locked"}, {"field", "id"}}}}
            })}
        };
        auto lockedPostsRes = client->Post("/api/v1/schemas", headers, lockedPosts.dump(), "application/json");
        ASSERT_TRUE(lockedPostsRes != nullptr);
        ASSERT_EQ(lockedPostsRes->status, 201) << lockedPostsRes->body;

        const nlohmann::json listLockAuthors = {
            {"name", "expand_authors_listlock"},
            {"type", "auth"},
            {"rules", listLockedGetPublicRules()},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
                {{"name", "password"}, {"type", "password"}, {"required", true}}
            })}
        };
        auto listLockAuthorsRes = client->Post("/api/v1/schemas", headers, listLockAuthors.dump(), "application/json");
        ASSERT_TRUE(listLockAuthorsRes != nullptr);
        ASSERT_EQ(listLockAuthorsRes->status, 201) << listLockAuthorsRes->body;

        const nlohmann::json listLockPosts = {
            {"name", "expand_posts_listlock"},
            {"type", "base"},
            {"rules", publicRules()},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "author"}, {"type", "string"},
                 {"foreign_key", {{"entity", "expand_authors_listlock"}, {"field", "id"}}}}
            })}
        };
        auto listLockPostsRes = client->Post("/api/v1/schemas", headers, listLockPosts.dump(), "application/json");
        ASSERT_TRUE(listLockPostsRes != nullptr);
        ASSERT_EQ(listLockPostsRes->status, 201) << listLockPostsRes->body;
    }

    std::string createAuthor(const std::string &entity, const std::string &email, const std::string &name,
                             const std::string &note = {}) {
        nlohmann::json body = {
            {"name", name},
            {"email", email},
            {"password", TestConfig::getTestPassword()}
        };
        if (!note.empty()) {
            body["internal_note"] = note;
        }
        auto res = client->Post("/api/v1/entities/" + entity, adminHeaders(), body.dump(), "application/json");
        EXPECT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 201) << (res ? res->body : "null");
        auto parsed = nlohmann::json::parse(res->body);
        return parsed["data"]["id"].get<std::string>();
    }

    std::string createPost(const std::string &entity, const std::string &title, const std::string &author_id) {
        nlohmann::json body = {{"title", title}, {"author", author_id}};
        auto res = client->Post("/api/v1/entities/" + entity, adminHeaders(), body.dump(), "application/json");
        EXPECT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 201) << (res ? res->body : "null");
        auto parsed = nlohmann::json::parse(res->body);
        return parsed["data"]["id"].get<std::string>();
    }

    void seedRecords() {
        authorId = createAuthor("expand_authors", "expand-author@test.com", "Ada", "secret-note");
        ASSERT_FALSE(authorId.empty());
        postId = createPost("expand_posts", "Hello expand", authorId);
        ASSERT_FALSE(postId.empty());
        for (int i = 0; i < 4; ++i) {
            createPost("expand_posts", "Batch " + std::to_string(i), authorId);
        }

        lockedAuthorId = createAuthor("expand_authors_locked", "locked-author@test.com", "Locked");
        ASSERT_FALSE(lockedAuthorId.empty());
        lockedPostId = createPost("expand_posts_locked", "Locked post", lockedAuthorId);
        ASSERT_FALSE(lockedPostId.empty());

        listLockAuthorId = createAuthor("expand_authors_listlock", "listlock-author@test.com", "ListLock");
        ASSERT_FALSE(listLockAuthorId.empty());
        listLockPostId = createPost("expand_posts_listlock", "List lock post", listLockAuthorId);
        ASSERT_FALSE(listLockPostId.empty());
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    std::string authorId;
    std::string postId;
    std::string lockedAuthorId;
    std::string lockedPostId;
    std::string listLockAuthorId;
    std::string listLockPostId;
};

TEST_F(IntegrationExpandTest, GetExpandIncludesAuthorObject) {
    auto res = client->Get("/api/v1/entities/expand_posts/" + postId + "?expand=author");
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;

    auto body = nlohmann::json::parse(res->body);
    ASSERT_TRUE(body["data"]["author"].is_object()) << res->body;
    EXPECT_EQ(body["data"]["author"]["id"], authorId);
    EXPECT_EQ(body["data"]["author"]["name"], "Ada");
    EXPECT_FALSE(body["data"]["author"].contains("password"));
    EXPECT_FALSE(body["data"]["author"].contains("internal_note"));
}

TEST_F(IntegrationExpandTest, GetWithoutExpandKeepsAuthorId) {
    auto res = client->Get("/api/v1/entities/expand_posts/" + postId);
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;

    auto body = nlohmann::json::parse(res->body);
    ASSERT_TRUE(body["data"]["author"].is_string()) << res->body;
    EXPECT_EQ(body["data"]["author"], authorId);
}

TEST_F(IntegrationExpandTest, DeniedAuthorGetKeepsId) {
    auto res = client->Get("/api/v1/entities/expand_posts_locked/" + lockedPostId + "?expand=author");
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;

    auto body = nlohmann::json::parse(res->body);
    ASSERT_TRUE(body["data"]["author"].is_string()) << res->body;
    EXPECT_EQ(body["data"]["author"], lockedAuthorId);
    EXPECT_FALSE(body["data"]["author"].is_object());
}

TEST_F(IntegrationExpandTest, AdminExpandReadsLockedAuthor) {
    auto res = client->Get("/api/v1/entities/expand_posts_locked/" + lockedPostId + "?expand=author", adminHeaders());
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;

    auto body = nlohmann::json::parse(res->body);
    ASSERT_TRUE(body["data"]["author"].is_object()) << res->body;
    EXPECT_EQ(body["data"]["author"]["id"], lockedAuthorId);
    EXPECT_FALSE(body["data"]["author"].contains("password"));
}

TEST_F(IntegrationExpandTest, ListExpandIncludesAuthorObjects) {
    auto res = client->Get("/api/v1/entities/expand_posts?expand=author&limit=50");
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;

    auto body = nlohmann::json::parse(res->body);
    ASSERT_TRUE(body["data"]["items"].is_array());
    ASSERT_GE(body["data"]["items"].size(), 5u);
    for (const auto &item : body["data"]["items"]) {
        ASSERT_TRUE(item["author"].is_object()) << item.dump();
        EXPECT_EQ(item["author"]["id"], authorId);
        EXPECT_FALSE(item["author"].contains("password"));
        EXPECT_FALSE(item["author"].contains("internal_note"));
    }
}

TEST_F(IntegrationExpandTest, ListExpandRequiresRelatedListRule) {
    auto getRes = client->Get("/api/v1/entities/expand_posts_listlock/" + listLockPostId + "?expand=author");
    ASSERT_TRUE(getRes != nullptr);
    ASSERT_EQ(getRes->status, 200) << getRes->body;
    auto getBody = nlohmann::json::parse(getRes->body);
    ASSERT_TRUE(getBody["data"]["author"].is_object()) << getRes->body;

    auto listRes = client->Get("/api/v1/entities/expand_posts_listlock?expand=author");
    ASSERT_TRUE(listRes != nullptr);
    ASSERT_EQ(listRes->status, 200) << listRes->body;
    auto listBody = nlohmann::json::parse(listRes->body);
    ASSERT_FALSE(listBody["data"]["items"].empty());
    ASSERT_TRUE(listBody["data"]["items"][0]["author"].is_string()) << listRes->body;
    EXPECT_EQ(listBody["data"]["items"][0]["author"], listLockAuthorId);
}

TEST_F(IntegrationExpandTest, UnknownExpandNameReturns400) {
    auto getRes = client->Get("/api/v1/entities/expand_posts/" + postId + "?expand=comments");
    ASSERT_TRUE(getRes != nullptr);
    EXPECT_EQ(getRes->status, 400) << getRes->body;
    auto getBody = nlohmann::json::parse(getRes->body);
    EXPECT_NE(getBody.value("error", "").find("comments"), std::string::npos);

    auto listRes = client->Get("/api/v1/entities/expand_posts?expand=title");
    ASSERT_TRUE(listRes != nullptr);
    EXPECT_EQ(listRes->status, 400) << listRes->body;
}

TEST_F(IntegrationExpandTest, ListExpandUsesSingleInLookup) {
    auto posts = mantis().entity("expand_posts");
    auto page = posts.listPage({{"pagination", {{"limit", 50}}}});
    ASSERT_GE(page.items.size(), 5u);

    const nlohmann::json adminAuth = {{"type", "admin"}};
    const nlohmann::json verification = nlohmann::json::object();
    const mb::MbAccessEvalContext ctx{adminAuth, verification, nullptr};

    SqlQueryCapture capture;
    mb::expandEntityRecords(mantis(), posts, page.items, "author", ctx, mb::ExpandParentOp::List);

    EXPECT_EQ(capture.countQueryContains(" IN "), 1);
    EXPECT_EQ(capture.countQueryContains("expand_authors"), 1);
    for (const auto &item : page.items) {
        ASSERT_TRUE(item["author"].is_object()) << item.dump();
        EXPECT_EQ(item["author"]["id"], authorId);
        EXPECT_FALSE(item["author"].contains("password"));
    }
}
