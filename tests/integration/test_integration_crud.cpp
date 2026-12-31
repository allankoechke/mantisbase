#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <soci/soci.h>
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_config.h"
#include "../common/test_http_client.h"

class IntegrationCRUDTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        createTestEntity();
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "test_products", adminToken);
        TestHelpers::cleanupTestEntity(*client, "test_users", adminToken);
        TestHelpers::cleanupTestEntity(*client, "hidden_notes", adminToken);
        TestHelpers::cleanupTestEntity(*client, "pin_locks", adminToken);
        TestHelpers::cleanupTestEntity(*client, "mail_vault", adminToken);
        MbServerFixture::TearDown();
    }

    void createTestEntity() {
        if (adminToken.empty()) return;

        const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

        const nlohmann::json schema = {
            {"name", "test_products"},
            {"type", "base"},
            {
                "rules", {
                    {"list", {{"mode", "public"}}},
                    {"get", {{"mode", "public"}}},
                    {"add", {{"mode", "auth"}}},
                    {"update", {{"mode", "auth"}}},
                    {"delete", {{"mode", ""}}}
                }
            },
            {
                "fields", nlohmann::json::array({
                    {{"name", "name"}, {"type", "string"}, {"required", true}},
                    {{"name", "price"}, {"type", "double"}, {"required", true}},
                    {{"name", "description"}, {"type", "string"}}
                })
            }
        };

        client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    }

    std::string createUserAndGetToken() {
        if (adminToken.empty()) return "";

        TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

        nlohmann::json userSchema = {
            {"name", "test_users"},
            {"type", "auth"},
            {
                "rules", {
                    {"list", {{"mode", "auth"}}},
                    {"get", {{"mode", "auth"}}},
                    {"add", {{"mode", "public"}}},
                    {"update", {{"mode", "auth"}}},
                    {"delete", {{"mode", ""}}}
                }
            },
            {
                "fields", nlohmann::json::array({
                    {{"name", "name"}, {"type", "string"}, {"required", true}},
                    {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
                    {{"name", "password"}, {"type", "string"}, {"required", true}}
                })
            }
        };

        client->Post("/api/v1/schemas", headers, userSchema.dump(), "application/json");

        nlohmann::json user = {
            {"name", "Test User"},
            {"email", "user@test.com"},
            {"password", TestConfig::getTestPassword()}
        };

        auto createRes = client->Post("/api/v1/entities/test_users", headers,
                                      user.dump(), "application/json");

        if (!createRes || createRes->status != 201) {
            return "";
        }

        nlohmann::json login = {
            {"identity", "user@test.com"},
            {"password", TestConfig::getTestPassword()}
        };

        auto loginRes = client->Post("/api/v1/auth/test_users/login",
                                     login.dump(), "application/json");

        if (loginRes && loginRes->status == 200) {
            auto response = nlohmann::json::parse(loginRes->body);
            if (response.contains("data") && response["data"].contains("token")) {
                return response["data"]["token"].get<std::string>();
            }
        }

        return "";
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
};

TEST_F(IntegrationCRUDTest, CreateRecord) {
    nlohmann::json record = {
        {"name", "Test Product"},
        {"price", 29.99},
        {"description", "A test product"}
    };

    auto res = client->Post("/api/v1/entities/test_products", {{"Authorization", "Bearer " + adminToken}},
                            record.dump(), "application/json");

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 201);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_TRUE(response.contains("data"));
    EXPECT_TRUE(response["data"].contains("id"));
    EXPECT_EQ(response["data"]["name"], "Test Product");
}

TEST_F(IntegrationCRUDTest, ListRecords) {
    nlohmann::json record = {
        {"name", "List Test Product"},
        {"price", 19.99}
    };
    client->Post("/api/v1/entities/test_products",
                 record.dump(), "application/json");

    auto res = client->Get("/api/v1/entities/test_products", {{"Authorization", "Bearer " + adminToken}});

    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200);

    auto response = nlohmann::json::parse(res->body);
    EXPECT_TRUE(response.contains("data") && response["data"].contains("items"));
    EXPECT_TRUE(response["data"]["items"].is_array());
    EXPECT_EQ(response["data"]["items"].size(), response["data"]["items_count"]);
}

