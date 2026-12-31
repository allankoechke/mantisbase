/**
 * @file entity.h
 * @brief MbEntity class for database table operations and CRUD functionality.
 *
 * Represents a database table/entity with schema information and provides
 * methods for creating, reading, updating, and deleting records. List and read
 * accept query opts (`filter`, `sort`, `fields`, `expand`, `decrypt_secrets`).
 * Batch helpers `createMany` / `updateMany` / `removeMany` cap at
 * @ref MAX_BATCH_SIZE and reject file fields.
 */

#ifndef MANTISBASE_ENTITY_H
#define MANTISBASE_ENTITY_H

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "../exceptions.h"
#include "../../utils/soci_wrappers.h"
#include "../types.h"
#include "access_rules.h"
#include "auth_methods.h"

namespace mb {
    class MantisBase; // forward declaration; MbEntity holds a non-owning pointer to it

    using Record = nlohmann::json;  ///< Single database record as JSON object
    using Records = std::vector<Record>;  ///< Collection of database records

    /** Result of a paginated entity list query. */
    struct MANTISBASE_API EntityListPage {
        Records items;
        bool has_more = false;
    };

    /** Custom list rule that limits a page to the rows its caller may see. */
    struct MANTISBASE_API MbListRuleFilter {
        std::string expr;    ///< Rule expression that reads `@record`
        nlohmann::json vars; ///< Values of `@auth` and `@req`
    };

    /// Upper bound on the number of records returned by a single list() page.
    /// Requests larger than this are clamped so one request cannot force an
    /// unbounded query or response allocation.
    inline constexpr int MAX_LIST_PAGE_SIZE = 500;

    /// Upper bound on records accepted by one batch create, update, or delete.
    inline constexpr int MAX_BATCH_SIZE = 100;

    /**
     * @brief Represents a database table/entity with schema and CRUD operations.
     *
     * MbEntity provides methods to interact with database tables including
     * creating, reading, updating, and deleting records. It encapsulates
     * schema information and access rules.
     *
     * @code
     * auto app = MantisBase::create();
     * json schema = {{"name", "users"}, {"type", "base"}, {"fields", json::array()}};
     * MbEntity entity(*app, schema);
     *
     * // Or by name after the schema exists in the database:
     * MbEntity users = app->entity("users");
     * @endcode
     */
    class MANTISBASE_API MbEntity: public MbAppMixin {
    public:
        /**
         * @brief Construct entity from schema JSON object, bound to its app.
         *
         * The app is injected at construction so every MbEntity is always bound to
         * the services (database, realtime) its CRUD operations need — there is
         * no separate bind step to forget. Copies carry the binding.
         *
         * @param app Owning application. Stored non-owning; must outlive the entity.
         * @param schema JSON object containing table schema (name, type, fields, rules, etc.)
         */
        MbEntity(const MantisBase &app, const nlohmann::json &schema);

        /**
         * @brief Construct entity with name and type, bound to its app.
         * @param app Owning application (see the schema constructor).
         * @param name Table name
         * @param type MbEntity type ("base", "auth", or "view")
         */
        MbEntity(const MantisBase &app, const std::string &name, const std::string &type);

        MbEntity(const MbEntity&) = default; // default copy constructor
        MbEntity(MbEntity&&) = default; // default move constructor

        // --------------- DB TABLE OPS ------------------ //
        /**
         * @brief Get entity unique identifier.
         * @return `mbt_` plus a Sqids encoding of the entity name
         */
        [[nodiscard]] std::string id() const;

        /**
         * @brief Get entity table name.
         * @return Table name
         */
        [[nodiscard]] std::string name() const;

        /**
         * @brief Get entity type ("base", "auth", or "view").
         * @return MbEntity type string
         */
        [[nodiscard]] std::string type() const;

        /**
         * @brief Check if entity is a system table.
         * @return true if system table, false otherwise
         */
        [[nodiscard]] bool isSystem() const;

        /**
         * @brief Check if entity has API endpoints enabled.
         * @return true if API enabled, false otherwise
         */
        [[nodiscard]] bool hasApi() const;

        /**
         * @brief Login methods for an auth entity.
         *
         * Non-auth entities report every method as disabled. Auth entities with
         * no stored `auth` object use the defaults (password on, OTP and OAuth off).
         */
        [[nodiscard]] MbAuthMethods authMethods() const;

        /**
         * @brief Empty when @p method is enabled, otherwise the client-facing reason.
         * @param method `password`, `otp`, or `oauth`
         */
        [[nodiscard]] std::string authMethodDisabledReason(std::string_view method) const;

        /**
         * @brief Get SQL query for view type entities.
         * @return View SQL query string
         * @throws MbException if entity is not a view type
         */
        [[nodiscard]] std::string viewQuery() const;

