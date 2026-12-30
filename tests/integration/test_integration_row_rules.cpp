#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <set>
#include <string>

#include "../common/test_config.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"
#include "mantisbase/core/expr_evaluator.h"

namespace {

nlohmann::json custom(const std::string &expr) {
    return {{"mode", "custom"}, {"expr", expr}};
}

const std::string kOwner = "@auth.id == @record.owner_id";

} // namespace

class IntegrationRowRulesTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());

        createSchema({
            {"name", "row_users"},
            {"type", "auth"},
            {"rules", {
                {"list", custom("@record.id == @auth.id")},
                {"get", custom("@record.id == @auth.id")},
                {"add", {{"mode", "public"}}},
                {"update", {{"mode", ""}}},
                {"delete", {{"mode", ""}}}
            }},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
                {{"name", "password"}, {"type", "password"}, {"required", true}}
            })}
        });
        createSchema(notesSchema());

        aliceId = createUser("alice@row.test");
        bobId = createUser("bob@row.test");
        alice = bearer(TestHelpers::loginUser(*client, "row_users", "alice@row.test", TestConfig::getTestPassword()));
        bob = bearer(TestHelpers::loginUser(*client, "row_users", "bob@row.test", TestConfig::getTestPassword()));
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "row_notes", adminToken);
        TestHelpers::cleanupTestEntity(*client, "row_users", adminToken);
        MbServerFixture::TearDown();
    }

    static nlohmann::json notesSchema() {
        return {
            {"name", "row_notes"},
            {"type", "base"},
            {"rules", {
                {"list", custom(kOwner)},
                {"get", custom(kOwner)},
                {"add", {{"mode", "public"}}},
                {"update", custom(kOwner + " && (!@req.body.has('owner_id') || @req.body.owner_id == @auth.id)")},
                {"delete", custom(kOwner)}
            }},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "owner_id"}, {"type", "string"},
                 {"foreign_key", {{"entity", "row_users"}, {"field", "id"}}}},
                {{"name", "shared"}, {"type", "bool"}},
                {{"name", "rank"}, {"type", "int"}},
                {{"name", "secret_note"}, {"type", "string"}, {"hidden", true}}
            })}
        };
    }

    static TestHttp::Headers bearer(const std::string &token) {
        EXPECT_FALSE(token.empty());
        return {{"Authorization", "Bearer " + token}};
    }

    TestHttp::Headers admin() const { return {{"Authorization", "Bearer " + adminToken}}; }

    void createSchema(const nlohmann::json &schema) {
        const auto res = client->Post("/api/v1/schemas", admin(), schema.dump(), "application/json");
        ASSERT_TRUE(res != nullptr);
        ASSERT_EQ(res->status, 201) << res->body;
    }

    int patchRules(const nlohmann::json &rules) {
        const auto res = client->Patch("/api/v1/schemas/row_notes", admin(),
                                       nlohmann::json{{"rules", rules}}.dump(), "application/json");
        return res ? res->status : 0;
    }

    std::string createUser(const std::string &email) {
        const nlohmann::json body = {{"name", email}, {"email", email}, {"password", TestConfig::getTestPassword()}};
        return create("row_users", body);
    }

    std::string create(const std::string &entity, const nlohmann::json &body) {
        const auto res = client->Post("/api/v1/entities/" + entity, admin(), body.dump(), "application/json");
        EXPECT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 201) << res->body;
        return nlohmann::json::parse(res->body)["data"]["id"].get<std::string>();
    }

    std::string note(const std::string &title, const nlohmann::json &owner, const nlohmann::json &extra = {}) {
        nlohmann::json body = {{"title", title}, {"owner_id", owner}};
        if (extra.is_object()) body.update(extra);
        return create("row_notes", body);
    }

    int status(const std::unique_ptr<TestHttp::Response> &res) {
        lastBody = res ? res->body : "";
        return res ? res->status : 0;
    }

    int get(const std::string &id, const TestHttp::Headers &headers = {}) {
        return status(client->Get("/api/v1/entities/row_notes/" + id, headers));
    }

    int patch(const std::string &id, const nlohmann::json &body, const TestHttp::Headers &headers = {}) {
        return status(client->Patch("/api/v1/entities/row_notes/" + id, headers, body.dump(), "application/json"));
    }

    std::set<std::string> listed(const std::string &query, const TestHttp::Headers &headers) {
        const auto res = client->Get("/api/v1/entities/row_notes" + query, headers);
        EXPECT_TRUE(res != nullptr);
        EXPECT_EQ(res->status, 200) << res->body;
        std::set<std::string> ids;
        if (res->status != 200) return ids;
        const auto body = nlohmann::json::parse(res->body);
        for (const auto &item: body["data"]["items"])
            ids.insert(item["id"].get<std::string>());
        return ids;
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken, aliceId, bobId, lastBody;
    TestHttp::Headers alice, bob;
};

