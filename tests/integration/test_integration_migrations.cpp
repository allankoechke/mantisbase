#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <chrono>
#include <fstream>
#include <future>
#include <iterator>
#include <nlohmann/json.hpp>
#include <soci/soci.h>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

#include "../../include/mantisbase/core/exceptions.h"
#include "../../include/mantisbase/core/migrations.h"
#include "../../include/mantisbase/core/models/entity_schema.h"
#include "../common/test_fixture.h"

namespace fs = std::filesystem;

namespace {
    nlohmann::json baseRules() {
        return {
            {"list", {{"mode", "public"}, {"expr", ""}}},
            {"get", {{"mode", "public"}, {"expr", ""}}},
            {"add", {{"mode", "public"}, {"expr", ""}}},
            {"update", {{"mode", "public"}, {"expr", ""}}},
            {"delete", {{"mode", "public"}, {"expr", ""}}}
        };
    }

    void writeText(const fs::path &path, const std::string &body) {
        std::ofstream out(path);
        ASSERT_TRUE(out.is_open());
        out << body;
    }

    bool schemaHasField(const nlohmann::json &schema, const std::string &name) {
        if (!schema.contains("fields") || !schema["fields"].is_array())
            return false;
        for (const auto &field: schema["fields"]) {
            if (field.value("name", "") == name)
                return true;
        }
        return false;
    }

    fs::path writeCurrentSchemaDump(mb::MantisBase &app, const fs::path &path) {
        nlohmann::json dump = nlohmann::json::array();
        for (const auto &row: mb::MbEntitySchema::listTables(app)) {
            const auto &schema = row.at("schema");
            if (schema.value("system", false))
                continue;
            dump.push_back(schema);
        }
        writeText(path, dump.dump(2));
        return path;
    }

    std::string schemaFieldId(const nlohmann::json &schema, const std::string &name) {
        if (!schema.contains("fields") || !schema["fields"].is_array())
            return {};
        for (const auto &field: schema["fields"]) {
            if (field.value("name", "") == name)
                return field.value("id", "");
        }
        return {};
    }

    std::string jsString(const std::string &value) {
        std::string out = "\"";
        for (const char c: value) {
            if (c == '"' || c == '\\')
                out.push_back('\\');
            out.push_back(c);
        }
        out.push_back('"');
        return out;
    }

    fs::path findMantisBin() {
#ifdef _WIN32
        const fs::path bin_name = "mantisbase.exe";
#else
        const fs::path bin_name = "mantisbase";
#endif
        const std::array<fs::path, 4> candidates{
            fs::path("bin") / bin_name,
            fs::path("../bin") / bin_name,
            fs::path("build/bin") / bin_name,
            fs::path(TEST_SOURCE_DIR).parent_path() / "build" / "bin" / bin_name
        };
        for (const auto &path: candidates) {
            if (fs::exists(path))
                return fs::absolute(path);
        }
        return {};
    }

    std::string quoteArg(const std::string &value) {
        std::string out = "\"";
        for (const char c: value) {
#ifdef _WIN32
            if (c == '"')
                out += "\"\"";
            else
                out.push_back(c);
#else
            if (c == '"' || c == '\\' || c == '$' || c == '`')
                out.push_back('\\');
            out.push_back(c);
#endif
        }
        out.push_back('"');
        return out;
    }

    std::string runCommand(const std::string &cmd, int &exit_code) {
        std::array<char, 256> buf{};
        std::string out;
#ifdef _WIN32
        // _popen runs `cmd.exe /c`. When the command has more than one quoted
        // argument, cmd strips the first and last quote and the executable path
        // becomes invalid. Wrapping the whole command keeps those quotes.
        const std::string wrapped = "\"" + cmd + "\"";
        FILE *pipe = _popen(wrapped.c_str(), "r");
#else
        FILE *pipe = popen(cmd.c_str(), "r");
#endif
        if (!pipe) {
            exit_code = -1;
            return {};
        }
        while (fgets(buf.data(), static_cast<int>(buf.size()), pipe))
            out += buf.data();
#ifdef _WIN32
        exit_code = _pclose(pipe);
#else
        const int status = pclose(pipe);
        if (status == -1)
            exit_code = -1;
        else
            exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : status;
#endif
        return out;
    }
}

