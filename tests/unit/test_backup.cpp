#include <gtest/gtest.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <thread>

#include <soci/soci.h>
#include <soci/sqlite3/soci-sqlite3.h>

#include "mantisbase/core/backup.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"

namespace {

std::string uniqueEntityName(const std::string &prefix) {
    auto id = mb::generateShortId(8);
    for (char &c: id) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!std::isalnum(static_cast<unsigned char>(c)))
            c = 'a';
    }
    return prefix + "_" + id;
}

class EnvGuard {
public:
    explicit EnvGuard(const char *key, const std::string &value) : key_(key) {
        previous_ = mb::getEnvOrDefault(key, "");
        TestHelpers::setEnvVar(key_.c_str(), value);
    }

    ~EnvGuard() {
        if (previous_.empty())
            TestHelpers::setEnvVar(key_.c_str(), std::nullopt);
        else
            TestHelpers::setEnvVar(key_.c_str(), previous_);
    }

private:
    std::string key_;
    std::string previous_;
};

void writeStoreZip(const fs::path &path, const std::string &name, const std::string &payload) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    auto w16 = [&](std::uint16_t v) {
        char b[2] = {static_cast<char>(v & 0xff), static_cast<char>((v >> 8) & 0xff)};
        out.write(b, 2);
    };
    auto w32 = [&](std::uint32_t v) {
        char b[4] = {
            static_cast<char>(v & 0xff),
            static_cast<char>((v >> 8) & 0xff),
            static_cast<char>((v >> 16) & 0xff),
            static_cast<char>((v >> 24) & 0xff),
        };
        out.write(b, 4);
    };
    w32(0x04034b50u);
    w16(20);
    w16(0);
    w16(0);
    w16(0);
    w16(0);
    w32(0);
    w32(static_cast<std::uint32_t>(payload.size()));
    w32(static_cast<std::uint32_t>(payload.size()));
    w16(static_cast<std::uint16_t>(name.size()));
    w16(0);
    out.write(name.data(), static_cast<std::streamsize>(name.size()));
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
}

mb::MbEntity makeEntity(mb::MantisBase &app, const std::string &name) {
    mb::MbEntitySchema schema{app, name, "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    mb::MbEntitySchema::createTable(schema);
    return app.entity(name);
}

} // namespace

class BackupTest : public MbAppFixture {};

TEST_F(BackupTest, SnapshotDuringInsertsKeepsCommittedRowsAndFiles) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "Online backup is SQLite-only";

    const auto entity_name = uniqueEntityName("bk");
    auto entity = makeEntity(mantis(), entity_name);
    const auto created = entity.create({{"title", "committed-before"}});
    ASSERT_EQ(created.value("title", ""), "committed-before");

    const auto note_dir = mantis().files().filesBaseDir() / entity_name;
    fs::create_directories(note_dir);
    const std::string payload = "uploaded-bytes";
    {
        std::ofstream note(note_dir / "note.txt", std::ios::binary);
        note << payload;
    }

    std::atomic<bool> running{true};
    std::atomic<int> inserts{0};
    std::thread writer([&]() {
        while (running.load()) {
            try {
                auto created_during = entity.create({{"title", "during"}});
                (void) created_during;
                inserts.fetch_add(1);
            } catch (const std::exception &) {
            }
        }
    });

    const auto started = std::chrono::steady_clock::now();
    while (inserts.load() == 0 && std::chrono::steady_clock::now() - started < std::chrono::seconds(5))
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    ASSERT_GT(inserts.load(), 0);

    const auto archive = fs::temp_directory_path() / ("mb-backup-" + mb::generateShortId(8) + ".zip");
    const auto restored = fs::temp_directory_path() / ("mb-restore-" + mb::generateShortId(8));
    mb::BackupOptions options;
    options.output_path = archive.string();
    options.include_files = true;
    options.include_logs = true;
    options.force_sync = true;

    mb::BackupJob job;
    ASSERT_NO_THROW(job = mantis().backup().create(options));
    running.store(false);
    writer.join();

    ASSERT_EQ(job.state, "completed") << job.error;
    ASSERT_TRUE(fs::exists(archive));

    ASSERT_NO_THROW(mb::MbBackup::extract(archive, restored));
    const auto restored_db = restored / "mantis.db";
    ASSERT_TRUE(fs::is_regular_file(restored_db));
    EXPECT_FALSE(fs::exists(fs::path(restored_db.string() + "-wal")));

    const auto restored_logs = restored / "mantis_logs.db";
    ASSERT_TRUE(fs::is_regular_file(restored_logs));
    {
        soci::session logs(soci::sqlite3, "db=" + restored_logs.string() + " timeout=5");
        std::string log_integrity;
        logs << "PRAGMA integrity_check", soci::into(log_integrity);
        EXPECT_EQ(log_integrity, "ok");
    }

    soci::session sql(soci::sqlite3, "db=" + restored_db.string() + " timeout=5");
    std::string integrity;
    sql << "PRAGMA integrity_check", soci::into(integrity);
    EXPECT_EQ(integrity, "ok");

    int committed = 0;
    std::string marker = "committed-before";
    sql << "SELECT COUNT(*) FROM " + entity_name + " WHERE title = :title",
            soci::use(marker), soci::into(committed);
    EXPECT_EQ(committed, 1);

    int broken = 0;
    sql << "SELECT COUNT(*) FROM " + entity_name + " WHERE title NOT IN ('committed-before', 'during')",
            soci::into(broken);
    EXPECT_EQ(broken, 0);

    std::ifstream restored_note(restored / "files" / entity_name / "note.txt", std::ios::binary);
    std::string restored_payload((std::istreambuf_iterator<char>(restored_note)), std::istreambuf_iterator<char>());
    EXPECT_EQ(restored_payload, payload);

    std::error_code ec;
    fs::remove(archive, ec);
    fs::remove_all(restored, ec);
}

