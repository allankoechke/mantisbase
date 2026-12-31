#include "../../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../../include/mantisbase/core/models/int_precision.h"
#include "../../../include/mantisbase/utils/name_id.h"
#include "../../../include/mantisbase/utils/utils.h"
#include "../../../include/mantisbase/core/exceptions.h"
#include "../../../include/mantisbase/utils/soci_wrappers.h"

#include <algorithm>
#include <cctype>

namespace mb {
    nlohmann::json IndexDefinition::toJSON() const {
        return {{"name", name}, {"unique", unique}, {"columns", columns}};
    }

    IndexDefinition IndexDefinition::fromJSON(const nlohmann::json &j) {
        if (!j.is_object() || !j.contains("name") || !j["name"].is_string())
            throw MbException(400, "Each index needs a string `name`.");
        if (!j.contains("columns") || !j["columns"].is_array() ||
            !std::ranges::all_of(j["columns"], [](const nlohmann::json &c) { return c.is_string(); }))
            throw MbException(400, "Each index needs a `columns` array of field names.");
        if (j.contains("unique") && !j["unique"].is_boolean())
            throw MbException(400, "Expected a bool for index property `unique`.");
        IndexDefinition idx;
        idx.name = j.at("name").get<std::string>();
        idx.unique = j.value("unique", false);
        idx.columns = j.at("columns").get<std::vector<std::string>>();
        return idx;
    }

    MbEntitySchemaField::MbEntitySchemaField(std::string field_name, std::string field_type)
        : m_name(std::move(field_name)),
          m_type(std::move(field_type)),
          m_constraints(defaultConstraints()) {
        if (!isValidFieldName(m_name))
            throw MbException(400, "Invalid field name: expected 1-64 alphanumeric or underscore characters.");
        if (m_type == "files") {
            m_type = "file";
            m_multiple = true;
            m_maxSelect = 99;
        }
        if (m_name == "password" || m_type == "password") {
            m_hidden = true;
            m_constraints["validator"] = "@password";
            m_constraints["min_value"] = 8;
        } else if (field_name == "email") {
            m_constraints["email"] = "@email";
            m_constraints["min_value"] = 5;
        }
    }

    MbEntitySchemaField::MbEntitySchemaField(const nlohmann::json &field_schema)
        : m_constraints(defaultConstraints()) {
        if (!field_schema.contains("name") || !field_schema["name"].is_string() || field_schema["name"].empty())
            throw MbException(400, "Field name is required!");

        if (!field_schema.contains("type") || !field_schema["type"].is_string() || field_schema["type"].empty())
            throw MbException(400, "Field type is required!");

        updateWith(field_schema);
    }

    MbEntitySchemaField::MbEntitySchemaField(const MbEntitySchemaField &other) = default;

    bool MbEntitySchemaField::operator==(const MbEntitySchemaField &other) const {
        return toJSON() == other.toJSON();
    }