class IntegrationMigrationsTest : public MbAppFixture {
protected:
    void SetUp() override {
        MbAppFixture::SetUp();
        suffix = mb::generateShortId(6);
        for (char &c: suffix)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        entity = "mig_" + suffix;
        previousMigrationsDir = mantis().migrationsDir();
        migrationsDir = fs::temp_directory_path() / "mantisbase_tests" / ("migrations_" + suffix);
        fs::create_directories(migrationsDir);
        mantis().setMigrationsDir(migrationsDir.string());
    }

    void TearDown() override {
        try {
            mantis().settings().configs().erase("automigrate");
        } catch (const std::exception &) {
        }

        try {
            if (mb::MbEntitySchema::tableExists(mantis(), entity))
                mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
        } catch (const std::exception &) {
        }

        try {
            const auto sql = mantis().db().session();
            const auto like = "%" + suffix + "%";
            *sql << "DELETE FROM mb_migrations WHERE id LIKE :id", soci::use(like);
        } catch (const std::exception &) {
        }

        mantis().setMigrationsDir(previousMigrationsDir);
        std::error_code ec;
        fs::remove_all(migrationsDir, ec);
        MbAppFixture::TearDown();
    }

    [[nodiscard]] std::string createSchemaJs() const {
        nlohmann::json schema = {
            {"name", entity},
            {"type", "base"},
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}}
            })},
            {"rules", baseRules()}
        };
        return schema.dump();
    }

    [[nodiscard]] std::string updateSchemaJs() const {
        nlohmann::json schema = {
            {"fields", nlohmann::json::array({
                {{"name", "title"}, {"type", "string"}, {"required", true}},
                {{"name", "body"}, {"type", "string"}}
            })}
        };
        return schema.dump();
    }

    [[nodiscard]] fs::path migrationFile(const std::string &stem) const {
        return migrationsDir / (stem + "_" + suffix + ".js");
    }

    std::string suffix;
    std::string entity;
    std::string previousMigrationsDir;
    fs::path migrationsDir;
};

TEST_F(IntegrationMigrationsTest, ApplyThenDownRestoresPreviousShape) {
    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "}, function (app) {\n"
              "  app.schemas.drop(" + jsString(entity) + ");\n"
              "});\n");

    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    ASSERT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));

    auto created = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    EXPECT_TRUE(schemaHasField(created["schema"], "title"));

    ASSERT_NO_THROW(mb::applyMigrationsDown(mantis()));
    EXPECT_FALSE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, DownOnUnappliedIdDoesNotDrop) {
    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "}, function (app) {\n"
              "  app.schemas.drop(" + jsString(entity) + ");\n"
              "});\n");
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    ASSERT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));

    try {
        mb::applyMigrationsDown(mantis(), "999_missing");
        FAIL() << "Expected rollback of an unapplied id to fail";
    } catch (const mb::MbException &e) {
        EXPECT_EQ(e.code(), 400);
        EXPECT_NE(std::string(e.what()).find("not applied"), std::string::npos);
    }

    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, DownRollsBackLastMigrationOnly) {
    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "}, function (app) {\n"
              "  app.schemas.drop(" + jsString(entity) + ");\n"
              "});\n");
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));

    writeText(migrationFile("002_add_body"),
              "migrate(function (app) {\n"
              "  app.schemas.update(" + jsString(entity) + ", " + updateSchemaJs() + ");\n"
              "}, function (app) {\n"
              "  app.schemas.update(" + jsString(entity) + ", { fields: [{ name: \"body\", op: \"delete\" }] });\n"
              "});\n");
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));

    auto updated = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    ASSERT_TRUE(schemaHasField(updated["schema"], "body"));

    ASSERT_NO_THROW(mb::applyMigrationsDown(mantis(), "002_add_body_" + suffix));
    auto rolled = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    EXPECT_TRUE(schemaHasField(rolled["schema"], "title"));
    EXPECT_FALSE(schemaHasField(rolled["schema"], "body"));
    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, MissingDownFailsAndLeavesDatabaseUnchanged) {
    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "});\n");
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    ASSERT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));

    try {
        mb::applyMigrationsDown(mantis());
        FAIL() << "Expected rollback without a down function to fail";
    } catch (const mb::MbException &e) {
        EXPECT_EQ(e.code(), 400);
        EXPECT_NE(std::string(e.what()).find("down"), std::string::npos) << e.what();
    }

    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, SqlDataStepRunsInsideMigration) {
    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "  app.db().query(\"INSERT INTO " + entity +
              " (id, title, created, updated) VALUES ('row1', '', '2026-01-01T00:00:00Z', '2026-01-01T00:00:00Z')\");\n"
              "  app.db().query(\"UPDATE " + entity + " SET title = 'untitled' WHERE title = ''\");\n"
              "}, function (app) {\n"
              "  app.schemas.drop(" + jsString(entity) + ");\n"
              "});\n");

    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    ASSERT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));

    std::string title;
    const auto sql = mantis().db().session();
    *sql << "SELECT title FROM " + entity + " WHERE id = 'row1'", soci::into(title);
    EXPECT_EQ(title, "untitled");
}