TEST_F(BackupTest, OverSyncLimitRunsInBackgroundUnlessRejected) {
    if (mantis().dbType() != "sqlite3")
        GTEST_SKIP() << "Online backup is SQLite-only";

    EnvGuard limit("MB_BACKUP_SYNC_LIMIT_BYTES", "1");
    const auto archive = fs::temp_directory_path() / ("mb-backup-limit-" + mb::generateShortId(8) + ".zip");

    mb::BackupOptions rejected;
    rejected.output_path = archive.string();
    rejected.include_files = false;
    rejected.reject_if_over_sync_limit = true;
    try {
        auto unused = mantis().backup().create(rejected);
        FAIL() << "expected the synchronous limit to reject the backup, state=" << unused.state;
    } catch (const mb::MbException &ex) {
        EXPECT_EQ(ex.code(), 413);
    }

    mb::BackupOptions background;
    background.output_path = (fs::temp_directory_path() / ("mb-backup-bg-" + mb::generateShortId(8) + ".zip")).string();
    background.include_files = false;
    const auto job = mantis().backup().create(background);
    EXPECT_TRUE(job.background);
    EXPECT_EQ(job.state, "running");

    mb::BackupJob done = job;
    for (int i = 0; i < 100 && done.state == "running"; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const auto current = mantis().backup().find(job.id);
        ASSERT_TRUE(current.has_value());
        done = *current;
    }
    EXPECT_EQ(done.state, "completed") << done.error;
    EXPECT_TRUE(fs::exists(done.path));

    std::error_code ec;
    fs::remove(archive, ec);
    fs::remove(done.path, ec);
}

TEST(BackupExtractTest, RejectsEntriesThatEscapeTheDestination) {
    const auto archive = fs::temp_directory_path() / ("mb-evil-" + mb::generateShortId(8) + ".zip");
    const auto dest = fs::temp_directory_path() / ("mb-evil-dest-" + mb::generateShortId(8));
    writeStoreZip(archive, "../evil.txt", "nope");

    EXPECT_THROW(mb::MbBackup::extract(archive, dest), mb::MbException);
    EXPECT_FALSE(fs::exists(dest / "evil.txt"));
    EXPECT_FALSE(fs::exists(fs::temp_directory_path() / "evil.txt"));

    std::error_code ec;
    fs::remove(archive, ec);
    fs::remove_all(dest, ec);
}
