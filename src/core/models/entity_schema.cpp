#include "../../../include/mantisbase/core/models/entity_schema.h"
#include "../../../include/mantisbase/core/models/validators.h"
#include "../../../include/mantisbase/utils/name_id.h"
#include "../../../include/mantisbase/utils/utils.h"
#include "mantisbase/core/exceptions.h"

#include <algorithm>
#include <cctype>
#include <unordered_set>
#include <utility>

namespace mb {
    MbEntitySchema::MbEntitySchema(const MantisBase &app) : MbAppMixin(app) {}

    MbEntitySchema::MbEntitySchema(const MantisBase &app, const std::string &entity_name, const std::string &entity_type)
        : MbAppMixin(app) {
        // Ensure name is valid
        if (!MbEntitySchema::isValidEntityName(entity_name)) {
            throw MbException(400, "Invalid entity name, expected alphanumeric + _ only!", entity_name);
        }

        if (!MbEntitySchema::isValidEntityType(entity_type)) {
            throw MbException(400, "Invalid entity type, expected `base`, `auth` or `view` only!", entity_type);
        }

        setName(entity_name).setType(entity_type);
    }

    MbEntitySchema::MbEntitySchema(const MbEntitySchema &other) = default;

    MbEntitySchema &MbEntitySchema::operator=(const MbEntitySchema &other) {
        if (this != &other) {
            m_name = other.m_name;
            m_type = other.m_type;
            m_viewSqlQuery = other.m_viewSqlQuery;
            m_isSystem = other.m_isSystem;
            m_hasApi = other.m_hasApi;
            m_authMethods = other.m_authMethods;
            m_fields = other.m_fields;
            m_indexes = other.m_indexes;
            m_listRule = other.m_listRule;
            m_getRule = other.m_getRule;
            m_addRule = other.m_addRule;
            m_updateRule = other.m_updateRule;
            m_deleteRule = other.m_deleteRule;
        }
        return *this;
    }

    MbEntitySchema &MbEntitySchema::operator=(MbEntitySchema &&other) noexcept {
        if (this != &other) {
            m_name = std::move(other.m_name);
            m_type = std::move(other.m_type);
            m_viewSqlQuery = std::move(other.m_viewSqlQuery);
            m_isSystem = other.m_isSystem;
            m_hasApi = other.m_hasApi;
            m_authMethods = other.m_authMethods;
            m_fields = std::move(other.m_fields);
            m_indexes = std::move(other.m_indexes);
            m_listRule = std::move(other.m_listRule);
            m_getRule = std::move(other.m_getRule);
            m_addRule = std::move(other.m_addRule);
            m_updateRule = std::move(other.m_updateRule);
            m_deleteRule = std::move(other.m_deleteRule);
        }
        return *this;
    }

    MbEntitySchema::~MbEntitySchema() = default;

    bool MbEntitySchema::operator==(const MbEntitySchema &other) const {
        return toJSON() == other.toJSON();
    }

