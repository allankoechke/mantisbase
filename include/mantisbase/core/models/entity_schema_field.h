/**
 * @file entity_schema_field.h
 * @brief MbEntity schema field definition and validation.
 *
 * Represents a single field in a database table schema with type,
 * constraints, and validation rules.
 */

#ifndef MANTISBASE_ENTITY_SCHEMA_FIELD_H
#define MANTISBASE_ENTITY_SCHEMA_FIELD_H

#include <optional>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "soci/soci-backend.h"
#include "mantisbase/core/models/int_precision.h"
#include "mantisbase/core/types.h"

namespace mb {
    /** Secondary index definition attached to an entity schema. */
    struct MANTISBASE_API IndexDefinition {
        std::string name;
        bool unique = false;
        std::vector<std::string> columns;

        /** Serialize index definition to schema JSON. */
        [[nodiscard]] nlohmann::json toJSON() const;

        /** Parse index definition from schema JSON. */
        static IndexDefinition fromJSON(const nlohmann::json &j);
    };

    class MANTISBASE_API MbEntitySchemaField {
    public:
        MbEntitySchemaField(std::string field_name, std::string field_type);

        /**
         * @brief Construct field from JSON schema object.
         * @param field_schema JSON object with field definition
         */
        explicit MbEntitySchemaField(const nlohmann::json &field_schema);

        MbEntitySchemaField(const MbEntitySchemaField &other);
        bool operator==(const MbEntitySchemaField &other) const;

        // ----------------- STATIC GLOBAL METHODS ---------------------- //

        /** @return Default base entity field names (`id`, `created`, `updated`). */
        static const std::vector<std::string> &defaultBaseFields();

        /** @return Default auth entity field names (includes password/email fields). */
        static const std::vector<std::string> &defaultAuthFields();

        /** @return Supported entity field type strings. */
        static const std::vector<std::string> &defaultEntityFieldTypes();

        // ----------------- SCHEMA FIELD METHODS ---------------------- //

        /**
         * @brief Get field unique identifier.
         * @return `mbf_` plus a Sqids encoding of the field name
         */
        [[nodiscard]] std::string id() const;

        /**
         * @brief Get field name.
         * @return Field name
         */
        [[nodiscard]] std::string name() const;

        /**
         * @brief Set field name (fluent interface).
         * @param name New field name
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setName(const std::string &name);

        /**
         * @brief Get field type.
         * @return Field type string
         */
        [[nodiscard]] std::string type() const;

        /** Set field type (fluent). @return Reference to self. */
        MbEntitySchemaField &setType(const std::string &type);

        /**
         * @brief Whether a `file` field stores more than one filename.
         *
         * Single-file fields store a filename string. Multiple-file fields store
         * a JSON array of filenames. Always false for non-file types.
         */
        [[nodiscard]] bool multiple() const;

        /** Set the multiple-file flag (fluent). Valid only on `file` fields. */
        MbEntitySchemaField &setMultiple(bool multiple);

        /** @return Max files stored on this `file` field. Always 1 for non-file types. */
        [[nodiscard]] int maxSelect() const;

        /** Set the file cap (fluent). Values above 1 enable multiple-file storage. */
        MbEntitySchemaField &setMaxSelect(int max_select);

        /** @return Allowed MIME types or extensions. Empty means the global allow-list. */
        [[nodiscard]] const std::vector<std::string> &mimeTypes() const;

        MbEntitySchemaField &setMimeTypes(const std::vector<std::string> &mime_types);

        /** @return Per-field max upload size in bytes, or 0 to use the app `maxFileSize`. */
        [[nodiscard]] int maxSize() const;

        MbEntitySchemaField &setMaxSize(int max_size);

        /** @return true when serving this field requires the file/entity access rule. */
        [[nodiscard]] bool isProtected() const;

        MbEntitySchemaField &setProtected(bool protected_field);

        /** @return Int storage precision for `int`-typed fields. */
        [[nodiscard]] MbIntPrecision intPrecision() const;

        MbEntitySchemaField &setIntPrecision(MbIntPrecision precision);

        /** Set precision from string token (`i32`, `u64`, …). */
        MbEntitySchemaField &setPrecision(const std::string &precision);

        /**
         * @brief Check if field is required.
         * @return true if required
         */
        [[nodiscard]] bool required() const;

        /**
         * @brief Set required flag (fluent interface).
         * @param required Required flag
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setRequired(bool required);

        /**
         * @brief Check if field is primary key.
         * @return true if primary key
         */
        [[nodiscard]] bool isPrimaryKey() const;

        /**
         * @brief Set primary key flag (fluent interface).
         * @param pk Primary key flag
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setIsPrimaryKey(bool pk);

        /**
         * @brief Check if field is system field.
         * @return true if system field
         */
        [[nodiscard]] bool isSystem() const;

        /**
         * @brief Set system field flag (fluent interface).
         * @param system System field flag
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setIsSystem(bool system);

        /**
         * @brief Check if field has unique constraint.
         * @return true if unique
         */
        [[nodiscard]] bool isUnique() const;

        /**
         * @brief Set unique constraint (fluent interface).
         *
         * Schema JSON uses the key `unique`.
         *
         * @param unique Unique flag
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setIsUnique(bool unique);

        /**
         * @brief Check if the field is omitted from API and realtime responses.
         *
         * A field named `password` or typed `password` is always hidden.
         */
        [[nodiscard]] bool hidden() const;

