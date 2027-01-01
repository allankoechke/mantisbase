#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/core/logger/logger.h"
#include "../../include/mantisbase/core/kv_store.h"
#include "../../include/mantisbase/core/exceptions.h"
#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/utils/soci_wrappers.h"
#include "../../include/mantisbase/scripting/script_lock.h"

#include <private/soci-mktime.h>
#include <soci/sqlite3/soci-sqlite3.h>

#include <vector>

#include "mantisbase/core/metrics.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/entity_schema_field.h"

#include <algorithm>
#include <chrono>
#include <regex>
#include <system_error>

#if MB_HAS_POSTGRESQL
#include <libpq-fe.h>
#include <soci/postgresql/soci-postgresql.h>
#endif

namespace mb {
    MbDatabase::MbDatabase(const MantisBase &app) : m_connPool(nullptr), mbApp(app) {
    }

    MbDatabase::~MbDatabase() { disconnect(); }

    bool MbDatabase::connect(const std::string &conn_str) {
        // If pool size is invalid, just return
        if (mbApp.poolSize() <= 0)
            throw std::runtime_error("Session pool size must be greater than 0");

        // All databases apart from SQLite should pass in a connection string
        if (mbApp.dbType() != "sqlite3" && conn_str.empty())
            throw std::runtime_error("Connection string for database connection is required!");

        try {
            // Create connection pool instance
            m_connPool = std::make_unique<soci::connection_pool>(mbApp.poolSize());

            const auto db_type = mbApp.dbType();

            m_connStr = conn_str;

            if (db_type=="sqlite3") {
                // For SQLite, lets explicitly define location and name of the database
                // we intend to use within the `dataDir`
                auto sqlite_db_path = joinPaths(mbApp.dataDir(), "mantis.db").string();
                // Private cache (the default) + WAL gives concurrent readers with
                // a single writer via the connection pool. shared_cache is a
                // legacy mode discouraged with WAL (adds table-level lock
                // contention), so it is intentionally not enabled. timeout=30
                // sets a 30s busy timeout.
                m_connStr = std::format("db={} timeout=30 synchronous=normal foreign_keys=on",
                                           sqlite_db_path);
            }

            auto pool_size = static_cast<size_t>(mbApp.poolSize());
            // Populate the pools with db connections
            for (std::size_t i = 0; i < pool_size; ++i) {
                mbApp.logger().trace("MbDatabase", "Session Creation",
                                   fmt::format("Creating db session for index `{}/{}`", i, pool_size));

                if (db_type == "sqlite3") {
                    soci::session &sql = m_connPool->at(i);
                    sql.open(soci::sqlite3, m_connStr);
                    sql.set_logger(new MbLoggerImpl()); // Set custom query logger

                    // Log SQL insert values in DevMode only!
                    if (mbApp.isDevMode())
                        sql.set_query_context_logging_mode(soci::log_context::always);
                    else
                        sql.set_query_context_logging_mode(soci::log_context::on_error);

                    // Open SQLite in WAL mode, helps in enabling multiple readers, single writer
                    sql << "PRAGMA journal_mode=WAL";
                    sql << "PRAGMA wal_autocheckpoint=500"; // Checkpoint every 500 pages
                } else if (db_type == "postgresql") {
#if MB_HAS_POSTGRESQL
                    // Connection Options
                    ///> Basic: "dbname=mydb user=scott password=tiger"
                    ///> With Host: "host=localhost port=5432 dbname=test user=postgres password=postgres");
                    ///> With Config: "dbname=mydatabase user=myuser password=mypass singlerows=true"

                    soci::session &sql = m_connPool->at(i);
                    sql.open(soci::postgresql, m_connStr);
                    sql.set_logger(new MbLoggerImpl()); // Set custom query logger

                    // Log SQL insert values in DevMode only!
                    if (mbApp.isDevMode())
                        sql.set_query_context_logging_mode(soci::log_context::always);
                    else
                        sql.set_query_context_logging_mode(soci::log_context::on_error);
#else
                    mbApp.logger().warn("MbDatabase", "PostgreSQL Not Implemented",
                                      "Database Connection for `PostgreSQL` has not been implemented yet!");
                    return false;
#endif
                } else {
                    mbApp.logger().warn("MbDatabase", "MbDatabase Type Not Implemented",
                                      fmt::format("Database Connection to `{}` Not Implemented Yet!", conn_str));
                    return false;
                }
            }
        } catch (const std::exception &e) {
            mbApp.logger().critical("MbDatabase", "Connection Error", fmt::format("MbDatabase Connection error: {}", e.what()));
            return false;
        } catch (...) {
            mbApp.logger().critical("MbDatabase", "Connection Error", "MbDatabase Connection error: Unknown Error");
            return false;
        }

        if (mbApp.dbType() == "sqlite3") writeCheckpoint();

        return true;
    }

    const std::string & MbDatabase::connectionStr() const { return m_connStr; }