    MbEntitySchema MbEntitySchema::fromSchema(const MantisBase &app, const json &entity_schema) {

        MbEntitySchema eSchema(app);

        app.logger().trace("MbEntitySchema", "Schema Creation", fmt::format("Creating MbEntity Schema from JSON"), entity_schema);

        if (!entity_schema.contains("name") || !entity_schema["name"].is_string() || entity_schema["name"].empty())
            throw MbException(400, "Missing required entity `name` in schema!", entity_schema.dump());

        if (!entity_schema.contains("type") || !entity_schema["type"].is_string() || entity_schema["type"].empty())
            throw MbException(400, "Missing required entity `type` in schema!", entity_schema.dump());

        const auto _name = entity_schema.at("name").get<std::string>();
        const auto _type = entity_schema.at("type").get<std::string>();

        // Ensure name is valid
        if (!MbEntitySchema::isValidEntityName(_name)) {
            throw MbException(400, "Invalid entity name, expected alphanumeric + _ only!", _name);
        }

        if (!MbEntitySchema::isValidEntityType(_type)) {
            throw MbException(400, "Invalid entity type, expected `base`, `auth` or `view` only!", _type);
        }

        eSchema.setName(_name);
        eSchema.setType(_type);

        if (entity_schema.contains("system") && entity_schema["system"].is_boolean())
            eSchema.setSystem(entity_schema.at("system").get<bool>());

        if (entity_schema.contains("has_api") && entity_schema["has_api"].is_boolean())
            eSchema.setHasApi(entity_schema.at("has_api").get<bool>());

        if (entity_schema.contains("auth")) {
            if (_type != "auth")
                throw MbException(400, "Auth methods apply only to auth entities.");
            auto methods = eSchema.authMethods();
            methods.mergeStrict(entity_schema["auth"]);
            eSchema.setAuthMethods(methods);
        }

        if (entity_schema.contains("rules")) {
            auto rules = entity_schema["rules"];

            if (rules.contains("list"))
                eSchema.setListRule(MbAccessRule::fromJSON(rules["list"]));

            if (rules.contains("get"))
                eSchema.setGetRule(MbAccessRule::fromJSON(rules["get"]));

            if (rules.contains("add"))
                eSchema.setAddRule(MbAccessRule::fromJSON(rules["add"]));

            if (rules.contains("update"))
                eSchema.setUpdateRule(MbAccessRule::fromJSON(rules["update"]));

            if (rules.contains("delete"))
                eSchema.setDeleteRule(MbAccessRule::fromJSON(rules["delete"]));
        }

        // 'auth' and 'base' types have 'fields' key ...
        if ((_type == "base" || _type == "auth") && entity_schema.contains("fields") && entity_schema["fields"].
            is_array()) {
            // For each defined field, create the field schema and push to the fields array ...
            for (const auto &field: entity_schema["fields"]) {
                // logEntry::trace("Field\n\t- {}", field.dump());
                auto field_json = field;
                MbEntitySchemaField::coerceLegacyFilesField(field_json);
                auto field_name = field_json["name"].get<std::string>();
                if (_type == "auth" && field_name == "password" && field_json.value("type", "") == "string") {
                    field_json["type"] = "password";
                    field_json["hidden"] = true;
                }
                if (!eSchema.hasField(field_name)) {
                    // logEntry::trace("Adding entity field: {}", field_json.dump());
                    eSchema.addField(MbEntitySchemaField(field_json));
                } else {
                    eSchema.field(field_name).updateWith(field_json);
                }
            }
        }

        // For 'view' types, check for 'view_query'
        if (_type == "view" && entity_schema.contains("view_query") && entity_schema["view_query"].is_string()
            && !entity_schema.at("view_query").get<std::string>().empty()) {
            eSchema.setViewQuery(entity_schema.at("view_query").get<std::string>());
        }

        if (entity_schema.contains("indexes") && entity_schema["indexes"].is_array()) {
            for (const auto &idx : entity_schema["indexes"]) {
                eSchema.addIndex(IndexDefinition::fromJSON(idx));
            }
        }

        return eSchema;
    }

    MbEntitySchema MbEntitySchema::fromEntity(const MantisBase &app, const MbEntity &entity) {
        MbEntitySchema eSchema(app);

        // Default schema fields
        eSchema.setName(entity.name());
        eSchema.setType(entity.type());
        eSchema.setHasApi(entity.hasApi());
        eSchema.setSystem(entity.isSystem());
        if (entity.type() == "auth")
            eSchema.setAuthMethods(entity.authMethods());

        // Reset fields to clear default added fields
        eSchema.fields().clear();

        // Rules
        eSchema.setAddRule(entity.addRule());
        eSchema.setGetRule(entity.getRule());
        eSchema.setListRule(entity.listRule());
        eSchema.setUpdateRule(entity.updateRule());
        eSchema.setDeleteRule(entity.deleteRule());

        // Fields ...
        if (entity.type() != "view") {
            eSchema.fields().reserve(entity.fields().size());
            for (const auto &field: entity.fields()) {
                eSchema.addField(MbEntitySchemaField(field));
            }
        }

        // For 'view' types, check for 'view_query'
        if (entity.type() == "view") {
            const auto &schema_json = entity.schema();
            if (schema_json.contains("view_query") && schema_json["view_query"].is_string()
                && !schema_json["view_query"].get<std::string>().empty()) {
                eSchema.setViewQuery(schema_json["view_query"].get<std::string>());
            }
        }

        // Copy indexes
        const auto &schema_json = entity.schema();
        if (schema_json.contains("indexes") && schema_json["indexes"].is_array()) {
            for (const auto &idx : schema_json["indexes"]) {
                eSchema.addIndex(IndexDefinition::fromJSON(idx));
            }
        }

        return eSchema;
    }

