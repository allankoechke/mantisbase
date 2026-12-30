/**
 * @file database.h
 * @brief MbDatabase connection, pooling, and system table migration.
 *
 * Handles database connections, connection pooling, and provides
 * session management for executing queries. Supports SQLite (default)
 * and PostgreSQL.
 */

#ifndef DATABASE_H
#define DATABASE_H

#include <chrono>
#include <memory>
#include <optional>
#include <vector>
#include <soci/soci.h>
#include <nlohmann/json.hpp>
#include <mantisbase/core/private-impl/soci_custom_types.hpp>
#include "types.h"

#ifdef MB_SCRIPTING_ENABLED
#include <dukglue/dukglue.h>
#endif

#include "../mantisbase.h"
#include "../utils/utils.h"
#include "logger/logger.h"

namespace mb {
    using json = nlohmann::json;

    /**
     * @brief MbDatabase connection and session management.
     *
     * Handles database connections, connection pooling, and provides
     * session management for executing queries. Supports SQLite (default)
     * and PostgreSQL.
     *
     * @code
     * auto app = MantisBase::create();
     * MbDatabase& db = app->db();
     * db.connect("dbname=mantis user=postgres password=pass");
     * auto session = db.session();
     * *session << "SELECT * FROM users", soci::into(rows);
     * @endcode
     */
    class MANTISBASE_API MbDatabase {
    public:
        /**
         * @brief Construct database instance bound to an application.
         * @param app The owning application; used for config (pool size, db
         *        type, data dir, dev mode). Stored by reference and must
         *        outlive this MbDatabase.
         */
        explicit MbDatabase(const MantisBase &app);

        /**
         * @brief Destructor (disconnects from database).
         */
        ~MbDatabase();

        /**
         * @brief Connect to database and initialize connection pool.
         * @param conn_str Connection string (format depends on database type)
         *   - SQLite: path to database file or empty for default
         *   - PostgreSQL: "dbname=name host=host port=5432 user=user password=pass"
         * @return true if connection successful, false otherwise
         */
        bool connect(const std::string &conn_str);

        /** @return Active connection string passed to @ref connect. */
        [[nodiscard]] const std::string& connectionStr() const;


        /**
         * @brief Close all database connections and destroy connection pool.
         */
        void disconnect();

        /**
         * @brief Create system tables (mb_tables, mb_admins, etc.).
         * @return true if migration successful, false otherwise
         */
        [[nodiscard]] bool createSysTables() const;

        /**
         * @brief Get a database session from the connection pool.
         * @return Shared pointer to soci::session
         * @code
         * auto sql = db.session();
         * *sql << "SELECT * FROM users WHERE id = :id", soci::use(id), soci::into(row);
         * @endcode
         */
        [[nodiscard]] std::shared_ptr<soci::session> session() const;

        /**
         * Pin one pooled session and begin a transaction for a JS migration.
         * While active, @ref session returns that same session so schema DDL
         * and `db.query` share the migration transaction.
         */
        void beginMigrationTx();
        void commitMigrationTx();
        void rollbackMigrationTx();
        [[nodiscard]] bool hasMigrationSession() const;

        /**
         * @brief Get access to the underlying connection pool.
         * @return Reference to soci::connection_pool
         */
        [[nodiscard]] soci::connection_pool &connectionPool() const;

        /**
         * @brief Check if database is connected.
         * @return true if connected, false otherwise
         */
        [[nodiscard]] bool isConnected() const;

        /**
         * @brief Readiness probe: run `SELECT 1` with a short timeout.
         *
         * For SQLite this opens a dedicated connection with a short busy
         * timeout so a locked database cannot hang the probe for the pool's
         * 30s timeout. Returns `std::nullopt` when healthy, or `"database"`
         * when the check fails or times out.
         *
         * @param timeout Maximum wait for the probe (rounded up to whole
         *        seconds for SQLite busy timeout; minimum 1s).
         */
        [[nodiscard]] std::optional<std::string> readyCheck(
            std::chrono::milliseconds timeout = std::chrono::milliseconds{1000}) const;

#ifdef MB_SCRIPTING_ENABLED
        /** Lease a session for a script and keep the script lock until that call returns. */
        [[nodiscard]] std::shared_ptr<soci::session> sessionJs() const;
        duk_ret_t query(duk_context *ctx) const;
        /** Run SQL on a session already leased by a script, so begin/commit/rollback apply. */
        duk_ret_t queryOn(duk_context *ctx) const;
#endif

    private:
        /**
         * @brief Write WAL data to db file and truncate the WAL file
         */
        void writeCheckpoint() const;

        static void seedOAuthPresets(soci::session &sql);

        /**
         * Add `email_verified` to auth tables created before that column existed.
         * New auth tables already include the field. Admin accounts are left unchanged.
         */
        void migrateAuthEmailVerified(soci::session &sql) const;

        /**
         * Rewrite stored auth schemas so a `password` field typed `string` becomes
         * type `password`. Existing bcrypt hashes are left unchanged.
         */
        void migrateAuthPasswordType(soci::session &sql) const;

        /**
         * Rewrite stored schemas so a `files` field becomes `file` with `multiple: true`.
         * Column storage stays text; existing JSON arrays of filenames are left unchanged.
         */
        void migrateFilesFieldType(soci::session &sql) const;

        /**
         * Rewrite schema and field ids from `std::hash` values to portable Sqids ids.
         * Existing rows are matched by `schema.name`, then `mb_tables.id` and the stored JSON ids are updated.
         */
        void migrateStableSchemaIds(soci::session &sql) const;

#ifdef MB_SCRIPTING_ENABLED
        /** A null @p sql leases a pooled session while the script lock is released. */
        duk_ret_t runScriptQuery(duk_context *ctx, const std::shared_ptr<soci::session> &sql, int sql_arg) const;
#endif

        std::string m_connStr;
        std::unique_ptr<soci::connection_pool> m_connPool;
        const MantisBase &mbApp;
        mutable std::shared_ptr<soci::session> m_migrationSession;
    };

    /**
     * @brief Optional sink for capturing SQL text issued through @ref MbLoggerImpl.
     *
     * Used by tests (and optionally by tooling) to assert which statements ran.
     * Pass nullptr to disable capture. Capture is thread-local.
     */
    namespace detail {
        MANTISBASE_API void setSqlQueryCapture(std::vector<std::string> *sink) noexcept;
        MANTISBASE_API std::vector<std::string> *sqlQueryCapture() noexcept;
    }

    /**
     * @brief MbLogger implementation for soci, allowing us to override the default logging behaviour
     * with our own custom logger.
     */
    class MbLoggerImpl : public soci::logger_impl {
    public:
        /**
         * @brief Called before query is executed by soci, we can log the query here.
         * @param query SQL Query to be executed
         */
        void start_query(std::string const &query) override {
            last_query_ = query;
            if (auto *sink = detail::sqlQueryCapture()) {
                sink->push_back(query);
            }
            logger_impl::start_query(query);
        }

        std::string get_last_query() const override { return last_query_; }

    private:
        /**
         * @brief Obtain a pointer to the logger implementation
         * @return MbLogger implementation pointer
         */
        logger_impl *do_clone() const override {
            auto *copy = new MbLoggerImpl();
            copy->last_query_ = last_query_;
            return copy;
        }

        std::string last_query_;
    };
} // mb

#endif //DATABASE_H