        /**
         * @brief Get all field definitions.
         * @return Reference to vector of field JSON objects
         */
        [[nodiscard]] const std::vector<json> &fields() const;

        /**
         * @brief Get field definition by name.
         * @param field_name Field name to lookup
         * @return Optional field JSON object if found
         */
        [[nodiscard]] std::optional<json> field(const std::string& field_name) const;

        /**
         * @brief Resolve a column that list queries may filter, sort, or project.
         *
         * Base and auth entities use schema fields. View entities have no schema
         * fields, so this returns the live view columns with types inferred from
         * the database.
         */
        [[nodiscard]] std::optional<json> queryField(const std::string& field_name) const;

        /**
         * @brief Check if field exists by name.
         * @param field_name Field name to check
         * @return Optional field JSON if exists, nullopt otherwise
         */
        [[nodiscard]] std::optional<json> hasField(const std::string& field_name) const;

        /**
         * @brief Get all access rules.
         * @return Reference to rules JSON object
         */
        [[nodiscard]] const json& rules() const;

        /**
         * @brief Get list access rule (for GET /api/v1/entities/{table}).
         * @return MbAccessRule for listing records
         */
        [[nodiscard]] MbAccessRule listRule() const;

        /**
         * @brief Get read access rule (for GET /api/v1/entities/{table}/:id).
         * @return MbAccessRule for reading a record
         */
        [[nodiscard]] MbAccessRule getRule() const;

        /**
         * @brief Get create access rule (for POST /api/v1/entities/{table}).
         * @return MbAccessRule for creating records
         */
        [[nodiscard]] MbAccessRule addRule() const;

        /**
         * @brief Get update access rule (for PATCH /api/v1/entities/{table}/:id).
         * @return MbAccessRule for updating records
         */
        [[nodiscard]] MbAccessRule updateRule() const;

        /**
         * @brief Get delete access rule (for DELETE /api/v1/entities/{table}/:id).
         * @return MbAccessRule for deleting records
         */
        [[nodiscard]] MbAccessRule deleteRule() const;

        // --------------- DB CRUD OPS ------------------ //
        /**
         * @brief Create a new record in the entity table.
         * @param record JSON object with field values
         * @param opts Optional parameters (currently unused)
         * @return Created record with generated ID and timestamps
         * @code
         * auto users = app.entity("users");
         * json newUser = {{"name", "John"}, {"email", "john@example.com"}};
         * Record created = users.create(newUser);
         * @endcode
         */
        [[nodiscard]] Record create(const json &record, const json &opts = json::object()) const;

        /**
         * @brief List entity records with cursor pagination.
         *
         * Supported @p opts keys:
         * - `pagination.limit` — page size (1–500, default 50)
         * - `pagination.after` — cursor (`id` of last item from previous page)
         * - `filter` — JSON object or JSON string of field filters. A scalar is
         *   equality. An object may use `eq`, `ne`, `gt`, `gte`, `lt`, `lte`,
         *   `in`, `like`, and `null`.
         * - `sort` — comma-separated `field` or `field:asc|desc`. `id` is always
         *   appended as a tie-break. Default is `id` ascending.
         * - `fields` — comma-separated or JSON list of columns to return. `id`
         *   is always included. Password and hidden fields stay omitted.
         * - `expand` — comma-separated or JSON list of foreign-key field names.
         *   Related rows are loaded without HTTP access-rule checks. Password,
         *   hidden, and secret fields on related rows stay redacted.
         * - `decrypt_secrets` — when true, return decrypted `secret` values.
         *
         * @param opts Optional list parameters
         * @param rule Optional list rule applied to every row in the query
         * @return Page of records and whether more rows exist
         */
        [[nodiscard]] EntityListPage listPage(const json &opts = json::object(),
                                              const MbListRuleFilter *rule = nullptr) const;

        /**
         * @brief List records (items only; see @ref listPage for pagination metadata).
         * @param opts Optional parameters passed to @ref listPage
         * @return Vector of record JSON objects
         */
        [[nodiscard]] Records list(const json &opts = json::object()) const;

        /**
         * @brief Read a single record by ID.
         * @param id Record identifier
         * @param opts `keep_passwords` (bool) includes password-typed fields.
         *        `decrypt_secrets` (bool) returns decrypted `secret` values instead of the mask.
         *        `fields` projects the returned columns (`id` is always kept).
         *        `expand` loads related foreign-key rows without HTTP rule checks.
         * @return Optional record JSON if found, nullopt otherwise
         */
        [[nodiscard]] std::optional<Record> read(const std::string &id, const json &opts = json::object()) const;

        /**
         * @brief Update an existing record by ID.
         * @param id Record identifier
         * @param data JSON object with fields to update
         * @param opts Optional parameters (currently unused)
         * @return Updated record JSON
         */
        [[nodiscard]] Record update(const std::string &id, const json &data, const json &opts = json::object()) const;

