#include <gtest/gtest.h>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

class IntegrationDashboardTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
    }

    std::unique_ptr<TestHttp::Client> client;
};

TEST_F(IntegrationDashboardTest, ServesSpaShell) {
    const auto home = client->Get("/mb");
    ASSERT_TRUE(home);
    EXPECT_EQ(home->status, 200);
    EXPECT_NE(home->header("Content-Type").find("text/html"), std::string::npos);
    EXPECT_EQ(home->body.find("/_next/"), std::string::npos);
    EXPECT_NE(home->body.find("id=\"app\""), std::string::npos);
}

TEST_F(IntegrationDashboardTest, SpaFallbackForSetupAndEntities) {
    for (const auto *path : {"/mb/setup", "/mb/login", "/mb/entities", "/mb/settings"}) {
        const auto res = client->Get(path);
        ASSERT_TRUE(res) << path;
        EXPECT_EQ(res->status, 200) << path;
        EXPECT_NE(res->header("Content-Type").find("text/html"), std::string::npos) << path;
        EXPECT_NE(res->body.find("id=\"app\""), std::string::npos) << path;
    }
}

TEST_F(IntegrationDashboardTest, DemoMarkerOnlyWhenEnabled) {
    TestHelpers::setEnvVar("MB_DEMO");
    const auto plain = client->Get("/mb");
    ASSERT_TRUE(plain);
    EXPECT_EQ(plain->body.find("name=\"mb-demo\""), std::string::npos);

    TestHelpers::setEnvVar("MB_DEMO", "1");
    for (const auto *path : {"/mb", "/mb/index.html", "/mb/login"}) {
        const auto res = client->Get(path);
        EXPECT_TRUE(res) << path;
        if (!res) continue;
        EXPECT_EQ(res->status, 200) << path;
        EXPECT_NE(res->header("Content-Type").find("text/html"), std::string::npos) << path;
        EXPECT_NE(res->body.find("name=\"mb-demo\""), std::string::npos) << path;
        EXPECT_NE(res->body.find("id=\"app\""), std::string::npos) << path;
    }
    const auto icon = client->Get("/mb/favicon.ico");
    EXPECT_TRUE(icon);
    if (icon) EXPECT_EQ(icon->body.find("name=\"mb-demo\""), std::string::npos);
    TestHelpers::setEnvVar("MB_DEMO");
}

TEST_F(IntegrationDashboardTest, FaviconUsesIconMimeType) {
    const auto res = client->Get("/mb/favicon.ico");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 200);
    EXPECT_NE(res->header("Content-Type").find("image/x-icon"), std::string::npos);
}

TEST_F(IntegrationDashboardTest, UnauthenticatedSchemaListStaysUnauthorized) {
    const auto res = client->Get("/api/v1/schemas");
    ASSERT_TRUE(res);
    EXPECT_EQ(res->status, 401);
}

TEST_F(IntegrationDashboardTest, ShellExposesNoEntityDataWithoutSession) {
    const auto token = TestHelpers::createTestAdminToken(*client, mantis());
    ASSERT_FALSE(token.empty());
    const TestHttp::Headers admin = {{"Authorization", "Bearer " + token}};

    const std::string entity = "dash_private_ledger";
    const std::string secret = "dash-private-value-7c1e";
    const nlohmann::json schema = {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({{{"name", "note"}, {"type", "string"}}})}
    };
    const auto created = client->Post("/api/v1/schemas", admin, schema.dump(), "application/json");
    ASSERT_EQ(created->status, 201) << created->body;
    const auto row = client->Post("/api/v1/entities/" + entity, admin,
                                  nlohmann::json{{"note", secret}}.dump(), "application/json");
    ASSERT_EQ(row->status, 201) << row->body;
    const auto id = nlohmann::json::parse(row->body)["data"]["id"].get<std::string>();

    for (const auto &path: {std::string("/mb"), "/mb/entities/" + entity}) {
        const auto shell = client->Get(path);
        EXPECT_EQ(shell->status, 200) << path;
        EXPECT_NE(shell->body.find("id=\"app\""), std::string::npos) << path;
        EXPECT_EQ(shell->body.find(entity), std::string::npos) << path;
        EXPECT_EQ(shell->body.find(secret), std::string::npos) << path;
        EXPECT_EQ(shell->body.find(TestConfig::getAdminEmail()), std::string::npos) << path;
    }

    for (const auto &path: {"/api/v1/entities/" + entity, "/api/v1/entities/" + entity + "/" + id,
                            "/api/v1/schemas/" + entity}) {
        const auto denied = client->Get(path);
        EXPECT_EQ(denied->status, 401) << path << " " << denied->body;
        EXPECT_EQ(denied->body.find(secret), std::string::npos) << path;
    }

    TestHelpers::cleanupTestEntity(*client, entity, token);
}