TEST_F(IntegrationRowRulesTest, OwnerRuleGuardsGetPatchAndDelete) {
    const auto id = note("mine", aliceId);

    EXPECT_EQ(get(id, alice), 200) << lastBody;
    EXPECT_EQ(get(id, bob), 403) << lastBody;
    EXPECT_EQ(get(id), 401) << lastBody;
    EXPECT_EQ(get(id, admin()), 200) << lastBody;
    EXPECT_EQ(get("missing", alice), 404) << lastBody;
    EXPECT_EQ(get("missing"), 401) << lastBody;

    EXPECT_EQ(patch(id, {{"title", "taken"}}, bob), 403) << lastBody;
    EXPECT_EQ(patch(id, {{"title", "taken"}}), 401) << lastBody;
    EXPECT_EQ(patch(id, {{"title", "renamed"}}, alice), 200) << lastBody;

    const auto path = "/api/v1/entities/row_notes/" + id;
    EXPECT_EQ(status(client->Delete(path, bob)), 403) << lastBody;
    EXPECT_EQ(status(client->Delete(path)), 401) << lastBody;
    EXPECT_EQ(get(id, alice), 200) << lastBody;
    EXPECT_EQ(nlohmann::json::parse(lastBody)["data"]["title"], "renamed");
    EXPECT_EQ(status(client->Delete(path, alice)), 204) << lastBody;
}

TEST_F(IntegrationRowRulesTest, UnownedRowsStayPrivate) {
    const auto id = note("orphan", nullptr);
    EXPECT_EQ(get(id), 401) << lastBody;
    EXPECT_EQ(get(id, alice), 403) << lastBody;
    EXPECT_TRUE(listed("", alice).empty());
}

TEST_F(IntegrationRowRulesTest, PatchBodyIsVisibleToTheRule) {
    const auto id = note("mine", aliceId);
    EXPECT_EQ(patch(id, {{"owner_id", bobId}}, alice), 403) << lastBody;
    EXPECT_EQ(patch(id, {{"owner_id", nullptr}}, alice), 403) << lastBody;
    EXPECT_EQ(patch(id, {{"owner_id", aliceId}, {"title", "same owner"}}, alice), 200) << lastBody;

    // A form must not hide the same field from the rule.
    const auto [body, type] = TestHttp::buildMultipart({{"owner_id", bobId}}, {});
    EXPECT_EQ(status(client->Patch("/api/v1/entities/row_notes/" + id, alice, body, type)), 403) << lastBody;
    EXPECT_EQ(get(id, alice), 200) << lastBody;
}