    MbEntity MbEntitySchema::toEntity() const {
        return MbEntity{mbApp(), toJSON()};
    }

    std::string MbEntitySchema::id() const {
        if (m_name.empty()) throw MbException(400, "Expected table name is empty!");
        return MbEntitySchema::genEntityId(m_name);
    }

    MbEntitySchemaField &MbEntitySchema::field(const std::string &field_name) {
        if (field_name.empty()) throw MbException(500, "Empty field name provided.");

        const auto it = std::ranges::find_if(m_fields, [field_name](const auto &field) {
            return field_name == field.name();
        });

        if (it == m_fields.end())
            throw MbException(404, "Field not found for name `" + field_name + "`");

        return *it;
    }

    MbEntitySchemaField &MbEntitySchema::fieldById(const std::string &field_id) {
        if (field_id.empty()) throw std::invalid_argument("Empty field id.");

        const auto it = std::ranges::find_if(m_fields, [field_id](const auto &field) {
            return field_id == field.id();
        });

        if (it == m_fields.end())
            throw std::out_of_range("Field not found for id `" + field_id + "`");

        return *it;
    }

    std::string MbEntitySchema::viewQuery() const {
        return m_viewSqlQuery;
    }

    MbEntitySchema &MbEntitySchema::setViewQuery(const std::string &viewQuery) {
        if (const auto err = MbValidators::viewTypeSQLCheck(viewQuery); err.has_value())
            throw MbException(400, err.value());
        m_viewSqlQuery = viewQuery;
        return *this;
    }

    const std::vector<IndexDefinition> &MbEntitySchema::indexes() const {
        return m_indexes;
    }

    MbEntitySchema &MbEntitySchema::addIndex(const IndexDefinition &index) {
        if (index.name.empty())
            throw MbException(400, "Index name is required.");
        if (index.columns.empty())
            throw MbException(400, "Index must have at least one column.");
        m_indexes.push_back(index);
        return *this;
    }

    bool MbEntitySchema::removeIndex(const std::string &index_name) {
        auto it = std::ranges::find_if(m_indexes, [&](const IndexDefinition &idx) {
            return idx.name == index_name;
        });
        if (it == m_indexes.end()) return false;
        m_indexes.erase(it);
        return true;
    }