TEST_F(IntegrationMigrationsTest, FailedSqlRollsBackSchemaCreate) {
    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "  app.db().query(\"THIS IS NOT SQL\");\n"
              "});\n");

    try {
        mb::applyMigrationsUp(mantis());
        FAIL() << "Expected invalid SQL to fail the migration";
    } catch (const mb::MbException &) {
    }

    EXPECT_FALSE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, AutoApplyOnStartAppliesPendingFiles) {
    const auto bin = findMantisBin();
    ASSERT_FALSE(bin.empty()) << "mantisbase binary not found";

    const auto base = TestFixture::makeTestBaseDir("mig_auto_" + suffix);
    const auto mig = base / "migrations";
    fs::create_directories(mig);
    writeText(mig / ("001_create_" + suffix + ".js"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "}, function (app) {\n"
              "  app.schemas.drop(" + jsString(entity) + ");\n"
              "});\n");

    const auto cmd = quoteArg(bin.string())
                     + " --data-dir " + quoteArg((base / "data").string())
                     + " --public-dir " + quoteArg((base / "www").string())
                     + " --migrations-dir " + quoteArg(mig.string())
                     + " --scripts-dir " + quoteArg((fs::path(TEST_SOURCE_DIR) / "scripting").string())
                     + " schema --ls";
    int exit_code = -1;
    const auto output = runCommand(cmd + " 2>&1", exit_code);
    EXPECT_EQ(exit_code, 0) << output;
    EXPECT_NE(output.find(entity), std::string::npos) << output;
    EXPECT_NE(output.find("001_create_" + suffix + ".js"), std::string::npos) << output;

    TestFixture::removeTestDir(base);
}

TEST_F(IntegrationMigrationsTest, DiffWritesCreateAndApplyRestoresEntity) {
    const auto previous = writeCurrentSchemaDump(mantis(), migrationsDir / "previous.json");
    nlohmann::json schema = {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })},
        {"rules", baseRules()}
    };
    auto created = mb::MbEntitySchema::fromSchema(mantis(), schema);
    ASSERT_FALSE(created.validate().has_value());
    mb::MbEntitySchema::createTable(created);

    mb::MigrationDiffOptions options;
    options.name = "diff_" + suffix;
    options.from_path = previous;
    const auto first = mb::generateMigrationDiff(mantis(), options);
    ASSERT_TRUE(first.changed);
    ASSERT_TRUE(fs::exists(first.path));

    std::ifstream in(first.path);
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_NE(body.find("app.schemas.create"), std::string::npos);
    EXPECT_NE(body.find(entity), std::string::npos);

    mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    {
        const auto sql = mantis().db().session();
        *sql << "DELETE FROM mb_migrations WHERE id = :id", soci::use(first.id);
    }
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, DiffWritesUpdateForNewColumn) {
    const auto previous = writeCurrentSchemaDump(mantis(), migrationsDir / "previous.json");
    nlohmann::json schema = {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })},
        {"rules", baseRules()}
    };
    auto created = mb::MbEntitySchema::fromSchema(mantis(), schema);
    ASSERT_FALSE(created.validate().has_value());
    mb::MbEntitySchema::createTable(created);

    mb::MigrationDiffOptions first_opts;
    first_opts.name = "base_" + suffix;
    first_opts.from_path = previous;
    const auto baseline = mb::generateMigrationDiff(mantis(), first_opts);
    ASSERT_TRUE(baseline.changed);

    mb::MbEntitySchema::updateTable(mantis(), mb::MbEntitySchema::genEntityId(entity), {
        {"fields", nlohmann::json::array({
            {{"name", "body"}, {"type", "string"}}
        })}
    });

    mb::MigrationDiffOptions second_opts;
    second_opts.name = "body_" + suffix;
    const auto diff = mb::generateMigrationDiff(mantis(), second_opts);
    ASSERT_TRUE(diff.changed);

    std::ifstream in(diff.path);
    std::string body((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_NE(body.find("app.schemas.update"), std::string::npos);
    EXPECT_NE(body.find("body"), std::string::npos);

    auto current = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    mb::MbEntitySchema::updateTable(mantis(), mb::MbEntitySchema::genEntityId(entity), {
        {"fields", nlohmann::json::array({
            {{"id", schemaFieldId(current["schema"], "body")}, {"name", "body"}, {"op", "delete"}}
        })}
    });
    auto before = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    ASSERT_FALSE(schemaHasField(before["schema"], "body"));

    {
        const auto sql = mantis().db().session();
        *sql << "DELETE FROM mb_migrations WHERE id = :id", soci::use(diff.id);
    }
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    auto after = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    EXPECT_TRUE(schemaHasField(after["schema"], "body"));
}

TEST_F(IntegrationMigrationsTest, DiffRefusesDroppedFieldWithoutFlag) {
    const auto previous = writeCurrentSchemaDump(mantis(), migrationsDir / "previous.json");
    nlohmann::json schema = {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}},
            {{"name", "body"}, {"type", "string"}}
        })},
        {"rules", baseRules()}
    };
    auto created = mb::MbEntitySchema::fromSchema(mantis(), schema);
    ASSERT_FALSE(created.validate().has_value());
    mb::MbEntitySchema::createTable(created);

    mb::MigrationDiffOptions baseline_opts;
    baseline_opts.name = "keep_" + suffix;
    baseline_opts.from_path = previous;
    ASSERT_TRUE(mb::generateMigrationDiff(mantis(), baseline_opts).changed);

    auto current = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    mb::MbEntitySchema::updateTable(mantis(), mb::MbEntitySchema::genEntityId(entity), {
        {"fields", nlohmann::json::array({
            {{"id", schemaFieldId(current["schema"], "body")}, {"name", "body"}, {"op", "delete"}}
        })}
    });

    mb::MigrationDiffOptions drop_opts;
    drop_opts.name = "drop_" + suffix;
    try {
        mb::generateMigrationDiff(mantis(), drop_opts);
        FAIL() << "Expected destructive diff to fail";
    } catch (const mb::MbException &e) {
        EXPECT_EQ(e.code(), 400);
        EXPECT_NE(std::string(e.what()).find("destructive"), std::string::npos);
    }

    drop_opts.allow_destructive = true;
    const auto allowed = mb::generateMigrationDiff(mantis(), drop_opts);
    EXPECT_TRUE(allowed.changed);
    EXPECT_TRUE(allowed.destructive);
}

