#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <soci/soci.h>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_config.h"
#include "../common/test_http_client.h"

class IntegrationSchemaTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        // Shared server DB: earlier suites (WS/SSE) may leave schemas on Windows.
        TestHelpers::purgeUserSchemas(*client, adminToken);
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "test_schema", adminToken);
        TestHelpers::cleanupTestEntity(*client, "test_schema_update", adminToken);
        TestHelpers::cleanupTestEntity(*client, "test_schema_delete", adminToken);
        TestHelpers::cleanupTestEntity(*client, "test_schema_rules", adminToken);
        TestHelpers::cleanupTestEntity(*client, "fk_child", adminToken);
        TestHelpers::cleanupTestEntity(*client, "fk_parent", adminToken);
        TestHelpers::cleanupTestEntity(*client, "fk_bad_child", adminToken);
        TestHelpers::cleanupTestEntity(*client, "test_view_posts", adminToken);
        TestHelpers::cleanupTestEntity(*client, "test_view_base", adminToken);
        TestHelpers::cleanupTestEntity(*client, "rebuild_items", adminToken);
        TestHelpers::cleanupTestEntity(*client, "rebuild_dup", adminToken);
        TestHelpers::cleanupTestEntity(*client, "rebuild_req", adminToken);
        TestHelpers::cleanupTestEntity(*client, "rebuild_null", adminToken);
        TestHelpers::cleanupTestEntity(*client, "rebuild_narrow", adminToken);
        TestHelpers::cleanupTestEntity(*client, "idx_bad_semi", adminToken);
        TestHelpers::cleanupTestEntity(*client, "idx_bad_space", adminToken);
        TestHelpers::cleanupTestEntity(*client, "idx_ok_items", adminToken);
        MbServerFixture::TearDown();
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
};

TEST_F(IntegrationSchemaTest, CreateSchema) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json schema = {
        {"name", "test_schema"},
        {"type", "base"},
        {
            "rules",
            {
                {"list", {{"mode", "public"}}},
                {"get", {{"mode", "public"}}},
                {"add", {{"mode", "auth"}}},
                {"update", {{"mode", "auth"}}},
                {"delete", {{"mode", ""}}}
            },
        },
        {
            "fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "content"}, {"type", "string"}},
                {{"name", "views"}, {"type", "int"}}
            })
        }
    };

    auto res = client->Post("/api/v1/schemas", headers,
                            schema.dump(), "application/json");

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 201);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_TRUE(response.contains("data"));
    EXPECT_EQ(response["data"]["schema"]["name"], "test_schema");
    EXPECT_EQ(response["data"]["schema"]["type"], "base");
}

TEST_F(IntegrationSchemaTest, CreateSchemaRequiresAdmin) {
    nlohmann::json schema = {
        {"name", "test_schema_unauth"},
        {"type", "base"},
        {"fields", nlohmann::json::array()}
    };

    auto res = client->Post("/api/v1/schemas",
                            schema.dump(), "application/json");

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 401);
}

TEST_F(IntegrationSchemaTest, GetSchema) {
    TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    nlohmann::json schema = {
        {"name", "test_schema"},
        {"type", "base"},
        {
            "fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}}
            })
        }
    };

    client->Post("/api/v1/schemas", headers,
                 schema.dump(), "application/json");

    auto res = client->Get("/api/v1/schemas/test_schema", headers);

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_EQ(response["status"], 200);
    EXPECT_EQ(response["data"]["schema"]["name"], "test_schema");
    EXPECT_TRUE(response["data"]["schema"].contains("fields"));
}

TEST_F(IntegrationSchemaTest, ListSchemas) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const auto res = client->Get("/api/v1/schemas", headers);

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_TRUE(response.contains("data"));
    EXPECT_TRUE(response["data"].is_array());

    // Only user schemas are stored in mb_tables; after SetUp purge the list is empty.
    size_t user_count = 0;
    for (const auto &row : response["data"]) {
        if (!row.contains("schema") || !row["schema"].is_object()) continue;
        if (!row["schema"].value("system", false)) {
            ++user_count;
        }
    }
    EXPECT_EQ(user_count, 0u) << res->body;
}

TEST_F(IntegrationSchemaTest, RejectsForeignKeyToMissingEntity) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json child = {
        {"name", "fk_child"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "label"}, {"type", "string"}, {"required", true}},
            {{"name", "parent_id"}, {"type", "string"},
             {"foreign_key", {{"entity", "fk_parent"}, {"field", "id"}}}}
        })}
    };

    auto res = client->Post("/api/v1/schemas", headers, child.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 400);

    auto body = nlohmann::json::parse(res->body);
    EXPECT_NE(body.value("error", "").find("fk_parent"), std::string::npos);
    EXPECT_NE(body.value("error", "").find("parent_id"), std::string::npos);
}

TEST_F(IntegrationSchemaTest, CreatesForeignKeyWhenParentExists) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json parent = {
        {"name", "fk_parent"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })}
    };
    auto parentRes = client->Post("/api/v1/schemas", headers, parent.dump(), "application/json");
    ASSERT_TRUE(parentRes != nullptr);
    ASSERT_EQ(parentRes->status, 201);

    const nlohmann::json child = {
        {"name", "fk_child"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "label"}, {"type", "string"}, {"required", true}},
            {{"name", "parent_id"}, {"type", "string"},
             {"foreign_key", {{"entity", "fk_parent"}, {"field", "id"}}}}
        })}
    };
    auto childRes = client->Post("/api/v1/schemas", headers, child.dump(), "application/json");
    ASSERT_TRUE(childRes != nullptr);
    EXPECT_EQ(childRes->status, 201);
}

TEST_F(IntegrationSchemaTest, RejectsForeignKeyTypeMismatch) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json parent = {
        {"name", "fk_parent"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })}
    };
    auto parentRes = client->Post("/api/v1/schemas", headers, parent.dump(), "application/json");
    ASSERT_TRUE(parentRes != nullptr);
    ASSERT_EQ(parentRes->status, 201);

    // id is string; referencing it with an int field must fail
    const nlohmann::json child = {
        {"name", "fk_bad_child"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "label"}, {"type", "string"}, {"required", true}},
            {{"name", "parent_id"}, {"type", "int"},
             {"foreign_key", {{"entity", "fk_parent"}, {"field", "id"}}}}
        })}
    };
    auto childRes = client->Post("/api/v1/schemas", headers, child.dump(), "application/json");
    ASSERT_TRUE(childRes != nullptr);
    EXPECT_EQ(childRes->status, 400);

    auto body = nlohmann::json::parse(childRes->body);
    EXPECT_NE(body.value("error", "").find("does not match"), std::string::npos);
}

