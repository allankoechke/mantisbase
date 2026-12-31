/**
 * @file mantisbase.h
 *
 * @brief The main application for mantisbase.
 *
 * Controls all other units creation, commandline parsing as well as handling application state.
 *
 * Created by allan on 16/05/2025.
 */

#ifndef MANTISBASE_APP_H
#define MANTISBASE_APP_H

#include <memory>
#include <optional>
#include <string>
#include <filesystem>
#include <chrono>
#include "export.h"
#include <argparse/argparse.hpp>

#include "core/auth.h"
#include "utils/snowflake.hpp"
#ifdef MB_SCRIPTING_ENABLED
#include <dukglue/dukglue.h>
namespace mb {
    class MbScriptingEngine;
    class MbMigrationSchemas;
    class MbScriptEntity;
}
#endif

#include "core/types.h"
#include "core/kv_store.h"

namespace mb
{
    class MbRealtimeDB;
    /**
     * @brief MantisBase entry point.
     *
     * This class handles the entrypoint to the `Mantis` world, where we can
     * set/get application flags and variables, as well as access other
     * application units. These units are:
     * - DatabaseMgr: For all database handling, @see DatabaseMgr for more information.
     * - HttpMgr: Low-level http server operation and routing. @see HttpMgr for low-level access or @see RouterMgr for a high level routing methods.
     * - LogsMgr: For logging capabilities, @see LoggingMgr for more details.
     * - RouterMgr: High level routing wrapper on top of @see HttpMgr, @see RouterMgr for more details.
     * - ValidatorMgr: A validation store using regex, @see Validator for more details.
     *
     * @note `create()` returns a `std::unique_ptr<MantisBase>` that you own.
     * Pass a `const MantisBase&` (or capture it in lambdas) to reach services
     * such as `auth()`, `entity()`, and `db()`. Types that participate in
     * request handling (`MbRequest`, `MbEntity`, `MbRouter`, `MbApiKeyMgr`,
     * etc.) inherit @ref MbAppMixin and expose `mbApp()` for the same access.
     * There is no global `instance()` accessor.
     */
    class MANTISBASE_API MantisBase
    {
    public:
        ~MantisBase();

        // Disable copying and moving
        MantisBase(const MantisBase&) = delete;
        MantisBase& operator=(const MantisBase&) = delete;
        MantisBase(MantisBase&&) = delete;
        MantisBase& operator=(MantisBase&&) = delete;

        /**
         * @brief Create class instance given cmd args passed in.
         * @see parseArgs() for expected cmd args to be passed in.
         *
         * @param argc Number of cmd args
         * @param argv Char array list
         * @return Owned application instance
         */
        static std::unique_ptr<MantisBase> create(int argc, char** argv);

        /**
         * @brief Convenience function to allow creating class instance given the
         * values needed to set up the app without any need for passing in cmd args.
         *
         * The expected values are:
         * {
         *     "db": "<db type>",
         *     "db_url": "<connection string>",
         *     "data-dir": "<path to dir>",
         *     "public-dir": "<path to dir>",
         *     "scripts-dir": "<path to dir>",
         *     "migrations-dir": "<path to dir>",
         *     "dev": true,
         *     "automigrate": true,
         *     "serve": {
         *         "port": <int value>,
         *         "host": "<host IP/addr>",
         *         "pool-size": <int value>,
         *         "skip-admin-setup": <boolean true/false>
         *     },
         *     "admins": {
         *         "add": ["<email>", "<password>"],
         *         "ls": true,
         *         "rm": "<email or id>"
         *     },
         *     "migrations": { "up": true, "down": false },
         *     "schema": { "ls": true, "rm": "<entity>", "add": "<json>", "update": { "entity": "<name>", "body": "<json>" } }
         * }
         *
         * @note All primary options above are optional, you can omit to use default values.
         * @note `admins` subcommand expects a subcommand with either the `add` or `rm`.
         * @note `serve` command can have an empty json object and the app will configure with defaults.
         *
         * @code
         * // Defaults only:
         * auto app = MantisBase::create(json::object());
         * return app->run();
         *
         * // With configuration:
         * json cfg;
         * cfg["db"] = "postgresql";
         * cfg["db_url"] = "dbname=mantis user=postgres password=12342532";
         * cfg["dev"] = true;
         * cfg["serve"] = json::object();
         * auto app = MantisBase::create(cfg);
         * auto token = app->auth().createToken({{"id", "u1"}, {"entity", "users"}});
         * return app->run();
         * @endcode
         *
         * @param config JSON Object bearing the cmd args values to be used
         * @return Owned application instance
         */
        static std::unique_ptr<MantisBase> create(const json& config = json::object());

