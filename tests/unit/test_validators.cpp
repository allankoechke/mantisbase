#include <gtest/gtest.h>
#include "mantisbase/core/models/validators.h"
#include "mantisbase/core/models/entity.h"
#include "mantisbase/core/exceptions.h"
#include "../common/test_fixture.h"

class ValidatorsTest : public MbAppFixture {
protected:
    static mb::json makeField(const std::string &name, const std::string &type,
                              const mb::json &extra = mb::json::object()) {
        mb::json field = {
            {"name", name},
            {"type", type},
            {"constraints", {
                {"default_value", nullptr},
                {"min_value", nullptr},
                {"max_value", nullptr},
                {"validator", nullptr}
            }}
        };
        for (auto &[key, val] : extra.items()) {
            field[key] = val;
        }
        return field;
    }
};

TEST_F(ValidatorsTest, FindPresetStripsAtPrefix) {
    auto preset = mb::MbValidators::findPreset("@email");
    ASSERT_TRUE(preset.has_value());
    EXPECT_TRUE(preset->contains("regex"));

    auto preset2 = mb::MbValidators::findPreset("email");
    ASSERT_TRUE(preset2.has_value());

    EXPECT_FALSE(mb::MbValidators::findPreset("unknown_preset").has_value());
    EXPECT_FALSE(mb::MbValidators::findPreset("").has_value());
}

TEST_F(ValidatorsTest, ValidatePresetAcceptsValidEmail) {
    EXPECT_NO_THROW(mb::MbValidators::validatePreset("email", "user@example.com"));
}

TEST_F(ValidatorsTest, ValidatePresetRejectsInvalidEmail) {
    EXPECT_THROW(mb::MbValidators::validatePreset("email", "not-an-email"), mb::MbException);
}

TEST_F(ValidatorsTest, ValidatePresetRejectsUnknownKey) {
    EXPECT_THROW(mb::MbValidators::validatePreset("unknown", "value"), mb::MbException);
}

TEST_F(ValidatorsTest, RequiredConstraintCheck) {
    auto field = makeField("name", "string", {{"required", true}});

    EXPECT_TRUE(mb::MbValidators::requiredConstraintCheck(field, mb::json::object()).has_value());
    EXPECT_FALSE(mb::MbValidators::requiredConstraintCheck(field, {{"name", "ok"}}).has_value());
    EXPECT_TRUE(mb::MbValidators::requiredConstraintCheck(field, {{"name", nullptr}}).has_value());
}

TEST_F(ValidatorsTest, MinimumConstraintCheck) {
    auto field = makeField("title", "string");
    field["constraints"]["min_value"] = 3;

    EXPECT_TRUE(mb::MbValidators::minimumConstraintCheck(field, {{"title", "ab"}}).has_value());
    EXPECT_FALSE(mb::MbValidators::minimumConstraintCheck(field, {{"title", "abc"}}).has_value());
}

TEST_F(ValidatorsTest, MaximumConstraintCheck) {
    auto field = makeField("count", "int");
    field["constraints"]["max_value"] = 10;

    EXPECT_TRUE(mb::MbValidators::maximumConstraintCheck(field, {{"count", 11}}).has_value());
    EXPECT_FALSE(mb::MbValidators::maximumConstraintCheck(field, {{"count", 5}}).has_value());
}

TEST_F(ValidatorsTest, ValidatorConstraintCheckPreset) {
    auto field = makeField("email", "string");
    field["constraints"]["validator"] = "@email";

    // Current implementation returns error string on regex mismatch
    EXPECT_TRUE(mb::MbValidators::validatorConstraintCheck(field, {{"email", "bad"}}).has_value());
    EXPECT_FALSE(mb::MbValidators::validatorConstraintCheck(field, {{"email", "good@example.com"}}).has_value());
}

TEST_F(ValidatorsTest, ForeignKeyConstraintCheckUnknownEntity) {
    auto field = makeField("ref_id", "string");
    field["foreign_key"] = {{"entity", "does_not_exist"}, {"field", "id"}};

    auto err = mb::MbValidators::foreignKeyConstraintCheck(mantis(), field, {{"ref_id", "abc"}});
    ASSERT_TRUE(err.has_value());
    EXPECT_NE(err->find("does_not_exist"), std::string::npos);
}

TEST_F(ValidatorsTest, ForeignKeyConstraintCheckKnownEntity) {
    auto field = makeField("admin_id", "string");
    field["foreign_key"] = {{"entity", "mb_admins"}, {"field", "id"}};

    auto err = mb::MbValidators::foreignKeyConstraintCheck(mantis(), field, {{"admin_id", "some-id"}});
    EXPECT_FALSE(err.has_value());
}

