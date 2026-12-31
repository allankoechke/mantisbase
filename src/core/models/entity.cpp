#include "../../../include/mantisbase/core/models/entity.h"
#include "../../../include/mantisbase/core/models/entity_schema.h"
#include "../../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../../include/mantisbase/core/database.h"
#include "../../../include/mantisbase/utils/uuidv7.h"
#include "../../../include/mantisbase/utils/utils.h"
#include "mantisbase/utils/soci_wrappers.h"
#include "mantisbase/utils/field_crypto.h"

namespace mb {
    namespace {
        std::string viewColumnQueryType(std::string sql_type) {
            toLowerCase(sql_type);
            if (sql_type.find("bool") != std::string::npos) {
                return "bool";
            }
            if (sql_type.find("int") != std::string::npos) {
                return "int";
            }
            if (sql_type.find("double") != std::string::npos || sql_type.find("real") != std::string::npos ||
                sql_type.find("float") != std::string::npos || sql_type.find("numeric") != std::string::npos ||
                sql_type.find("decimal") != std::string::npos) {
                return "double";
            }
            if (sql_type.find("date") != std::string::npos || sql_type.find("time") != std::string::npos) {
                return "date";
            }
            if (sql_type.find("json") != std::string::npos) {
                return "json";
            }
            return "string";
        }

        json viewColumnField(const std::string &name, const std::string &sql_type) {
            return json{{"name", name}, {"type", viewColumnQueryType(sql_type)}, {"from_view", true}};
        }
    }
    MbEntity::MbEntity(const MantisBase &app, const nlohmann::json &schema)
    : MbAppMixin(app) {
        logger().trace("MbEntity", "MbEntity Creation", "Creating MbEntity from JSON Schema", schema);

        if (!schema.contains("name") || !schema["name"].is_string() || schema["name"].empty())
            throw MbException(400, "Missing required entity `name` in schema!", schema.dump());

        if (!schema.contains("type") || !schema["type"].is_string() || schema["type"].empty())
            throw MbException(400, "Missing required entity `type` in schema!", schema.dump());

        // Ensure name is valid
        if (!MbEntitySchema::isValidEntityName(schema["name"].get<std::string>())) {
            throw MbException(400, "Invalid character in entity name", schema.dump());
        }

        if (!MbEntitySchema::isValidEntityType(schema["type"].get<std::string>())) {
            throw MbException(400, "Invalid entity type, expected `base`, `auth` or `view` only!",
                                  schema["type"].get<std::string>());
        }

        // Build the schema locally with all defaults filled in, then freeze it
        // into an immutable shared object (see m_schema docs).
        json s = schema;

        // Ensure we have defaults for any missing fields so that T& does not fail
        if (!s.contains("id"))
            s["id"] = MbEntitySchema::genEntityId(s.at("name").get<std::string>());
        if (!s.contains("system"))
            s["system"] = false;
        if (!s.contains("has_api"))
            s["has_api"] = true;

        json rules = s.contains("rules") ? schema["rules"] : json::object();
        if (!rules.contains("list"))
            rules = {{"list", MbAccessRule{}.toJSON()}};
        if (!rules.contains("get"))
            rules = {{"get", MbAccessRule{}.toJSON()}};
        if (!rules.contains("add"))
            rules = {{"add", MbAccessRule{}.toJSON()}};
        if (!rules.contains("update"))
            rules = {{"update", MbAccessRule{}.toJSON()}};
        if (!rules.contains("delete"))
            rules = {{"delete", MbAccessRule{}.toJSON()}};

        s["rules"] = rules;

        if (s.at("type").get<std::string>() == "view") {
            if (!s.contains("view_query"))
                s["view_query"] = "";
        } else {
            if (!s.contains("fields"))
                s["fields"] = json::array();
            if (s["fields"].is_array()) {
                for (auto &field: s["fields"])
                    MbEntitySchemaField::coerceLegacyFilesField(field);
            }
            // Existing auth schemas stored the login field as type string.
            if (s.at("type").get<std::string>() == "auth" && s["fields"].is_array()) {
                for (auto &field: s["fields"]) {
                    if (field.is_object() && field.value("name", "") == "password" &&
                        field.value("type", "") == "string") {
                        field["type"] = "password";
                        field["hidden"] = true;
                    }
                }
            }
        }

        m_schema = std::make_shared<const json>(std::move(s));
    }