    void MbEntitySchema::updateWith(const nlohmann::json &new_data) {
        if (new_data.empty()) return;

        if (new_data.contains("name")) {
            if (!new_data["name"].is_string() || new_data["name"].empty()) {
                throw MbException(400, "Expected name to be a valid string.");
            }

            setName(new_data["name"].get<std::string>());
        }

        if (new_data.contains("type")) {
            if (!new_data["type"].is_string() || new_data["type"].empty()) {
                throw MbException(400, "Expected `type` to be a valid string.");
            }

            setType(new_data["type"].get<std::string>());
        }

        if (new_data.contains("system")) {
            if (!new_data["system"].is_boolean()) {
                throw MbException(400, "Expected `system` to be a bool.");
            }

            setSystem(new_data.at("system").get<bool>());
        }

        if (new_data.contains("has_api")) {
            if (!new_data["has_api"].is_boolean()) {
                throw MbException(400, "Expected `has_api` to be a bool.");
            }

            setHasApi(new_data.at("has_api").get<bool>());
        }

        if (new_data.contains("auth")) {
            if (m_type != "auth")
                throw MbException(400, "Auth methods apply only to auth entities.");
            m_authMethods.mergeStrict(new_data["auth"]);
        }

        if (new_data.contains("rules")) {
            auto rules = new_data["rules"];

            if (rules.contains("list")) {
                setListRule(MbAccessRule::fromJSON(rules["list"]));
            }

            if (rules.contains("get"))
                setGetRule(MbAccessRule::fromJSON(rules["get"]));

            if (rules.contains("add"))
                setAddRule(MbAccessRule::fromJSON(rules["add"]));

            if (rules.contains("update"))
                setUpdateRule(MbAccessRule::fromJSON(rules["update"]));

            if (rules.contains("delete"))
                setDeleteRule(MbAccessRule::fromJSON(rules["delete"]));
        }

        // 'auth' and 'base' types have 'fields' key ...
        if ((m_type == "base" || m_type == "auth") && new_data.contains("fields") && new_data["fields"].
            is_array()) {
            for (const auto &field: new_data["fields"]) {
                const auto name = field.contains("name") && field["name"].is_string()
                                      ? field["name"].get<std::string>()
                                      : "";
                const auto id = field.contains("id") && field["id"].is_string()
                                    ? field["id"].get<std::string>()
                                    : "";

                if (name.empty() && id.empty())
                    throw MbException(
                        400, "At least field `id` or `name` should be provided for each field entry.");

                if (!id.empty() && hasFieldById(id)) {
                    // Update existing item by id
                    auto &f = fieldById(id);

                    // Check if op is set to delete/remove
                    if (field.contains("op") && field["op"].is_string() && !field["op"].empty()) {
                        const auto op = field["op"].get<std::string>();
                        if (op == "delete" || op == "remove") {
                            removeField(f.name());
                            continue;
                        }

                        throw MbException(
                            400, "Field `op` expected `remove` or `delete` value but found `" + op + "`");
                    }

                    const auto old_name = f.name();
                    f.updateWith(field);
                    if (old_name != f.name() && !new_data.contains("indexes")) {
                        for (auto &idx: m_indexes)
                            std::ranges::replace(idx.columns, old_name, f.name());
                    }
                } else if (!name.empty() && hasField(name)) {
                    // try updating via name
                    auto &f = MbEntitySchema::field(name);

                    // Check if op is set to delete/remove
                    if (field.contains("op") && field["op"].is_string() && !field["op"].empty()) {
                        const auto op = field["op"].get<std::string>();
                        if (op == "delete" || op == "remove") {
                            removeField(f.name());
                            continue;
                        }
                    }

                    f.updateWith(field);
                } else {
                    // create new field
                    m_fields.emplace_back(field);
                }
            }
        }

        // For 'view' types, check for 'view_query'
        if (m_type == "view" && new_data.contains("view_query") && new_data["view_query"].is_string()
            && !new_data.at("view_query").get<std::string>().empty()) {
            setViewQuery(new_data.at("view_query").get<std::string>());
        }

        if (new_data.contains("indexes") && !new_data["indexes"].is_array())
            throw MbException(400, "Expected `indexes` to be an array.");

        if (new_data.contains("indexes") && new_data["indexes"].is_array()) {
            m_indexes.clear();
            for (const auto &idx : new_data["indexes"]) {
                addIndex(IndexDefinition::fromJSON(idx));
            }
        }
    }

    std::string MbEntitySchema::name() const { return m_name; }

    MbEntitySchema &MbEntitySchema::setName(const std::string &name) {
        m_name = name;
        return *this;
    }

    std::string MbEntitySchema::type() const { return m_type; }

    MbEntitySchema &MbEntitySchema::setType(const std::string &type) {
        if (!(type == "base" || type == "auth" || type == "view"))
            throw std::invalid_argument("Type should either be `base`, `auth` or `view` only.");

        if (type == "view")
            m_fields.clear(); // Clear all fields if we are turning it to a view type

        else if (type == "base") {
            // Add base fields if they don't exist yet ...
            addFieldsIfNotExist("base");
        } else {
            // Add auth specific system fields ...
            addFieldsIfNotExist("auth");
        }

        m_type = type;
        return *this;
    }

    bool MbEntitySchema::hasApi() const { return m_hasApi; }

    MbAuthMethods MbEntitySchema::authMethods() const { return m_authMethods; }

    MbEntitySchema &MbEntitySchema::setAuthMethods(const MbAuthMethods &methods) {
        m_authMethods = methods;
        return *this;
    }

    MbEntitySchema &MbEntitySchema::setHasApi(const bool &hasApi) {
        m_hasApi = hasApi;
        return *this;
    }

    bool MbEntitySchema::isSystem() const { return m_isSystem; }

    MbEntitySchema &MbEntitySchema::setSystem(const bool &isSystem) {
        m_isSystem = isSystem;
        return *this;
    }

    MbAccessRule MbEntitySchema::listRule() const { return m_listRule; }

    MbEntitySchema &MbEntitySchema::setListRule(const MbAccessRule &listRule) {
        m_listRule = listRule;
        return *this;
    }