    MbEntitySchemaField &MbEntitySchemaField::updateWith(const nlohmann::json &field_schema) {
        if (field_schema.contains("name")) {
            if (!field_schema["name"].is_string() || field_schema["name"].empty())
                throw MbException(400, "Invalid field name provided!");

            setName(field_schema["name"].get<std::string>());
        }

        if (field_schema.contains("type")) {
            if (!field_schema["type"].is_string() || field_schema["type"].empty())
                throw MbException(400, "Invalid field name provided!");

            setType(field_schema["type"].get<std::string>());
        }

        if (field_schema.contains("multiple")) {
            if (!field_schema["multiple"].is_boolean())
                throw MbException(400, "Expected a bool for field property `multiple`.");

            setMultiple(field_schema["multiple"].get<bool>());
        }

        if (field_schema.contains("maxSelect")) {
            if (!field_schema["maxSelect"].is_number_integer())
                throw MbException(400, "Expected an integer for field property `maxSelect`.");
            setMaxSelect(field_schema["maxSelect"].get<int>());
        }

        if (field_schema.contains("mimeTypes")) {
            if (!field_schema["mimeTypes"].is_array())
                throw MbException(400, "Expected an array for field property `mimeTypes`.");
            std::vector<std::string> types;
            for (const auto &item: field_schema["mimeTypes"]) {
                if (!item.is_string() || item.get<std::string>().empty())
                    throw MbException(400, "Expected non-empty strings in field property `mimeTypes`.");
                types.push_back(item.get<std::string>());
            }
            setMimeTypes(types);
        }

        if (field_schema.contains("maxSize")) {
            if (!field_schema["maxSize"].is_number_integer())
                throw MbException(400, "Expected an integer for field property `maxSize`.");
            setMaxSize(field_schema["maxSize"].get<int>());
        }

        if (field_schema.contains("protected")) {
            if (!field_schema["protected"].is_boolean())
                throw MbException(400, "Expected a bool for field property `protected`.");
            setProtected(field_schema["protected"].get<bool>());
        }

        if (field_schema.contains("precision")) {
            if (field_schema["precision"].is_string()) {
                setPrecision(field_schema["precision"].get<std::string>());
            } else if (field_schema["precision"].is_number_integer()) {
                setIntPrecision(intPrecisionFromField(field_schema));
            } else {
                throw MbException(400,
                                      "Expected a string precision token (i8, u32, ...) or legacy integer bit width.");
            }
        }

        if (field_schema.contains("required")) {
            if (!field_schema["required"].is_boolean())
                throw MbException(400, "Expected a bool for field property `required`.");

            setRequired(field_schema["required"].get<bool>());
        }

        // Primary Key Flag
        if (field_schema.contains("primary_key")) {
            if (!field_schema["primary_key"].is_boolean())
                throw MbException(400, "Expected a bool for field property `primary_key`.");

            setIsPrimaryKey(field_schema["primary_key"].get<bool>());
        }

        // System Flag
        if (field_schema.contains("system")) {
            if (!field_schema["system"].is_boolean())
                throw MbException(400, "Expected a bool for field property `system`.");

            setIsSystem(field_schema["system"].get<bool>());
        }

        // Unique Flag
        if (field_schema.contains("unique")) {
            if (!field_schema["unique"].is_boolean())
                throw MbException(400, "Expected a bool for field property `unique`.");

            setIsUnique(field_schema["unique"].get<bool>());
        }

        if (field_schema.contains("hidden")) {
            if (!field_schema["hidden"].is_boolean())
                throw MbException(400, "Expected a bool for field property `hidden`.");

            setHidden(field_schema["hidden"].get<bool>());
        }

        if (field_schema.contains("writable")) {
            if (!field_schema["writable"].is_boolean())
                throw MbException(400, "Expected a bool for field property `writable`.");

            setWritable(field_schema["writable"].get<bool>());
        }

        // Constraints Object
        if (field_schema.contains("constraints")) {
            if (!(field_schema["constraints"].is_object() || field_schema["constraints"].is_null()))
                throw MbException(400, "Expected an object or null for `constraint` property.");

            setConstraints(field_schema["constraints"].get<nlohmann::json>());
        }

        // Foreign Key Object
        if (field_schema.contains("foreign_key")) {
            if (field_schema["foreign_key"].is_null()) {
                // Explicitly remove foreign key if set to null
                removeForeignKey();
            } else {
                if (!field_schema["foreign_key"].is_object())
                    throw MbException(400, "Expected an object for `foreign_key` property.");

                const auto &fk = field_schema["foreign_key"];
                if (!fk.contains("entity") || !fk["entity"].is_string() || fk["entity"].get<std::string>().empty())
                    throw MbException(400, "Foreign key `entity` is required and must be a non-empty string.");

                const std::string fkTable = fk["entity"].get<std::string>();
                const std::string fkColumn = fk.contains("field") && fk["field"].is_string()
                                                 ? fk["field"].get<std::string>()
                                                 : "id";
                const std::string fkOnUpdate = fk.contains("on_update") && fk["on_update"].is_string()
                                                   ? fk["on_update"].get<std::string>()
                                                   : "RESTRICT";
                const std::string fkOnDelete = fk.contains("on_delete") && fk["on_delete"].is_string()
                                                   ? fk["on_delete"].get<std::string>()
                                                   : "RESTRICT";

                setForeignKey(fkTable, fkColumn, fkOnUpdate, fkOnDelete);
            }
        }

        return *this;
    }