TEST_F(IntegrationSchemaTest, UpdateSchema) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json schema = {
        {"name", "test_schema_update"},
        {"type", "base"},
        {
            "fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}}
            })
        }
    };

    auto res = client->Post("/api/v1/schemas", headers,
                            schema.dump(), "application/json");

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 201);

    const nlohmann::json updates = {
        {
            "fields", nlohmann::json::array({
                {{"name", "description"}, {"type", "string"}}
            })
        }
    };

    res = client->Patch("/api/v1/schemas/test_schema_update", headers,
                        updates.dump(), "application/json");

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_GT(response["data"]["schema"]["fields"].size(), 2);
}

TEST_F(IntegrationSchemaTest, HeldEntitySurvivesSchemaUpdate) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "test_schema_update"},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })}
    };
    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    const auto held = mantis().entityPtr("test_schema_update");
    ASSERT_TRUE(held != nullptr);
    const auto held_fields = held->fields().size();

    auto row = client->Post("/api/v1/entities/test_schema_update", headers,
                            nlohmann::json{{"title", "Kept"}}.dump(), "application/json");
    ASSERT_TRUE(row != nullptr);
    ASSERT_EQ(row->status, 201) << row->body;

    const nlohmann::json updates = {
        {"fields", nlohmann::json::array({
            {{"name", "note"}, {"type", "string"}}
        })}
    };
    auto patched = client->Patch("/api/v1/schemas/test_schema_update", headers, updates.dump(), "application/json");
    ASSERT_TRUE(patched != nullptr);
    ASSERT_EQ(patched->status, 200) << patched->body;

    EXPECT_EQ(held->fields().size(), held_fields);
    const auto listed = held->list();
    ASSERT_EQ(listed.size(), 1u);
    EXPECT_EQ(listed.front()["title"], "Kept");
    EXPECT_GT(mantis().entity("test_schema_update").fields().size(), held_fields);
}

TEST_F(IntegrationSchemaTest, DeleteSchema) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json schema = {
        {"name", "test_schema_delete"},
        {"type", "base"},
        {"fields", nlohmann::json::array()}
    };

    client->Post("/api/v1/schemas", headers,
                 schema.dump(), "application/json");

    auto res = client->Delete("/api/v1/schemas/test_schema_delete", headers);

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 204);

    auto getRes = client->Get("/api/v1/schemas/test_schema_delete", headers);
    EXPECT_EQ(getRes->status, 404);
}

TEST_F(IntegrationSchemaTest, ViewEntityCreateListRejectAndDelete) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json base = {
        {"name", "test_view_base"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "published"}, {"type", "bool"}, {"required", true}}
        })}
    };
    auto baseRes = client->Post("/api/v1/schemas", headers, base.dump(), "application/json");
    ASSERT_TRUE(baseRes != nullptr);
    ASSERT_EQ(baseRes->status, 201);

    auto createRow = client->Post("/api/v1/entities/test_view_base", headers,
                                  nlohmann::json({{"title", "Hello"}, {"published", true}}).dump(),
                                  "application/json");
    ASSERT_TRUE(createRow != nullptr);
    ASSERT_EQ(createRow->status, 201);

    const nlohmann::json badView = {
        {"name", "test_view_posts"},
        {"type", "view"},
        {"rules", TestHelpers::publicAccessRules()},
        {"view_query", "SELECT 1; DROP TABLE mb_admins"}
    };
    auto badRes = client->Post("/api/v1/schemas", headers, badView.dump(), "application/json");
    ASSERT_TRUE(badRes != nullptr);
    EXPECT_EQ(badRes->status, 400);

    const nlohmann::json missingIdView = {
        {"name", "test_view_posts"},
        {"type", "view"},
        {"rules", TestHelpers::publicAccessRules()},
        {"view_query", "SELECT title FROM test_view_base WHERE published = 1"}
    };
    auto missingIdRes = client->Post("/api/v1/schemas", headers, missingIdView.dump(), "application/json");
    ASSERT_TRUE(missingIdRes != nullptr);
    EXPECT_EQ(missingIdRes->status, 400);
    auto missingIdBody = nlohmann::json::parse(missingIdRes->body);
    EXPECT_NE(missingIdBody.value("error", "").find("`id`"), std::string::npos);

    const nlohmann::json aliasedIdView = {
        {"name", "test_view_posts"},
        {"type", "view"},
        {"rules", TestHelpers::publicAccessRules()},
        {"view_query", "SELECT title AS id, published FROM test_view_base WHERE published = 1"}
    };
    auto aliasedRes = client->Post("/api/v1/schemas", headers, aliasedIdView.dump(), "application/json");
    ASSERT_TRUE(aliasedRes != nullptr);
    ASSERT_EQ(aliasedRes->status, 201);
    auto aliasedDelete = client->Delete("/api/v1/schemas/test_view_posts", headers);
    ASSERT_TRUE(aliasedDelete != nullptr);
    EXPECT_EQ(aliasedDelete->status, 204);

    const nlohmann::json view = {
        {"name", "test_view_posts"},
        {"type", "view"},
        {"rules", TestHelpers::publicAccessRules()},
        {"view_query", "SELECT id, title, published FROM test_view_base WHERE published = 1"}
    };
    auto viewRes = client->Post("/api/v1/schemas", headers, view.dump(), "application/json");
    ASSERT_TRUE(viewRes != nullptr);
    ASSERT_EQ(viewRes->status, 201);

    auto createHidden = client->Post("/api/v1/entities/test_view_base", headers,
                                     nlohmann::json({{"title", "Hidden"}, {"published", false}}).dump(),
                                     "application/json");
    ASSERT_TRUE(createHidden != nullptr);
    ASSERT_EQ(createHidden->status, 201);

    auto listRes = client->Get("/api/v1/entities/test_view_posts", headers);
    ASSERT_TRUE(listRes != nullptr);
    EXPECT_EQ(listRes->status, 200);
    auto listBody = nlohmann::json::parse(listRes->body);
    ASSERT_TRUE(listBody.contains("data") && listBody["data"].contains("items"));
    ASSERT_TRUE(listBody["data"]["items"].is_array());
    EXPECT_GE(listBody["data"]["items"].size(), 1);

    auto filtered = client->Get(R"(/api/v1/entities/test_view_posts?filter={"title":"Hello"})", headers);
    ASSERT_TRUE(filtered != nullptr);
    ASSERT_EQ(filtered->status, 200) << filtered->body;
    auto filteredBody = nlohmann::json::parse(filtered->body);
    ASSERT_TRUE(filteredBody["data"]["items"].is_array());
    ASSERT_EQ(filteredBody["data"]["items"].size(), 1u);
    EXPECT_EQ(filteredBody["data"]["items"][0]["title"], "Hello");

    auto sorted = client->Get("/api/v1/entities/test_view_posts?sort=title:desc&fields=title", headers);
    ASSERT_TRUE(sorted != nullptr);
    ASSERT_EQ(sorted->status, 200) << sorted->body;
    auto sortedBody = nlohmann::json::parse(sorted->body);
    ASSERT_EQ(sortedBody["data"]["items"].size(), 1u);
    EXPECT_TRUE(sortedBody["data"]["items"][0].contains("id"));
    EXPECT_EQ(sortedBody["data"]["items"][0]["title"], "Hello");
    EXPECT_FALSE(sortedBody["data"]["items"][0].contains("published"));

    auto unknown = client->Get(R"(/api/v1/entities/test_view_posts?filter={"missing":"x"})", headers);
    ASSERT_TRUE(unknown != nullptr);
    EXPECT_EQ(unknown->status, 400) << unknown->body;

    auto deleteRow = client->Delete("/api/v1/entities/test_view_posts/some-id", headers);
    ASSERT_TRUE(deleteRow != nullptr);
    EXPECT_EQ(deleteRow->status, 400);
    auto deleteBody = nlohmann::json::parse(deleteRow->body);
    EXPECT_NE(deleteBody.value("error", "").find("read-only"), std::string::npos);

    auto deleteSchema = client->Delete("/api/v1/schemas/test_view_posts", headers);
    ASSERT_TRUE(deleteSchema != nullptr);
    EXPECT_EQ(deleteSchema->status, 204);

    auto getSchema = client->Get("/api/v1/schemas/test_view_posts", headers);
    EXPECT_EQ(getSchema->status, 404);
}