TEST_F(IntegrationCRUDTest, GetRecord) {
    nlohmann::json record = {
        {"name", "Get Test Product"},
        {"price", 39.99}
    };

    const TestHttp::Headers headers{{"Authorization", "Bearer " + adminToken}};

    auto createRes = client->Post("/api/v1/entities/test_products",
                                  headers,
                                  record.dump(), "application/json");

    ASSERT_TRUE(createRes != nullptr);
    ASSERT_TRUE(createRes->status == 201);
    ASSERT_FALSE(createRes->body.empty());

    auto createResponse = nlohmann::json::parse(createRes->body);
    std::string recordId = createResponse["data"]["id"];

    auto getRes = client->Get("/api/v1/entities/test_products/" + recordId, headers);

    ASSERT_TRUE(getRes != nullptr);
    EXPECT_EQ(getRes->status, 200);

    auto getResponse = nlohmann::json::parse(getRes->body);
    EXPECT_EQ(getResponse["data"]["id"], recordId);
    EXPECT_EQ(getResponse["data"]["name"], "Get Test Product");
}

TEST_F(IntegrationCRUDTest, UpdateRecord) {
    std::string userToken = createUserAndGetToken();
    ASSERT_FALSE(userToken.empty());

    TestHttp::Headers headers = {{"Authorization", "Bearer " + userToken}};

    nlohmann::json record = {
        {"name", "Update Test Product"},
        {"price", 49.99}
    };

    auto createRes = client->Post("/api/v1/entities/test_products",
                                  headers, record.dump(), "application/json");

    ASSERT_TRUE(createRes != nullptr);
    auto createResponse = nlohmann::json::parse(createRes->body);
    std::string recordId = createResponse["data"]["id"];

    nlohmann::json updates = {
        {"name", "Updated Product Name"},
        {"price", 59.99}
    };

    auto updateRes = client->Patch("/api/v1/entities/test_products/" + recordId,
                                   headers, updates.dump(), "application/json");

    ASSERT_TRUE(updateRes != nullptr);
    EXPECT_EQ(updateRes->status, 200);

    auto updateResponse = nlohmann::json::parse(updateRes->body);
    EXPECT_EQ(updateResponse["data"]["name"], "Updated Product Name");
    EXPECT_EQ(updateResponse["data"]["price"], 59.99);
}

TEST_F(IntegrationCRUDTest, DeleteRecord) {
    nlohmann::json record = {
        {"name", "Delete Test Product"},
        {"price", 99.99}
    };

    auto createRes = client->Post("/api/v1/entities/test_products",
                                  {{"Authorization", "Bearer " + adminToken}},
                                  record.dump(), "application/json");

    ASSERT_TRUE(createRes != nullptr);
    ASSERT_TRUE(createRes->status == 201);
    ASSERT_FALSE(createRes->body.empty());

    auto createResponse = nlohmann::json::parse(createRes->body);
    std::string recordId = createResponse["data"]["id"];

    TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    auto deleteRes = client->Delete("/api/v1/entities/test_products/" + recordId, headers);

    ASSERT_TRUE(deleteRes != nullptr);
    EXPECT_EQ(deleteRes->status, 204);

    auto getRes = client->Get("/api/v1/entities/test_products/" + recordId, headers);
    EXPECT_EQ(getRes->status, 404);
}

class IntegrationValidationTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
        createSchemas();
    }

    void TearDown() override {
        TestHelpers::cleanupTestEntity(*client, "val_products", adminToken);
        TestHelpers::cleanupTestEntity(*client, "val_users", adminToken);
        MbServerFixture::TearDown();
    }

    void createSchemas() {
        if (adminToken.empty()) return;

        const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

        nlohmann::json products = {
            {"name", "val_products"},
            {"type", "base"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "price"}, {"type", "double"}, {"required", true}}
            })}
        };
        client->Post("/api/v1/schemas", headers, products.dump(), "application/json");

        nlohmann::json users = {
            {"name", "val_users"},
            {"type", "auth"},
            {"rules", TestHelpers::publicAccessRules()},
            {"fields", nlohmann::json::array({
                {{"name", "name"}, {"type", "string"}, {"required", true}},
                {{"name", "email"}, {"type", "string"}, {"required", true},
                 {"constraints", {{"validator", "@email"}}}},
                {{"name", "password"}, {"type", "string"}, {"required", true},
                 {"constraints", {{"validator", "@password"}}}}
            })}
        };
        client->Post("/api/v1/schemas", headers, users.dump(), "application/json");
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
};

