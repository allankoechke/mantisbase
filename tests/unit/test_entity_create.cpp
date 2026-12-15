#include <gtest/gtest.h>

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