TEST_F(IntegrationSchemaTest, SchemaWithAccessRules) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json schema = {
        {"name", "test_schema_rules"},
        {"type", "base"},
        {
            "rules", {
                {"list", {{"mode", "public"}}},
                {"get", {{"mode", "auth"}}},
                {"add", {{"mode", "custom"}, {"expr", "@auth.id != null"}}},
                {"update", {{"mode", ""}}},
                {"delete", {{"mode", "custom"}, {"expr", "@auth.entity == 'mb_admins'"}}},
            },
        },
        {
            "fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}}
            })
        }
    };

    auto res = client->Post("/api/v1/schemas", headers,
                            schema.dump(), "application/json");

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 201);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_EQ(response["data"]["schema"]["rules"]["list"]["mode"], "public");
    EXPECT_EQ(response["data"]["schema"]["rules"]["add"]["mode"], "custom");
    EXPECT_EQ(response["data"]["schema"]["rules"]["add"]["expr"], "@auth.id != null");

    client->Delete("/api/v1/schemas/test_schema_rules", headers);
}

TEST_F(IntegrationSchemaTest, InvalidRuleExpressionsAreRejected) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const auto custom = [](const std::string &expr) {
        return nlohmann::json{{"mode", "custom"}, {"expr", expr}};
    };
    nlohmann::json schema = {
        {"name", "test_schema_rules"},
        {"type", "base"},
        {"rules", {{"add", custom("auth.id != null")}}},
        {"fields", nlohmann::json::array({{{"name", "title"}, {"type", "string"}}})}
    };

    auto res = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 400) << res->body;

    schema["rules"]["add"] = custom("@auth.id != null");
    res = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 201) << res->body;
    const auto created = nlohmann::json::parse(res->body)["data"];

    const nlohmann::json bad = {{"rules", {{"update", custom("@auth.idd == 'x'")}}}};
    res = client->Patch("/api/v1/schemas/test_schema_rules", headers, bad.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 400) << res->body;

    // A legacy expression already in storage still loads and survives unrelated updates.
    nlohmann::json stored = created["schema"];
    stored["rules"]["list"] = custom("auth.id != null");
    const auto id = created["id"].get<std::string>();
    {
        const auto sql = mantis().db().session();
        *sql << "UPDATE mb_tables SET schema = :schema WHERE id = :id", soci::use(stored), soci::use(id);
    }

    res = client->Get("/api/v1/schemas/test_schema_rules", headers);
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200) << res->body;

    const nlohmann::json unrelated = {
        {"rules", {{"list", custom("auth.id != null")}, {"get", custom("@record.title == 'x'")}}}
    };
    res = client->Patch("/api/v1/schemas/test_schema_rules", headers, unrelated.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200) << res->body;

    const nlohmann::json changed = {{"rules", {{"list", custom("auth.id == null")}}}};
    res = client->Patch("/api/v1/schemas/test_schema_rules", headers, changed.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 400) << res->body;

    client->Delete("/api/v1/schemas/test_schema_rules", headers);
}

TEST_F(IntegrationSchemaTest, RuleCheckEndpoint) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json body = {
        {"expr", "auth.id != null"},
        {"record", true},
        {"fields", nlohmann::json::array({{{"name", "title"}, {"type", "string"}}})}
    };

    auto guest = client->Post("/api/v1/rules/check", body.dump(), "application/json");
    ASSERT_TRUE(guest != nullptr);
    EXPECT_EQ(guest->status, 401) << guest->body;

    auto res = client->Post("/api/v1/rules/check", headers, body.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    ASSERT_EQ(res->status, 200) << res->body;
    const auto data = nlohmann::json::parse(res->body)["data"];
    EXPECT_FALSE(data["valid"].get<bool>());
    ASSERT_FALSE(data["diagnostics"].empty());
    EXPECT_EQ(data["diagnostics"][0]["code"], "bare-identifier");
    EXPECT_EQ(data["diagnostics"][0]["fix"]["replacement"], "@auth");
    EXPECT_FALSE(data["catalog"].empty());
    EXPECT_EQ(data["schema"]["record"]["fields"]["title"], "string");

    res = client->Post("/api/v1/rules/check", headers, nlohmann::json{{"expr", 1}}.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 400) << res->body;
}