TEST_F(IntegrationValidationTest, RejectsMissingRequiredField) {
    auto res = client->Post("/api/v1/entities/val_products",
                            R"({"price": 9.99})", "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 400);
}

TEST_F(IntegrationValidationTest, RejectsInvalidEmailPreset) {
    nlohmann::json body = {
        {"name", "Bad User"},
        {"email", "not-an-email"},
        {"password", TestConfig::getTestPassword()}
    };
    auto res = client->Post("/api/v1/entities/val_users", body.dump(), "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 400);
}

TEST_F(IntegrationValidationTest, RejectsShortPasswordPreset) {
    nlohmann::json body = {
        {"name", "Bad User"},
        {"email", "valid@example.com"},
        {"password", "short"}
    };
    auto res = client->Post("/api/v1/entities/val_users", body.dump(), "application/json");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 400);
}

TEST_F(IntegrationValidationTest, RejectsUnknownFieldOnUpdate) {
    nlohmann::json createBody = {{"name", "Widget"}, {"price", 1.0}};
    auto createRes = client->Post("/api/v1/entities/val_products",
                                  createBody.dump(), "application/json");
    ASSERT_TRUE(createRes);
    ASSERT_EQ(createRes->status, 201);

    auto createJson = nlohmann::json::parse(createRes->body);
    const auto id = createJson["data"]["id"].get<std::string>();

    auto updateRes = client->Patch("/api/v1/entities/val_products/" + id,
                                   TestHttp::Headers{},
                                   R"({"unknown_field":"x"})", "application/json");
    ASSERT_TRUE(updateRes);
    EXPECT_TRUE(updateRes->status == 400 || updateRes->status == 500);
}

TEST_F(IntegrationCRUDTest, ListPaginationHasMoreAndCursor) {
    TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    for (int i = 0; i < 3; ++i) {
        nlohmann::json product = {
            {"name", "Product " + std::to_string(i)},
            {"price", 1.0 + i},
            {"description", "pagination test"}
        };
        auto createRes = client->Post("/api/v1/entities/test_products", headers,
                                      product.dump(), "application/json");
        ASSERT_TRUE(createRes != nullptr);
        ASSERT_EQ(createRes->status, 201);
    }

    auto page1 = client->Get("/api/v1/entities/test_products?limit=2", headers);
    ASSERT_TRUE(page1 != nullptr);
    EXPECT_EQ(page1->status, 200);

    auto body1 = nlohmann::json::parse(page1->body);
    EXPECT_TRUE(body1["data"]["has_more"].get<bool>());
    EXPECT_EQ(body1["data"]["items_count"].get<int>(), 2);
    EXPECT_FALSE(body1["data"]["cursor"].get<std::string>().empty());

    const auto cursor = body1["data"]["cursor"].get<std::string>();
    auto page2 = client->Get("/api/v1/entities/test_products?limit=2&after=" + cursor, headers);
    ASSERT_TRUE(page2 != nullptr);
    EXPECT_EQ(page2->status, 200);

    auto body2 = nlohmann::json::parse(page2->body);
    EXPECT_FALSE(body2["data"]["has_more"].get<bool>());
    EXPECT_GE(body2["data"]["items_count"].get<int>(), 1);
}

TEST_F(IntegrationCRUDTest, ListFilterByField) {
    TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    client->Post("/api/v1/entities/test_products", headers,
                 nlohmann::json({{"name", "Alpha"}, {"price", 1.0}}).dump(), "application/json");
    client->Post("/api/v1/entities/test_products", headers,
                 nlohmann::json({{"name", "Beta"}, {"price", 2.0}}).dump(), "application/json");

    auto res = client->Get(R"(/api/v1/entities/test_products?filter={"name":"Alpha"})", headers);
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200);

    auto body = nlohmann::json::parse(res->body);
    EXPECT_EQ(body["data"]["items_count"].get<int>(), 1);
    EXPECT_EQ(body["data"]["items"][0]["name"].get<std::string>(), "Alpha");
}

