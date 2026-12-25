#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <string>

#include <soci/soci.h>

#include "mantisbase/core/database.h"
#include "mantisbase/core/kv_store.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"
#include "mantisbase/utils/name_id.h"
#include "../common/test_fixture.h"

TEST(NameIds, EntityAndFieldIdsAreDeterministicAndReversible) {
    const auto entity_id = mb::MbEntitySchema::genEntityId("posts");
    const auto field_id = mb::MbEntitySchemaField::genFieldId("title");

    EXPECT_EQ(entity_id, mb::MbEntitySchema::genEntityId("posts"));
    EXPECT_EQ(field_id, mb::MbEntitySchemaField::genFieldId("title"));
    EXPECT_TRUE(entity_id.starts_with("mbt_"));
    EXPECT_TRUE(field_id.starts_with("mbf_"));
    EXPECT_GE(entity_id.size() - 4, mb::kNameSqidMinLength);
    EXPECT_GE(field_id.size() - 4, mb::kNameSqidMinLength);

    const auto decoded_entity = mb::decodeNameSqid(entity_id.substr(4));
    const auto decoded_field = mb::decodeNameSqid(field_id.substr(4));
    ASSERT_TRUE(decoded_entity.has_value());
    ASSERT_TRUE(decoded_field.has_value());
    EXPECT_EQ(*decoded_entity, "posts");
    EXPECT_EQ(*decoded_field, "title");
}

TEST(NameIds, ShortNamesArePaddedToMinimumLength) {
    const auto encoded = mb::encodeNameSqid("a");
    EXPECT_GE(encoded.size(), mb::kNameSqidMinLength);
    const auto decoded = mb::decodeNameSqid(encoded);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(*decoded, "a");
}

TEST(NameIds, CheckedInVectorsStayStable) {
    EXPECT_EQ(mb::MbEntitySchema::genEntityId("posts"), "mbt_LKhpnGH1wbrJ77S");
    EXPECT_EQ(mb::MbEntitySchemaField::genFieldId("title"), "mbf_z2lc3zw2DmiAkXA");
    EXPECT_EQ(mb::encodeNameSqid("configs"), "RguerDN9ZTcrPcs842CqS");
}

class NameIdRewriteTest : public MbAppFixture {
protected:
    void TearDown() override {
        if (!entity_name_.empty()) {
            const auto sql = mantis().db().session();
            *sql << "DROP TABLE IF EXISTS " + entity_name_;
            const auto new_id = mb::MbEntitySchema::genEntityId(entity_name_);
            *sql << "DELETE FROM mb_tables WHERE id = :id OR id = :legacy",
                    soci::use(new_id, "id"),
                    soci::use(legacy_id_, "legacy");
        }
        MbAppFixture::TearDown();
    }

    std::string entity_name_;
    std::string legacy_id_;
};

TEST_F(NameIdRewriteTest, StartupRewritesLegacySchemaAndFieldIds) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "Legacy id rewrite is asserted on SQLite";
    }

    entity_name_ = "legacy_sqid_posts";
    legacy_id_ = "mbt_legacy_hash_posts";
    const nlohmann::json legacy_schema = {
        {"id", legacy_id_},
        {"name", entity_name_},
        {"type", "base"},
        {"fields", nlohmann::json::array({
            {{"id", "mbf_legacy_hash_title"}, {"name", "title"}, {"type", "string"}}
        })}
    };

    {
        const auto sql = mantis().db().session();
        *sql << "INSERT INTO mb_tables (id, schema, created, updated) "
                "VALUES (:id, :schema, datetime('now'), datetime('now'))",
                soci::use(legacy_id_), soci::use(legacy_schema);
    }

    ASSERT_TRUE(mantis().db().createSysTables());

    const auto new_id = mb::MbEntitySchema::genEntityId(entity_name_);
    const auto record = mb::MbEntitySchema::getTable(mantis(), new_id);
    EXPECT_EQ(record.at("id").get<std::string>(), new_id);
    EXPECT_EQ(record.at("schema").at("id").get<std::string>(), new_id);
    ASSERT_TRUE(record.at("schema").contains("fields"));
    ASSERT_FALSE(record.at("schema").at("fields").empty());
    EXPECT_EQ(record.at("schema").at("fields")[0].at("id").get<std::string>(),
              mb::MbEntitySchemaField::genFieldId("title"));

    int legacy_count = 0;
    {
        const auto sql = mantis().db().session();
        *sql << "SELECT COUNT(*) FROM mb_tables WHERE id = :id",
                soci::use(legacy_id_), soci::into(legacy_count);
    }
    EXPECT_EQ(legacy_count, 0);
}

TEST_F(NameIdRewriteTest, SettingsMigrateRewritesLegacyConfigRow) {
    if (mantis().dbType() != "sqlite3") {
        GTEST_SKIP() << "Legacy settings rewrite is asserted on SQLite";
    }

    const auto original = mantis().settings().configs();
    const auto new_id = std::string("mbs_") + mb::encodeNameSqid("configs");
    const std::string legacy_id = "legacy_configs_hash";
    nlohmann::json legacy = original;
    legacy["orgName"] = "Legacy Org";

    {
        const auto sql = mantis().db().session();
        *sql << "DELETE FROM mb_store";
        *sql << "INSERT INTO mb_store (id, value, created, updated) "
                "VALUES (:id, :value, datetime('now'), datetime('now'))",
                soci::use(legacy_id), soci::use(legacy);
    }

    mantis().settings().migrate();
    EXPECT_EQ(mantis().settings().configs().value("orgName", ""), "Legacy Org");

    std::string stored_id;
    {
        const auto sql = mantis().db().session();
        *sql << "SELECT id FROM mb_store LIMIT 1", soci::into(stored_id);
        *sql << "UPDATE mb_store SET value = :value WHERE id = :id",
                soci::use(original), soci::use(new_id);
    }
    EXPECT_EQ(stored_id, new_id);

    mantis().settings().migrate();
    EXPECT_EQ(mantis().settings().configs().value("orgName", ""), original.value("orgName", ""));
}