    MbAccessRule MbEntitySchema::getRule() const { return m_getRule; }

    MbEntitySchema &MbEntitySchema::setGetRule(const MbAccessRule &getRule) {
        m_getRule = getRule;
        return *this;
    }

    MbAccessRule MbEntitySchema::addRule() const { return m_addRule; }

    MbEntitySchema &MbEntitySchema::setAddRule(const MbAccessRule &addRule) {
        m_addRule = addRule;
        return *this;
    }

    MbAccessRule MbEntitySchema::updateRule() const { return m_updateRule; }

    MbEntitySchema &MbEntitySchema::setUpdateRule(const MbAccessRule &updateRule) {
        m_updateRule = updateRule;
        return *this;
    }

    MbAccessRule MbEntitySchema::deleteRule() const { return m_deleteRule; }

    MbEntitySchema &MbEntitySchema::setDeleteRule(const MbAccessRule &deleteRule) {
        m_deleteRule = deleteRule;
        return *this;
    }

    std::vector<MbEntitySchemaField> MbEntitySchema::fields() const { return m_fields; }

    MbEntitySchema &MbEntitySchema::addField(const MbEntitySchemaField &field) {
        if (const auto err = field.validate(); err.has_value()) {
            throw MbException(400, std::format("Field validation failed for entity schema with message: {}",
                                                   err.value()));
        }

        m_fields.push_back(field);
        return *this;
    }

    bool MbEntitySchema::removeField(const std::string &field_name) {
        // If the field does not exist yet, return false
        if (!hasField(field_name)) return false;

        std::erase_if(
            m_fields,
            [&](const MbEntitySchemaField &field) { return field.name() == field_name; }
        );

        return true;
    }

    nlohmann::json MbEntitySchema::toJSON() const {
        json j;
        j["id"] = id();
        j["name"] = m_name;
        j["type"] = m_type;
        j["system"] = m_isSystem;
        j["has_api"] = m_hasApi;
        if (m_type == "auth")
            j["auth"] = m_authMethods.toJSON();

        j["rules"] = {
            {"list", m_listRule.toJSON()},
            {"get", m_getRule.toJSON()},
            {"add", m_addRule.toJSON()},
            {"update", m_updateRule.toJSON()},
            {"delete", m_deleteRule.toJSON()}
        };

        if (m_type == "view") {
            j["view_query"] = m_viewSqlQuery;
        } else {
            j["fields"] = json::array();
            for (const auto &field: m_fields) {
                j["fields"].emplace_back(field.toJSON());
            }
        }

        if (!m_indexes.empty()) {
            j["indexes"] = json::array();
            for (const auto &idx : m_indexes) {
                j["indexes"].emplace_back(idx.toJSON());
            }
        }

        return j;
    }

    std::string MbEntitySchema::toDDL() const {
        if (m_type == "view") {
            std::ostringstream ddl;
            // PostgreSQL has no IF NOT EXISTS for views; createTable() already rejects duplicates.
            ddl << (mbApp().dbType() == "postgresql" ? "CREATE VIEW " : "CREATE VIEW IF NOT EXISTS ")
                << m_name << " AS " << m_viewSqlQuery;
            return ddl.str();
        }

        return toCreateTableDDL(m_name, true);
    }

