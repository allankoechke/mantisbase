#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <soci/soci.h>

#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/models/entity.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/utils/field_crypto.h"
#include "mantisbase/utils/utils.h"
#include "../common/test_fixture.h"
#include "../common/test_helpers.h"

class SensitiveFieldsTest : public MbAppFixture {
protected:
    void TearDown() override {
        try {
            if (mantis().hasEntity("pin_users"))
                mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId("pin_users"));
        } catch (...) {
        }
        try {
            if (mantis().hasEntity("vault_items"))
                mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId("vault_items"));
        } catch (...) {
        }
        MbAppFixture::TearDown();
    }
};

TEST(FieldCrypto, DetectsBcryptAndKeepMask) {
    EXPECT_TRUE(mb::isSensitiveKeepMask("********"));
    EXPECT_FALSE(mb::isSensitiveKeepMask("secret"));
    const auto hashed = mb::hashPassword("typed-pass-1");
    EXPECT_TRUE(mb::looksLikePasswordHash(hashed));
    EXPECT_FALSE(mb::looksLikePasswordHash("plaintext"));
}

TEST_F(SensitiveFieldsTest, PasswordTypeHashesOnWriteAndOmitsFromRead) {
    mb::MbEntitySchema schema{mantis(), "pin_users", "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    schema.addField(mb::MbEntitySchemaField("pin", "password"));
    schema.setListRule(mb::MbAccessRule("public", ""));
    schema.setGetRule(mb::MbAccessRule("public", ""));
    schema.setAddRule(mb::MbAccessRule("public", ""));
    mb::MbEntitySchema::createTable(schema);

    auto entity = mantis().entity("pin_users");
    const auto created = entity.create({{"title", "lock"}, {"pin", "12345678"}});
    EXPECT_FALSE(created.contains("pin"));
    EXPECT_EQ(created["title"], "lock");

    const auto id = created["id"].get<std::string>();
    {
        const auto sql = mantis().db().session();
        std::string stored;
        *sql << "SELECT pin FROM pin_users WHERE id = :id", soci::use(id), soci::into(stored);
        EXPECT_TRUE(mb::looksLikePasswordHash(stored));
        EXPECT_NE(stored, "12345678");
    }

    const auto got = entity.read(id);
    ASSERT_TRUE(got.has_value());
    EXPECT_FALSE(got->contains("pin"));

    const auto kept = entity.read(id, {{"keep_passwords", true}});
    ASSERT_TRUE(kept.has_value());
    ASSERT_TRUE(kept->contains("pin"));
    EXPECT_TRUE(mb::looksLikePasswordHash(kept->at("pin").get<std::string>()));

    const auto before = kept->at("pin").get<std::string>();
    (void)entity.update(id, {{"pin", "********"}});
    const auto after = entity.read(id, {{"keep_passwords", true}});
    ASSERT_TRUE(after.has_value());
    EXPECT_EQ(after->at("pin").get<std::string>(), before);

    std::string logged;
    {
        const auto sql = mantis().db().session();
        *sql << "SELECT COALESCE(old_data, '') || COALESCE(new_data, '') || COALESCE(changed_cols, '') "
                "FROM mb_change_log WHERE entity = 'pin_users' AND row_id = :id "
                "ORDER BY id DESC LIMIT 1",
                soci::use(id), soci::into(logged);
    }
    EXPECT_EQ(logged.find("12345678"), std::string::npos);
    EXPECT_EQ(logged.find(before), std::string::npos);
    EXPECT_EQ(logged.find("pin"), std::string::npos);
}

TEST_F(SensitiveFieldsTest, SecretTypeEncryptsMasksAndDecrypts) {
    mb::MbEntitySchema schema{mantis(), "vault_items", "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    schema.addField(mb::MbEntitySchemaField("smtp_key", "secret"));
    ASSERT_NO_THROW(mb::MbEntitySchema::createTable(schema));

    auto entity = mantis().entity("vault_items");
    const auto created = entity.create({{"title", "mail"}, {"smtp_key", "smtp-password-1"}});
    ASSERT_TRUE(created.contains("smtp_key"));
    EXPECT_EQ(created["smtp_key"], "********");

    const auto id = created["id"].get<std::string>();
    std::string stored;
    {
        const auto sql = mantis().db().session();
        *sql << "SELECT smtp_key FROM vault_items WHERE id = :id", soci::use(id), soci::into(stored);
        EXPECT_TRUE(mb::looksLikeEncryptedSecret(stored));
        EXPECT_EQ(stored.find("smtp-password-1"), std::string::npos);

        std::string logged;
        *sql << "SELECT COALESCE(old_data, '') || COALESCE(new_data, '') || COALESCE(changed_cols, '') "
                "FROM mb_change_log WHERE entity = 'vault_items' AND row_id = :id "
                "ORDER BY id DESC LIMIT 1",
                soci::use(id), soci::into(logged);
        EXPECT_EQ(logged.find("smtp-password-1"), std::string::npos);
        EXPECT_EQ(logged.find(stored), std::string::npos);
        EXPECT_EQ(logged.find("smtp_key"), std::string::npos);
    }

    const auto masked = entity.read(id);
    ASSERT_TRUE(masked.has_value());
    EXPECT_EQ((*masked)["smtp_key"], "********");

    const auto decrypted = entity.read(id, {{"decrypt_secrets", true}});
    ASSERT_TRUE(decrypted.has_value());
    EXPECT_EQ((*decrypted)["smtp_key"], "smtp-password-1");

    (void)entity.update(id, {{"smtp_key", "********"}});
    const auto kept = entity.read(id, {{"decrypt_secrets", true}});
    ASSERT_TRUE(kept.has_value());
    EXPECT_EQ((*kept)["smtp_key"], "smtp-password-1");
}

TEST_F(SensitiveFieldsTest, MissingFieldKeyRejectsSecretWrite) {
#ifdef _WIN32
    _putenv_s("MB_FIELD_ENCRYPTION_KEY", "");
#else
    unsetenv("MB_FIELD_ENCRYPTION_KEY");
#endif

    mb::MbEntitySchema schema{mantis(), "vault_items", "base"};
    schema.addField(mb::MbEntitySchemaField("title", "string").setRequired(true));
    schema.addField(mb::MbEntitySchemaField("smtp_key", "secret"));
    if (!mantis().hasEntity("vault_items"))
        mb::MbEntitySchema::createTable(schema);

    auto entity = mantis().entity("vault_items");
    EXPECT_THROW(
        {
            const auto created = entity.create({{"title", "mail"}, {"smtp_key", "smtp-password-1"}});
            (void) created;
        },
        mb::MbException);

#ifdef _WIN32
    _putenv_s("MB_FIELD_ENCRYPTION_KEY", "mantisbase-test-field-encryption-key-32b");
#else
    setenv("MB_FIELD_ENCRYPTION_KEY", "mantisbase-test-field-encryption-key-32b", 1);
#endif
}

TEST_F(SensitiveFieldsTest, TypedAuthPasswordLoginStillWorks) {
    if (mantis().hasEntity("typed_users"))
        mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId("typed_users"));

    mb::json schema = {
        {"name", "typed_users"},
        {"type", "auth"},
        {"fields", mb::json::array({
            {{"name", "name"}, {"type", "string"}, {"required", true}},
            {{"name", "email"}, {"type", "string"}, {"required", true}, {"unique", true}},
            {{"name", "password"}, {"type", "password"}, {"required", true}}
        })},
        {"rules", {
            {"list", {{"mode", "public"}}},
            {"get", {{"mode", "public"}}},
            {"add", {{"mode", "public"}}},
            {"update", {{"mode", "auth"}}},
            {"delete", {{"mode", ""}}}
        }}
    };
    mb::MbEntitySchema::createTable(mb::MbEntitySchema::fromSchema(mantis(), schema));

    auto entity = mantis().entity("typed_users");
    EXPECT_EQ(entity.authPasswordFieldName(), "password");
    const auto created = entity.create({
        {"name", "Ada"},
        {"email", "ada-typed@example.com"},
        {"password", "typed-pass-1"}
    });
    EXPECT_FALSE(created.contains("password"));

    const auto stored = entity.read(created["id"].get<std::string>(), {{"keep_passwords", true}});
    ASSERT_TRUE(stored.has_value());
    EXPECT_TRUE(mb::verifyPassword("typed-pass-1", stored->at("password").get<std::string>()));

    mb::MbEntitySchema::dropTable(mantis(), mb::MbEntitySchema::genEntityId("typed_users"));
}
