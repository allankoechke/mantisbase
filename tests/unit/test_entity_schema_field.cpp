#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "mantisbase/core/models/entity.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"

TEST(MbEntitySchemaField, BasicConstructor) {
    mb::MbEntitySchemaField field("name", "string");
    
    EXPECT_EQ(field.name(), "name");
    EXPECT_EQ(field.type(), "string");
    EXPECT_FALSE(field.required());
    EXPECT_FALSE(field.isPrimaryKey());
    EXPECT_FALSE(field.isSystem());
    EXPECT_FALSE(field.isUnique());
}

TEST(MbEntitySchemaField, SetRequired) {
    mb::MbEntitySchemaField field("email", "string");
    
    EXPECT_FALSE(field.required());
    field.setRequired(true);
    EXPECT_TRUE(field.required());
    
    field.setRequired(false);
    EXPECT_FALSE(field.required());
}

TEST(MbEntitySchemaField, SetPrimaryKey) {
    mb::MbEntitySchemaField field("id", "string");
    
    EXPECT_FALSE(field.isPrimaryKey());
    field.setIsPrimaryKey(true);
    EXPECT_TRUE(field.isPrimaryKey());
}

TEST(MbEntitySchemaField, SetSystem) {
    mb::MbEntitySchemaField field("created", "date");
    
    EXPECT_FALSE(field.isSystem());
    field.setIsSystem(true);
    EXPECT_TRUE(field.isSystem());
}

TEST(MbEntitySchemaField, SetUnique) {
    mb::MbEntitySchemaField field("email", "string");
    
    EXPECT_FALSE(field.isUnique());
    field.setIsUnique(true);
    EXPECT_TRUE(field.isUnique());
}

TEST(MbEntitySchemaField, Constraints) {
    mb::MbEntitySchemaField field("password", "string");
    
    auto constraints = field.constraints();
    EXPECT_TRUE(constraints.is_object());
    
    // Add constraint
    nlohmann::json newConstraints = {
        {"validator", "@password"},
        {"min_value", 8}
    };
    field.setConstraints(newConstraints);
    
    auto updated = field.constraints();
    EXPECT_EQ(updated["validator"], "@password");
    EXPECT_EQ(updated["min_value"], 8);
}

TEST(MbEntitySchemaField, ToJSON) {
    mb::MbEntitySchemaField field("name", "string");
    field.setRequired(true);
    field.setIsUnique(true);
    
    auto json = field.toJSON();
    
    EXPECT_EQ(json["name"], "name");
    EXPECT_EQ(json["type"], "string");
    EXPECT_TRUE(json["required"].get<bool>());
    EXPECT_TRUE(json["unique"].get<bool>());
}

TEST(MbEntitySchemaField, UpdateWith) {
    mb::MbEntitySchemaField field("name", "string");
    
    nlohmann::json updates = {
        {"required", true},
        {"unique", true},
        {"type", "json"}
    };
    
    field.updateWith(updates);
    
    EXPECT_TRUE(field.required());
    EXPECT_TRUE(field.isUnique());
    EXPECT_EQ(field.type(), "json");
}

TEST(MbEntitySchemaField, DefaultBaseFields) {
    auto fields = mb::MbEntitySchema::defaultBaseFieldsSchema();
    
    EXPECT_FALSE(fields.empty());
    
    // Check for id field
    bool hasId = false;
    for (const auto& field : fields) {
        if (field.name() == "id") {
            hasId = true;
            EXPECT_TRUE(field.isPrimaryKey());
            EXPECT_TRUE(field.isSystem());
            break;
        }
    }
    EXPECT_TRUE(hasId);
}

TEST(MbEntitySchemaField, DefaultAuthFields) {
    auto fields = mb::MbEntitySchema::defaultAuthFieldsSchema();
    
    EXPECT_FALSE(fields.empty());
    
    // Check for email and password fields
    bool hasEmail = false;
    bool hasPassword = false;
    bool hasVerified = false;
    for (const auto& field : fields) {
        if (field.name() == "email") {
            hasEmail = true;
        }
        if (field.name() == "password") {
            hasPassword = true;
        }
        if (field.name() == "email_verified") {
            hasVerified = true;
            EXPECT_EQ(field.type(), "bool");
            EXPECT_TRUE(field.isSystem());
            EXPECT_TRUE(field.required());
        }
    }
    EXPECT_TRUE(hasEmail);
    EXPECT_TRUE(hasPassword);
    EXPECT_TRUE(hasVerified);
}

TEST(MbEntitySchemaField, HiddenAndWritableFlags) {
    mb::MbEntitySchemaField title("title", "string");
    EXPECT_FALSE(title.hidden());
    EXPECT_TRUE(title.writable());

    title.updateWith({
        {"hidden", true},
        {"writable", false}
    });
    EXPECT_TRUE(title.hidden());
    EXPECT_FALSE(title.writable());

    const auto json = title.toJSON();
    EXPECT_TRUE(json["hidden"].get<bool>());
    EXPECT_FALSE(json["writable"].get<bool>());

    mb::MbEntitySchemaField roundtrip(json);
    EXPECT_TRUE(roundtrip.hidden());
    EXPECT_FALSE(roundtrip.writable());

    EXPECT_THROW(title.updateWith({{"hidden", "yes"}}), mb::MbException);
    EXPECT_THROW(mb::MbEntitySchemaField("note", "string").updateWith({{"writable", 1}}), mb::MbException);
}