    std::string MbEntitySchema::toCreateTableDDL(const std::string &table_name, const bool if_not_exists) const {
        const auto sql = mbApp().db().session();
        std::ostringstream ddl;

        ddl << "CREATE TABLE ";
        if (if_not_exists)
            ddl << "IF NOT EXISTS ";
        ddl << table_name << " (";

        for (size_t i = 0; i < m_fields.size(); ++i) {
            if (i > 0) ddl << ", ";
            const auto &field = m_fields[i];

            ddl << field.name()
                    << " "
                    << getFieldType(field.type(), sql, field.intPrecision());

            if (field.required()) ddl << " NOT NULL";
            if (field.constraints().contains("default_value") && !field.constraints()["default_value"].is_null())
                ddl << " DEFAULT " << toDefaultSqlValue(field.type(), field.constraints()["default_value"]);
        }

        for (const auto &field: m_fields) {
            if (field.isPrimaryKey()) {
                std::string constraintName = std::format("pk_{}_{}", m_name, field.name());
                ddl << ", CONSTRAINT " << constraintName << " PRIMARY KEY (" << field.name() << ")";
            }

            if (field.isUnique()) {
                std::string constraintName = std::format("uniq_{}_{}", m_name, field.name());
                ddl << ", CONSTRAINT " << constraintName << " UNIQUE (" << field.name() << ")";
            }

            if (field.isForeignKey()) {
                std::string constraintName = std::format("fk_{}_{}", m_name, field.name());

                ddl << ", CONSTRAINT " << constraintName << " FOREIGN KEY (" << field.name() << ") "
                        << "REFERENCES " << field.foreignKeyTable()
                        << "(" << field.foreignKeyColumn() << ")";

                if (field.foreignKeyOnUpdate() != "NO ACTION" && !field.foreignKeyOnUpdate().empty()) {
                    ddl << " ON UPDATE " << field.foreignKeyOnUpdate();
                }

                if (field.foreignKeyOnDelete() != "NO ACTION" && !field.foreignKeyOnDelete().empty()) {
                    ddl << " ON DELETE " << field.foreignKeyOnDelete();
                }
            }
        }

        ddl << ");";

        return ddl.str();
    }

    std::vector<std::string> MbEntitySchema::indexDDL() const {
        std::vector<std::string> stmts;
        const auto table_name = sqlIdentifier(m_name);
        for (const auto &idx : m_indexes) {
            const auto index_name = sqlIdentifier(idx.name);
            std::ostringstream ddl;
            ddl << "CREATE ";
            if (idx.unique) ddl << "UNIQUE ";
            ddl << "INDEX IF NOT EXISTS " << index_name << " ON " << table_name << "(";
            for (size_t i = 0; i < idx.columns.size(); ++i) {
                if (i > 0) ddl << ", ";
                ddl << sqlIdentifier(idx.columns[i]);
            }
            ddl << ")";
            stmts.push_back(ddl.str());
        }
        return stmts;
    }

    bool MbEntitySchema::hasField(const std::string &field_name) const {
        if (m_type == "view") return false;

        return std::ranges::find_if(m_fields, [field_name](const MbEntitySchemaField &field) {
            return field.name() == field_name;
        }) != m_fields.end();
    }

    bool MbEntitySchema::hasFieldById(const std::string &field_id) const {
        if (field_id.empty()) return false;
        if (m_type == "view") return false;

        return std::ranges::find_if(m_fields, [field_id](const MbEntitySchemaField &field) {
            return field.id() == field_id;
        }) != m_fields.end();
    }

    std::string MbEntitySchema::toDefaultSqlValue(const std::string &type, const nlohmann::json &v) {
        if (type.empty())
            throw std::invalid_argument("Required field type can't be empty!");

        if (v.is_null()) return "NULL";

        if (type == "string" || type == "file" || type == "files" ||
            type == "password" || type == "secret") {
            if ((type == "file" || type == "files") && (v.is_array() || v.is_object())) {
                std::string raw = v.dump();
                std::string escaped;
                escaped.reserve(raw.size() + 2);
                for (char c : raw) {
                    if (c == '\'') escaped += "''";
                    else escaped += c;
                }
                return "'" + escaped + "'";
            }
            if (!v.is_string())
                throw std::invalid_argument("Expected a string default value for type `" + type + "`.");
            std::string raw = v.get<std::string>();
            std::string escaped;
            escaped.reserve(raw.size() + 2);
            for (char c : raw) {
                if (c == '\'') escaped += "''";
                else escaped += c;
            }
            return "'" + escaped + "'";
        }

        if (type == "int") {
            if (!v.is_number_integer())
                throw std::invalid_argument("Expected an integer default value for type `int`.");
            return std::to_string(v.get<long long>());
        }

        if (type == "double") {
            if (!v.is_number())
                throw std::invalid_argument("Expected a numeric default value for type `double`.");
            return std::to_string(v.get<double>());
        }

        if (type == "bool") {
            if (!v.is_boolean())
                throw std::invalid_argument("Expected a boolean default value for type `bool`.");
            return v.get<bool>() ? "1" : "0";
        }

        if (type == "date") {
            if (!v.is_string())
                throw std::invalid_argument("Expected a string default value for type `date`.");
            std::string raw = v.get<std::string>();
            // Schema writes reject invalid date defaults. One saved by an older
            // version is kept as is, so the table can still be rebuilt.
            try {
                raw = tmToStr(parseEntityDateTime(raw));
            } catch (const MbException &) {
            }
            std::string escaped;
            escaped.reserve(raw.size() + 2);
            for (char c : raw) {
                if (c == '\'') escaped += "''";
                else escaped += c;
            }
            return "'" + escaped + "'";
        }

        if (type == "json") {
            std::string raw = v.dump();
            std::string escaped;
            escaped.reserve(raw.size() + 2);
            for (char c : raw) {
                if (c == '\'') escaped += "''";
                else escaped += c;
            }
            return "'" + escaped + "'";
        }

        throw std::runtime_error("Unsupported field type `" + type + "`");
    }

