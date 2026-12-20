#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include "mantisbase/core/database.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/models/entity.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"
#include "mantisbase/utils/utils.h"
#include "../common/test_fixture.h"

namespace {

class SqlQueryCapture {
public:
    SqlQueryCapture() {
        mb::detail::setSqlQueryCapture(&queries_);
    }

    ~SqlQueryCapture() {
        mb::detail::setSqlQueryCapture(nullptr);
    }

    SqlQueryCapture(const SqlQueryCapture &) = delete;
    SqlQueryCapture &operator=(const SqlQueryCapture &) = delete;

    [[nodiscard]] bool anyQueryContains(const std::string &needle) const {
        return std::any_of(queries_.begin(), queries_.end(), [&](const std::string &q) {
            return q.find(needle) != std::string::npos;
        });
    }

    [[nodiscard]] int countQueryContains(const std::string &needle) const {
        return static_cast<int>(std::count_if(queries_.begin(), queries_.end(), [&](const std::string &q) {
            return q.find(needle) != std::string::npos;
        }));
    }

private:
    std::vector<std::string> queries_;
};

std::string uniqueEntityName(const std::string &prefix) {
    auto id = mb::generateShortId(10);
    for (char &c: id) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!std::isalnum(static_cast<unsigned char>(c))) {
            c = 'a';
        }
    }
    return prefix + "_" + id;
}

mb::MbEntity createBaseEntity(mb::MantisBase &app, const std::string &name) {
    mb::MbEntitySchema schema{app, name, "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    mb::MbEntitySchema::createTable(schema);
    return app.entity(name);
}

} // namespace

class EntityCreateTest : public MbAppFixture {
};

TEST_F(EntityCreateTest, CreateDoesNotProbeRecordExistsOnSuccess) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "Query-capture assertion targets SQLite test runs";
    }

    const auto entity_name = uniqueEntityName("create_noprobe");
    auto entity = createBaseEntity(mantis(), entity_name);

    SqlQueryCapture capture;
    const auto created = entity.create({{"title", "hello"}});

    EXPECT_FALSE(created.value("id", "").empty());
    EXPECT_EQ(created.value("title", ""), "hello");

    // Success path must insert without a pre-flight SELECT on the new id.
    EXPECT_FALSE(capture.anyQueryContains("SELECT id FROM"));
    EXPECT_TRUE(capture.anyQueryContains("INSERT INTO"));
}

TEST_F(EntityCreateTest, CreateStopsAfterBoundedIdCollisionRetries) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "Collision trigger uses SQLite RAISE";
    }

    const auto entity_name = uniqueEntityName("create_exhaust");
    auto entity = createBaseEntity(mantis(), entity_name);

    {
        const auto sql = mantis().db().session();
        *sql << std::format(
            "CREATE TRIGGER __mb_always_id_collision_{0} "
            "BEFORE INSERT ON {0} "
            "BEGIN "
            "  SELECT RAISE(FAIL, 'UNIQUE constraint failed: {0}.id'); "
            "END",
            entity_name);
    }

    SqlQueryCapture capture;
    try {
        (void)entity.create({{"title", "never"}});
        FAIL() << "Expected MbException after bounded retries";
    } catch (const mb::MbException &e) {
        EXPECT_EQ(e.code(), 500);
        EXPECT_NE(std::string(e.what()).find("id collision"), std::string::npos);
    }

    // Exactly three INSERT attempts — never an unbounded loop.
    EXPECT_EQ(capture.countQueryContains("INSERT INTO"), 3);
}

TEST_F(EntityCreateTest, CreateDoesNotRetryNonIdUniqueViolations) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "Unique-violation shape asserted on SQLite";
    }

    const auto entity_name = uniqueEntityName("create_uniq");
    mb::MbEntitySchema schema{mantis(), entity_name, "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true).setIsUnique(true));
    mb::MbEntitySchema::createTable(schema);
    auto entity = mantis().entity(entity_name);

    ASSERT_NO_THROW((void)entity.create({{"title", "same"}}));

    SqlQueryCapture capture;
    EXPECT_THROW((void)entity.create({{"title", "same"}}), soci::soci_error);

    // Field uniqueness must fail immediately — no id-collision retry loop.
    EXPECT_EQ(capture.countQueryContains("INSERT INTO"), 1);
}