TEST(MbEntitySchemaField, PasswordStaysHidden) {
    mb::MbEntitySchemaField field("password", "string");
    EXPECT_TRUE(field.hidden());
    EXPECT_TRUE(field.writable());

    field.setHidden(false);
    EXPECT_TRUE(field.hidden());
    EXPECT_TRUE(field.toJSON()["hidden"].get<bool>());

    mb::MbEntitySchemaField pin("pin", "password");
    EXPECT_TRUE(pin.hidden());
    EXPECT_EQ(pin.constraints()["validator"], "@password");

    EXPECT_TRUE(mb::MbEntity::fieldIsHidden({{"name", "password"}, {"type", "string"}}));
    EXPECT_TRUE(mb::MbEntity::fieldIsHidden({{"name", "pin"}, {"type", "password"}}));
    EXPECT_TRUE(mb::MbEntity::fieldIsHidden({{"name", "api_token"}, {"hidden", true}}));
    EXPECT_FALSE(mb::MbEntity::fieldIsHidden({{"name", "title"}, {"type", "string"}}));
    EXPECT_FALSE(mb::MbEntity::fieldIsHidden({{"name", "smtp_key"}, {"type", "secret"}}));
    EXPECT_TRUE(mb::MbEntity::fieldIsOmittedFromRealtime({{"name", "smtp_key"}, {"type", "secret"}}));
    EXPECT_TRUE(mb::MbEntity::fieldIsWritable({{"name", "api_token"}, {"hidden", true}}));
    EXPECT_FALSE(mb::MbEntity::fieldIsWritable({{"name", "legacy"}, {"writable", false}}));
}

TEST(MbEntitySchemaField, ValidFieldTypes) {
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("string"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("date"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("bool"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("file"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("int"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("json"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("password"));
    EXPECT_TRUE(mb::MbEntitySchemaField::isValidFieldType("secret"));
    
    EXPECT_FALSE(mb::MbEntitySchemaField::isValidFieldType("invalid"));
    EXPECT_FALSE(mb::MbEntitySchemaField::isValidFieldType("number"));
    EXPECT_FALSE(mb::MbEntitySchemaField::isValidFieldType("xml"));
    EXPECT_FALSE(mb::MbEntitySchemaField::isValidFieldType("blob"));
    EXPECT_FALSE(mb::MbEntitySchemaField::isValidFieldType("files"));
    EXPECT_FALSE(mb::MbEntitySchemaField::isValidFieldType(""));
}

TEST(MbEntitySchemaField, FileMultipleFlag) {
    mb::MbEntitySchemaField single("attachment", "file");
    EXPECT_FALSE(single.multiple());
    EXPECT_FALSE(single.toJSON().value("multiple", true));

    single.setMultiple(true);
    EXPECT_TRUE(single.multiple());
    EXPECT_TRUE(single.toJSON()["multiple"].get<bool>());

    mb::MbEntitySchemaField gallery(nlohmann::json{
        {"name", "gallery"},
        {"type", "file"},
        {"multiple", true}
    });
    EXPECT_EQ(gallery.type(), "file");
    EXPECT_TRUE(gallery.multiple());

    mb::MbEntitySchemaField legacy(nlohmann::json{
        {"name", "photos"},
        {"type", "files"}
    });
    EXPECT_EQ(legacy.type(), "file");
    EXPECT_TRUE(legacy.multiple());
    EXPECT_EQ(legacy.toJSON()["type"], "file");
    EXPECT_TRUE(legacy.toJSON()["multiple"].get<bool>());

    EXPECT_THROW(mb::MbEntitySchemaField("title", "string").setMultiple(true), mb::MbException);
}

TEST(MbEntitySchemaField, FileFieldOptions) {
    mb::MbEntitySchemaField gallery(nlohmann::json{
        {"name", "gallery"},
        {"type", "file"},
        {"multiple", true},
        {"maxSelect", 5},
        {"mimeTypes", nlohmann::json::array({"image/png", ".jpg"})},
        {"maxSize", 1024},
        {"protected", true}
    });
    EXPECT_TRUE(gallery.multiple());
    EXPECT_EQ(gallery.maxSelect(), 5);
    EXPECT_EQ(gallery.maxSize(), 1024);
    EXPECT_TRUE(gallery.isProtected());
    EXPECT_EQ(gallery.mimeTypes().size(), 2u);

    const auto json = gallery.toJSON();
    EXPECT_EQ(json["maxSelect"], 5);
    EXPECT_TRUE(json["protected"].get<bool>());

    mb::MbEntitySchemaField roundtrip(json);
    EXPECT_EQ(roundtrip.maxSelect(), 5);
    EXPECT_EQ(roundtrip.maxSize(), 1024);
    EXPECT_TRUE(roundtrip.isProtected());
}