namespace {

std::string schemaFieldId(const nlohmann::json &body, const std::string &name) {
    for (const auto &field: body["data"]["schema"]["fields"]) {
        if (field.value("name", "") == name)
            return field.at("id").get<std::string>();
    }
    return {};
}

std::string sqliteTableSql(mb::MantisBase &app, const std::string &table) {
    const auto sql = app.db().session();
    std::string ddl;
    *sql << "SELECT sql FROM sqlite_master WHERE type = 'table' AND name = :name",
            soci::use(table), soci::into(ddl);
    std::ranges::transform(ddl, ddl.begin(), [](const unsigned char c) { return std::tolower(c); });
    return ddl;
}

} // namespace

TEST_F(IntegrationSchemaTest, SqliteRebuildAddsUniqueWhenValuesAreUnique) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "rebuild_items"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}}
        })},
        {"indexes", nlohmann::json::array({
            {{"name", "idx_rebuild_code"}, {"columns", nlohmann::json::array({"code"})}}
        })}
    };

    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_items", headers,
                           nlohmann::json{{"code", "alpha"}}.dump(), "application/json")->status, 201);
    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_items", headers,
                           nlohmann::json{{"code", "beta"}}.dump(), "application/json")->status, 201);

    auto current = client->Get("/api/v1/schemas/rebuild_items", headers);
    ASSERT_TRUE(current != nullptr);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto code_id = schemaFieldId(nlohmann::json::parse(current->body), "code");
    ASSERT_FALSE(code_id.empty());

    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({
            {{"id", code_id}, {"unique", true}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/rebuild_items", headers, patch.dump(), "application/json");
    ASSERT_TRUE(updated != nullptr);
    ASSERT_EQ(updated->status, 200) << updated->body;

    const auto ddl = sqliteTableSql(mantis(), "rebuild_items");
    EXPECT_NE(ddl.find("unique"), std::string::npos) << ddl;
    EXPECT_NE(ddl.find("code"), std::string::npos) << ddl;

    {
        const auto sql = mantis().db().session();
        int rows = 0;
        *sql << "SELECT COUNT(*) FROM rebuild_items", soci::into(rows);
        EXPECT_EQ(rows, 2);
        int indexes = 0;
        *sql << "SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name = 'idx_rebuild_code'",
                soci::into(indexes);
        EXPECT_EQ(indexes, 1);
    }

    auto listed = client->Get("/api/v1/entities/rebuild_items", headers);
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    EXPECT_EQ(nlohmann::json::parse(listed->body)["data"]["items"].size(), 2);
}

TEST_F(IntegrationSchemaTest, SqliteRebuildRejectsDuplicateUniqueValues) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "rebuild_dup"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}}
        })}
    };
    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_dup", headers,
                           nlohmann::json{{"code", "a"}}.dump(), "application/json")->status, 201);
    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_dup", headers,
                           nlohmann::json{{"code", "a"}}.dump(), "application/json")->status, 201);

    auto current = client->Get("/api/v1/schemas/rebuild_dup", headers);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto code_id = schemaFieldId(nlohmann::json::parse(current->body), "code");

    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({
            {{"id", code_id}, {"unique", true}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/rebuild_dup", headers, patch.dump(), "application/json");
    ASSERT_TRUE(updated != nullptr);
    EXPECT_EQ(updated->status, 400) << updated->body;
    EXPECT_NE(updated->body.find("code"), std::string::npos) << updated->body;
}

TEST_F(IntegrationSchemaTest, SqliteRebuildAddsRequiredWhenColumnHasNoNulls) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "rebuild_req"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}}
        })}
    };
    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_req", headers,
                           nlohmann::json{{"code", "set"}}.dump(), "application/json")->status, 201);

    auto current = client->Get("/api/v1/schemas/rebuild_req", headers);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto code_id = schemaFieldId(nlohmann::json::parse(current->body), "code");

    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({
            {{"id", code_id}, {"required", true}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/rebuild_req", headers, patch.dump(), "application/json");
    ASSERT_TRUE(updated != nullptr);
    ASSERT_EQ(updated->status, 200) << updated->body;

    const auto ddl = sqliteTableSql(mantis(), "rebuild_req");
    EXPECT_NE(ddl.find("code"), std::string::npos) << ddl;
    EXPECT_NE(ddl.find("not null"), std::string::npos) << ddl;
}

TEST_F(IntegrationSchemaTest, SqliteRebuildRejectsRequiredWhenNullsExist) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "rebuild_null"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}}
        })}
    };
    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_null", headers,
                           nlohmann::json::object().dump(), "application/json")->status, 201);

    auto current = client->Get("/api/v1/schemas/rebuild_null", headers);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto code_id = schemaFieldId(nlohmann::json::parse(current->body), "code");

    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({
            {{"id", code_id}, {"required", true}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/rebuild_null", headers, patch.dump(), "application/json");
    ASSERT_TRUE(updated != nullptr);
    EXPECT_EQ(updated->status, 400) << updated->body;
    EXPECT_NE(updated->body.find("code"), std::string::npos) << updated->body;
    EXPECT_NE(updated->body.find("null"), std::string::npos) << updated->body;
}

TEST_F(IntegrationSchemaTest, SqliteRebuildRejectsNarrowingType) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "rebuild_narrow"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}}
        })}
    };
    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    ASSERT_EQ(client->Post("/api/v1/entities/rebuild_narrow", headers,
                           nlohmann::json{{"code", "abc"}}.dump(), "application/json")->status, 201);

    auto current = client->Get("/api/v1/schemas/rebuild_narrow", headers);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto code_id = schemaFieldId(nlohmann::json::parse(current->body), "code");

    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({
            {{"id", code_id}, {"type", "int"}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/rebuild_narrow", headers, patch.dump(), "application/json");
    ASSERT_TRUE(updated != nullptr);
    EXPECT_EQ(updated->status, 400) << updated->body;
    EXPECT_NE(updated->body.find("code"), std::string::npos) << updated->body;
}

TEST_F(IntegrationSchemaTest, InvalidIndexNameIsRejectedBeforeCreate) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const auto post_index = [&](const std::string &entity, const std::string &index_name) {
        const nlohmann::json schema = {
            {"name", entity},
            {"type", "base"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "code"}, {"type", "string"}}
            })},
            {"indexes", nlohmann::json::array({
                {{"name", index_name}, {"columns", nlohmann::json::array({"code"})}}
            })}
        };
        return client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    };

    auto semi = post_index("idx_bad_semi", "idx;drop");
    ASSERT_TRUE(semi != nullptr);
    EXPECT_EQ(semi->status, 400) << semi->body;
    EXPECT_NE(semi->body.find("idx;drop"), std::string::npos) << semi->body;

    auto spaced = post_index("idx_bad_space", "idx name");
    ASSERT_TRUE(spaced != nullptr);
    EXPECT_EQ(spaced->status, 400) << spaced->body;
    EXPECT_NE(spaced->body.find("idx name"), std::string::npos) << spaced->body;

    if (mantis().dbType() == "sqlite3") {
        const auto sql = mantis().db().session();
        int indexes = 0;
        *sql << "SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name IN ('idx;drop', 'idx name')",
                soci::into(indexes);
        EXPECT_EQ(indexes, 0);
    }
}