    void MbDatabase::disconnect() {
        // Make disconnect() safe to call multiple times and handle null/invalid states
        if (!m_connPool) {
            // Already disconnected or never connected, nothing to do
            return;
        }

        // Write checkpoint out (may fail if database is already closed, that's ok)
        writeCheckpoint();

        // Pool size cast - may fail if MantisBase instance is invalid, that's ok
        const auto pool_size = static_cast<size_t>(mbApp.poolSize());

        // Close all sessions in the pool
        for (std::size_t i = 0; i < pool_size; ++i) {
            try {
                if (soci::session &sess = m_connPool->at(i); sess.is_connected()) {
                    sess.close();
                    mbApp.logger().debug("MbDatabase", "Session Shutdown",
                                       fmt::format("DB Shutdown: Closing soci::session object  {} of {} connections",
                                                   i + 1, pool_size));
                } else {
                    mbApp.logger().debug("MbDatabase", "Session Shutdown", fmt::format(
                                           "DB Shutdown: soci::session object at index `{}` of {} connections is not connected.",
                                           i + 1, pool_size));
                }
            } catch (const soci::soci_error &e) {
                mbApp.logger().critical("MbDatabase", "Disconnection Error",
                                      fmt::format("Database disconnection soci::error at index `{}`: {}", i, e.what()));
            } catch (...) {
                // Ignore other errors during session close
            }
        }

        // Reset the connection pool
        m_connPool.reset();

        mbApp.logger().debug("MbDatabase", "Shutdown Complete", "DB Shutdown: Session disconnection completed.");
    }