namespace {
    std::vector<fs::path> jsFiles(const fs::path &dir) {
        std::vector<fs::path> files;
        if (!fs::exists(dir))
            return files;
        for (const auto &entry: fs::directory_iterator(dir)) {
            if (entry.is_regular_file() && entry.path().extension() == ".js")
                files.push_back(entry.path());
        }
        std::sort(files.begin(), files.end());
        return files;
    }

    std::string readFile(const fs::path &path) {
        std::ifstream in(path);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
}

TEST_F(IntegrationMigrationsTest, AutomigrateWritesDiffOnSchemaChange) {
    writeCurrentSchemaDump(mantis(), migrationsDir / ".mb_schema_snapshot.json");
    mantis().settings().configs()["automigrate"] = true;

    nlohmann::json schema = {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })},
        {"rules", baseRules()}
    };
    auto created = mb::MbEntitySchema::fromSchema(mantis(), schema);
    ASSERT_FALSE(created.validate().has_value());
    mb::MbEntitySchema::createTable(created);

    auto files = jsFiles(migrationsDir);
    ASSERT_EQ(files.size(), 1u);
    const auto created_body = readFile(files.front());
    EXPECT_NE(created_body.find("app.schemas.create"), std::string::npos);
    EXPECT_NE(created_body.find(entity), std::string::npos);

    mb::MbEntitySchema::updateTable(mantis(), mb::MbEntitySchema::genEntityId(entity), {
        {"fields", nlohmann::json::array({
            {{"name", "body"}, {"type", "string"}}
        })}
    });

    files = jsFiles(migrationsDir);
    ASSERT_EQ(files.size(), 2u);
    const auto updated_body = readFile(files.back());
    EXPECT_NE(updated_body.find("app.schemas.update"), std::string::npos);
    EXPECT_NE(updated_body.find("body"), std::string::npos);

    mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    files = jsFiles(migrationsDir);
    ASSERT_EQ(files.size(), 3u);
    const auto dropped_body = readFile(files.back());
    EXPECT_NE(dropped_body.find("app.schemas.drop"), std::string::npos);
    EXPECT_NE(dropped_body.find(entity), std::string::npos);
}

