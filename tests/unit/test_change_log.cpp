#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <soci/soci.h>

#include <chrono>
#include <string>
#include <thread>

#include "mantisbase/core/models/entity_schema.h"
#include "../common/test_fixture.h"

class ChangeLogTest : public MbAppFixture {
protected:
    void TearDown() override {
        try {
            if (mantis().hasEntity("change_log_docs"))
                mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId("change_log_docs"));
        } catch (...) {
        }
        MbAppFixture::TearDown();
    }
};

namespace {
std::string latestLogDump(mb::MantisBase &app, const std::string &entity, const std::string &id) {
    const auto sql = app.db().session();
    std::string logged;
    *sql << "SELECT COALESCE(old_data, '') || COALESCE(new_data, '') || COALESCE(changed_cols, '') "
            "FROM mb_change_log WHERE entity = :entity AND row_id = :id "
            "ORDER BY id DESC LIMIT 1",
            soci::use(entity), soci::use(id), soci::into(logged);
    return logged;
}

int changeLogCount(mb::MantisBase &app) {
    const auto sql = app.db().session();
    int count = 0;
    *sql << "SELECT COUNT(*) FROM mb_change_log", soci::into(count);
    return count;
}
} // namespace

TEST_F(ChangeLogTest, LargeJsonInsertWritesCompactLogRow) {
    mb::MbEntitySchema schema{mantis(), "change_log_docs", "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    schema.addField(mb::MbEntitySchemaField("payload", "json"));
    mb::MbEntitySchema::createTable(schema);

    const std::string marker = "change-log-blob-marker-9f3a";
    const std::string blob = marker + std::string(8192, 'x');
    auto entity = mantis().entity("change_log_docs");
    const auto created = entity.create({
        {"title", "wide-row"},
        {"payload", mb::json{{"blob", blob}}}
    });
    const auto id = created["id"].get<std::string>();

    if (mantis().dbType() != "sqlite3") {
        // PostgreSQL has no change log; the oversized row must still be stored.
        EXPECT_TRUE(entity.read(id).has_value());
        return;
    }

    const auto logged = latestLogDump(mantis(), "change_log_docs", id);
    EXPECT_EQ(logged.find(marker), std::string::npos) << logged;
    EXPECT_EQ(logged.find(blob), std::string::npos) << logged;
    EXPECT_NE(logged.find("payload"), std::string::npos) << logged;
    EXPECT_NE(logged.find("title"), std::string::npos) << logged;
    EXPECT_LT(logged.size(), blob.size());
}

TEST_F(ChangeLogTest, UpdateLogsChangedColumnNames) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "Only SQLite writes mb_change_log.";

    if (!mantis().hasEntity("change_log_docs")) {
        mb::MbEntitySchema schema{mantis(), "change_log_docs", "base"};
        schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
        schema.addField(mb::MbEntitySchemaField("payload", "json"));
        mb::MbEntitySchema::createTable(schema);
    }

    auto entity = mantis().entity("change_log_docs");
    const auto created = entity.create({
        {"title", "before"},
        {"payload", mb::json{{"n", 1}}}
    });
    const auto id = created["id"].get<std::string>();

    (void)entity.update(id, {{"title", "after"}});

    const auto sql = mantis().db().session();
    std::string type;
    std::string changed;
    soci::indicator changed_ind = soci::i_ok;
    *sql << "SELECT type, changed_cols FROM mb_change_log WHERE entity = 'change_log_docs' "
            "AND row_id = :id ORDER BY id DESC LIMIT 1",
            soci::use(id), soci::into(type), soci::into(changed, changed_ind);

    EXPECT_EQ(type, "UPDATE");
    ASSERT_EQ(changed_ind, soci::i_ok);
    EXPECT_NE(changed.find("title"), std::string::npos) << changed;
    EXPECT_EQ(changed.find("payload"), std::string::npos) << changed;
}

class ChangeLogServerTest : public MbServerFixture {};

TEST_F(ChangeLogServerTest, ConsumedRowsArePruned) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "Only SQLite writes mb_change_log.";

    if (!mantis().hasEntity("change_log_prune")) {
        mb::MbEntitySchema schema{mantis(), "change_log_prune", "base"};
        schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
        mb::MbEntitySchema::createTable(schema);
    }

    auto entity = mantis().entity("change_log_prune");
    for (int i = 0; i < 520; ++i) {
        (void)entity.create({{"title", "prune-" + std::to_string(i)}});
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    int count = changeLogCount(mantis());
    while (count >= 500 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        count = changeLogCount(mantis());
    }

    EXPECT_LT(count, 500) << "mb_change_log grew without being pruned";

    try {
        mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId("change_log_prune"));
    } catch (...) {
    }
}