    bool MbDatabase::createSysTables() const {
        const auto sql = session();
        soci::transaction tr{*sql};

        try {
            // Create admin table, for managing and auth for admin accounts
            MbEntitySchema admin_schema{mbApp, "mb_admins", "auth"};
            admin_schema.removeField("name");
            admin_schema.removeField("email_verified");
            admin_schema.setSystem(true);
            *sql << admin_schema.toDDL();

            // Internal use for service accounts
            // Use `base` type to avoid login via /api/auth/*
            // Used for `id` to track given tokens for single use only
            MbEntitySchema service_schema{mbApp, "mb_service_acc", "base"};
            service_schema.setSystem(true);
            service_schema.setHasApi(false);
            *sql << service_schema.toDDL();

            // Create and manage other db tables, keeping track of access rules, schema, etc.!
            MbEntitySchema tables_schema{mbApp, "mb_tables", "base"};
            tables_schema.setSystem(true);
            tables_schema.addField(MbEntitySchemaField({
                {"name", "schema"}, {"type", "json"}, {"required", true}, {"system", true}
            }));
            *sql << tables_schema.toDDL();

            // A Key - Value settings store. The configs row id is a portable Sqids encoding.
            MbEntitySchema store_schema{mbApp, "mb_store", "base"};
            store_schema.setSystem(true);
            store_schema.addField(MbEntitySchemaField({
                {"name", "value"}, {"type", "json"}, {"required", true}, {"system", true}
            }));
            *sql << store_schema.toDDL();

            // Applied JS migration filenames, used by `migrate apply --down`.
            *sql << "CREATE TABLE IF NOT EXISTS mb_migrations ("
                    "id TEXT PRIMARY KEY, "
                    "applied_at TEXT NOT NULL"
                    ")";
            {
                bool has_legacy_cols = false;
                if (mbApp.dbType() == "sqlite3") {
                    const soci::rowset<soci::row> cols = (sql->prepare << "PRAGMA table_info(mb_migrations)");
                    for (const auto &col: cols) {
                        if (col.get<std::string>(1) == "entity_name")
                            has_legacy_cols = true;
                    }
                }
#if MB_HAS_POSTGRESQL
                else if (mbApp.dbType() == "postgresql") {
                    int count = 0;
                    *sql << "SELECT COUNT(*) FROM information_schema.columns "
                            "WHERE table_schema = 'public' AND table_name = 'mb_migrations' "
                            "AND column_name = 'entity_name'",
                            soci::into(count);
                    has_legacy_cols = count > 0;
                }
#endif
                if (has_legacy_cols) {
                    *sql << "CREATE TABLE mb_migrations_new ("
                            "id TEXT PRIMARY KEY, "
                            "applied_at TEXT NOT NULL"
                            ")";
                    *sql << "INSERT INTO mb_migrations_new (id, applied_at) "
                            "SELECT id, applied_at FROM mb_migrations";
                    *sql << "DROP TABLE mb_migrations";
                    *sql << "ALTER TABLE mb_migrations_new RENAME TO mb_migrations";
                }
            }

            // Sessions table for JWT session tracking
            *sql << "CREATE TABLE IF NOT EXISTS mb_sessions ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "user_id TEXT NOT NULL, "
                    "token_hash TEXT NOT NULL, "
                    "refresh_token_hash TEXT, "
                    "expires_at TEXT NOT NULL, "
                    "created TEXT NOT NULL"
                    ")";

            // API keys table
            *sql << "CREATE TABLE IF NOT EXISTS mb_api_keys ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "user_id TEXT NOT NULL, "
                    "key_hash TEXT NOT NULL UNIQUE, "
                    "label TEXT NOT NULL DEFAULT 'API Key', "
                    "permissions TEXT NOT NULL DEFAULT '[]', "
                    "last_used TEXT, "
                    "created TEXT NOT NULL, "
                    "expires_at TEXT"
                    ")";
            *sql << "CREATE INDEX IF NOT EXISTS idx_api_keys_hash ON mb_api_keys(key_hash)";

            // OAuth providers table
            *sql << "CREATE TABLE IF NOT EXISTS mb_oauth_providers ("
                    "id TEXT PRIMARY KEY, "
                    "name TEXT NOT NULL UNIQUE, "
                    "client_id TEXT NOT NULL DEFAULT '', "
                    "client_secret_encrypted TEXT NOT NULL DEFAULT '', "
                    "discovery_url TEXT NOT NULL DEFAULT '', "
                    "scopes TEXT NOT NULL DEFAULT 'openid email profile', "
                    "is_preset INTEGER NOT NULL DEFAULT 0, "
                    "enabled INTEGER NOT NULL DEFAULT 1"
                    ")";

            // MbEntity-specific OAuth configuration
            *sql << "CREATE TABLE IF NOT EXISTS mb_entity_oauth_config ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "provider_id TEXT NOT NULL, "
                    "enabled INTEGER NOT NULL DEFAULT 1, "
                    "UNIQUE(entity_name, provider_id)"
                    ")";

            // OAuth state storage for PKCE flow
            *sql << "CREATE TABLE IF NOT EXISTS mb_oauth_states ("
                    "id TEXT PRIMARY KEY, "
                    "state TEXT NOT NULL UNIQUE, "
                    "pkce_verifier TEXT NOT NULL, "
                    "entity_name TEXT NOT NULL, "
                    "provider_id TEXT NOT NULL, "
                    "redirect_uri TEXT NOT NULL, "
                    "expires_at TEXT NOT NULL"
                    ")";

            // One-time email sign-in codes. code_hash is a password hash, never the code itself.
            *sql << "CREATE TABLE IF NOT EXISTS mb_login_otps ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "user_id TEXT NOT NULL, "
                    "email TEXT NOT NULL, "
                    "code_hash TEXT NOT NULL, "
                    "expires_at TEXT NOT NULL, "
                    "attempts INTEGER NOT NULL DEFAULT 0, "
                    "created TEXT NOT NULL"
                    ")";
            *sql << "CREATE INDEX IF NOT EXISTS idx_login_otps_lookup ON mb_login_otps(entity_name, email)";

            // One-time email verification links. token_hash is SHA-256, never the raw token.
            *sql << "CREATE TABLE IF NOT EXISTS mb_email_verifications ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "user_id TEXT NOT NULL, "
                    "email TEXT NOT NULL, "
                    "token_hash TEXT NOT NULL, "
                    "expires_at TEXT NOT NULL, "
                    "created TEXT NOT NULL"
                    ")";
            *sql << "CREATE INDEX IF NOT EXISTS idx_email_verifications_hash "
                    "ON mb_email_verifications(entity_name, token_hash)";

            // One-time password reset links. token_hash is SHA-256, never the raw token.
            *sql << "CREATE TABLE IF NOT EXISTS mb_password_resets ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "user_id TEXT NOT NULL, "
                    "email TEXT NOT NULL, "
                    "token_hash TEXT NOT NULL, "
                    "expires_at TEXT NOT NULL, "
                    "created TEXT NOT NULL"
                    ")";
            *sql << "CREATE INDEX IF NOT EXISTS idx_password_resets_hash "
                    "ON mb_password_resets(entity_name, token_hash)";

            // OAuth linked accounts
            *sql << "CREATE TABLE IF NOT EXISTS mb_oauth_accounts ("
                    "id TEXT PRIMARY KEY, "
                    "entity_name TEXT NOT NULL, "
                    "user_id TEXT NOT NULL, "
                    "provider_id TEXT NOT NULL, "
                    "provider_user_id TEXT NOT NULL, "
                    "access_token_encrypted TEXT, "
                    "refresh_token_encrypted TEXT, "
                    "id_token_sub TEXT, "
                    "linked_at TEXT NOT NULL, "
                    "UNIQUE(entity_name, provider_id, provider_user_id)"
                    ")";

            // Seed default OAuth provider presets
            seedOAuthPresets(*sql);

            // Existing auth entities predate email_verified. Add the column in place.
            migrateAuthEmailVerified(*sql);

            // Existing auth schemas stored the login field as type string.
            migrateAuthPasswordType(*sql);

            *sql << "CREATE TABLE IF NOT EXISTS mb_files ("
                    "id TEXT PRIMARY KEY, "
                    "filename TEXT NOT NULL, "
                    "original_name TEXT NOT NULL DEFAULT '', "
                    "size BIGINT NOT NULL DEFAULT 0, "
                    "content_type TEXT NOT NULL DEFAULT '', "
                    "owner_entity TEXT NOT NULL DEFAULT '', "
                    "owner_id TEXT NOT NULL DEFAULT '', "
                    "entity_name TEXT NOT NULL DEFAULT '', "
                    "record_id TEXT NOT NULL DEFAULT '', "
                    "field_name TEXT NOT NULL DEFAULT '', "
                    "get_rule TEXT NOT NULL DEFAULT '{}', "
                    "update_rule TEXT NOT NULL DEFAULT '{}', "
                    "delete_rule TEXT NOT NULL DEFAULT '{}', "
                    "rules_overridden INTEGER NOT NULL DEFAULT 0, "
                    "created TEXT NOT NULL, "
                    "updated TEXT NOT NULL"
                    ")";
            {
                bool has_override_col = false;
                if (mbApp.dbType() == "sqlite3") {
                    const soci::rowset<soci::row> cols = (sql->prepare << "PRAGMA table_info(mb_files)");
                    for (const auto &col: cols) {
                        if (col.get<std::string>(1) == "rules_overridden")
                            has_override_col = true;
                    }
                    if (!has_override_col)
                        *sql << "ALTER TABLE mb_files ADD COLUMN rules_overridden INTEGER NOT NULL DEFAULT 0";
                }
#if MB_HAS_POSTGRESQL
                else if (mbApp.dbType() == "postgresql") {
                    int count = 0;
                    *sql << "SELECT COUNT(*) FROM information_schema.columns "
                            "WHERE table_schema = 'public' AND table_name = 'mb_files' "
                            "AND column_name = 'rules_overridden'",
                            soci::into(count);
                    if (count == 0)
                        *sql << "ALTER TABLE mb_files ADD COLUMN rules_overridden INTEGER NOT NULL DEFAULT 0";
                }
#endif
            }
            *sql << "CREATE UNIQUE INDEX IF NOT EXISTS idx_mb_files_entity_filename ON mb_files(entity_name, filename)";
            *sql << "CREATE INDEX IF NOT EXISTS idx_mb_files_record ON mb_files(entity_name, record_id)";

            // Existing schemas stored multi-file fields as type `files`.
            migrateFilesFieldType(*sql);

            // Existing schemas stored ids derived from std::hash.
            migrateStableSchemaIds(*sql);

            // Commit changes
            tr.commit();

            return true;
        } catch (std::exception &e) {
            tr.rollback();
            mbApp.logger().critical("MbDatabase", "System Tables Creation Failed",
                                  fmt::format("Create System Tables Failed: {}", e.what()));
            return false;
        }
    }

