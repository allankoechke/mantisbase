#include <gtest/gtest.h>

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sys/wait.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <soci/soci.h>
#include <string>
#include <vector>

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
        const std::array<fs::path, 4> candidates{
            fs::path("bin/mantisbase"),
            fs::path("../bin/mantisbase"),
            fs::path("build/bin/mantisbase"),
            fs::path(TEST_SOURCE_DIR).parent_path() / "build" / "bin" / "mantisbase"
        };
        for (const auto &path: candidates) {
            if (fs::exists(path))
                return fs::absolute(path);
        }
        return {};
    }

    std::string runCommand(const std::string &cmd, int &exit_code) {
        std::array<char, 256> buf{};
        std::string out;
        FILE *pipe = popen(cmd.c_str(), "r");
        if (!pipe) {
            exit_code = -1;
            return {};
        }
        while (fgets(buf.data(), static_cast<int>(buf.size()), pipe))
            out += buf.data();
        const int status = pclose(pipe);
        exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : status;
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

    const auto cmd = bin.string()
                     + " --data-dir " + (base / "data").string()
                     + " --public-dir " + (base / "www").string()
                     + " --migrations-dir " + mig.string()
                     + " --scripts-dir " + (fs::path(TEST_SOURCE_DIR) / "scripting").string()
                     + " schema --ls";
    int exit_code = -1;
    const auto output = runCommand(cmd + " 2>&1", exit_code);
    EXPECT_EQ(exit_code, 0) << output;
    EXPECT_NE(output.find(entity), std::string::npos) << output;
    EXPECT_NE(output.find("001_create_" + suffix + ".js"), std::string::npos) << output;

    TestFixture::removeTestDir(base);
}