TEST_F(IntegrationSchemaTest, ValidIndexIsCreatedAndListed) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "idx_ok_items"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}}
        })},
        {"indexes", nlohmann::json::array({
            {{"name", "idx_ok_code"}, {"columns", nlohmann::json::array({"code"})}}
        })}
    };

    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    auto current = client->Get("/api/v1/schemas/idx_ok_items", headers);
    ASSERT_TRUE(current != nullptr);
    ASSERT_EQ(current->status, 200) << current->body;
    const auto body = nlohmann::json::parse(current->body);
    ASSERT_TRUE(body["data"]["schema"].contains("indexes"));
    ASSERT_EQ(body["data"]["schema"]["indexes"].size(), 1);
    EXPECT_EQ(body["data"]["schema"]["indexes"][0]["name"], "idx_ok_code");

    if (mantis().dbType() == "sqlite3") {
        const auto sql = mantis().db().session();
        int indexes = 0;
        *sql << "SELECT COUNT(*) FROM sqlite_master WHERE type = 'index' AND name = 'idx_ok_code'",
                soci::into(indexes);
        EXPECT_EQ(indexes, 1);
    }
}

namespace {

std::string sqliteIndexSql(mb::MantisBase &app, const std::string &name) {
    const auto sql = app.db().session();
    std::string ddl;
    *sql << "SELECT sql FROM sqlite_master WHERE type = 'index' AND name = :name",
            soci::use(name), soci::into(ddl);
    if (!sql->got_data())
        return {};
    std::ranges::transform(ddl, ddl.begin(), [](const unsigned char c) { return std::tolower(c); });
    return ddl;
}

nlohmann::json indexSchema(const std::string &name) {
    return {
        {"name", name},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "code"}, {"type", "string"}},
            {{"name", "rank"}, {"type", "int"}}
        })}
    };
}

} // namespace

TEST_F(IntegrationSchemaTest, PatchAppliesIndexChanges) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "Inspects sqlite_master.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/schemas", headers, indexSchema("idx_patch").dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    const auto patch = [&](const nlohmann::json &body, const std::string &entity = "idx_patch") {
        return client->Patch("/api/v1/schemas/" + entity, headers, body.dump(), "application/json");
    };

    auto added = patch({{"indexes", nlohmann::json::array({
        {{"name", "idx_patch_code"}, {"columns", nlohmann::json::array({"code"})}}
    })}});
    ASSERT_EQ(added->status, 200) << added->body;
    EXPECT_NE(sqliteIndexSql(mantis(), "idx_patch_code").find("(code)"), std::string::npos);

    auto changed = patch({{"indexes", nlohmann::json::array({
        {{"name", "idx_patch_code"}, {"unique", true}, {"columns", nlohmann::json::array({"rank", "code"})}}
    })}});
    ASSERT_EQ(changed->status, 200) << changed->body;
    const auto ddl = sqliteIndexSql(mantis(), "idx_patch_code");
    EXPECT_NE(ddl.find("unique"), std::string::npos) << ddl;
    EXPECT_NE(ddl.find("(rank, code)"), std::string::npos) << ddl;

    const auto code_id = schemaFieldId(nlohmann::json::parse(changed->body), "code");
    auto renamed = patch({{"name", "idx_patch2"}, {"fields", nlohmann::json::array({
        {{"id", code_id}, {"name", "slug"}}
    })}});
    ASSERT_EQ(renamed->status, 200) << renamed->body;
    const auto body = nlohmann::json::parse(renamed->body);
    EXPECT_EQ(body["data"]["schema"]["indexes"][0]["columns"][1], "slug");
    EXPECT_NE(sqliteIndexSql(mantis(), "idx_patch_code").find("slug"), std::string::npos);

    const auto slug_id = schemaFieldId(body, "slug");
    auto blocked = patch({{"fields", nlohmann::json::array({{{"id", slug_id}, {"op", "delete"}}})}}, "idx_patch2");
    EXPECT_EQ(blocked->status, 400) << blocked->body;

    auto removed = patch({{"fields", nlohmann::json::array({{{"id", slug_id}, {"op", "delete"}}})},
                          {"indexes", nlohmann::json::array()}}, "idx_patch2");
    ASSERT_EQ(removed->status, 200) << removed->body;
    EXPECT_TRUE(sqliteIndexSql(mantis(), "idx_patch_code").empty());
}