    std::string MbEntitySchemaField::id() const {
        return MbEntitySchemaField::genFieldId(m_name);
    }

    std::string MbEntitySchemaField::name() const {
        return m_name;
    }

    bool MbEntitySchemaField::isValidFieldName(const std::string &name) {
        if (name.empty() || name.length() > 64) return false;
        return std::ranges::all_of(name, [](const unsigned char c) {
            return std::isalnum(c) || c == '_';
        });
    }

    MbEntitySchemaField &MbEntitySchemaField::setName(const std::string &name) {
        auto trimmed = trim(name);
        if (!isValidFieldName(trimmed))
            throw MbException(400, "Invalid field name: expected 1-64 alphanumeric or underscore characters.");

        m_name = trimmed;
        if (m_name == "password" || m_type == "password")
            m_hidden = true;
        return *this;
    }

    std::string MbEntitySchemaField::type() const {
        return m_type;
    }

    MbEntitySchemaField &MbEntitySchemaField::setType(const std::string &type) {
        if (type.empty())
            throw MbException(400, "Field type is required, none provided!");

        std::string resolved = type;
        const bool legacy_files = resolved == "files";
        if (legacy_files)
            resolved = "file";

        if (!isValidFieldType(resolved))
            throw MbException(400, "Unsupported field type `" + type + "`");

        m_type = resolved;
        if (legacy_files) {
            m_multiple = true;
            if (m_maxSelect < 2) m_maxSelect = 99;
        } else if (m_type != "file") {
            m_multiple = false;
            m_maxSelect = 1;
            m_maxSize = 0;
            m_protected = false;
            m_mimeTypes.clear();
        }
        if (m_type == "password") {
            m_hidden = true;
            if (!m_constraints.contains("validator") || m_constraints["validator"].is_null())
                m_constraints["validator"] = "@password";
            if (!m_constraints.contains("min_value") || m_constraints["min_value"].is_null())
                m_constraints["min_value"] = 8;
        }
        return *this;
    }

    bool MbEntitySchemaField::multiple() const {
        return m_type == "file" && m_multiple;
    }

    MbEntitySchemaField &MbEntitySchemaField::setMultiple(const bool multiple) {
        if (multiple && m_type != "file")
            throw MbException(400, "Field property `multiple` applies only to `file` fields.");
        m_multiple = multiple && m_type == "file";
        if (m_multiple && m_maxSelect < 2)
            m_maxSelect = 99;
        if (!m_multiple)
            m_maxSelect = 1;
        return *this;
    }

    int MbEntitySchemaField::maxSelect() const {
        return m_type == "file" ? std::max(1, m_maxSelect) : 1;
    }

    MbEntitySchemaField &MbEntitySchemaField::setMaxSelect(const int max_select) {
        if (m_type != "file")
            throw MbException(400, "Field property `maxSelect` applies only to `file` fields.");
        if (max_select < 1)
            throw MbException(400, "Field property `maxSelect` must be at least 1.");
        m_maxSelect = max_select;
        m_multiple = max_select > 1;
        return *this;
    }

    const std::vector<std::string> &MbEntitySchemaField::mimeTypes() const {
        return m_mimeTypes;
    }