        /**
         * @brief Delete a record by ID.
         * @param id Record identifier to delete
         */
        void remove(const std::string &id) const;

        /**
         * @brief Create many records in one call.
         *
         * Accepts at most @ref MAX_BATCH_SIZE objects and rejects file fields.
         * Malformed items fail the whole call. Per-item write errors are
         * returned in `{items, ok, failed}`.
         */
        [[nodiscard]] json createMany(const json &records) const;

        /**
         * @brief Update many records in one call.
         *
         * Each item must include a string `id`. Same limits as @ref createMany.
         */
        [[nodiscard]] json updateMany(const json &records) const;

        /**
         * @brief Delete many records in one call.
         *
         * Each item is an id string or `{id}` object. Same size limit as @ref createMany.
         */
        [[nodiscard]] json removeMany(const json &ids) const;

        // --------------- SCHEMA OPS ------------------ //
        /**
         * @brief Get complete entity schema JSON.
         * @return Reference to schema JSON object
         */
        [[nodiscard]] const json &schema() const;

        /**
         * @brief Count records in the entity table, optionally matching a filter.
         * @param filter JSON object matching list `filter` (scalar equality or operator objects)
         * @return Number of matching records
         */
        [[nodiscard]] int countRecords(const json &filter = json::object()) const;

        /**
         * @brief Check if entity table is empty.
         * @return true if no records exist, false otherwise
         */
        [[nodiscard]] bool isEmpty() const;

        // --------------- UTILITY OPS ------------------ //
        /**
         * @brief Check if a record exists by ID.
         * @param id Record identifier to check
         * @return true if record exists, false otherwise
         */
        [[nodiscard]] bool recordExists(const std::string &id) const;

        /**
         * @brief Find field definition by name (alias for field()).
         * @param field_name Field name to find
         * @return Optional field JSON if found
         */
        [[nodiscard]] std::optional<json> findField(const std::string &field_name) const;

        /**
         * @brief Whether a field is left out of API and realtime payloads.
         *
         * True when `hidden` is true, and always true for password-typed fields
         * and the legacy field named `password`.
         */
        [[nodiscard]] static bool fieldIsHidden(const nlohmann::json &field);

        /**
         * @brief Whether a field is left out of realtime change-log payloads.
         *
         * Hidden fields, password fields, and `secret` fields are omitted from
         * realtime payloads so subscribers never receive hashes, masks, or
         * plaintext secrets. SQLite `mb_change_log` stores the row id and
         * changed column names; the worker loads the public row only when a
         * subscriber is listening.
         */
        [[nodiscard]] static bool fieldIsOmittedFromRealtime(const nlohmann::json &field);

        /**
         * @brief Name of the auth password field.
         *
         * Prefers a field typed `password`, then the legacy field named `password`.
         * Empty when the entity has no password field.
         */
        [[nodiscard]] std::string authPasswordFieldName() const;

        /**
         * @brief Whether a caller who passes the add or update rule may write the field.
         *
         * Hidden fields stay writable unless `writable` is false.
         */
        [[nodiscard]] static bool fieldIsWritable(const nlohmann::json &field);

        /**
         * @brief Remove hidden fields from a record before it is returned or broadcast.
         * @param record Row JSON. Unchanged when it is not an object.
         * @param keep_password When true, leave password-typed fields in place. Other hidden fields are still removed.
         */
        void omitHiddenFields(nlohmann::json &record, bool keep_password = false) const;

        /**
         * @brief Omit hidden fields and mask `secret` values for API and realtime payloads.
         * @param decrypt_secrets When true, decrypt stored secrets instead of masking them.
         */
        void redactSensitiveFields(nlohmann::json &record, bool keep_password = false,
                                   bool decrypt_secrets = false) const;

        /**
         * @brief Query records by searching across multiple columns.
         * @param value Value to search for
         * @param columns Column names to search in
         * @return Optional record JSON if found
         */
        [[nodiscard]] std::optional<json> queryFromCols(const std::string &value,
                                                        const std::vector<std::string> &columns) const;

    private:

        /// Immutable schema shared across copies. An MbEntity is never mutated
        /// after construction, so copies (returned from the cache on every
        /// request) only bump a refcount instead of deep-copying the JSON, and
        /// the pointed-to schema is safe to read concurrently from multiple
        /// threads.
        std::shared_ptr<const nlohmann::json> m_schema;
        /// View column defs loaded on first query. Shared so copies of one
        /// request reuse the same introspection.
        mutable std::shared_ptr<const std::vector<nlohmann::json>> m_view_columns;
    };
} // mb

// Included after MbEntity is complete. mantis.h pulls in router.h, which
// stores shared MbEntity instances. Including it above leaves MbEntity
// incomplete on libstdc++ from GCC 11 (the CI compiler).
#include <mantisbase/mantis.h>

#endif //MANTISBASE_ENTITY_H
