#include <gtest/gtest.h>

#include <nlohmann/json.hpp>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"

class IntegrationUpdateTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
        adminToken = TestHelpers::createTestAdminToken(*client, mantis());
    }

    std::unique_ptr<TestHttp::Client> client;
    std::string adminToken;
};

TEST_F(IntegrationUpdateTest, NonAdminsCannotCheckOrApply) {
    auto anonymous_get = client->Get("/api/v1/sys/update");
    ASSERT_TRUE(anonymous_get != nullptr);
    EXPECT_EQ(anonymous_get->status, 401);

    auto anonymous_post = client->Post("/api/v1/sys/update", "{}", "application/json");
    ASSERT_TRUE(anonymous_post != nullptr);
    EXPECT_EQ(anonymous_post->status, 401);
}

TEST_F(IntegrationUpdateTest, AdminCheckRequiresAuthHeaderShape) {
    ASSERT_FALSE(adminToken.empty());
    TestHttp::Headers headers{{"Authorization", "Bearer " + adminToken}};
    auto res = client->Get("/api/v1/sys/update", headers, 20.0);
    ASSERT_TRUE(res != nullptr);
    if (res->status == 502 || res->status == 404) {
        GTEST_SKIP() << "GitHub Releases API was not reachable from this environment";
    }
    EXPECT_EQ(res->status, 200);
    const auto body = nlohmann::json::parse(res->body);
    ASSERT_TRUE(body.contains("data"));
    EXPECT_TRUE(body["data"].contains("current_version"));
    EXPECT_TRUE(body["data"].contains("latest_tag"));
    EXPECT_TRUE(body["data"].contains("update_available"));
}