        /**
         * @brief Start the http server and start listening for requests.
         * @return `0` if execution was okay, else a non-zero value.
         */
        [[nodiscard]] int run();

        /**
         * @brief Close the application and reset object
         * instances that are dependent on the class
         *
         * Internally, this stops running http server,
         * disconnects from the database and does any required
         * cleanup
         */
        void close();

        /**
         * @brief Quit the running application immediately.
         * @param exitCode Exit code value
         * @param reason User-friendly reason for the exit.
         * @return `exitCode` value.
         */
        int quit(const int& exitCode = 0, const std::string& reason = "Something went wrong!");

        /**
         * @brief Retrieve HTTP Listening port.
         * @return Http Listening Port.
         */
        [[nodiscard]] int port() const;
        /**
         * @brief Set a new port value for HTTP server
         * @param port New HTTP port value.
         */
        void setPort(const int& port);

        /**
         * @brief Retrieve the database pool size value.
         * @return SOCI's database pool size.
         */
        [[nodiscard]] int poolSize() const;
        void setPoolSize(const int& pool_size);

        /**
         * @brief Retrieve HTTP Server host address. For instance, a host of `127.0.0.1`, `0.0.0.0`, etc.
         * @return HTTP Server Host address.
         */
        [[nodiscard]] std::string host() const;
        /**
         * @brief Update HTTP Server host address.
         * @param host New HTTP Server host address.
         */
        void setHost(const std::string& host);

        /**
         * @brief Retrieve the public static file directory.
         * @return MantisApp public directory.
         */
        [[nodiscard]] std::string publicDir() const;
        /**
         * @brief Update HTTP server static file directory.
         * @param dir New directory path.
         */
        void setPublicDir(const std::string& dir);

        /**
         * @brief Retrieves the data directory where SQLite db and files are stored.
         * @return MantisApp data directory.
         */
        [[nodiscard]] std::string dataDir() const;
        /**
         * @brief Update the data directory for MantisApp.
         * @param dir New data directory.
         */
        void setDataDir(const std::string& dir);

        /**
         * @brief Retrieves the scripts directory where JavaScript files are stored
         * used for extending functionality in Mantis.
         *
         * @return MantisApp scripts directory.
         */
        [[nodiscard]] std::string scriptsDir() const;
        /**
         * @brief Update the scripts directory for MantisApp.
         * @param dir New scripts directory.
         */
        void setScriptsDir(const std::string& dir);

        /**
         * @brief Retrieves the templates directory where email template files are stored
         * used for sending confirmation/password reset emails.
         *
         * @return MantisApp scripts directory.
         */
        [[nodiscard]] std::string templatesDir() const;
        /**
         * @brief Update the templates directory for MantisBase.
         * @param dir New templates directory.
         */
        void setTemplatesDir(const std::string& dir);

        /**
         * @brief Retrieves the migrations directory path.
         * @return Migrations directory.
         */
        [[nodiscard]] std::string migrationsDir() const;
        /**
         * @brief Update the migrations directory path.
         * @param dir New migrations directory.
         */
        void setMigrationsDir(const std::string& dir);

        /** Whether first-boot admin setup (browser) should be skipped on serve. */
        [[nodiscard]] bool skipAdminSetup() const;
        /** Enable or disable first-boot admin setup on serve. */
        void setSkipAdminSetup(bool skip);

        /** Whether `serve --metrics` was set. `MB_METRICS` is checked separately per request. */
        [[nodiscard]] bool metricsEnabled() const;
        /** Enable process metrics for this process (`mantisbase serve --metrics`). */
        void setMetricsEnabled(bool enabled);

        /**
         * @brief Retrieves the active database type.
         * @return Selected DatabaseType enum value.
         */
        [[nodiscard]] std::string dbType() const;

        /**
         * @brief Update the active database type for Mantis.
         * @param dbType New database type (`sqlite3` or `postgresql`).
         */
        void setDbType(const std::string& dbType);
        /**
         * @brief Retrieve the JWT secret key.
         * @return JWT Secret value.
         */
        [[nodiscard]] std::string jwtSecretKey() const;