    void MbDatabase::seedOAuthPresets(soci::session &sql) {
        struct Preset {
            std::string name;
            std::string discovery_url;
            std::string scopes;
        };

        const std::vector<Preset> presets = {
            {
                .name = "google",
                .discovery_url = "https://accounts.google.com/.well-known/openid-configuration",
                .scopes = "openid email profile"
            },
            {
                .name = "github",
                .discovery_url = "",
                .scopes = "read:user user:email"
            },
            {
                .name = "discord",
                .discovery_url = "",
                .scopes = "identify email"
            },
            {
                .name = "microsoft",
                .discovery_url = "https://login.microsoftonline.com/common/v2.0/.well-known/openid-configuration",
                .scopes = "openid email profile"
            }
        };

        for (const auto &[name, discovery_url, scopes] : presets) {
            int count = 0;
            sql << "SELECT COUNT(*) FROM mb_oauth_providers WHERE name = :name",
                soci::use(name), soci::into(count);

            if (count == 0) {
                auto id = generateTimeBasedId();
                sql << "INSERT INTO mb_oauth_providers (id, name, client_id, client_secret_encrypted, "
                        "discovery_url, scopes, is_preset, enabled) "
                        "VALUES (:id, :name, '', '', :du, :sc, 1, 1)",
                    soci::use(id), soci::use(name), soci::use(discovery_url), soci::use(scopes);
            }
        }
    }

    namespace {
        bool tableHasColumn(soci::session &sql, const std::string &db_type,
                            const std::string &table, const std::string &column) {
            const auto safe_table = sqlIdentifier(table);
            if (db_type == "sqlite3") {
                const soci::rowset<soci::row> rows =
                        (sql.prepare << "PRAGMA table_info(" + safe_table + ")");
                for (const auto &row: rows) {
                    if (row.get<std::string>(1) == column)
                        return true;
                }
                return false;
            }

            int count = 0;
            sql << "SELECT COUNT(*) FROM information_schema.columns "
                   "WHERE table_name = :table AND column_name = :column",
                    soci::use(table), soci::use(column), soci::into(count);
            return count > 0;
        }

        json emailVerifiedFieldJson() {
            for (const auto &field: MbEntitySchema::defaultAuthFieldsSchema()) {
                if (field.name() == "email_verified")
                    return field.toJSON();
            }
            throw MbException(500, "Auth schema is missing the email_verified field.");
        }
    }