TEST_F(IntegrationCRUDTest, HiddenFieldIsStoredButOmittedFromResponses) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json schema = {
        {"name", "hidden_notes"},
        {"type", "base"},
        {"rules", TestHelpers::publicAccessRules()},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "secret"}, {"type", "string"}, {"hidden", true}},
            {{"name", "legacy_code"}, {"type", "string"}, {"writable", false}}
        })}
    };

    auto schemaRes = client->Post("/api/v1/schemas", headers, schema.dump(), "application/json");
    ASSERT_TRUE(schemaRes != nullptr);
    ASSERT_EQ(schemaRes->status, 201) << schemaRes->body;

    auto schemaGet = client->Get("/api/v1/schemas/hidden_notes", headers);
    ASSERT_TRUE(schemaGet != nullptr);
    ASSERT_EQ(schemaGet->status, 200) << schemaGet->body;
    const auto stored_schema = nlohmann::json::parse(schemaGet->body)["data"]["schema"];
    bool saw_secret = false;
    bool saw_legacy = false;
    for (const auto &field : stored_schema["fields"]) {
        if (field.value("name", "") == "secret") {
            saw_secret = true;
            EXPECT_TRUE(field["hidden"].get<bool>());
            EXPECT_TRUE(field["writable"].get<bool>());
        }
        if (field.value("name", "") == "legacy_code") {
            saw_legacy = true;
            EXPECT_FALSE(field["writable"].get<bool>());
        }
    }
    EXPECT_TRUE(saw_secret);
    EXPECT_TRUE(saw_legacy);

    const nlohmann::json record = {{"title", "note"}, {"secret", "topsecret"}};
    auto created = client->Post("/api/v1/entities/hidden_notes", headers, record.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    const auto created_body = nlohmann::json::parse(created->body);
    EXPECT_EQ(created_body["data"]["title"], "note");
    EXPECT_FALSE(created_body["data"].contains("secret"));
    const auto id = created_body["data"]["id"].get<std::string>();

    {
        const auto sql = mantis().db().session();
        std::string stored;
        *sql << "SELECT secret FROM hidden_notes WHERE id = :id", soci::use(id), soci::into(stored);
        EXPECT_EQ(stored, "topsecret");

        // PostgreSQL sends changes through NOTIFY and keeps no change log.
        if (mantis().dbType() == "sqlite3") {
            std::string logged;
            *sql << "SELECT COALESCE(old_data, '') || COALESCE(new_data, '') || COALESCE(changed_cols, '') "
                    "FROM mb_change_log WHERE entity = 'hidden_notes' AND row_id = :id "
                    "ORDER BY id DESC LIMIT 1",
                    soci::use(id), soci::into(logged);
            EXPECT_EQ(logged.find("topsecret"), std::string::npos);
            EXPECT_EQ(logged.find("secret"), std::string::npos);
            EXPECT_NE(logged.find("title"), std::string::npos);
        }
    }

    auto got = client->Get("/api/v1/entities/hidden_notes/" + id, headers);
    ASSERT_TRUE(got != nullptr);
    ASSERT_EQ(got->status, 200) << got->body;
    EXPECT_FALSE(nlohmann::json::parse(got->body)["data"].contains("secret"));

    auto listed = client->Get("/api/v1/entities/hidden_notes?fields=id,title,secret", headers);
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    const auto items = nlohmann::json::parse(listed->body)["data"]["items"];
    ASSERT_FALSE(items.empty());
    EXPECT_FALSE(items[0].contains("secret"));
    EXPECT_EQ(items[0]["title"], "note");

    auto patched = client->Patch("/api/v1/entities/hidden_notes/" + id, headers,
                                 nlohmann::json({{"secret", "changed"}}).dump(), "application/json");
    ASSERT_TRUE(patched != nullptr);
    ASSERT_EQ(patched->status, 200) << patched->body;
    EXPECT_FALSE(nlohmann::json::parse(patched->body)["data"].contains("secret"));
    {
        const auto sql = mantis().db().session();
        std::string stored;
        *sql << "SELECT secret FROM hidden_notes WHERE id = :id", soci::use(id), soci::into(stored);
        EXPECT_EQ(stored, "changed");
    }

    auto rejected = client->Patch("/api/v1/entities/hidden_notes/" + id, headers,
                                  nlohmann::json({{"legacy_code", "nope"}}).dump(), "application/json");
    ASSERT_TRUE(rejected != nullptr);
    EXPECT_EQ(rejected->status, 400) << rejected->body;
    EXPECT_NE(rejected->body.find("not writable"), std::string::npos);
}