TEST_F(IntegrationMigrationsTest, AutomigrateOffLeavesSchemaUntracked) {
    writeCurrentSchemaDump(mantis(), migrationsDir / ".mb_schema_snapshot.json");
    mantis().settings().configs()["automigrate"] = false;

    nlohmann::json schema = {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true}}
        })},
        {"rules", baseRules()}
    };
    auto created = mb::MbEntitySchema::fromSchema(mantis(), schema);
    ASSERT_FALSE(created.validate().has_value());
    mb::MbEntitySchema::createTable(created);

    EXPECT_TRUE(jsFiles(migrationsDir).empty());
}

TEST_F(IntegrationMigrationsTest, AutomigrateDoesNotRewriteAppliedMigrations) {
    writeCurrentSchemaDump(mantis(), migrationsDir / ".mb_schema_snapshot.json");
    mantis().settings().configs()["automigrate"] = true;

    writeText(migrationFile("001_create"),
              "migrate(function (app) {\n"
              "  app.schemas.create(" + createSchemaJs() + ");\n"
              "}, function (app) {\n"
              "  app.schemas.drop(" + jsString(entity) + ");\n"
              "});\n");

    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    ASSERT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
    EXPECT_EQ(jsFiles(migrationsDir).size(), 1u);
}

/// Runs `mantisbase migrate apply` as a separate process. On PostgreSQL that
/// process shares the database with this one; on SQLite it gets its own file.
class IntegrationMigrateCliTest : public IntegrationMigrationsTest {
protected:
    void SetUp() override {
        IntegrationMigrationsTest::SetUp();
        bin = findMantisBin();
        ASSERT_FALSE(bin.empty()) << "mantisbase binary not found";
        base = TestFixture::makeTestBaseDir("mig_cli_" + suffix);
        second = "mig2_" + suffix;
        third = "mig3_" + suffix;
    }

    void TearDown() override {
        for (const auto &name: {second, third}) {
            try {
                if (mantis().dbType() == "postgresql") {
                    mantis().router().reloadSchemaCache();
                    if (mb::MbEntitySchema::tableExists(mantis(), name))
                        mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId(name));
                }
            } catch (const std::exception &) {
            }
        }
        TestFixture::removeTestDir(base);
        IntegrationMigrationsTest::TearDown();
    }

    std::string command(const std::string &args, const fs::path &dir, const fs::path &data) {
        std::string cmd = quoteArg(bin.string())
                          + " --data-dir " + quoteArg(data.string())
                          + " --public-dir " + quoteArg((base / "www").string())
                          + " --migrations-dir " + quoteArg(dir.string())
                          + " --scripts-dir " + quoteArg((fs::path(TEST_SOURCE_DIR) / "scripting").string());
        if (mantis().dbType() == "postgresql")
            cmd += " --db postgresql --db-url " + quoteArg(TestConfig::getPostgresUrl());
        return cmd + " " + args + " 2>&1";
    }

    int cli(const std::string &args, const fs::path &dir) {
        int code = -1;
        output = runCommand(command(args, dir, base / "data"), code);
        return code;
    }

    int cli(const std::string &args) { return cli(args, migrationsDir); }

    /// Schema names in the database, read without applying pending files.
    std::string schemas() {
        const auto empty = base / "no_migrations";
        fs::create_directories(empty);
        EXPECT_EQ(cli("schema --ls", empty), 0) << output;
        return output;
    }

    bool has(const std::string &listing, const std::string &name) const {
        return listing.find(name) != std::string::npos;
    }

    static std::string createJs(const std::string &name) {
        const nlohmann::json schema = {
            {"name", name},
            {"type", "base"},
            {"fields", nlohmann::json::array({{{"name", "title"}, {"type", "string"}}})},
            {"rules", baseRules()}
        };
        return "  app.schemas.create(" + schema.dump() + ");\n";
    }

    static std::string insertJs(const std::string &table, const std::string &id) {
        return "  app.db().query(\"INSERT INTO " + table + " (id, title, created, updated) VALUES ('" + id +
               "', 'seed', '2026-01-01T00:00:00Z', '2026-01-01T00:00:00Z')\");\n";
    }

    static std::string migration(const std::string &up, const std::string &down) {
        return "migrate(function (app) {\n" + up + "}, function (app) {\n" + down + "});\n";
    }

    static std::string dropJs(const std::string &name) {
        return "  app.schemas.drop(" + jsString(name) + ");\n";
    }

    fs::path bin, base;
    std::string output, second, third;
};