TEST_F(ValidatorsTest, ValidateTableSchema) {
    EXPECT_TRUE(mb::MbValidators::validateTableSchema(mb::json::object()).has_value());

    mb::json schema = {
        {"name", "items"},
        {"type", "base"},
        {"fields", mb::json::array({{{"name", "title"}, {"type", "string"}}})}
    };
    EXPECT_FALSE(mb::MbValidators::validateTableSchema(schema).has_value());

    mb::json bad_view = {{"name", "v"}, {"type", "view"}};
    EXPECT_TRUE(mb::MbValidators::validateTableSchema(bad_view).has_value());
}

TEST_F(ValidatorsTest, ViewTypeSQLCheckAcceptsSelectAndWith) {
    const std::string select_sql = "SELECT id, name FROM users";
    const std::string with_sql =
        "WITH active AS (SELECT id FROM users WHERE active = 1) SELECT id FROM active";
    EXPECT_FALSE(mb::MbValidators::viewTypeSQLCheck(select_sql).has_value());
    EXPECT_FALSE(mb::MbValidators::viewTypeSQLCheck(with_sql).has_value());
}

TEST_F(ValidatorsTest, ViewTypeSQLCheckRejectsUnsafeQueries) {
    const std::string multi = "SELECT 1; DROP TABLE mb_admins";
    const std::string block_comment = "SELECT 1 /*; DROP TABLE mb_admins */";
    const std::string line_comment = "SELECT 1 -- DROP TABLE mb_admins";
    const std::string insert_sql = "INSERT INTO users VALUES (1)";
    const std::string attach_sql = "ATTACH DATABASE 'x.db' AS other";
    const std::string with_insert = "WITH x AS (SELECT 1) INSERT INTO t SELECT * FROM x";

    EXPECT_TRUE(mb::MbValidators::viewTypeSQLCheck(multi).has_value());
    EXPECT_TRUE(mb::MbValidators::viewTypeSQLCheck(block_comment).has_value());
    EXPECT_TRUE(mb::MbValidators::viewTypeSQLCheck(line_comment).has_value());
    EXPECT_TRUE(mb::MbValidators::viewTypeSQLCheck(insert_sql).has_value());
    EXPECT_TRUE(mb::MbValidators::viewTypeSQLCheck(attach_sql).has_value());
    EXPECT_TRUE(mb::MbValidators::viewTypeSQLCheck(with_insert).has_value());
}

TEST_F(ValidatorsTest, ValidateRequestBodyRejectsNonWritableField) {
    mb::json schema = {
        {"name", "items"},
        {"type", "base"},
        {"fields", mb::json::array({
            {{"name", "title"}, {"type", "string"},
             {"constraints", {
                 {"default_value", nullptr},
                 {"min_value", nullptr},
                 {"max_value", nullptr},
                 {"validator", nullptr}
             }}},
            {{"name", "legacy_code"}, {"type", "string"}, {"writable", false},
             {"constraints", {
                 {"default_value", nullptr},
                 {"min_value", nullptr},
                 {"max_value", nullptr},
                 {"validator", nullptr}
             }}}
        })}
    };
    mb::MbEntity entity(mantis(), schema);

    auto created = mb::MbValidators::validateRequestBody(entity, {{"title", "ok"}, {"legacy_code", "nope"}});
    ASSERT_TRUE(created.has_value());
    EXPECT_NE(created->find("not writable"), std::string::npos);

    auto updated = mb::MbValidators::validateUpdateRequestBody(entity, {{"legacy_code", "nope"}});
    ASSERT_TRUE(updated.has_value());
    EXPECT_NE(updated->find("legacy_code"), std::string::npos);

    EXPECT_FALSE(mb::MbValidators::validateRequestBody(entity, {{"title", "ok"}}).has_value());
}

TEST_F(ValidatorsTest, ValidateRequestBodyRequiredField) {
    mb::json schema = {
        {"name", "items"},
        {"type", "base"},
        {"fields", mb::json::array({
            {{"name", "title"}, {"type", "string"}, {"required", true},
             {"constraints", {
                 {"default_value", nullptr},
                 {"min_value", nullptr},
                 {"max_value", nullptr},
                 {"validator", nullptr}
             }}}
        })}
    };
    mb::MbEntity entity(mantis(), schema);

    auto err = mb::MbValidators::validateRequestBody(entity, mb::json::object());
    ASSERT_TRUE(err.has_value());
    EXPECT_NE(err->find("title"), std::string::npos);
}