TEST_F(IntegrationRowRulesTest, ListReturnsOnlyVisibleRows) {
    const auto a1 = note("a1", aliceId, {{"rank", 1}});
    const auto b1 = note("b1", bobId, {{"rank", 2}});
    const auto a2 = note("a2", aliceId, {{"rank", 3}});
    note("none", nullptr);

    EXPECT_EQ(listed("", alice), (std::set<std::string>{a1, a2}));
    EXPECT_EQ(listed("", bob), (std::set<std::string>{b1}));
    EXPECT_EQ(listed("", admin()).size(), 4u);
    EXPECT_EQ(listed("?fields=title", alice), (std::set<std::string>{a1, a2}));
    EXPECT_TRUE(listed(R"(?filter={"title":"b1"})", alice).empty());
    EXPECT_EQ(listed("?limit=1", alice), (std::set<std::string>{a1}));
    EXPECT_EQ(listed("?limit=1&after=" + a1, alice), (std::set<std::string>{a2}));
    EXPECT_EQ(listed("?sort=rank&after=" + a1, alice), (std::set<std::string>{a2}));

    // Another user's row cannot be used to probe its sort values.
    EXPECT_EQ(status(client->Get("/api/v1/entities/row_notes?sort=rank&after=" + b1, alice)), 400) << lastBody;
    EXPECT_EQ(status(client->Get("/api/v1/entities/row_notes")), 401) << lastBody;
}

TEST_F(IntegrationRowRulesTest, BatchChecksEachStoredRow) {
    const auto mine = note("mine", aliceId);
    const auto theirs = note("theirs", bobId);
    const std::string path = "/api/v1/batch/entities/row_notes";

    const auto update = [&](const nlohmann::json &items, const TestHttp::Headers &headers) {
        return status(client->Patch(path, headers, items.dump(), "application/json"));
    };
    EXPECT_EQ(update({{{"id", mine}, {"title", "x"}}, {{"id", theirs}, {"title", "x"}}}, alice), 403) << lastBody;
    // Handlers trim ids, so padding must not hide the row from the rule.
    EXPECT_EQ(update(nlohmann::json::array({{{"id", " " + theirs + " "}, {"title", "x"}}}), alice), 403) << lastBody;
    EXPECT_EQ(update(nlohmann::json::array({{{"id", mine}, {"owner_id", bobId}}}), alice), 403) << lastBody;
    EXPECT_EQ(update(nlohmann::json::array({{{"id", mine}, {"title", "x"}}}), {}), 401) << lastBody;
    EXPECT_EQ(update(nlohmann::json::array({{{"id", mine}, {"title", "ok"}}}), alice), 200) << lastBody;

    const auto remove = [&](const nlohmann::json &ids, const TestHttp::Headers &headers) {
        return status(client->Delete(path, headers, ids.dump(), "application/json"));
    };
    EXPECT_EQ(remove({mine, theirs}, alice), 403) << lastBody;
    EXPECT_EQ(get(mine, alice), 200) << lastBody;
    EXPECT_EQ(remove(nlohmann::json::array({mine}), alice), 200) << lastBody;
    EXPECT_EQ(get(theirs, bob), 200) << lastBody;
    EXPECT_EQ(nlohmann::json::parse(lastBody)["data"]["title"], "theirs");
}

TEST_F(IntegrationRowRulesTest, ExpandChecksTheRelatedRow) {
    ASSERT_EQ(patchRules({{"list", {{"mode", "public"}}}, {"get", {{"mode", "public"}}}}), 200);
    const auto mine = note("mine", aliceId);
    const auto theirs = note("theirs", bobId);

    const auto owner = [&](const std::string &id) {
        EXPECT_EQ(get(id + "?expand=owner_id", alice), 200) << lastBody;
        return nlohmann::json::parse(lastBody)["data"]["owner_id"];
    };
    EXPECT_TRUE(owner(mine).is_object());
    EXPECT_EQ(owner(theirs), bobId);

    ASSERT_EQ(status(client->Get("/api/v1/entities/row_notes?expand=owner_id", alice)), 200) << lastBody;
    const auto page = nlohmann::json::parse(lastBody);
    ASSERT_EQ(page["data"]["items"].size(), 2u);
    for (const auto &item: page["data"]["items"])
        EXPECT_EQ(item["owner_id"].is_object(), item["id"] == mine) << item;
}