TEST_F(IntegrationMigrateCliTest, AppliesInOrderSkipsAppliedAndRollsBack) {
    // Written out of order: 002 only succeeds once 001 has run.
    writeText(migrationFile("002_extend"), migration(insertJs(entity, "row1") + createJs(second), dropJs(second)));
    writeText(migrationFile("001_create"), migration(createJs(entity), dropJs(entity)));

    ASSERT_EQ(cli("migrate apply --up"), 0) << output;
    auto listing = schemas();
    EXPECT_TRUE(has(listing, entity)) << listing;
    EXPECT_TRUE(has(listing, second)) << listing;

    // A second run must skip both files; re-running either would fail.
    ASSERT_EQ(cli("migrate apply --up"), 0) << output;
    EXPECT_TRUE(has(output, "Skipping already applied migration")) << output;

    ASSERT_EQ(cli("migrate apply --down"), 0) << output;
    listing = schemas();
    EXPECT_TRUE(has(listing, entity)) << listing;
    EXPECT_FALSE(has(listing, second)) << listing;

    ASSERT_EQ(cli("migrate apply --down --id 001_create_" + suffix), 0) << output;
    listing = schemas();
    EXPECT_FALSE(has(listing, entity)) << listing;

    EXPECT_NE(cli("migrate apply --down"), 0) << output;
    EXPECT_TRUE(has(output, "No applied migrations")) << output;
}

TEST_F(IntegrationMigrateCliTest, FailedStepStopsAndCanBeRetried) {
    writeText(migrationFile("001_create"), migration(createJs(entity), dropJs(entity)));
    writeText(migrationFile("002_broken"),
              migration(createJs(second) + "  app.db().query(\"THIS IS NOT SQL\");\n", dropJs(second)));
    writeText(migrationFile("003_later"), migration(createJs(third), dropJs(third)));

    EXPECT_NE(cli("migrate apply --up"), 0) << output;
    auto listing = schemas();
    EXPECT_TRUE(has(listing, entity)) << listing;   // earlier step stays applied
    EXPECT_FALSE(has(listing, second)) << listing;  // failed step is rolled back
    EXPECT_FALSE(has(listing, third)) << listing;   // later step never ran

    writeText(migrationFile("002_broken"), migration(createJs(second), dropJs(second)));
    ASSERT_EQ(cli("migrate apply --up"), 0) << output;
    listing = schemas();
    EXPECT_TRUE(has(listing, second)) << listing;
    EXPECT_TRUE(has(listing, third)) << listing;
}

TEST_F(IntegrationMigrateCliTest, SecondProcessSharesTheLiveDatabase) {
    const fs::path live = mantis().dataDir();
    const auto schema_file = base / "schema.json";
    writeText(schema_file, nlohmann::json{{"name", entity}, {"type", "base"},
                                          {"fields", nlohmann::json::array({{{"name", "title"}, {"type", "string"}}})}}
                               .dump());

    // Hold the write lock so the other process has to wait for it.
    const auto sql = mantis().db().session();
    if (mantis().dbType() == "postgresql") {
        *sql << "BEGIN";
        *sql << "LOCK TABLE mb_tables IN EXCLUSIVE MODE";
    } else {
        *sql << "BEGIN IMMEDIATE";
    }

    const auto cmd = command("schema --add " + quoteArg(schema_file.string()), migrationsDir, live);
    auto other = std::async(std::launch::async, [cmd] {
        int code = -1;
        auto out = runCommand(cmd, code);
        return std::make_pair(code, out);
    });
    EXPECT_EQ(other.wait_for(std::chrono::milliseconds(1500)), std::future_status::timeout);
    *sql << "COMMIT";

    ASSERT_EQ(other.wait_for(std::chrono::seconds(40)), std::future_status::ready);
    const auto [code, out] = other.get();
    ASSERT_EQ(code, 0) << out;

    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
    mantis().router().reloadSchemaCache();
    ASSERT_TRUE(mantis().hasEntity(entity));
    EXPECT_NO_THROW((void) mantis().entity(entity).create({{"title", "from the first process"}}));
}