    MbEntity::MbEntity(const MantisBase &app, const std::string &name, const std::string &type)
        : MbEntity(app, {{"name", name}, {"type", type}}) {
        // Ensure name is valid
        if (!MbEntitySchema::isValidEntityName(name)) {
            throw MbException(400, "Invalid entity name, expected alphanumeric + _ only!", name);
        }

        if (!MbEntitySchema::isValidEntityType(type)) {
            throw MbException(400, "Invalid entity type, expected `base`, `auth` or `view` only!", type);
        }
    }

    std::string MbEntity::id() const {
        return m_schema->at("id").get<std::string>();
    }

    std::string MbEntity::name() const {
        return m_schema->at("name").get<std::string>();
    }

    MbAuthMethods MbEntity::authMethods() const {
        if (type() != "auth")
            return {.password = true, .otp = false, .oauth = false};
        if (!m_schema->contains("auth") || !(*m_schema)["auth"].is_object())
            return {};
        return MbAuthMethods::fromJSON(m_schema->at("auth"));
    }

    std::string MbEntity::authMethodDisabledReason(const std::string_view method) const {
        const auto methods = authMethods();
        const bool enabled = method == "password"
                                 ? methods.password
                                 : method == "otp"
                                       ? methods.otp
                                       : method == "oauth"
                                             ? methods.oauth
                                             : false;
        if (enabled)
            return {};
        if (method == "password")
            return "Password login is disabled for this entity.";
        if (method == "otp")
            return "Email sign-in codes are disabled for this entity.";
        if (method == "oauth")
            return "OAuth login is disabled for this entity.";
        return "This login method is disabled for this entity.";
    }

    std::string MbEntity::type() const {
        return m_schema->at("type").get<std::string>();
    }

    bool MbEntity::isSystem() const {
        return m_schema->contains("system") ? m_schema->at("system").get<bool>() : false;
    }

    bool MbEntity::hasApi() const {
        return m_schema->contains("has_api") ? m_schema->at("has_api").get<bool>() : false;
    }

    std::string MbEntity::viewQuery() const {
        if (type() != "view")
            throw MbException(500, "View Query only allowed for `view` types!");

        if (!m_schema->contains("view_query"))
            throw std::invalid_argument("Missing view_query statement!");

        return m_schema->at("view_query").get<std::string>();
    }

    const std::vector<json> &MbEntity::fields() const {
        if (!m_schema->contains("fields") || m_schema->at("fields").is_null()) {
            static const std::vector<json> empty_fields;
            return empty_fields;
        }
        return m_schema->at("fields").get_ref<const std::vector<json> &>();
    }

    std::optional<json> MbEntity::field(const std::string &field_name) const {
        if (!m_schema->contains("fields")) return std::nullopt;
        for (const auto &_field: (*m_schema)["fields"]) {
            if (_field.contains("name") && _field["name"].get<std::string>() == field_name)
                return _field;
        }
        return std::nullopt;
    }

    std::optional<json> MbEntity::queryField(const std::string &field_name) const {
        if (auto found = field(field_name)) {
            return found;
        }
        if (type() != "view") {
            return std::nullopt;
        }

        if (!m_view_columns) {
            std::vector<json> columns;
            const auto sql = mbApp().db().session();
            const auto relation = sqlIdentifier(name());
            if (mbApp().dbType() == "sqlite3") {
                const soci::rowset<soci::row> rows = (sql->prepare << "PRAGMA table_info(" + relation + ")");
                for (const auto &row: rows) {
                    columns.push_back(viewColumnField(row.get<std::string>(1), row.get<std::string>(2, "")));
                }
            } else {
                const auto table = name();
                const soci::rowset<soci::row> rows =
                        (sql->prepare << "SELECT column_name, data_type FROM information_schema.columns "
                                         "WHERE table_schema = 'public' AND table_name = :table "
                                         "ORDER BY ordinal_position",
                         soci::use(table));
                for (const auto &row: rows) {
                    columns.push_back(viewColumnField(row.get<std::string>(0), row.get<std::string>(1, "")));
                }
            }
            m_view_columns = std::make_shared<const std::vector<json>>(std::move(columns));
        }

        for (const auto &column: *m_view_columns) {
            if (column.value("name", "") == field_name) {
                return column;
            }
        }
        return std::nullopt;
    }

