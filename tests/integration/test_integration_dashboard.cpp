#include <gtest/gtest.h>

#include "../common/test_fixture.h"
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