    void MbDatabase::migrateAuthEmailVerified(soci::session &sql) const {
        struct Pending {
            std::string id;
            json schema;
        };
        std::vector<Pending> pending;
        {
            const soci::rowset<soci::row> rows = (sql.prepare << "SELECT id, schema FROM mb_tables");
            for (const auto &row: rows)
                pending.push_back({row.get<std::string>(0), row.get<json>(1)});
        }

        const auto field_json = emailVerifiedFieldJson();
        MbEntitySchemaField field{field_json};
        const auto db_type = mbApp.dbType();

        for (auto &item: pending) {
            auto &schema = item.schema;
            if (!schema.is_object() || schema.value("type", "") != "auth")
                continue;
            if (schema.value("name", "") == "mb_admins")
                continue;
            if (!schema.contains("fields") || !schema["fields"].is_array())
                continue;

            bool present = false;
            for (const auto &existing: schema["fields"]) {
                if (existing.value("name", "") == "email_verified") {
                    present = true;
                    break;
                }
            }
            if (present)
                continue;

            const auto table = schema.at("name").get<std::string>();
            if (!MbEntitySchema::isValidEntityName(table))
                continue;

            if (!tableHasColumn(sql, db_type, table, "email_verified")) {
                std::string query = sql.get_backend()->add_column(
                    table, "email_verified", field.toSociType(), 0, 0);
                query += " NOT NULL DEFAULT 0";
                sql << query;
                mbApp.logger().info("MbDatabase", "Auth schema updated",
                                    fmt::format("Added email_verified to `{}`.", table));
            }

            schema["fields"].push_back(field_json);
            sql << "UPDATE mb_tables SET schema = :schema WHERE id = :id",
                    soci::use(schema), soci::use(item.id);
        }
    }

    void MbDatabase::migrateAuthPasswordType(soci::session &sql) const {
        struct Pending {
            std::string id;
            json schema;
        };
        std::vector<Pending> pending;
        {
            const soci::rowset<soci::row> rows = (sql.prepare << "SELECT id, schema FROM mb_tables");
            for (const auto &row: rows)
                pending.push_back({row.get<std::string>(0), row.get<json>(1)});
        }

        for (auto &item: pending) {
            auto &schema = item.schema;
            if (!schema.is_object() || schema.value("type", "") != "auth")
                continue;
            if (!schema.contains("fields") || !schema["fields"].is_array())
                continue;

            bool changed = false;
            for (auto &field: schema["fields"]) {
                if (!field.is_object())
                    continue;
                if (field.value("name", "") != "password")
                    continue;
                if (field.value("type", "") != "string")
                    continue;
                field["type"] = "password";
                field["hidden"] = true;
                changed = true;
            }
            if (!changed)
                continue;

            sql << "UPDATE mb_tables SET schema = :schema WHERE id = :id",
                    soci::use(schema), soci::use(item.id);
            mbApp.logger().info("MbDatabase", "Auth schema updated",
                                fmt::format("Typed password field on `{}` as `password`.",
                                            schema.value("name", "")));
        }
    }

    void MbDatabase::migrateFilesFieldType(soci::session &sql) const {
        struct Pending {
            std::string id;
            json schema;
        };
        std::vector<Pending> pending;
        {
            const soci::rowset<soci::row> rows = (sql.prepare << "SELECT id, schema FROM mb_tables");
            for (const auto &row: rows)
                pending.push_back({row.get<std::string>(0), row.get<json>(1)});
        }

        for (auto &item: pending) {
            auto &schema = item.schema;
            if (!schema.is_object() || !schema.contains("fields") || !schema["fields"].is_array())
                continue;

            bool changed = false;
            for (auto &field: schema["fields"]) {
                if (!field.is_object() || field.value("type", "") != "files")
                    continue;
                field["type"] = "file";
                field["multiple"] = true;
                changed = true;
            }
            if (!changed)
                continue;

            sql << "UPDATE mb_tables SET schema = :schema WHERE id = :id",
                    soci::use(schema), soci::use(item.id);
            mbApp.logger().info("MbDatabase", "Schema updated",
                                fmt::format("Rewrote `files` fields on `{}` to `file` with `multiple`.",
                                            schema.value("name", "")));
        }
    }

    void MbDatabase::migrateStableSchemaIds(soci::session &sql) const {
        struct Pending {
            std::string id;
            json schema;
        };
        std::vector<Pending> pending;
        {
            const soci::rowset<soci::row> rows = (sql.prepare << "SELECT id, schema FROM mb_tables");
            for (const auto &row: rows)
                pending.push_back({row.get<std::string>(0), row.get<json>(1)});
        }

        for (auto &item: pending) {
            auto &schema = item.schema;
            if (!schema.is_object())
                continue;

            const auto name = schema.value("name", "");
            if (!MbEntitySchema::isValidEntityName(name))
                continue;

            const auto new_id = MbEntitySchema::genEntityId(name);
            bool changed = item.id != new_id || schema.value("id", "") != new_id;
            schema["id"] = new_id;

            if (schema.contains("fields") && schema["fields"].is_array()) {
                for (auto &field: schema["fields"]) {
                    if (!field.is_object())
                        continue;
                    const auto field_name = field.value("name", "");
                    if (!MbEntitySchemaField::isValidFieldName(field_name))
                        continue;
                    const auto new_field_id = MbEntitySchemaField::genFieldId(field_name);
                    if (field.value("id", "") != new_field_id) {
                        field["id"] = new_field_id;
                        changed = true;
                    }
                }
            }

            if (!changed)
                continue;

            sql << "UPDATE mb_tables SET id = :new_id, schema = :schema WHERE id = :old_id",
                    soci::use(new_id), soci::use(schema), soci::use(item.id);
            mbApp.logger().info("MbDatabase", "Schema ids updated",
                                fmt::format("Rewrote stored ids for `{}`.", name));
        }
    }