    MbEntitySchemaField &MbEntitySchemaField::setMimeTypes(const std::vector<std::string> &mime_types) {
        if (m_type != "file")
            throw MbException(400, "Field property `mimeTypes` applies only to `file` fields.");
        m_mimeTypes = mime_types;
        return *this;
    }

    int MbEntitySchemaField::maxSize() const {
        return m_type == "file" ? m_maxSize : 0;
    }

    MbEntitySchemaField &MbEntitySchemaField::setMaxSize(const int max_size) {
        if (m_type != "file")
            throw MbException(400, "Field property `maxSize` applies only to `file` fields.");
        if (max_size < 0)
            throw MbException(400, "Field property `maxSize` cannot be negative.");
        m_maxSize = max_size;
        return *this;
    }

    bool MbEntitySchemaField::isProtected() const {
        return m_type == "file" && m_protected;
    }

    MbEntitySchemaField &MbEntitySchemaField::setProtected(const bool protected_field) {
        if (protected_field && m_type != "file")
            throw MbException(400, "Field property `protected` applies only to `file` fields.");
        m_protected = protected_field && m_type == "file";
        return *this;
    }

    MbIntPrecision MbEntitySchemaField::intPrecision() const {
        return m_intPrecision;
    }

    MbEntitySchemaField &MbEntitySchemaField::setIntPrecision(const MbIntPrecision precision) {
        m_intPrecision = precision;
        return *this;
    }

    MbEntitySchemaField &MbEntitySchemaField::setPrecision(const std::string &precision) {
        m_intPrecision = intPrecisionFromString(precision);
        return *this;
    }

    bool MbEntitySchemaField::required() const {
        return m_required;
    }

    MbEntitySchemaField &MbEntitySchemaField::setRequired(const bool required) {
        m_required = required;
        return *this;
    }

    bool MbEntitySchemaField::isPrimaryKey() const {
        return m_primaryKey;
    }

    MbEntitySchemaField &MbEntitySchemaField::setIsPrimaryKey(const bool pk) {
        m_primaryKey = pk;
        return *this;
    }

    bool MbEntitySchemaField::isSystem() const {
        return m_isSystem;
    }

    MbEntitySchemaField &MbEntitySchemaField::setIsSystem(const bool system) {
        m_isSystem = system;
        return *this;
    }

    bool MbEntitySchemaField::isUnique() const {
        return m_isUnique;
    }

    MbEntitySchemaField &MbEntitySchemaField::setIsUnique(const bool unique) {
        m_isUnique = unique;
        return *this;
    }

    bool MbEntitySchemaField::hidden() const {
        return m_hidden || m_name == "password" || m_type == "password";
    }

    MbEntitySchemaField &MbEntitySchemaField::setHidden(const bool hidden) {
        m_hidden = hidden || m_name == "password" || m_type == "password";
        return *this;
    }

    bool MbEntitySchemaField::writable() const {
        return m_writable;
    }

    MbEntitySchemaField &MbEntitySchemaField::setWritable(const bool writable) {
        m_writable = writable;
        return *this;
    }

    bool MbEntitySchemaField::isForeignKey() const {
        return !m_foreignKey.empty()
        && m_foreignKey.contains("entity")
        && m_foreignKey["entity"].is_string()
        && !m_foreignKey["entity"].get<std::string>().empty();
    }

    std::string MbEntitySchemaField::foreignKeyTable() const {
        return m_foreignKey.contains("entity") ? m_foreignKey["entity"].get<std::string>() : "";
    }

    std::string MbEntitySchemaField::foreignKeyColumn() const {
        return m_foreignKey.contains("field") ? m_foreignKey["field"].get<std::string>() : "";
    }

    std::string MbEntitySchemaField::foreignKeyOnUpdate() const {
        return m_foreignKey.contains("on_update") ? m_foreignKey["on_update"].get<std::string>() : "";
    }