TEST_F(IntegrationRowRulesTest, ListRulesAreCheckedWhenSaved) {
    for (const auto &expr: {
             "@record.rank > 3",
             "@record.title.startsWith('a')",
             "@record.owner_id == @record.title",
             "@record.nope == 1",
             "@record.secret_note == @auth.id",
             "@record.title && true",
             "let me = @auth.id; @record.owner_id == me",
             "@record != null"
         }) {
        EXPECT_EQ(patchRules({{"list", custom(expr)}}), 400) << expr;
    }
    // Single-row rules are evaluated directly and keep the whole language.
    EXPECT_EQ(patchRules({{"get", custom("@record.title.startsWith('a')")}}), 200);
}

TEST_F(IntegrationRowRulesTest, ListSqlMatchesEvaluation) {
    note("a", aliceId, {{"shared", true}, {"rank", 1}});
    note("b", bobId, {{"shared", false}, {"rank", 2}});
    note("c", nullptr, {{"shared", true}});
    note("d", nullptr);
    note("it's", aliceId, {{"rank", 5}});

    const auto entity = mantis().entity("row_notes");
    const auto rows = entity.list();
    ASSERT_EQ(rows.size(), 5u);

    const nlohmann::json user = {
        {"id", aliceId}, {"type", "user"}, {"user", {{"role", "editor"}, {"teams", {aliceId, bobId}}, {"rank", 2}}}
    };
    const nlohmann::json guest = {{"id", nullptr}, {"type", "guest"}, {"user", nullptr}};

    for (const std::string expr: {
             "@auth.id == @record.owner_id",
             "@record.owner_id != @auth.id",
             "!(@record.owner_id == @auth.id)",
             "!(@record.owner_id != @auth.id)",
             "@record.owner_id == null",
             "null != @record.owner_id",
             "@record.shared",
             "!@record.shared",
             "@record.shared == true || @record.owner_id == @auth.id",
             "@record.shared != true && @record.owner_id == @auth.id",
             "@auth.user.role == 'editor' || @record.shared == true",
             "@auth.user.role == 'editor' && @record.shared == true",
             "@record.owner_id in @auth.user.teams",
             "@record.shared == true || @record.owner_id in @auth.user.teams",
             "@auth.user.role.startsWith('e') || @record.shared == true",
             "@record.shared == true || @auth.user.role.startsWith('e')",
             "!(@record.shared == true && @auth.user.role.startsWith('x'))",
             "@record.rank in [1, 5]",
             "@record.rank not in [1, 5]",
             "@record.rank not in [1, null]",
             "@record.rank in []",
             "@record.rank == @auth.user.rank",
             "@record.rank == 1.0",
             "@record.rank == 1.5",
             "@record.rank != 1.5",
             "@record.rank == '1'",
             "@record.rank != '1'",
             "@record['title'] == \"it's\"",
             "@record.title == @req.body.title",
             "(@record.title == 'a' || @record.title == 'b') && !(@record.owner_id == @auth.id)"
         }) {
        for (const auto &auth: {user, guest}) {
            nlohmann::json vars = {{"auth", auth}, {"req", {{"body", nlohmann::json::object()}}}};
            const mb::MbListRuleFilter rule{expr, vars};

            std::set<std::string> expected, actual;
            for (const auto &row: rows) {
                vars["record"] = row;
                if (mb::Expr::eval(expr, vars)) expected.insert(row["title"].get<std::string>());
            }
            for (const auto &row: entity.listPage({}, &rule).items) actual.insert(row["title"].get<std::string>());
            EXPECT_EQ(actual, expected) << expr << " as " << auth["type"];
        }
    }

    // Stricter than evaluation: a guest's missing id never matches rows without an owner.
    const mb::MbListRuleFilter rule{"@record.owner_id in [@auth.id]", {{"auth", guest}}};
    EXPECT_TRUE(entity.listPage({}, &rule).items.empty());
}