    std::shared_ptr<soci::session> MbDatabase::session() const {
        if (m_migrationSession)
            return m_migrationSession;

        const auto start = std::chrono::steady_clock::now();
        auto sql = std::make_shared<soci::session>(*m_connPool);
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start).count();
        metricsAddPoolCheckout(ns > 0 ? static_cast<std::uint64_t>(ns) : 0);
        return sql;
    }

    soci::connection_pool &MbDatabase::connectionPool() const {
        return *m_connPool;
    }

    void MbDatabase::beginMigrationTx() {
        if (m_migrationSession)
            throw MbException(500, "A migration transaction is already active.");

        m_migrationSession = std::make_shared<soci::session>(*m_connPool);
        m_migrationSession->begin();
    }

    void MbDatabase::commitMigrationTx() {
        if (!m_migrationSession)
            return;
        m_migrationSession->commit();
        m_migrationSession.reset();
    }

    void MbDatabase::rollbackMigrationTx() {
        if (!m_migrationSession)
            return;
        try {
            m_migrationSession->rollback();
        } catch (const std::exception &) {
        }
        m_migrationSession.reset();
    }

    bool MbDatabase::hasMigrationSession() const {
        return static_cast<bool>(m_migrationSession);
    }

    bool MbDatabase::isConnected() const {
        if (!m_connPool) return false;

        const auto sql = session();
        return sql->is_connected();
    }

    namespace {
        std::string withBusyTimeoutSeconds(const std::string &conn_str, const int seconds) {
            static const std::regex re(R"(timeout=\d+)");
            const auto replacement = "timeout=" + std::to_string(std::max(1, seconds));
            if (std::regex_search(conn_str, re)) {
                return std::regex_replace(conn_str, re, replacement);
            }
            return conn_str + " " + replacement;
        }

        std::optional<std::string> runSelectOne(soci::session &sql) {
            int one = 0;
            sql << "SELECT 1", soci::into(one);
            if (!sql.got_data() || one != 1) {
                return "database";
            }
            return std::nullopt;
        }
    }

    std::optional<std::string> MbDatabase::readyCheck(const std::chrono::milliseconds timeout) const {
        try {
            const auto db_type = mbApp.dbType();
            // Round up to whole seconds; SQLite SOCI `timeout=` is in seconds.
            const int timeout_sec = std::max(
                1, static_cast<int>((timeout.count() + 999) / 1000));

            if (db_type == "sqlite3") {
                // Fail fast when the DB path is missing or not a regular file
                // (e.g. replaced by a directory). Do this before opening so
                // Windows/Linux both report unavailable without depending on
                // rename-while-open semantics of the connection pool.
                const auto db_path = joinPaths(mbApp.dataDir(), "mantis.db");
                std::error_code ec;
                if (!fs::is_regular_file(db_path, ec)) {
                    return "database";
                }

                // Dedicated short-timeout connection: do not borrow from the
                // pool (whose connections use a 30s busy timeout). Pool may be
                // absent during tests that briefly release SQLite file handles.
                if (m_connStr.empty()) {
                    return "database";
                }
                soci::session sql(soci::sqlite3, withBusyTimeoutSeconds(m_connStr, timeout_sec));
                return runSelectOne(sql);
            }

            if (!m_connPool) {
                return "database";
            }

            const auto sql = session();
            if (!sql || !sql->is_connected()) {
                return "database";
            }

            if (db_type == "postgresql") {
#if MB_HAS_POSTGRESQL
                // statement_timeout is milliseconds when given as an integer.
                *sql << "SET statement_timeout TO " + std::to_string(timeout.count());
                const auto result = runSelectOne(*sql);
                try {
                    *sql << "SET statement_timeout TO 0";
                } catch (...) {
                }
                return result;
#else
                return runSelectOne(*sql);
#endif
            }

            return runSelectOne(*sql);
        } catch (const std::exception &) {
            return "database";
        } catch (...) {
            return "database";
        }
    }

    void MbDatabase::writeCheckpoint() const {
        // Make writeCheckpoint() safe to call during shutdown
        if (!m_connPool) {
            // No connection pool, nothing to checkpoint
            return;
        }

        // Enable this write checkpoint for SQLite databases ONLY
        try {
            if (mbApp.dbType() == "sqlite3") {
                try {
                    // Write out the WAL data to db file & truncate it
                    if (const auto sql = session(); sql->is_connected()) {
                        *sql << "PRAGMA wal_checkpoint(TRUNCATE)";
                    }
                } catch (std::exception &e) {
                    mbApp.logger().critical("MbDatabase", "SOCI Connection Error",
                                          fmt::format("Database Connection SOCI::Error: {}", e.what()));
                }
            }
        } catch (...) {
            // If MantisBase instance is invalid or dbType() fails, ignore it
            // This can happen during shutdown when instance is being torn down
        }
    }