TEST_F(EntityCreateTest, FileFieldStoresOneOrManyFromSchemaFlag) {
    const auto entity_name = uniqueEntityName("file_fields");
    mb::MbEntitySchema schema{mantis(), entity_name, "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    schema.addField(mb::MbEntitySchemaField("attachment", "file"));
    schema.addField(mb::MbEntitySchemaField(nlohmann::json{
        {"name", "gallery"},
        {"type", "file"},
        {"multiple", true}
    }));
    mb::MbEntitySchema::createTable(schema);
    auto entity = mantis().entity(entity_name);

    const auto stored = schema.toJSON();
    bool saw_attachment = false;
    bool saw_gallery = false;
    for (const auto &field: stored["fields"]) {
        if (field.value("name", "") == "attachment") {
            saw_attachment = true;
            EXPECT_EQ(field.value("type", ""), "file");
            EXPECT_FALSE(field.value("multiple", true));
        }
        if (field.value("name", "") == "gallery") {
            saw_gallery = true;
            EXPECT_EQ(field.value("type", ""), "file");
            EXPECT_TRUE(field.value("multiple", false));
        }
    }
    EXPECT_TRUE(saw_attachment);
    EXPECT_TRUE(saw_gallery);

    const auto created = entity.create({
        {"title", "docs"},
        {"attachment", "cover.txt"},
        {"gallery", nlohmann::json::array({"a.txt", "b.txt"})}
    });
    EXPECT_EQ(created.value("attachment", ""), "cover.txt");
    ASSERT_TRUE(created["gallery"].is_array());
    EXPECT_EQ(created["gallery"].size(), 2u);

    const auto updated = entity.update(created.at("id").get<std::string>(), {
        {"gallery", nlohmann::json::array({"b.txt"})}
    });
    ASSERT_TRUE(updated["gallery"].is_array());
    EXPECT_EQ(updated["gallery"].size(), 1u);
    EXPECT_EQ(updated["gallery"][0], "b.txt");

    EXPECT_THROW((void)entity.create({
                     {"title", "bad"},
                     {"gallery", "not-an-array"}
                 }),
                 mb::MbException);

    mb::MbEntitySchema::dropTable(mantis(), schema.id());
}

TEST_F(EntityCreateTest, LegacyFilesTypeIsStoredAsMultipleFile) {
    const auto entity_name = uniqueEntityName("legacy_files");
    const nlohmann::json raw = {
        {"name", entity_name},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"name", "title"}, {"type", "string"}},
            {{"name", "photos"}, {"type", "files"}}
        })}
    };

    auto schema = mb::MbEntitySchema::fromSchema(mantis(), raw);
    ASSERT_TRUE(schema.hasField("photos"));
    EXPECT_EQ(schema.field("photos").type(), "file");
    EXPECT_TRUE(schema.field("photos").multiple());

    mb::MbEntitySchema::createTable(schema);
    auto entity = mantis().entity(entity_name);
    const auto photos = entity.field("photos");
    ASSERT_TRUE(photos.has_value());
    EXPECT_EQ(photos->value("type", ""), "file");
    EXPECT_TRUE(photos->value("multiple", false));

    const auto created = entity.create({
        {"title", "album"},
        {"photos", nlohmann::json::array({"one.png"})}
    });
    ASSERT_TRUE(created["photos"].is_array());
    EXPECT_EQ(created["photos"][0], "one.png");

    mb::MbEntitySchema::dropTable(mantis(), schema.id());
}

TEST_F(EntityCreateTest, StartupRewritesStoredFilesFieldType) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "Legacy schema rewrite is asserted on SQLite";
    }

    const auto entity_name = uniqueEntityName("mig_files");
    const auto schema_id = mb::MbEntitySchema::genEntityId(entity_name);
    {
        const auto sql = mantis().db().session();
        *sql << "CREATE TABLE " + entity_name + " (id TEXT PRIMARY KEY, created TEXT, updated TEXT, photos TEXT)";
        const nlohmann::json legacy_schema = {
            {"id", schema_id},
            {"name", entity_name},
            {"type", "base"},
            {"fields", nlohmann::json::array({
                {{"name", "id"}, {"type", "string"}},
                {{"name", "created"}, {"type", "date"}},
                {{"name", "updated"}, {"type", "date"}},
                {{"name", "photos"}, {"type", "files"}}
            })}
        };
        *sql << "INSERT INTO mb_tables (id, schema, created, updated) "
                "VALUES (:id, :schema, datetime('now'), datetime('now'))",
                soci::use(schema_id), soci::use(legacy_schema);
    }

    ASSERT_TRUE(mantis().db().createSysTables());

    nlohmann::json stored;
    {
        const auto sql = mantis().db().session();
        *sql << "SELECT schema FROM mb_tables WHERE id = :id", soci::use(schema_id), soci::into(stored);
        *sql << "DROP TABLE IF EXISTS " + entity_name;
        *sql << "DELETE FROM mb_tables WHERE id = :id", soci::use(schema_id);
    }

    bool found = false;
    for (const auto &field: stored["fields"]) {
        if (field.value("name", "") != "photos")
            continue;
        found = true;
        EXPECT_EQ(field.value("type", ""), "file");
        EXPECT_TRUE(field.value("multiple", false));
    }
    EXPECT_TRUE(found);
}
