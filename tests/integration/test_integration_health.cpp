#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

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

    const auto conn_str = mantis().db().connectionStr();
    bool disconnected = false;
    bool rt_stopped = false;

    auto restore = [&]() -> bool {
        std::error_code ec;
        if (fs::is_directory(db_path, ec)) {
            fs::remove(db_path, ec);
        }
        if (fs::exists(bak_path, ec)) {
            if (!disconnected) {
                mantis().db().disconnect();
                disconnected = true;
            }
            fs::rename(bak_path, db_path, ec);
            if (ec || !fs::exists(db_path)) {
                ec.clear();
                fs::copy_file(bak_path, db_path, fs::copy_options::overwrite_existing, ec);
                fs::remove(bak_path, ec);
            }
        }
        bool ok = true;
        if (disconnected) {
            ok = mantis().db().connect(conn_str);
            disconnected = false;
        }
        if (rt_stopped) {
            mantis().rt().restartWorker();
            rt_stopped = false;
        }
        return ok;
    };

    // Windows cannot rename mantis.db while any SQLite handle is open. The
    // pool is one source; the realtime poller also keeps a read-only session
    // on the same file. Release both before moving the path aside.
    mantis().rt().stopWorker();
    rt_stopped = true;
    mantis().db().disconnect();
    disconnected = true;

    std::error_code rename_ec;
    fs::remove(bak_path, rename_ec);
    bool renamed = false;
    for (int attempt = 0; attempt < 40; ++attempt) {
        rename_ec.clear();
        fs::rename(db_path, bak_path, rename_ec);
        if (!rename_ec) {
            renamed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    if (!renamed) {
        EXPECT_TRUE(restore()) << "Failed to restore DB after rename error";
        FAIL() << "Failed to move SQLite DB aside: " << rename_ec.message();
    }
    fs::create_directory(db_path);

    auto res = client->Get("/api/v1/health");
    ASSERT_TRUE(res != nullptr);
    EXPECT_EQ(res->status, 503);

    if (res->status == 503) {
        auto body = nlohmann::json::parse(res->body);
        EXPECT_EQ(body.value("status", ""), "unavailable");
        EXPECT_EQ(body.value("reason", ""), "database");
    }

    ASSERT_TRUE(restore()) << "Failed to restore SQLite DB after readiness probe";
}