#ifdef MB_SCRIPTING_ENABLED
    namespace {
        json rowToJson(const std::string &db_type, const soci::row &row) {
            json obj = json::object();
            for (std::size_t i = 0; i < row.size(); ++i) {
                const auto name = row.get_properties(i).get_name();
                if (row.get_indicator(i) == soci::i_null) {
                    obj[name] = nullptr;
                    continue;
                }

                switch (row.get_properties(i).get_data_type()) {
                case soci::dt_string:
                    obj[name] = row.get<std::string>(i);
                    break;
                case soci::dt_integer:
                    obj[name] = row.get<int>(i);
                    break;
                case soci::dt_long_long:
                    obj[name] = row.get<long long>(i);
                    break;
                case soci::dt_unsigned_long_long:
                    obj[name] = row.get<unsigned long long>(i);
                    break;
                case soci::dt_double:
                    obj[name] = row.get<double>(i);
                    break;
                case soci::dt_date:
                    obj[name] = mb::dbDateToString(db_type, row, static_cast<int>(i));
                    break;
                default:
                    try {
                        obj[name] = row.get<std::string>(i);
                    } catch (...) {
                        obj[name] = nullptr;
                    }
                    break;
                }
            }
            return obj;
        }
    }

    namespace {
        // duk_error() longjmps, so the error text is copied onto the Duktape
        // stack and raised only after C++ locals in the caller have been destroyed.
        duk_ret_t raiseScriptQueryError(duk_context *ctx) {
            const auto code = static_cast<duk_errcode_t>(duk_require_int(ctx, -2));
            const char *message = duk_require_string(ctx, -1);
            return duk_error(ctx, code, "%s", message);
        }

        duk_ret_t pushScriptQueryError(duk_context *ctx, duk_errcode_t code, const std::string &message) {
            duk_push_int(ctx, code);
            duk_push_lstring(ctx, message.data(), static_cast<duk_size_t>(message.size()));
            return -1;
        }
    }

    duk_ret_t MbDatabase::runScriptQuery(duk_context *ctx, const std::shared_ptr<soci::session> &sql, const int sql_arg) const {
        const int nargs = duk_get_top(ctx);

        if (nargs <= sql_arg) {
            mbApp.logger().critical("MbDatabase", "Invalid Arguments", "[JS] Expected a query string");
            return pushScriptQueryError(ctx, DUK_ERR_TYPE_ERROR, "Expected a query string");
        }

        const std::string query = duk_require_string(ctx, sql_arg);

        // Collect remaining arguments (bind parameters)
        soci::values vals;
        const SociValuesCleaner vals_cleaner(vals);
        std::string pending_error;
        duk_errcode_t pending_code = DUK_ERR_ERROR;

        try {
            for (int i = sql_arg + 1; i < nargs; i++) {
                if (!duk_is_object(ctx, i)) {
                    mbApp.logger().critical("MbDatabase", "Invalid Arguments", "[JS] Arguments after query must be objects.");
                    pending_error = "Arguments after query must be objects";
                    pending_code = DUK_ERR_TYPE_ERROR;
                    break;
                }

                // Convert JavaScript object to JSON string
                duk_dup(ctx, i); // Duplicate the object at index i
                const char *json_char = duk_json_encode(ctx, -1);

                // Create a string out of the char*, else, json::parse throws an exception
                const std::string json_str = json_char ? std::string(json_char) : std::string();

                duk_pop(ctx); // Pop the encoded string

                nlohmann::json json_obj = json::object();
                try {
                    // Parse into nlohmann::json
                    json_obj = nlohmann::json::parse(json_str);
                } catch (const std::exception &e) {
                    mbApp.logger().critical("MbDatabase", "Parsing Exception", fmt::format("[JS] Parsing exception: {}", e.what()));
                } catch (const char *e) {
                    mbApp.logger().critical("MbDatabase", "Parsing Exception", "[JS] Unknown Parsing exception");
                }
                mbApp.logger().trace("MbDatabase", "Parsing Complete", fmt::format("After Parsing, object? `{}`", json_obj.dump()));

                for (auto &[key, value]: json_obj.items()) {
                    if (value.is_string()) {
                        auto str_val = value.get<std::string>();
                        mbApp.logger().trace("MbDatabase", "Value Binding", fmt::format("[JS] Str Value: `{}` - `{}`", key, str_val));
                        vals.set(key, str_val);
                        mbApp.logger().trace("MbDatabase", "Value Binding", "[JS] After Set Value");
                        mbApp.logger().trace("MbDatabase", "Value Binding",
                                           fmt::format("[JS] After Set Value To: `{}`", vals.get<std::string>(key)));
                    } else if (value.is_number_integer()) {
                        int int_val = value.get<int>();
                        mbApp.logger().trace("MbDatabase", "Value Binding", fmt::format("[JS] Int Value: `{}`", int_val));
                        vals.set(key, int_val);
                    } else if (value.is_number_float()) {
                        double double_val = value.get<double>();
                        mbApp.logger().trace("MbDatabase", "Value Binding", fmt::format("[JS] Double Value: `{}`", double_val));
                        vals.set(key, double_val);
                    } else if (value.is_boolean()) {
                        bool bool_val = value.get<bool>();
                        mbApp.logger().trace("MbDatabase", "Value Binding", fmt::format("[JS] Bool Value: `{}`", bool_val));
                        vals.set(key, bool_val);
                    } else if (value.is_null()) {
                        std::optional<int> val;
                        mbApp.logger().trace("MbDatabase", "Value Binding", "[JS] Null Value: `null`");
                        vals.set(key, val, soci::i_null);
                    } else if (value.is_object() || value.is_array()) {
                        mbApp.logger().trace("MbDatabase", "Value Binding", fmt::format("[JS] JSON Value: `{}`", value.dump()));
                        vals.set(key, value);
                    } else {
                        pending_error = std::format("Could not cast type at {} to DB supported types.", (i - sql_arg));
                        pending_code = DUK_ERR_TYPE_ERROR;
                        mbApp.logger().critical("MbDatabase", "Value Casting Error", fmt::format("[JS] Casting Value > {}", pending_error));
                        break;
                    }
                }
                if (!pending_error.empty()) break;
            }
        } catch (const std::exception &e) {
            mbApp.logger().critical("MbDatabase", "Binding Values Failed",
                                  fmt::format("[JS] Getting Binding Values Failed: Why? {}", e.what()));
        }

        if (!pending_error.empty())
            return pushScriptQueryError(ctx, pending_code, pending_error);

        mbApp.logger().trace("MbDatabase", "Value Binding", fmt::format("[JS] soci::value binding? {}", nargs - sql_arg - 1));

        try {
            json results = json::array();
            {
                // A session the script leased may be shared with other calls.
                if (sql)
                    pinScriptCall();
                const MbScriptUnlock unlock;
                const auto conn = sql ? sql : session();
                soci::row data_row;
                soci::statement st(*conn);
                st.alloc();
                st.prepare(query);
                if (nargs >= sql_arg + 2)
                    st.bind(vals);

                bool has_rows = true;
#if MB_HAS_POSTGRESQL
                if (mbApp.dbType() == "postgresql") {
                    // SOCI runs a column-less PostgreSQL statement a second time
                    // when it is bound to a row, so ask the server first.
                    auto *backend = static_cast<soci::postgresql_statement_backend *>(st.get_backend());
                    PGresult *described = PQdescribePrepared(backend->session_.conn_,
                                                             backend->statementName_.c_str());
                    has_rows = PQresultStatus(described) != PGRES_COMMAND_OK || PQnfields(described) > 0;
                    PQclear(described);
                }
#endif
                if (!has_rows) {
                    st.define_and_bind();
                    st.execute(true);
                } else {
                    st.exchange(soci::into(data_row));
                    st.define_and_bind();
                    st.execute(); // Execute statement

                    while (st.fetch()) {
                        nlohmann::json obj = rowToJson(mbApp.dbType(), data_row);
                        results.push_back(obj);
                    }
                }
            }

            mbApp.logger().trace("MbDatabase", "Query Results", fmt::format("[JS] Results: {}", results.dump()));

            if (results.empty()) {
                // Return null
                duk_push_null(ctx);
                return 1;
            }

            // Convert nlohmann::json to JavaScript object
            std::string results_str = results.size() == 1 ? results[0].dump() : results.dump();
            duk_push_string(ctx, results_str.c_str());
            duk_json_decode(ctx, -1);
            return 1;
        } catch (const std::exception &e) {
            mbApp.logger().critical("MbDatabase", "Query Failed", fmt::format("[JS] {}", e.what()));
            return pushScriptQueryError(ctx, DUK_ERR_ERROR, e.what());
        }
    }

    std::shared_ptr<soci::session> MbDatabase::sessionJs() const {
        pinScriptCall();
        return session();
    }

    duk_ret_t MbDatabase::query(duk_context *ctx) const {
        const duk_ret_t rc = runScriptQuery(ctx, nullptr, 0);
        if (rc < 0) return raiseScriptQueryError(ctx);
        return rc;
    }

    duk_ret_t MbDatabase::queryOn(duk_context *ctx) const {
        if (duk_get_top(ctx) < 2) {
            duk_error(ctx, DUK_ERR_TYPE_ERROR, "queryOn expects a session and a query string");
            return DUK_RET_TYPE_ERROR;
        }

        duk_ret_t rc = 0;
        bool missing_session = false;
        {
            const auto sql = dukglue::types::DukType<std::shared_ptr<soci::session>>::read<
                std::shared_ptr<soci::session>>(ctx, 0);
            if (!sql) {
                missing_session = true;
            } else {
                rc = runScriptQuery(ctx, sql, 1);
            }
        }
        if (missing_session) {
            duk_error(ctx, DUK_ERR_TYPE_ERROR, "queryOn expected a database session");
            return DUK_RET_TYPE_ERROR;
        }
        if (rc < 0) return raiseScriptQueryError(ctx);
        return rc;
    }
#endif

    namespace detail {
        namespace {
            thread_local std::vector<std::string> *g_sql_query_capture = nullptr;
        }

        void setSqlQueryCapture(std::vector<std::string> *sink) noexcept {
            g_sql_query_capture = sink;
        }

        std::vector<std::string> *sqlQueryCapture() noexcept {
            return g_sql_query_capture;
        }
    } // namespace detail
} // namespace mb