    std::string MbEntitySchema::dump() const {
        auto str = std::format(
            "\n\tid: {}\n\tName: {}\n\tType: {}\n\tIs System? {}\n\tHas API? {}\n\tAuth methods: {}\n\tRules:\n\t\t- list: {}\n\t\t- get: {}\n\t\t- add: {}\n\t\t- update: {}\n\t\t- delete: {}",
            id(),
            m_name,
            m_type,
            m_isSystem,
            m_hasApi,
            m_type == "auth" ? m_authMethods.toJSON().dump() : "n/a",
            m_listRule.toJSON().dump(),
            m_getRule.toJSON().dump(),
            m_addRule.toJSON().dump(),
            m_updateRule.toJSON().dump(),
            m_deleteRule.toJSON().dump()
        );

        if (m_type == "view") {
            str += std::format("\n\tView Query: `{}`", m_viewSqlQuery);
        } else {
            str += "\n\tFields:";
            for (const auto &field: m_fields) {
                str += std::format("\n\t  - Name: `{}`\n\t\tSchema: {}", field.name(), field.toJSON().dump());
            }
        }

        if (!m_indexes.empty()) {
            str += "\n\tIndexes:";
            for (const auto &idx : m_indexes) {
                str += std::format("\n\t  - Name: `{}`\n\t\tSchema: {}", idx.name, idx.toJSON().dump());
            }
        }

        return str;
    }

    std::string MbEntitySchema::genEntityId(const std::string &entity_name) {
        return "mbt_" + encodeNameSqid(entity_name);
    }