        /** @return Next Snowflake ID string for records and sessions. */
        std::string snowflakeId() const;

        /**
         * Fetch the application version
         * @return Application version
         */
        static std::string appVersion();
        /** @return Major version component from @ref appVersion(). */
        static int appMajorVersion();
        /** @return Minor version component from @ref appVersion(). */
        static int appMinorVersion();
        /** @return Patch version component from @ref appVersion(). */
        static int appPatchVersion();

        /// Get the database unit object
        [[nodiscard]] MbDatabase& db() const;

        /** @return Command-line argument parser populated during @ref create. */
        [[nodiscard]] argparse::ArgumentParser& cmd() const;

        /** @return HTTP router (route registration, schema cache, SSE manager). */
        [[nodiscard]] MbRouter& router() const;

        /** @return Application settings key-value store (`/api/v1/sys/settings`). */
        [[nodiscard]] MbKVStore& settings() const;

        /** @return MbLogger (alias of @ref logger). */
        [[nodiscard]] MbLogger& logs() const;

        /** @return Realtime change-detection worker (SQLite/PostgreSQL → SSE/WS). */
        [[nodiscard]] MbRealtimeDB& rt() const;

        /** @return File asset manager for entity upload fields. */
        [[nodiscard]] MbFilesMgr& files() const;

        /** @return Consistent SQLite snapshot and archive service. */
        [[nodiscard]] MbBackup& backup() const;

        /** @return Structured application logger. */
        [[nodiscard]] MbLogger& logger() const;

        /** @return JWT, API key, and OAuth services. */
        [[nodiscard]] MbAuth& auth() const;

        /** @return Mailer service. */
        [[nodiscard]] MbMailer& mailer() const;

        /**
         * @brief Fetch a table schema encapsulated by an `MbEntity` object from given the table name.
         * If table does not exist yet, return an emty object.
         *
         * @param entity_name Name of the table of interest
         * @return MbEntity object for the selected table
         */
        [[nodiscard]] MbEntity entity(const std::string& entity_name) const;

        /**
         * @brief Shared cached entity for `entity_name`.
         *
         * The pointer remains valid after a schema update replaces the cache
         * entry. Request handlers should hold this for the duration of the call.
         */
        [[nodiscard]] std::shared_ptr<MbEntity> entityPtr(const std::string& entity_name) const;

        /**
         * @brief Check if table schema encapsulated by an `MbEntity` object from given the table name exists.
         * If table does not exist yet, return false.
         *
         * @param entity_name Name of the table of interest
         * @return true if entity exists, false otherwise.
         */
        [[nodiscard]] bool hasEntity(const std::string& entity_name) const;

        /// Get the duktape context
#ifdef MB_SCRIPTING_ENABLED
        /** @return Duktape VM context for server-side JavaScript extensions. */
        [[nodiscard]] duk_context* ctx() const;
#endif


        /**
         * @brief Launch browser with the admin dashboard page. If all goes well, the default
         * OS browser should open (if not opened) with the admin dashboard URL.
         *
         * > Added in v0.1.6
         */
        void openBrowserOnStart() const;

        /**
         * @brief Get the server start time in std::chrono::
         *
         * @return Server start time
         */
        [[nodiscard]] std::chrono::time_point<std::chrono::steady_clock> startTime() const;

        /** @return `true` when the app was started with dev-mode flags enabled. */
        [[nodiscard]] bool isDevMode() const;

        /**
         * @return `true` when schema changes should write the next JS migration.
         *
         * CLI `--automigrate` / `--no-automigrate` wins, then the `automigrate`
         * settings key when it is a boolean, then @ref isDevMode.
         */
        [[nodiscard]] bool automigrateEnabled() const;

        /** Force automigrate on or off for this process. */
        void setAutomigrateOverride(std::optional<bool> enabled);

        /** @return `true` when scripting was disabled via CLI or environment. */
        [[nodiscard]] bool isScriptingDisabled() const;

#ifdef MB_SCRIPTING_ENABLED
        void notifyScriptRecordCreated(const std::string &entity, const std::string &recordId) const;
        void notifyScriptRecordUpdated(const std::string &entity, const std::string &recordId) const;

