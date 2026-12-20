//
// Created by allan on 18/06/2025.
//

#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>
#include <soci/sqlite3/soci-sqlite3.h>
#include <mantisbase/mantis.h>
#include "../common/test_fixture.h"

namespace fs = std::filesystem;

class DatabaseTest : public MbAppFixture {
};

TEST_F(DatabaseTest, TestDatabaseConnected) {
    EXPECT_TRUE(mantis().db().isConnected());
}

TEST_F(DatabaseTest, ReadyCheckSucceedsWhenHealthy) {
    EXPECT_FALSE(mantis().db().readyCheck().has_value());
}

TEST(SqliteReadyProbe, ShortBusyTimeoutFailsUnderExclusiveLock) {
    // Mirrors MbDatabase::readyCheck's dedicated short-timeout connection:
    // a 1s busy timeout must fail quickly under locking_mode=EXCLUSIVE, not
    // wait for the pool's 30s timeout.
    const auto dir = fs::temp_directory_path() / ("mb_ready_" + mb::generateShortId(8));
    fs::create_directories(dir);
    const auto db_path = (dir / "probe.db").string();

    soci::session locker(soci::sqlite3, "db=" + db_path + " timeout=30");
    locker << "PRAGMA locking_mode=EXCLUSIVE";
    locker << "CREATE TABLE t(x INTEGER)";

    const auto start = std::chrono::steady_clock::now();
    bool failed = false;
    try {
        soci::session probe(soci::sqlite3, "db=" + db_path + " timeout=1");
        int one = 0;
        probe << "SELECT 1", soci::into(one);
    } catch (const std::exception &) {
        failed = true;
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;

    EXPECT_TRUE(failed);
    EXPECT_LT(elapsed, std::chrono::seconds{5});

    locker.close();
    std::error_code ec;
    fs::remove_all(dir, ec);
}

TEST_F(DatabaseTest, CheckSystemSchemaMigrated) {
    auto &mApp = mantis();
    auto admin_entity = mApp.entity("mb_admins");

    EXPECT_EQ(admin_entity.type(), "auth");
    EXPECT_EQ(admin_entity.name(), "mb_admins");
    EXPECT_TRUE(admin_entity.hasApi());
    EXPECT_TRUE(admin_entity.isSystem());

    mb::MbEntitySchema admin_schema = mb::MbEntitySchema::fromEntity(mApp, admin_entity);

    EXPECT_TRUE(admin_schema.hasField("id"));
    EXPECT_EQ(admin_schema.field("id").type(), "string");

    EXPECT_TRUE(admin_schema.field("id").isSystem());
    EXPECT_TRUE(admin_schema.field("id").isPrimaryKey());

    EXPECT_TRUE(admin_schema.hasField("updated"));
    EXPECT_EQ(admin_schema.field("updated").type(), "date");

    EXPECT_TRUE(admin_schema.hasField("created"));
    EXPECT_EQ(admin_schema.field("created").type(), "date");

    EXPECT_TRUE(admin_schema.hasField("email"));
    EXPECT_EQ(admin_schema.field("email").type(), "string");

    EXPECT_TRUE(admin_schema.hasField("password"));
    EXPECT_EQ(admin_schema.field("password").type(), "password");
    auto c = admin_schema.field("password").constraints();
    EXPECT_EQ(c["validator"].get<std::string>(), "@password");
}

TEST_F(DatabaseTest, EntityOperations) {
    const auto &mApp = mantis();

    EXPECT_NO_THROW(auto _ = mApp.entity("mb_admins"));
    EXPECT_THROW(auto _ = mApp.entity("mb_tables"), mb::MbException);

    const auto admin_entity = mApp.entity("mb_admins");
    EXPECT_TRUE(admin_entity.isSystem());
    EXPECT_EQ(admin_entity.type(), "auth");

    EXPECT_TRUE(admin_entity.hasField("id"));
    EXPECT_TRUE(admin_entity.hasField("password"));
    EXPECT_TRUE(admin_entity.hasField("email"));
    EXPECT_TRUE(admin_entity.hasField("name"));
    EXPECT_TRUE(admin_entity.hasField("created"));
    EXPECT_TRUE(admin_entity.hasField("updated"));
}