TEST_F(IntegrationCRUDTest, AuthPasswordStaysOutOfCreateAndList) {
    const auto token = createUserAndGetToken();
    ASSERT_FALSE(token.empty());

    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};
    const nlohmann::json user = {
        {"name", "Second User"},
        {"email", "second@test.com"},
        {"password", TestConfig::getTestPassword()}
    };
    auto created = client->Post("/api/v1/entities/test_users", headers, user.dump(), "application/json");
    ASSERT_TRUE(created != nullptr);
    ASSERT_EQ(created->status, 201) << created->body;
    EXPECT_FALSE(nlohmann::json::parse(created->body)["data"].contains("password"));
    EXPECT_EQ(nlohmann::json::parse(created->body)["data"]["email"], "second@test.com");

    auto listed = client->Get("/api/v1/entities/test_users", headers);
    ASSERT_TRUE(listed != nullptr);
    ASSERT_EQ(listed->status, 200) << listed->body;
    const auto items = nlohmann::json::parse(listed->body)["data"]["items"];
    ASSERT_GE(items.size(), 2);
    for (const auto &item : items) {
        EXPECT_FALSE(item.contains("password"));
    }
}

TEST_F(IntegrationCRUDTest, PasswordAndSecretFieldTypesRedactHttpPayloads) {
    const TestHttp::Headers headers = {{"Authorization", "Bearer " + adminToken}};

    const nlohmann::json pin_schema = {
        {"name", "pin_locks"},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "pin"}, {"type", "password"}}
        })},
        {"rules", {
            {"list", {{"mode", "public"}}},
            {"get", {{"mode", "public"}}},
            {"add", {{"mode", "public"}}},
            {"update", {{"mode", "public"}}},
            {"delete", {{"mode", ""}}}
        }}
    };
    auto pin_schema_res = client->Post("/api/v1/schemas", headers, pin_schema.dump(), "application/json");
    ASSERT_TRUE(pin_schema_res != nullptr);
    ASSERT_EQ(pin_schema_res->status, 201) << pin_schema_res->body;

    auto pin_created = client->Post("/api/v1/entities/pin_locks", headers,
                                    nlohmann::json({{"title", "door"}, {"pin", "12345678"}}).dump(),
                                    "application/json");
    ASSERT_TRUE(pin_created != nullptr);
    ASSERT_EQ(pin_created->status, 201) << pin_created->body;
    EXPECT_FALSE(nlohmann::json::parse(pin_created->body)["data"].contains("pin"));
    const auto pin_id = nlohmann::json::parse(pin_created->body)["data"]["id"].get<std::string>();

    auto pin_got = client->Get("/api/v1/entities/pin_locks/" + pin_id, headers);
    ASSERT_TRUE(pin_got != nullptr);
    ASSERT_EQ(pin_got->status, 200) << pin_got->body;
    EXPECT_FALSE(nlohmann::json::parse(pin_got->body)["data"].contains("pin"));

    const nlohmann::json secret_schema = {
        {"name", "mail_vault"},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "smtp_key"}, {"type", "secret"}}
        })},
        {"rules", {
            {"list", {{"mode", "public"}}},
            {"get", {{"mode", "public"}}},
            {"add", {{"mode", "public"}}},
            {"update", {{"mode", "public"}}},
            {"delete", {{"mode", ""}}}
        }}
    };
    auto secret_schema_res = client->Post("/api/v1/schemas", headers, secret_schema.dump(), "application/json");
    ASSERT_TRUE(secret_schema_res != nullptr);
    ASSERT_EQ(secret_schema_res->status, 201) << secret_schema_res->body;

    auto secret_created = client->Post("/api/v1/entities/mail_vault", headers,
                                       nlohmann::json({{"title", "smtp"}, {"smtp_key", "smtp-password-1"}}).dump(),
                                       "application/json");
    ASSERT_TRUE(secret_created != nullptr);
    ASSERT_EQ(secret_created->status, 201) << secret_created->body;
    EXPECT_EQ(nlohmann::json::parse(secret_created->body)["data"]["smtp_key"], "********");
    const auto secret_id = nlohmann::json::parse(secret_created->body)["data"]["id"].get<std::string>();

    auto secret_got = client->Get("/api/v1/entities/mail_vault/" + secret_id, headers);
    ASSERT_TRUE(secret_got != nullptr);
    ASSERT_EQ(secret_got->status, 200) << secret_got->body;
    EXPECT_EQ(nlohmann::json::parse(secret_got->body)["data"]["smtp_key"], "********");

    auto secret_plain = client->Get("/api/v1/entities/mail_vault/" + secret_id + "?decrypt_secrets=1", headers);
    ASSERT_TRUE(secret_plain != nullptr);
    ASSERT_EQ(secret_plain->status, 200) << secret_plain->body;
    EXPECT_EQ(nlohmann::json::parse(secret_plain->body)["data"]["smtp_key"], "smtp-password-1");
}