        /** Load a script file relative to scriptsDir (JavaScript API). */
        void loadScriptJs(const std::string &relativePath) const;

        std::string version_JSWrapper() const { return appVersion(); }
        std::string jwtSecretKey_JSWrapper() const { return jwtSecretKey(); }
        void quit_JSWrapper(int code, const std::string &msg);

        [[nodiscard]] MbDatabase *duk_db() const;
        [[nodiscard]] MbRouter *duk_router() const;
        [[nodiscard]] MbKVStore *duk_settings() const;
        [[nodiscard]] MbAuth *duk_auth() const;
        [[nodiscard]] MbFilesMgr *duk_files() const;
        [[nodiscard]] MbLogger *duk_logs() const;
        [[nodiscard]] MbRealtimeDB *duk_rt() const;
        [[nodiscard]] MbMailer *duk_mailer() const;
        [[nodiscard]] MbMigrationSchemas *duk_schemas() const;
        /** Heap handle owned by the JavaScript wrapper until that object is collected. */
        [[nodiscard]] std::shared_ptr<MbScriptEntity> duk_entity(const std::string &entity_name) const;
        [[nodiscard]] MbScriptingEngine *scripting() const { return m_scripting.get(); }
#endif

    private:
        // Factory-only construction via create().
        MantisBase();

        /**
         * @brief Run initialization actions for Mantis, ensuring all objects are initialized properly before use.
         */
        void init(int argc = 0, char* argv[] = {});

        // Private members
        void parseArgs(); ///> Parse command-line arguments
        void init_units(); ///> Initialize application units

        [[nodiscard]]
        bool ensureDirsAreCreated() const; /// Ensures we created all required directories

        [[nodiscard]] bool isCreated() const;

#ifdef MB_SCRIPTING_ENABLED
        /**
         * @brief Initialize JS engine and register Mantis functions to JS
         */
        void initJSEngine();

        /**
         * @brief Load startup `.js` file `main.mb.js` from the mantisbase
         * scripts directory.
         */
        void loadStartScript() const;

        /**
         * @brief Load and execute a passed in file path for a `.js` file.
         *
         * @param filePath File path to load and execute
         */
        void loadAndExecuteScript(const std::string& filePath) const;

        /**
         * @brief Load a script file and execute it
         *
         * @param relativePath Relative file path to be loaded.
         */
        void loadScript(const std::string& relativePath) const;
#endif

        // Store commandline args passed in, to be used in the init phase.
        std::vector<std::string> m_cmdArgs;

        // Hold state if the instance has be initialized already!
        std::atomic<bool> m_isCreated = false;

        std::string m_publicDir;
        std::string m_dataDir;
        std::string m_scriptsDir;
        std::string m_migrationsDir;
        std::string m_templatesDir;
        std::string m_dbType;

        // System uptime checkpoint
        std::chrono::time_point<std::chrono::steady_clock> m_startTime;

        int m_port = 7070;
        std::string m_host = "127.0.0.1";

        // For snowflake ID generation
        uint8_t m_zoneId = 0;
        uint8_t m_shardNo = 0;

        //
        int m_poolSize = 2;
        bool m_toStartServer = false;
        bool m_launchAdminPanel = false;
        bool m_isDevMode = false;
        std::optional<bool> m_automigrateOverride;
        bool m_skipAdminSetup = false;
        bool m_metricsEnabled = false;
        bool m_scriptingDisabled = false;

        std::unique_ptr<MbLogger> m_logger;
        std::unique_ptr<MbDatabase> m_database;
        std::unique_ptr<MbFilesMgr> m_files;
        std::unique_ptr<MbBackup> m_backup;
        std::unique_ptr<MbRealtimeDB> m_realtime;
        std::unique_ptr<MbAuth> m_auth;
        std::unique_ptr<MbRouter> m_router;
        std::unique_ptr<MbMailer> m_mailer;
        std::unique_ptr<MbKVStore> m_kvStore;
        std::unique_ptr<argparse::ArgumentParser> m_opts;
        mutable Snowflake<1534832906275L> m_snowflakeId{};
#ifdef MB_SCRIPTING_ENABLED
        std::unique_ptr<MbScriptingEngine> m_scripting;
        std::unique_ptr<MbMigrationSchemas> m_migrationSchemas;
#endif
    };
}

#endif //MANTISBASE_APP_H
