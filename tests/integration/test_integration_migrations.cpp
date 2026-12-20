#include <gtest/gtest.h>

#include <cctype>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <soci/soci.h>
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

    void writeJson(const fs::path &path, const nlohmann::json &body) {
        std::ofstream out(path);
        ASSERT_TRUE(out.is_open());
        out << body.dump(2);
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

    nlohmann::json fieldByName(const nlohmann::json &schema, const std::string &name) {
        for (const auto &field: schema.at("fields")) {
            if (field.value("name", "") == name)
                return field;
        }
        return nlohmann::json::object();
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
            *sql << "DELETE FROM mb_migrations WHERE entity_name = :name", soci::use(entity);
        } catch (const std::exception &) {
        }

        mantis().setMigrationsDir(previousMigrationsDir);
        std::error_code ec;
        fs::remove_all(migrationsDir, ec);
        MbAppFixture::TearDown();
    }

    nlohmann::json createSchema(const std::vector<nlohmann::json> &fields) const {
        return {
            {"name", entity},
            {"type", "base"},
            {"fields", fields},
            {"rules", baseRules()}
        };
    }

    [[nodiscard]] fs::path migrationFile(const std::string &stem) const {
        return migrationsDir / (stem + "_" + suffix + ".json");
    }

    std::string suffix;
    std::string entity;
    std::string previousMigrationsDir;
    fs::path migrationsDir;
};

TEST_F(IntegrationMigrationsTest, ApplyThenDownRestoresPreviousShape) {
    writeJson(migrationFile("001_create"), createSchema({
        {{"name", "title"}, {"type", "string"}, {"required", true}}
    }));

    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));
    ASSERT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));

    auto created = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    EXPECT_TRUE(schemaHasField(created["schema"], "title"));

    ASSERT_NO_THROW(mb::applyMigrationsDown(mantis()));
    EXPECT_FALSE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, DownOnUnappliedIdDoesNotDrop) {
    writeJson(migrationFile("001_create"), createSchema({
        {{"name", "title"}, {"type", "string"}, {"required", true}}
    }));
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
    writeJson(migrationFile("001_create"), createSchema({
        {{"name", "title"}, {"type", "string"}, {"required", true}}
    }));
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));

    writeJson(migrationFile("002_add_body"), createSchema({
        {{"name", "title"}, {"type", "string"}, {"required", true}},
        {{"name", "body"}, {"type", "string"}}
    }));
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));

    auto updated = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    ASSERT_TRUE(schemaHasField(updated["schema"], "body"));

    ASSERT_NO_THROW(mb::applyMigrationsDown(mantis(), "002_add_body_" + suffix));
    auto rolled = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    EXPECT_TRUE(schemaHasField(rolled["schema"], "title"));
    EXPECT_FALSE(schemaHasField(rolled["schema"], "body"));
    EXPECT_TRUE(mb::MbEntitySchema::tableExists(mantis(), entity));
}

TEST_F(IntegrationMigrationsTest, IrreversibleStepRequiresDownSection) {
    writeJson(migrationFile("001_create"), createSchema({
        {{"name", "title"}, {"type", "string"}, {"required", true}},
        {{"name", "extra"}, {"type", "string"}}
    }));
    ASSERT_NO_THROW(mb::applyMigrationsUp(mantis()));

    auto current = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    const auto extra = fieldByName(current["schema"], "extra");
    ASSERT_FALSE(extra.empty());

    writeJson(migrationFile("002_drop_extra"), {
        {"name", entity},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"id", extra.at("id")}, {"name", "extra"}, {"op", "delete"}}
        })}
    });

    try {
        mb::applyMigrationsUp(mantis());
        FAIL() << "Expected irreversible migration without `down` to fail";
    } catch (const mb::MbException &e) {
        EXPECT_EQ(e.code(), 400);
        EXPECT_NE(std::string(e.what()).find("down"), std::string::npos) << e.what();
    }

    auto after = mb::MbEntitySchema::getTable(mantis(), mb::MbEntitySchema::genEntityId(entity));
    EXPECT_TRUE(schemaHasField(after["schema"], "extra"));
}