    std::optional<std::string> MbEntitySchema::validate(const MbEntitySchema &table_schema) {
        if (table_schema.name().empty())
            return "Entity schema name is empty!";

        if (!(table_schema.type() == "base" || table_schema.type() == "view" || table_schema.type() == "auth")) {
            return "Expected entity type to be either `base`, `auth` or `view`!";
        }

        if (table_schema.type() == "view") {
            if (const auto err = MbValidators::viewTypeSQLCheck(table_schema.viewQuery()); err.has_value())
                return err.value();
        } else {
            // First validate each field
            for (const auto &field: table_schema.fields()) {
                if (auto err = field.validate(); err.has_value())
                    return err.value();

                // Validate foreign key references
                if (field.isForeignKey()) {
                    const std::string refEntity = field.foreignKeyTable();
                    const std::string refField = field.foreignKeyColumn();
                    const bool isSelfRef = refEntity == table_schema.name();

                    if (!isSelfRef && !tableExists(table_schema.mbApp(), refEntity)) {
                        return std::format(
                            "Foreign key field `{}` references entity `{}` which does not exist. "
                            "Create the referenced entity first.",
                            field.name(), refEntity);
                    }

                    try {
                        std::string refFieldType;
                        if (isSelfRef) {
                            if (!table_schema.hasField(refField)) {
                                return "Foreign key references non-existent field `" + refField +
                                       "` in entity `" + refEntity + "`";
                            }
                            for (const auto &f: table_schema.fields()) {
                                if (f.name() == refField) {
                                    refFieldType = f.type();
                                    break;
                                }
                            }
                        } else {
                            const auto refEntityData = getTable(table_schema.mbApp(),
                                                                MbEntitySchema::genEntityId(refEntity));
                            if (!refEntityData.contains("schema")) {
                                return "Invalid schema data for referenced entity: `" + refEntity + "`";
                            }

                            MbEntitySchema refEntitySchema = MbEntitySchema::fromSchema(
                                table_schema.mbApp(), refEntityData["schema"]);

                            if (!refEntitySchema.hasField(refField)) {
                                return "Foreign key references non-existent field `" + refField +
                                       "` in entity `" + refEntity + "`";
                            }

                            refFieldType = refEntitySchema.field(refField).type();
                        }

                        if (field.type() != refFieldType) {
                            return std::format(
                                "Foreign key field `{}` type `{}` does not match referenced field `{}` "
                                "type `{}` in entity `{}`",
                                field.name(), field.type(), refField, refFieldType, refEntity);
                        }
                    } catch (const MbException &e) {
                        return "Error validating foreign key reference: " + std::string(e.what());
                    } catch (const std::exception &e) {
                        return "Error validating foreign key reference: " + std::string(e.what());
                    }
                }
            }

            // Check that base fields are present
            if (table_schema.type() == "base") {
                for (const auto &field_name: MbEntitySchemaField::defaultBaseFields()) {
                    if (!table_schema.hasField(field_name))
                        return "Entity schema does not have field: `" + field_name + "` required for `" + table_schema.
                               type() + "` types.";
                }
            }

            if (table_schema.type() == "auth") {
                for (const auto &field_name: MbEntitySchemaField::defaultAuthFields()) {
                    if (!table_schema.hasField(field_name))
                        return "Entity schema does not have field: `" + field_name + "` required for `" + table_schema.
                               type() + "` types.";
                }
            }
        }

        if (table_schema.type() == "view" && !table_schema.indexes().empty())
            return "View entities cannot have indexes.";

        std::unordered_set<std::string> index_names;
        for (const auto &idx: table_schema.indexes()) {
            try {
                sqlIdentifier(idx.name);
                auto lowered = idx.name;
                toLowerCase(lowered);
                if (!index_names.insert(lowered).second)
                    return std::format("Index name `{}` is used more than once.", idx.name);
                if (idx.columns.empty())
                    return std::format("Index `{}` must name at least one column.", idx.name);
                std::unordered_set<std::string> columns;
                for (const auto &column: idx.columns) {
                    sqlIdentifier(column);
                    if (!table_schema.hasField(column))
                        return std::format("Index `{}` uses unknown column `{}`.", idx.name, column);
                    if (!columns.insert(column).second)
                        return std::format("Index `{}` lists column `{}` more than once.", idx.name, column);
                }
            } catch (const MbException &e) {
                return e.what();
            }
        }

        return std::nullopt;
    }

    std::optional<std::string> MbEntitySchema::validate() const {
        return validate(*this);
    }

    bool MbEntitySchema::isValidEntityType(const std::string &type) {
        if (type == "base" || type == "view" || type == "auth") {
            return true;
        }
        return false;
    }

    bool MbEntitySchema::isValidEntityName(const std::string &name) {
        if (name.empty() || name.length() > 64) return false;
        return std::ranges::all_of(name, [](const char c) {
            return std::isalnum(c) || c == '_';
        });
    }

    std::string MbEntitySchema::getFieldType(const std::string &type, std::shared_ptr<soci::session> sql,
                                           const MbIntPrecision precision) {
        const auto db_type = sql->get_backend()->get_backend_name();

        if (db_type == "sqlite3" && type == "date") {
            return "text";
        }

        if (db_type == "postgresql" && type == "int"
            && (precision == MbIntPrecision::I8 || precision == MbIntPrecision::U8)) {
            return sql->get_backend()->create_column_type(soci::db_int16, 0, 0);
        }

        if (db_type == "postgresql" && type == "bool") {
            return sql->get_backend()->create_column_type(soci::db_uint16, 0, 0);
        }

        return sql->get_backend()->create_column_type(MbEntitySchemaField::toSociType(type, precision), 0, 0);
    }

    void MbEntitySchema::addFieldsIfNotExist(const std::string &type) {
        if (type == "base") {
            for (const auto &field: MbEntitySchema::defaultBaseFieldsSchema()) {
                if (!hasField(field.name())) {
                    addField(field);
                }
            }
        } else if (type == "auth") {
            for (const auto &field: MbEntitySchema::defaultAuthFieldsSchema()) {
                if (!hasField(field.name())) {
                    addField(field);
                }
            }
        } else {
            throw MbException(500, "Operation not supported for `view` types.");
        }
    }
} // mb