    std::string MbEntitySchemaField::foreignKeyOnDelete() const {
        return m_foreignKey.contains("on_delete") ? m_foreignKey["on_delete"].get<std::string>() : "";
    }

    MbEntitySchemaField &MbEntitySchemaField::setForeignKey(const std::string &table,
                                                        const std::string &column,
                                                        const std::string &onUpdate,
                                                        const std::string &onDelete) {
        if (table.empty()) {
            throw MbException(400, "Foreign key reference table cannot be empty!");
        }

        if (!isValidFieldName(table))
            throw MbException(400, "Invalid foreign key reference table name: expected alphanumeric + _ only.");

        std::string resolvedColumn = column.empty() ? "id" : column;
        if (!isValidFieldName(resolvedColumn))
            throw MbException(400, "Invalid foreign key reference column name: expected alphanumeric + _ only.");

        // Validate update/delete policies
        const std::vector<std::string> validPolicies = {
            "CASCADE", "SET NULL", "RESTRICT", "NO ACTION", "SET DEFAULT"
        };

        std::string upperUpdate = onUpdate;
        std::string upperDelete = onDelete;

        toUpperCase(upperUpdate);
        toUpperCase(upperDelete);

        if (std::ranges::find(validPolicies, upperUpdate) == validPolicies.end()) {
            throw MbException(400, "Invalid foreign key update policy: " + onUpdate +
                                       ". Must be one of: CASCADE, SET NULL, RESTRICT, NO ACTION, SET DEFAULT");
        }

        if (std::ranges::find(validPolicies, upperDelete) == validPolicies.end()) {
            throw MbException(400, "Invalid foreign key delete policy: " + onDelete +
                                       ". Must be one of: CASCADE, SET NULL, RESTRICT, NO ACTION, SET DEFAULT");
        }

        m_foreignKey["entity"] = table;
        m_foreignKey["field"] = resolvedColumn;
        m_foreignKey["on_update"] = upperUpdate;
        m_foreignKey["on_delete"] = upperDelete;

        return *this;
    }

    MbEntitySchemaField &MbEntitySchemaField::removeForeignKey() {
        m_foreignKey = nullptr; // Reset the object
        return *this;
    }

    nlohmann::json MbEntitySchemaField::constraints() const {
        return m_constraints;
    }

    nlohmann::json MbEntitySchemaField::constraint(const std::string &key) const {
        if (!m_constraints.contains(key)) {
            throw MbException(404, "No constraint found for key `" + key + "`");
        }

        return m_constraints[key];
    }

    MbEntitySchemaField &MbEntitySchemaField::setConstraints(const nlohmann::json &opts) {
        nlohmann::json constraints = m_constraints.empty() || m_constraints.is_null()
                                         ? defaultConstraints()
                                         : m_constraints;

        if (opts.contains("validator") && (opts["validator"].is_string() || opts["validator"].is_null()))
            constraints["validator"] = opts["validator"];

        // Default value can be of any type, keep it generic here
        if (opts.contains("default_value"))
            constraints["default_value"] = opts["default_value"];

        // Minimum value should be either null or numeric type
        if (opts.contains("min_value") && (opts["min_value"].is_number() || opts["min_value"].is_null()))
            constraints["min_value"] = opts["min_value"];

        // Maximum value should be either null or numeric type
        if (opts.contains("max_value") && (opts["max_value"].is_number() || opts["max_value"].is_null()))
            constraints["max_value"] = opts["max_value"];

        // Update the constraint value
        m_constraints = constraints;

        // Return self for chaining purposes
        return *this;
    }