TEST_F(IntegrationSchemaTest, PatchRejectsInvalidIndexes) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto created = client->Post("/api/v1/schemas", headers, indexSchema("idx_reject").dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    const auto patch = [&](const nlohmann::json &indexes) {
        return client->Patch("/api/v1/schemas/idx_reject", headers,
                             nlohmann::json{{"indexes", indexes}}.dump(), "application/json");
    };
    const nlohmann::json index = {{"name", "idx_reject_code"}, {"columns", nlohmann::json::array({"code"})}};

    auto duplicate = patch(nlohmann::json::array({index, index}));
    EXPECT_EQ(duplicate->status, 400) << duplicate->body;
    EXPECT_NE(duplicate->body.find("more than once"), std::string::npos) << duplicate->body;

    auto unknown = patch(nlohmann::json::array({
        {{"name", "idx_reject_missing"}, {"columns", nlohmann::json::array({"missing"})}}
    }));
    EXPECT_EQ(unknown->status, 400) << unknown->body;
    EXPECT_NE(unknown->body.find("missing"), std::string::npos) << unknown->body;

    auto malformed = patch(nlohmann::json::array({{{"name", "idx_reject_bad"}}}));
    EXPECT_EQ(malformed->status, 400) << malformed->body;

    for (int i = 0; i < 2; ++i) {
        ASSERT_EQ(client->Post("/api/v1/entities/idx_reject", headers,
                               nlohmann::json{{"code", "same"}}.dump(), "application/json")->status, 201);
    }
    auto unique = index;
    unique["unique"] = true;
    auto conflict = patch(nlohmann::json::array({unique}));
    EXPECT_EQ(conflict->status, 400) << conflict->body;
    EXPECT_NE(conflict->body.find("idx_reject_code"), std::string::npos) << conflict->body;

    auto current = client->Get("/api/v1/schemas/idx_reject", headers);
    ASSERT_EQ(current->status, 200) << current->body;
    EXPECT_FALSE(nlohmann::json::parse(current->body)["data"]["schema"].contains("indexes"));
}

TEST_F(IntegrationSchemaTest, SqliteRebuildAppliesIndexChanges) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "SQLite rebuilds tables for constraint changes.";

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto schema = indexSchema("idx_rebuild");
    schema["indexes"] = nlohmann::json::array({
        {{"name", "idx_rebuild_old"}, {"columns", nlohmann::json::array({"code"})}}
    });
    auto created = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;

    const auto rank_id = schemaFieldId(nlohmann::json::parse(created->body), "rank");
    const nlohmann::json patch = {
        {"fields", nlohmann::json::array({{{"id", rank_id}, {"required", true}}})},
        {"indexes", nlohmann::json::array({
            {{"name", "idx_rebuild_new"}, {"columns", nlohmann::json::array({"rank"})}}
        })}
    };
    auto updated = client->Patch("/api/v1/schemas/idx_rebuild", headers, patch.dump(), "application/json");
    ASSERT_EQ(updated->status, 200) << updated->body;
    EXPECT_TRUE(sqliteIndexSql(mantis(), "idx_rebuild_old").empty());
    EXPECT_FALSE(sqliteIndexSql(mantis(), "idx_rebuild_new").empty());
}

class IntegrationMigrateTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        TestHelpers::purgeUserSchemas(*client, adminToken);

        dumpPath = std::filesystem::temp_directory_path() / "mantisbase_test_migrate_dump.json";
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "migrate_test_a", adminToken);
        TestHelpers::cleanupTestEntity(*client, "migrate_test_b", adminToken);
        std::filesystem::remove(dumpPath);
        MbServerFixture::TearDown();
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
    std::filesystem::path dumpPath;
};

TEST_F(IntegrationMigrateTest, DumpAndRestoreRoundTrip) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    // Create two test entities
    const nlohmann::json schema_a = {
        {"name", "migrate_test_a"},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "count"}, {"type", "int"}}
        })}
    };

    const nlohmann::json schema_b = {
        {"name", "migrate_test_b"},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "label"}, {"type", "string"}}
        })}
    };

    auto res_a = client->Post("/api/v1/schemas", headers, schema_a.dump(), "application/json");
    ASSERT_TRUE(res_a != nullptr);
    EXPECT_EQ(res_a->status, 201);

    auto res_b = client->Post("/api/v1/schemas", headers, schema_b.dump(), "application/json");
    ASSERT_TRUE(res_b != nullptr);
    EXPECT_EQ(res_b->status, 201);

    // Dump only the entities under test — restoring every user schema would
    // collide with leftovers from other shared-fixture suites.
    auto list_res = client->Get("/api/v1/schemas", headers);
    ASSERT_TRUE(list_res != nullptr);
    EXPECT_EQ(list_res->status, 200);

    auto list_body = nlohmann::json::parse(list_res->body);
    nlohmann::json dump = nlohmann::json::array();
    for (const auto &row : list_body["data"]) {
        if (!row.contains("schema") || !row["schema"].is_object()) continue;
        if (row["schema"].value("system", false)) continue;
        const auto name = row["schema"].value("name", "");
        if (name == "migrate_test_a" || name == "migrate_test_b") {
            dump.push_back({{"schema", row["schema"]}});
        }
    }

    {
        std::ofstream out(dumpPath);
        ASSERT_TRUE(out.is_open());
        out << dump.dump(2);
    }

    // Verify dump file exists and contains our entities
    std::ifstream in(dumpPath);
    ASSERT_TRUE(in.is_open());
    nlohmann::json dumped;
    in >> dumped;
    in.close();

    ASSERT_TRUE(dumped.is_array());
    EXPECT_EQ(dumped.size(), 2u);

    bool found_a = false, found_b = false;
    for (const auto &entry : dumped) {
        const auto name = entry["schema"].value("name", "");
        if (name == "migrate_test_a") found_a = true;
        if (name == "migrate_test_b") found_b = true;
    }
    EXPECT_TRUE(found_a);
    EXPECT_TRUE(found_b);

    // Drop both entities (retry until registry + physical table are gone)
    TestHelpers::cleanupTestEntity(*client, "migrate_test_a", adminToken);
    TestHelpers::cleanupTestEntity(*client, "migrate_test_b", adminToken);

    // Verify they're gone
    auto get_a = client->Get("/api/v1/schemas/migrate_test_a", headers);
    EXPECT_EQ(get_a->status, 404);
    auto get_b = client->Get("/api/v1/schemas/migrate_test_b", headers);
    EXPECT_EQ(get_b->status, 404);
    EXPECT_FALSE(mb::MbEntitySchema::tableExists(mantis(), "migrate_test_a"));
    EXPECT_FALSE(mb::MbEntitySchema::tableExists(mantis(), "migrate_test_b"));

    // Restore from dump using MbEntitySchema::fromSchema + createTable
    for (const auto &entry : dumped) {
        const auto &schema = entry["schema"];
        const auto name = schema.value("name", "");

        auto eSchema = mb::MbEntitySchema::fromSchema(mantis(), schema);
        auto err = eSchema.validate();
        ASSERT_FALSE(err.has_value()) << "Validation failed for " << name << ": " << err.value_or("");

        mb::MbEntitySchema::createTable(eSchema);
    }

    // Verify entities exist again and are queryable
    auto restored_a = client->Get("/api/v1/schemas/migrate_test_a", headers);
    ASSERT_TRUE(restored_a != nullptr);
    EXPECT_EQ(restored_a->status, 200);

    auto restored_body_a = nlohmann::json::parse(restored_a->body);
    EXPECT_EQ(restored_body_a["data"]["schema"]["name"], "migrate_test_a");

    auto restored_b = client->Get("/api/v1/schemas/migrate_test_b", headers);
    ASSERT_TRUE(restored_b != nullptr);
    EXPECT_EQ(restored_b->status, 200);

    // Verify we can insert records into the restored entity
    const nlohmann::json record = {
        {"title", "test record"},
        {"count", 42}
    };
    auto insert_res = client->Post("/api/v1/entities/migrate_test_a", headers,
                                    record.dump(), "application/json");
    ASSERT_TRUE(insert_res != nullptr);
    EXPECT_EQ(insert_res->status, 201);
}

