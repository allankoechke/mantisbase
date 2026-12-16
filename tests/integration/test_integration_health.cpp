#include <gtest/gtest.h>
#include <filesystem>

#include "../common/test_fixture.h"
#include "../common/test_helpers.h"
#include "../common/test_http_client.h"

namespace fs = std::filesystem;

class IntegrationHealthTest : public MbServerFixture {
protected:
    void SetUp() override {
        MbServerFixture::SetUp();
        client = std::make_unique<TestHttp::Client>("127.0.0.1", getPort());
    }

    std::unique_ptr<TestHttp::Client> client;
};

TEST_F(IntegrationHealthTest, HealthyReturnsOk) {
    auto res = client->Get("/api/v1/health");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 200);

    auto body = nlohmann::json::parse(res->body);
    EXPECT_EQ(body.value("status", ""), "OK");
}

TEST_F(IntegrationHealthTest, MissingDatabaseFileReturns503) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "SQLite-only missing file probe";
    }

    const auto db_path = fs::path(mantis().dataDir()) / "mantis.db";
    const auto bak_path = fs::path(mantis().dataDir()) / "mantis.db.ready_bak";
    ASSERT_TRUE(fs::exists(db_path));

    // Move the DB aside and put a directory at the path so open() fails.
    // Existing pool fds stay valid; readiness uses a dedicated open.
    fs::rename(db_path, bak_path);
    fs::create_directory(db_path);

    auto res = client->Get("/api/v1/health");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 503);

    auto body = nlohmann::json::parse(res->body);
    EXPECT_EQ(body.value("status", ""), "unavailable");
    EXPECT_EQ(body.value("reason", ""), "database");

    fs::remove(db_path);
    fs::rename(bak_path, db_path);
}