    nlohmann::json MbEntitySchemaField::toJSON() const {
        nlohmann::json json_obj = {
            {"id", genFieldId(m_name)},
            {"name", m_name},
            {"type", m_type},
            {"required", m_required},
            {"primary_key", m_primaryKey},
            {"system", m_isSystem},
            {"unique", m_isUnique},
            {"hidden", hidden()},
            {"writable", m_writable},
            {"constraints", m_constraints}
        };

        if (m_type == "int") {
            json_obj["precision"] = intPrecisionToString(m_intPrecision);
        }

        if (m_type == "file") {
            json_obj["multiple"] = m_multiple;
            json_obj["maxSelect"] = maxSelect();
            json_obj["mimeTypes"] = m_mimeTypes;
            json_obj["maxSize"] = m_maxSize;
            json_obj["protected"] = m_protected;
        }

        if (isForeignKey()) {
            json_obj["foreign_key"] = m_foreignKey;
        }

        return json_obj;
    }

    soci::db_type MbEntitySchemaField::toSociType() const {
        return MbEntitySchemaField::toSociType(m_type, m_intPrecision);
    }

    soci::db_type MbEntitySchemaField::toSociType(const std::string &type) {
        return toSociType(type, defaultIntPrecision());
    }

    soci::db_type MbEntitySchemaField::toSociType(const std::string &type, const MbIntPrecision precision) {
        if (trim(type).empty())
            throw MbException(400, "Field type is required, none provided!");

        if (type == "double")
            return soci::db_double;
        if (type == "date")
            return soci::db_date;
        if (type == "int")
            return intPrecisionToSociType(precision);
        if (type == "bool")
            return soci::db_uint16;
        if (type == "json" || type == "string" || type == "file" ||
            type == "password" || type == "secret")
            return soci::db_string;

        throw MbException(400, "Unsupported field type `" + type + "`");
    }

    std::optional<std::string> MbEntitySchemaField::validate() const {
        if (m_name.empty()) return "Entity field name is empty";
        if (!isValidFieldName(m_name)) return "Invalid field name: expected 1-64 alphanumeric or underscore characters.";
        if (m_type.empty()) return "Entity field type is empty";

        if (m_type == "int") {
            if (const auto err = validateIntConstraintBounds(toJSON()); err.has_value()) {
                return err;
            }
        }

        if (m_multiple && m_type != "file")
            return "Field property `multiple` applies only to `file` fields.";
        if (m_type == "file" && m_maxSelect < 1)
            return "Field property `maxSelect` must be at least 1.";
        if (m_type != "file" && (m_maxSelect != 1 || m_maxSize != 0 || m_protected || !m_mimeTypes.empty()))
            return "File field properties apply only to `file` fields.";

        return std::nullopt;
    }

    bool MbEntitySchemaField::isValidFieldType(const std::string &type) {
        const auto it = std::ranges::find(defaultEntityFieldTypes(), type);
        return it != defaultEntityFieldTypes().end();
    }

    void MbEntitySchemaField::coerceLegacyFilesField(nlohmann::json &field) {
        if (!field.is_object())
            return;
        if (field.value("type", "") != "files")
            return;
        field["type"] = "file";
        field["multiple"] = true;
        if (!field.contains("maxSelect"))
            field["maxSelect"] = 99;
    }

    bool MbEntitySchemaField::isFileField(const nlohmann::json &field) {
        const auto type = field.value("type", "");
        return type == "file" || type == "files";
    }

    bool MbEntitySchemaField::allowsMultipleFiles(const nlohmann::json &field) {
        if (field.value("type", "") == "files")
            return true;
        if (field.value("type", "") != "file" && field.value("type", "") != "files")
            return false;
        if (field.value("multiple", false) || field.value("type", "") == "files")
            return true;
        return field.value("maxSelect", 1) > 1;
    }

    std::string MbEntitySchemaField::genFieldId(const std::string &id) {
        return "mbf_" + encodeNameSqid(id);
    }

    const nlohmann::json &MbEntitySchemaField::defaultConstraints() {
        static const nlohmann::json default_constraints = {
            {"min_value", nullptr},
            {"max_value", nullptr},
            {"validator", nullptr},
            {"default_value", nullptr}
        };
        return default_constraints;
    }
} // mantis