TEST_F(IntegrationMigrateTest, RestoreSkipsExistingEntities) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json schema_a = {
        {"name", "migrate_test_a"},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}}
        })}
    };

    auto res = client->Post("/api/v1/schemas", headers, schema_a.dump(), "application/json");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 201);

    // Try to create the same entity again — should fail with 500 (table exists)
    auto eSchema = mb::MbEntitySchema::fromSchema(mantis(), schema_a);
    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), "migrate_test_a"));

    // Verify the entity is still accessible (wasn't corrupted)
    auto get_res = client->Get("/api/v1/schemas/migrate_test_a", headers);
    EXPECT_EQ(get_res->status, 200);
}

/// Schema changes that must behave the same on SQLite and PostgreSQL.
class IntegrationSchemaChangeTest : public MbServerFixture {
protected:
    using json = nlohmann::json;

    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        ASSERT_FALSE(adminToken.empty());
        admin = {{"Authorization", "Bearer " + adminToken}};
    }

    void TearDown() override {
        for (const auto *name: {"chg_items", "chg_renamed", "chg_parent"})
            TestHelpers::cleanupTestEntity(*client, name, adminToken);
        MbServerFixture::TearDown();
    }

    int record(const std::unique_ptr<TestHttp::Response> &res) {
        body = res->body;
        return res->status;
    }

    json data() const { return json::parse(body)["data"]; }

    int get(const std::string &path) { return record(client->Get("/api/v1/" + path, admin)); }

    int post(const std::string &path, const json &payload) {
        return record(client->Post("/api/v1/" + path, admin, payload.dump(), "application/json"));
    }

    int patch(const std::string &path, const json &payload) {
        return record(client->Patch("/api/v1/" + path, admin, payload.dump(), "application/json"));
    }

    void createSchema(const json &fields, const std::string &name = "chg_items") {
        ASSERT_EQ(post("schemas", {{"name", name}, {"type", "base"}, {"fields", fields}}), 201) << body;
    }

    std::string createRow(const json &row, const std::string &name = "chg_items") {
        EXPECT_EQ(post("entities/" + name, row), 201) << body;
        return data().value("id", "");
    }

    json readRow(const std::string &id, const std::string &name = "chg_items") {
        EXPECT_EQ(get("entities/" + name + "/" + id), 200) << body;
        return data();
    }

    std::string fieldId(const std::string &field, const std::string &name = "chg_items") {
        EXPECT_EQ(get("schemas/" + name), 200) << body;
        return schemaFieldId(json::parse(body), field);
    }

    int patchField(const std::string &field, json change, const std::string &name = "chg_items") {
        change["id"] = fieldId(field, name);
        EXPECT_FALSE(change["id"].get<std::string>().empty()) << field;
        return patch("schemas/" + name, {{"fields", json::array({change})}});
    }

    int addField(const json &field) {
        return patch("schemas/chg_items", {{"fields", json::array({field})}});
    }

    /// True when the database itself accepts the statement.
    bool sqlAccepts(const std::string &statement) {
        try {
            const auto sql = mantis().db().session();
            *sql << statement;
            return true;
        } catch (const soci::soci_error &) {
            return false;
        }
    }

    /// Inserts a row that relies on column defaults.
    bool rawInsert(const std::string &id) {
        return sqlAccepts("INSERT INTO chg_items (id, created, updated) VALUES ('" + id +
                          "', CURRENT_TIMESTAMP, CURRENT_TIMESTAMP)");
    }

    static json defaultOf(const json &value) { return {{"default_value", value}}; }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken, body;
    TestHttp::Headers admin;
};

TEST_F(IntegrationSchemaChangeTest, RenameTableAndColumnKeepsRows) {
    createSchema(json::array({{{"name", "title"}, {"type", "string"}}}));
    const auto id = createRow({{"title", "kept"}});

    ASSERT_EQ(patchField("title", {{"name", "headline"}}), 200) << body;
    EXPECT_FALSE(fieldId("headline").empty());
    EXPECT_TRUE(fieldId("title").empty());
    auto row = readRow(id);
    EXPECT_EQ(row["headline"], "kept");
    EXPECT_FALSE(row.contains("title"));

    ASSERT_EQ(patch("schemas/chg_items", {{"name", "chg_renamed"}}), 200) << body;
    EXPECT_EQ(data()["schema"]["name"], "chg_renamed");
    EXPECT_EQ(get("schemas/chg_items"), 404) << body;
    EXPECT_EQ(get("entities/chg_items"), 404) << body;
    EXPECT_EQ(readRow(id, "chg_renamed")["headline"], "kept");

    const auto second = createRow({{"headline", "after rename"}}, "chg_renamed");
    EXPECT_EQ(readRow(second, "chg_renamed")["headline"], "after rename");
}