    std::optional<json> MbEntity::hasField(const std::string &field_name) const {
        return field(field_name).has_value();
    }

    const json &MbEntity::rules() const {
        return (*m_schema)["rules"];
    }

    MbAccessRule MbEntity::listRule() const {
        return MbAccessRule::fromJSON(rules()["list"]);
    }

    MbAccessRule MbEntity::getRule() const {
        return MbAccessRule::fromJSON(rules()["get"]);
    }

    MbAccessRule MbEntity::addRule() const {
        return MbAccessRule::fromJSON(rules()["add"]);
    }

    MbAccessRule MbEntity::updateRule() const {
        return MbAccessRule::fromJSON(rules()["update"]);
    }

    MbAccessRule MbEntity::deleteRule() const {
        return MbAccessRule::fromJSON(rules()["delete"]);
    }

    const json &MbEntity::schema() const { return *m_schema; }

    std::optional<json> MbEntity::findField(const std::string &field_name) const {
        if (field_name.empty()) return std::nullopt;

        for (auto field: fields()) {
            if (field.value("name", "") == field_name) return field;
        }

        return std::nullopt;
    }

    bool MbEntity::fieldIsHidden(const nlohmann::json &field) {
        if (isPasswordField(field))
            return true;
        return field.contains("hidden") && field["hidden"].is_boolean() && field["hidden"].get<bool>();
    }

    bool MbEntity::fieldIsOmittedFromRealtime(const nlohmann::json &field) {
        return fieldIsHidden(field) || isSecretField(field);
    }

    std::string MbEntity::authPasswordFieldName() const {
        std::string typed;
        for (const auto &field: fields()) {
            if (field.value("type", "") != "password")
                continue;
            const auto name = field.value("name", "");
            if (name == "password")
                return name;
            if (typed.empty())
                typed = name;
        }
        if (!typed.empty())
            return typed;
        if (field("password").has_value())
            return "password";
        return {};
    }

    bool MbEntity::fieldIsWritable(const nlohmann::json &field) {
        if (!field.contains("writable") || field["writable"].is_null())
            return true;
        return field["writable"].is_boolean() && field["writable"].get<bool>();
    }

    void MbEntity::omitHiddenFields(nlohmann::json &record, const bool keep_password) const {
        if (!record.is_object())
            return;

        std::vector<std::string> drop;
        for (const auto &field: fields()) {
            if (!fieldIsHidden(field))
                continue;
            if (!field.contains("name") || !field["name"].is_string())
                continue;
            const auto name = field["name"].get<std::string>();
            if (keep_password && isPasswordField(field))
                continue;
            drop.push_back(name);
        }
        for (const auto &name: drop)
            record.erase(name);
        if (!keep_password)
            record.erase("password");
    }

    void MbEntity::redactSensitiveFields(nlohmann::json &record, const bool keep_password,
                                         const bool decrypt_secrets) const {
        omitHiddenFields(record, keep_password);
        if (!record.is_object())
            return;

        for (const auto &field: fields()) {
            if (!isSecretField(field))
                continue;
            if (!field.contains("name") || !field["name"].is_string())
                continue;
            const auto name = field["name"].get<std::string>();
            if (!record.contains(name) || record[name].is_null())
                continue;
            if (!record[name].is_string())
                continue;
            const auto stored = record[name].get<std::string>();
            if (stored.empty())
                continue;
            if (decrypt_secrets) {
                record[name] = decryptSecretField(stored, mbApp().isDevMode());
            } else {
                record[name] = kSensitiveKeepMask;
            }
        }
    }
} // mantis