        /** Set the hidden flag (fluent). Password fields stay hidden. */
        MbEntitySchemaField &setHidden(bool hidden);

        /**
         * @brief Check if clients may write the field on create and update.
         * @return false only when `writable` is explicitly false
         */
        [[nodiscard]] bool writable() const;

        /** Set the writable flag (fluent). */
        MbEntitySchemaField &setWritable(bool writable);

        /**
         * @brief Check if field is a foreign key.
         * @return true if foreign key
         */
        [[nodiscard]] bool isForeignKey() const;

        /**
         * @brief Get foreign key reference table name.
         * @return Reference table name, empty if not a foreign key
         */
        [[nodiscard]] std::string foreignKeyTable() const;

        /**
         * @brief Get foreign key reference column name.
         * @return Reference column name, defaults to "id" if not specified
         */
        [[nodiscard]] std::string foreignKeyColumn() const;

        /**
         * @brief Get foreign key update policy.
         * @return Update policy ("CASCADE", "SET NULL", "RESTRICT", "NO ACTION", "SET DEFAULT")
         */
        [[nodiscard]] std::string foreignKeyOnUpdate() const;

        /**
         * @brief Get foreign key delete policy.
         * @return Delete policy ("CASCADE", "SET NULL", "RESTRICT", "NO ACTION", "SET DEFAULT")
         */
        [[nodiscard]] std::string foreignKeyOnDelete() const;

        /**
         * @brief Set foreign key reference (fluent interface).
         * @param table Reference table name
         * @param column Reference column name (defaults to "id")
         * @param onUpdate Update policy (defaults to "RESTRICT")
         * @param onDelete Delete policy (defaults to "RESTRICT")
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setForeignKey(const std::string &table, 
                                         const std::string &column = "id",
                                         const std::string &onUpdate = "RESTRICT",
                                         const std::string &onDelete = "RESTRICT");

        /**
         * @brief Remove foreign key constraint (fluent interface).
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &removeForeignKey();

        /**
         * @brief Get all field constraints.
         * @return JSON object with constraints (min, max, validator, etc.)
         */
        [[nodiscard]] nlohmann::json constraints() const;

        /**
         * @brief Get specific constraint by key.
         * @param key Constraint key (e.g., "min", "max", "validator")
         * @return Constraint value JSON
         */
        [[nodiscard]] nlohmann::json constraint(const std::string &key) const;

        /**
         * @brief Set field constraints (fluent interface).
         * @param opts JSON object with constraint values
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &setConstraints(const nlohmann::json &opts);

        // ----------------- SCHEMA FIELD OPS ---------------------- //
        /**
         * @brief Update field with new JSON data.
         * @param field_schema JSON object with field updates
         * @return Reference to self for chaining
         */
        MbEntitySchemaField &updateWith(const nlohmann::json &field_schema);

        /**
         * @brief Convert field to JSON representation.
         * @return JSON object with field definition
         */
        [[nodiscard]] nlohmann::json toJSON() const;

        /**
         * @brief Convert field type to SOCI database type.
         * @return SOCI db_type enum value
         */
        [[nodiscard]] soci::db_type toSociType() const;

        /** Map a type string to SOCI db_type (non-int types). */
        [[nodiscard]] static soci::db_type toSociType(const std::string &type);

        /** Map int type + precision to SOCI db_type. */
        [[nodiscard]] static soci::db_type toSociType(const std::string &type, MbIntPrecision precision);

        /**
         * @brief Validate field definition.
         * @return Optional error message if validation fails
         */
        [[nodiscard]] std::optional<std::string> validate() const;

        /**
         * @brief Check if field type is valid.
         * @param type Type string to validate
         * @return true if valid type
         */
        static bool isValidFieldType(const std::string &type);

        /**
         * Rewrite a legacy `files` field to `file` with `multiple: true`.
         * No-op when the field is not an object or is not typed `files`.
         */
        static void coerceLegacyFilesField(nlohmann::json &field);

        /** @return true when the field type is `file`, or the legacy type `files`. */
        static bool isFileField(const nlohmann::json &field);

        /** @return true when the field stores a JSON array of filenames. */
        static bool allowsMultipleFiles(const nlohmann::json &field);

        /** @return `true` if `name` is a valid SQL-safe field identifier. */
        static bool isValidFieldName(const std::string &name);

        /**
         * @brief Generate a portable field ID from name.
         * @param id Field name or identifier
         * @return `mbf_` plus a Sqids encoding of the name, stable across platforms
         */
        static std::string genFieldId(const std::string &id);

        /**
         * @brief Get default constraints JSON.
         * @return Reference to default constraints object
         */
        static const nlohmann::json &defaultConstraints();

    private:
        std::string m_id, m_name, m_type;
        MbIntPrecision m_intPrecision = MbIntPrecision::I32;
        bool m_required = false, m_primaryKey = false, m_isSystem = false, m_isUnique = false;
        bool m_hidden = false, m_writable = true, m_multiple = false;
        int m_maxSelect = 1, m_maxSize = 0;
        bool m_protected = false;
        std::vector<std::string> m_mimeTypes{};
        nlohmann::json m_constraints{}, m_foreignKey{};
    };
} // mb

#endif //MANTISBASE_ENTITY_SCHEMA_FIELD_H