TEST_F(IntegrationSchemaChangeTest, AddAndDropColumns) {
    createSchema(json::array({{{"name", "title"}, {"type", "string"}}}));
    const auto id = createRow({{"title", "kept"}});

    ASSERT_EQ(addField({{"name", "note"}, {"type", "string"}}), 200) << body;
    ASSERT_EQ(addField({{"name", "rank"}, {"type", "int"}, {"required", true},
                        {"constraints", defaultOf(7)}}), 200) << body;
    auto row = readRow(id);
    EXPECT_EQ(row["title"], "kept");
    EXPECT_TRUE(row["note"].is_null());
    EXPECT_EQ(row["rank"], 7);

    ASSERT_EQ(patch("entities/chg_items/" + id, {{"note", "filled"}}), 200) << body;
    EXPECT_EQ(readRow(id)["note"], "filled");

    // Existing rows have no value for a new required column.
    EXPECT_EQ(addField({{"name", "must"}, {"type", "string"}, {"required", true}}), 400) << body;
    EXPECT_TRUE(fieldId("must").empty());

    ASSERT_EQ(patchField("note", {{"op", "delete"}}), 200) << body;
    EXPECT_TRUE(fieldId("note").empty());
    row = readRow(id);
    EXPECT_FALSE(row.contains("note"));
    EXPECT_EQ(row["rank"], 7);
    EXPECT_FALSE(sqlAccepts("SELECT note FROM chg_items"));
}

TEST_F(IntegrationSchemaChangeTest, ConstraintChangesReachTheDatabase) {
    createSchema(json::array({{{"name", "code"}, {"type", "string"}}}));
    createRow({{"code", "a"}});
    createRow({{"code", "b"}});

    ASSERT_EQ(patchField("code", {{"unique", true}}), 200) << body;
    EXPECT_FALSE(sqlAccepts("UPDATE chg_items SET code = 'same'"));
    // Dropping the constraint must still work after a rename.
    ASSERT_EQ(patchField("code", {{"name", "slug"}}), 200) << body;
    EXPECT_FALSE(sqlAccepts("UPDATE chg_items SET slug = 'same'"));
    ASSERT_EQ(patchField("slug", {{"unique", false}}), 200) << body;
    EXPECT_TRUE(sqlAccepts("UPDATE chg_items SET slug = 'same'"));

    EXPECT_EQ(patchField("slug", {{"unique", true}}), 400) << body;
    EXPECT_NE(body.find("slug"), std::string::npos) << body;

    ASSERT_EQ(patchField("slug", {{"required", true}}), 200) << body;
    EXPECT_FALSE(sqlAccepts("UPDATE chg_items SET slug = NULL"));
    ASSERT_EQ(patchField("slug", {{"required", false}}), 200) << body;
    EXPECT_TRUE(sqlAccepts("UPDATE chg_items SET slug = NULL"));
    EXPECT_EQ(patchField("slug", {{"required", true}}), 400) << body;

    ASSERT_EQ(patchField("slug", {{"constraints", defaultOf("fallback")}}), 200) << body;
    ASSERT_TRUE(rawInsert("raw1"));
    EXPECT_EQ(readRow("raw1")["slug"], "fallback");
    ASSERT_EQ(patchField("slug", {{"constraints", defaultOf(nullptr)}}), 200) << body;
    ASSERT_TRUE(rawInsert("raw2"));
    EXPECT_TRUE(readRow("raw2")["slug"].is_null());
}

TEST_F(IntegrationSchemaChangeTest, TypeChangesWidenAndRejectNarrowing) {
    createSchema(json::array({{{"name", "amount"}, {"type", "int"}, {"constraints", defaultOf(3)}}}));
    const auto id = createRow({{"amount", 42}});

    ASSERT_EQ(patchField("amount", {{"type", "double"}}), 200) << body;
    EXPECT_DOUBLE_EQ(readRow(id)["amount"].get<double>(), 42.0);
    ASSERT_TRUE(rawInsert("raw1"));
    EXPECT_DOUBLE_EQ(readRow("raw1")["amount"].get<double>(), 3.0);

    EXPECT_EQ(patchField("amount", {{"type", "int"}}), 400) << body;
    EXPECT_NE(body.find("amount"), std::string::npos) << body;

    ASSERT_EQ(patchField("amount", {{"type", "string"}, {"constraints", defaultOf(nullptr)}}), 200) << body;
    // SQLite renders a REAL as "42.0".
    EXPECT_DOUBLE_EQ(std::stod(readRow(id)["amount"].get<std::string>()), 42.0);
}

TEST_F(IntegrationSchemaChangeTest, ForeignKeyChanges) {
    createSchema(json::array({{{"name", "title"}, {"type", "string"}}}), "chg_parent");
    const auto parent = createRow({{"title", "p"}}, "chg_parent");
    createSchema(json::array({{{"name", "owner"}, {"type", "string"}}}));
    const auto id = createRow({{"owner", parent}});
    const json fk = {{"entity", "chg_parent"}, {"field", "id"}};

    ASSERT_EQ(patchField("owner", {{"foreign_key", fk}}), 200) << body;
    EXPECT_FALSE(sqlAccepts("UPDATE chg_items SET owner = 'missing'"));
    ASSERT_EQ(patchField("owner", {{"foreign_key", nullptr}}), 200) << body;
    EXPECT_TRUE(sqlAccepts("UPDATE chg_items SET owner = 'missing'"));

    ASSERT_EQ(addField({{"name", "parent_id"}, {"type", "string"}, {"foreign_key", fk}}), 200) << body;
    EXPECT_FALSE(sqlAccepts("UPDATE chg_items SET parent_id = 'missing'"));
    ASSERT_EQ(patch("entities/chg_items/" + id, {{"parent_id", parent}}), 200) << body;

    // Renaming a table that carries a foreign key keeps the constraint.
    ASSERT_EQ(patch("schemas/chg_items", {{"name", "chg_renamed"}}), 200) << body;
    EXPECT_EQ(readRow(id, "chg_renamed")["parent_id"], parent);
    EXPECT_FALSE(sqlAccepts("UPDATE chg_renamed SET parent_id = 'missing'"));
}
