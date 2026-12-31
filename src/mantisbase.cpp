#include "../include/mantisbase/mantis.h"
#include "../include/mantisbase/utils/crypto_utils.h"
#include "../include/mantisbase/config.hpp"
#include "../include/mantisbase/core/models/entity.h"
#include "../include/mantisbase/core/kv_store.h"
#include "../include/mantisbase/core/realtime.h"

#ifdef MB_SCRIPTING_ENABLED
#include "../include/mantisbase/scripting/scripting_engine.h"
#include "../include/mantisbase/scripting/migration_schemas.h"
#include "../include/mantisbase/scripting/script_entity.h"
#endif

#include <cmrc/cmrc.hpp>
#include <fstream>
#include <memory>

#include "mantisbase/core/email.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#if defined(_MSC_VER)
#pragma comment(lib, "shell32.lib")
#endif
#else
#include <unistd.h>
#include <sys/wait.h>
#endif

namespace mb {
    MantisBase::MantisBase()
        : m_dbType("sqlite3"),
          m_startTime(std::chrono::steady_clock::now()) {
        std::cout << "mantisbase v" << appVersion() << std::endl << std::endl;
        m_logger = std::make_unique<MbLogger>(*this);
        m_snowflakeId.init(1, 1);

        // wolfSSL's Windows locks are CRITICAL_SECTIONs with no static
        // initializer. HMAC and the RNG fault if they run first. The C++
        // test harness calls this from main(); the library has to do it
        // for every other entry point.
        if (!initWolfSsl())
            logger().critical("Crypto", "wolfSSL_Init failed");
    }

    MantisBase::~MantisBase() {
#ifdef MB_SCRIPTING_ENABLED
        // Run any shutdown scripting actions before we exit
        if (m_scripting) m_scripting->fireOnServerShutdown();
        m_scripting.reset();
#endif

        close(); // Confirm all units were closed/cleared before we exit
    }

    void MantisBase::init(const int argc, char *argv[]) {
        // Set that the object was created successfully, now initializing
        m_isCreated.store(true);

        // Store cmd args into our member vector (skip when pre-built by create(json))
        if (argc > 0) {
            m_cmdArgs.clear();
            m_cmdArgs.reserve(argc);
            for (int i = 0; i < argc; ++i) {
                m_cmdArgs.emplace_back(argv[i]); // copy each string over
            }
        }

        parseArgs(); // Parse args & start units

#ifdef MB_SCRIPTING_ENABLED
        initJSEngine(); // No-op if parseArgs already started the engine
#endif
    }

    std::unique_ptr<MantisBase> MantisBase::create(const int argc, char **argv) {
        auto app = std::unique_ptr<MantisBase>(new MantisBase());
        // Initialize the app with passed in args
        app->init(argc, argv);

        // Return the instance
        return app;
    }

    std::unique_ptr<MantisBase> MantisBase::create(const json &config) {
        auto app = std::unique_ptr<MantisBase>(new MantisBase());

        // Start from a clean slate: on a create() -> close() -> create() cycle
        // (e.g. across test runs in one process) the arg vector would otherwise
        // accumulate the previous run's arguments.
        app->m_cmdArgs.clear();
        app->m_cmdArgs.emplace_back("mantisbase");

        if (config.contains("database") || config.contains("db")) {
            app->m_cmdArgs.emplace_back("--db");
            app->m_cmdArgs.push_back(config.contains("db")
                                         ? config.at("db").get<std::string>()
                                         : config.at("database").get<std::string>());
        }

        if (config.contains("connection") || config.contains("db_url")) {
            app->m_cmdArgs.emplace_back("--db-url");
            app->m_cmdArgs.push_back(config.contains("db_url")
                                         ? config.at("db_url").get<std::string>()
                                         : config.at("connection").get<std::string>());
        }

        if (config.contains("dataDir") || config.contains("data-dir")) {
            app->m_cmdArgs.emplace_back("--data-dir");
            app->m_cmdArgs.push_back(config.contains("data-dir")
                                         ? config.at("data-dir").get<std::string>()
                                         : config.at("dataDir").get<std::string>());
        }

        if (config.contains("publicDir") || config.contains("public-dir")) {
            app->m_cmdArgs.emplace_back("--public-dir");
            app->m_cmdArgs.push_back(config.contains("public-dir")
                                         ? config.at("public-dir").get<std::string>()
                                         : config.at("publicDir").get<std::string>());
        }

        if (config.contains("scriptsDir") || config.contains("scripts-dir")) {
            app->m_cmdArgs.emplace_back("--scripts-dir");
            app->m_cmdArgs.push_back(config.contains("scripts-dir")
                                         ? config.at("scripts-dir").get<std::string>()
                                         : config.at("scriptsDir").get<std::string>());
        }

        if (config.contains("migrationsDir") || config.contains("migrations-dir")) {
            app->m_cmdArgs.emplace_back("--migrations-dir");
            app->m_cmdArgs.push_back(config.contains("migrations-dir")
                                         ? config.at("migrations-dir").get<std::string>()
                                         : config.at("migrationsDir").get<std::string>());
        }

        if (config.contains("dev")) {
            app->m_cmdArgs.emplace_back("--dev");
        }

        if (config.contains("automigrate")) {
            app->m_cmdArgs.emplace_back(config.at("automigrate").get<bool>()
                                            ? "--automigrate"
                                            : "--no-automigrate");
        }

        if (config.contains("serve")) {
            app->m_cmdArgs.emplace_back("serve");
            const auto &serve = config["serve"];

            if (serve.is_object()) {
                if (serve.contains("host")) {
                    app->m_cmdArgs.emplace_back("--host");
                    app->m_cmdArgs.push_back(serve.at("host").get<std::string>());
                }

                if (serve.contains("port")) {
                    app->m_cmdArgs.emplace_back("--port");
                    app->m_cmdArgs.push_back(std::to_string(serve.at("port").get<int>()));
                }

                if (serve.contains("skip-admin-setup") && serve.at("skip-admin-setup").get<bool>()) {
                    app->m_cmdArgs.emplace_back("--skip-admin-setup");
                }

                if (serve.contains("pool-size") || serve.contains("poolSize")) {
                    app->m_cmdArgs.emplace_back("--pool-size");
                    app->m_cmdArgs.push_back(std::to_string(serve.contains("pool-size")
                                                                ? serve.at("pool-size").get<int>()
                                                                : serve.at("poolSize").get<int>()));
                }
            }
        }

        if (config.contains("admins")) {
            app->m_cmdArgs.emplace_back("admins");
            const auto &admins = config["admins"];

            if (admins.contains("add")) {
                app->m_cmdArgs.emplace_back("--add");
                if (admins["add"].is_array()) {
                    app->m_cmdArgs.push_back(admins["add"].at(0).get<std::string>());
                    app->m_cmdArgs.push_back(admins["add"].at(1).get<std::string>());
                } else if (admins["add"].is_string()) {
                    app->m_cmdArgs.push_back(admins["add"].get<std::string>());
                    if (admins.contains("password"))
                        app->m_cmdArgs.push_back(admins.at("password").get<std::string>());
                }
            } else if (admins.contains("ls") && admins["ls"].get<bool>()) {
                app->m_cmdArgs.emplace_back("--ls");
            } else if (admins.contains("rm")) {
                app->m_cmdArgs.emplace_back("--rm");
                app->m_cmdArgs.push_back(admins.at("rm").get<std::string>());
            } else {
                throw std::runtime_error(
                    "MantisBase `admins` command expects `add`, `ls`, or `rm`.");
            }
        }

        if (config.contains("migrations")) {
            app->m_cmdArgs.emplace_back("migrations");
            const auto &migrations = config["migrations"];
            if (migrations.contains("up") && migrations["up"].get<bool>())
                app->m_cmdArgs.emplace_back("--up");
            else if (migrations.contains("down") && migrations["down"].get<bool>())
                app->m_cmdArgs.emplace_back("--down");
        }

        if (config.contains("schema")) {
            app->m_cmdArgs.emplace_back("schema");
            const auto &schema = config["schema"];
            if (schema.contains("ls") && schema["ls"].get<bool>()) {
                app->m_cmdArgs.emplace_back("--ls");
            } else if (schema.contains("rm")) {
                app->m_cmdArgs.emplace_back("--rm");
                app->m_cmdArgs.push_back(schema.at("rm").get<std::string>());
            } else if (schema.contains("add")) {
                app->m_cmdArgs.emplace_back("--add");
                app->m_cmdArgs.push_back(schema.at("add").get<std::string>());
            } else if (schema.contains("update")) {
                app->m_cmdArgs.emplace_back("--update");
                app->m_cmdArgs.push_back(schema.at("update").at("entity").get<std::string>());
                app->m_cmdArgs.push_back(schema.at("update").at("body").get<std::string>());
            }
        }

        // Initialize the app with passed in args
        app->init();

        // Return the instance
        return app;
    }

    void MantisBase::init_units() {
        if (!ensureDirsAreCreated())
            quit(-1, "Failed to create database directories!");

        // Create instance objects
        m_database = std::make_unique<MbDatabase>(*this); // depends on log()
        m_realtime = std::make_unique<MbRealtimeDB>(*this); // depends on db()
        m_router = std::make_unique<MbRouter>(*this); // depends on db() & http()
        m_mailer = std::make_unique<MbMailer>(*this);
        m_kvStore = std::make_unique<MbKVStore>(*this); // depends on db(), router() & http()
        m_opts = std::make_unique<argparse::ArgumentParser>();
        m_files = std::make_unique<MbFilesMgr>(*this);
        m_backup = std::make_unique<MbBackup>(*this);
        m_auth = std::make_unique<MbAuth>(*this);
    }

    int MantisBase::quit(const int &exitCode, const std::string &reason) {
        // Stop server if running
        close();

        if (exitCode != 0)
            logger().critical(std::to_string(exitCode), reason);

        std::exit(exitCode);
    }

    void MantisBase::close() {
        // Already closed, nothing to do
        if (!isCreated()) {
            return;
        }

        logger().trace("Core", "Closing Units");
#ifdef MB_SCRIPTING_ENABLED
        // Queued record hooks still need the units below.
        if (m_scripting) m_scripting->stopRecordHooks();
#endif
        try {
            // Join any snapshot thread before the database closes.
            if (m_backup) m_backup.reset();

            // Reset MbAuth object
            if (m_auth) m_auth.reset();

            // Reset files manager
            if (m_files) m_files.reset();

            // Reset argument parser
            if (m_opts) m_opts.reset();

            // Reset KV Store
            if (m_kvStore) m_kvStore.reset();

            // Reset router object
            if (m_router) {
                m_router->close();
                m_router.reset();
                logger().trace("MbRouter", "MbRouter stopped");
            }

            // Reset realtime db & worker
            if (m_realtime) {
                m_realtime->stopWorker();
                m_realtime.reset();
            }

            // Reset database object
            if (m_database) {
                m_database->disconnect();
                m_database.reset();
            }

            logger().trace("Close", "MantisBase Units Reset Completed!");
        } catch (const std::exception &e) {
            std::cerr << "Error during reset: " << e.what() << std::endl;
        }

        // Reset created flag
        m_isCreated.store(false);

        // Drain queued log rows before later logs are dropped.
        logger().flush();
        MbLogger::isDbInitialized.store(false);
        logger().debug("Core", "Shutdown Complete");
    }

    int MantisBase::run() {
        // Set server start time
        m_startTime = std::chrono::steady_clock::now();

#ifdef MB_SCRIPTING_ENABLED
        // Load start script for Mantis
        if (m_scripting) {
            m_scripting->loadStartScript();
            m_scripting->fireOnServerStart();
        }
#endif

        // If server command is explicitly passed in, start listening,
        // else, exit!
        if (m_toStartServer) {
            // Fail closed: never serve traffic in production with an unset/blank
            // JWT secret. Otherwise token signing would fall back to a shipped
            // default and anyone could forge admin/user tokens. Development mode
            // is allowed to run with an insecure, clearly-marked default.
            if (const auto secret = getEnvOrDefault("MB_JWT_SECRET", std::string{}); secret.empty()) {
                if (!m_isDevMode) {
                    logger().critical(
                        "Config",
                        "MB_JWT_SECRET is not set. Refusing to start the server without a "
                        "signing key in production. \n\t-> Set MB_JWT_SECRET to a strong, secret "
                        "value, or pass --dev for local development.");
                    return quit(1, "MB_JWT_SECRET not set");
                }

                logger().warn(
                    "Config",
                    "MB_JWT_SECRET is not set; using an insecure development-only default. "
                    "Do NOT use this in production — set MB_JWT_SECRET.");
            }

            if (!m_router->listen())
                return 500;
        }

        return 0;
    }

    MbDatabase &MantisBase::db() const {
        if (!isCreated()) {
            throw MbException(500, "DB is not created!");
        }

        return *m_database;
    }

    argparse::ArgumentParser &MantisBase::cmd() const {
        return *m_opts;
    }

    MbRouter &MantisBase::router() const {
        if (!isCreated()) {
            throw MbException(500, "Router is not created!");
        }

        return *m_router;
    }

    MbKVStore &MantisBase::settings() const {
        if (!isCreated()) {
            throw MbException(500, "KV Store is not created!");
        }

        return *m_kvStore;
    }

    MbLogger &MantisBase::logs() const {
        return *m_logger;
    }

    MbRealtimeDB &MantisBase::rt() const {
        if (!isCreated()) {
            throw MbException(500, "Rt Db is not created!");
        }

        return *m_realtime;
    }

    MbFilesMgr &MantisBase::files() const {
        if (!isCreated()) {
            throw MbException(500, "File Mgr is not created!");
        }

        return *m_files;
    }

    MbBackup &MantisBase::backup() const {
        if (!isCreated()) {
            throw MbException(500, "Backup Mgr is not created!");
        }

        return *m_backup;
    }

    MbLogger &MantisBase::logger() const {
        return *m_logger;
    }

    MbAuth &MantisBase::auth() const {
        if (!isCreated()) {
            throw MbException(500, "Auth Mgr is not created!");
        }

        return *m_auth;
    }


    MbMailer& MantisBase::mailer() const {
        if (!isCreated()) {
            throw MbException(500, "Mailer is not created!");
        }

        return *m_mailer;
    }

    MbEntity MantisBase::entity(const std::string &entity_name) const {
        if (!MbEntitySchema::isValidEntityName(entity_name))
            throw MbException(400,
                                  std::format("Invalid entity name `{}` provided.", entity_name));

        // Get schema cache from db, check if we have this data, return data if available
        auto entity_obj = m_router->schemaCacheEntity(entity_name);
        return entity_obj;
    }

    std::shared_ptr<MbEntity> MantisBase::entityPtr(const std::string &entity_name) const {
        if (!MbEntitySchema::isValidEntityName(entity_name))
            throw MbException(400,
                                  std::format("Invalid entity name `{}` provided.", entity_name));

        return m_router->schemaCacheEntityPtr(entity_name);
    }

    bool MantisBase::hasEntity(const std::string &entity_name) const {
        return m_router->hasSchemaCache(entity_name);
    }

#ifdef MB_SCRIPTING_ENABLED
    duk_context *MantisBase::ctx() const {
        return m_scripting ? m_scripting->ctx() : nullptr;
    }

    bool MantisBase::isScriptingDisabled() const {
        return m_scriptingDisabled;
    }

    void MantisBase::notifyScriptRecordCreated(const std::string &entity,
                                               const std::string &recordId) const {
        if (m_scripting) {
            m_scripting->fireOnRecordCreated(entity, recordId);
        }
    }

    void MantisBase::notifyScriptRecordUpdated(const std::string &entity,
                                               const std::string &recordId) const {
        if (m_scripting) {
            m_scripting->fireOnRecordUpdated(entity, recordId);
        }
    }
#endif

    void MantisBase::openBrowserOnStart() const {
        if (getEnvOrDefault("MB_DISABLE_ADMIN_ON_FIRST_BOOT", "0") == "1") return;

        std::cout << std::endl;

        try {
            const auto s_acc = entity("mb_service_acc");
            auto record = s_acc.create({});

            nlohmann::json claims;
            claims["id"] = record["id"];
            claims["entity"] = "mb_service_acc";

            const auto token = m_auth->createToken(claims, 30 * 60);

            const std::string url = std::format("http://localhost:{}/mb/setup?token={}", m_port, token);
            // The setup URL carries a live 30-minute service-account token, so keep it out
            // of the persisted log store and print it to the console only, where it is still
            // needed for headless first-boot setup.
            std::cout << "\tOpen this link to set up the first admin user (valid 30 mins):"
                    << std::endl << "\t" << url << std::endl;
            logger().info("Admin Setup",
                          fmt::format("Admin setup link printed to the console (token redacted from logs). "
                                      "Token valid for 30mins only.\n\t— http://localhost:{}/mb/setup?token=<redacted>"
                                      "\n\t— Alternatively use mantisbase admins --add <email> <password>\n",
                                      m_port));

#ifdef _WIN32
            auto launch_result = reinterpret_cast<intptr_t>(
                ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            if (launch_result <= 32) {
                logger().warn("Browser Open Failed",
                              fmt::format("Could not open browser, ShellExecute result: {}", launch_result));
            }
#elif __APPLE__
            pid_t pid = fork();
            if (pid == 0) {
                execlp("open", "open", url.c_str(), nullptr);
                _exit(127);
            } else if (pid < 0) {
                logger().warn("Browser Open Failed", "fork() failed when trying to open browser");
            } else {
                waitpid(pid, nullptr, 0);
            }
#elif __linux__
            pid_t pid = fork();
            if (pid == 0) {
                execlp("xdg-open", "xdg-open", url.c_str(), nullptr);
                _exit(127);
            } else if (pid < 0) {
                logger().warn("Browser Open Failed", "fork() failed when trying to open browser");
            } else {
                waitpid(pid, nullptr, 0);
            }
#else
            logger().critical("Unsupported Platform", "Unsupported platform");
#endif
        } catch (const std::exception &e) {
            logger().critical("Admin Dashboard Failed",
                              fmt::format("Failed to spin admin dashboard\n\t— {}", e.what()));
        }

        std::cout << std::endl;
    }

    std::chrono::time_point<std::chrono::steady_clock> MantisBase::startTime() const {
        return m_startTime;
    }

    bool MantisBase::isDevMode() const {
        return m_isDevMode;
    }

    bool MantisBase::automigrateEnabled() const {
        if (m_automigrateOverride.has_value())
            return m_automigrateOverride.value();

        if (m_kvStore) {
            const auto &cfg = m_kvStore->configs();
            if (cfg.contains("automigrate") && cfg["automigrate"].is_boolean())
                return cfg["automigrate"].get<bool>();
        }

        return m_isDevMode;
    }

    void MantisBase::setAutomigrateOverride(const std::optional<bool> enabled) {
        m_automigrateOverride = enabled;
    }

    void MantisBase::setDbType(const std::string &dbType) {
        if (dbType == "sqlite3" || dbType == "postgresql") {
            m_dbType = dbType;
            return;
        }

        throw MbException(500, "Expected database type of either `sqlite3` or `postgresql` but got `" + dbType + "`.");
    }

    std::string MantisBase::jwtSecretKey() const {
        // Prefer an explicitly configured secret. In production the server
        // refuses to start when this is unset (see MantisBase::run()), so we
        // never sign tokens with a shipped default.
        if (auto secret = getEnvOrDefault("MB_JWT_SECRET", std::string{}); !secret.empty())
            return secret;

        // Development-only fallback. Reaching this in production would mean the
        // startup guard was bypassed, so fail loudly rather than emit a token
        // signed with a well-known key.
        if (isDevMode())
            return "mb-insecure-dev-secret-do-not-use-in-production";

        throw MbException(500, "MB_JWT_SECRET env var is not configured");
    }

    std::string MantisBase::snowflakeId() const {
        return std::to_string(m_snowflakeId.nextID());
    }

    std::string MantisBase::appVersion() {
        return getVersionString();
    }

    int MantisBase::appMinorVersion() {
        return MB_VERSION_MINOR;
    }

    int MantisBase::appMajorVersion() {
        return MB_VERSION_MAJOR;
    }

    int MantisBase::appPatchVersion() {
        return MB_VERSION_PATCH;
    }

    std::string MantisBase::dbType() const {
        return m_dbType;
    }

    int MantisBase::port() const {
        return m_port;
    }

    void MantisBase::setPort(const int &port) {
        if (port < 0 || port > 65535)
            return;

        m_port = port;
        logger().debug("Server Configuration", fmt::format("Setting Server Port to {}", port));
    }

    std::string MantisBase::host() const {
        return m_host;
    }

    void MantisBase::setHost(const std::string &host) {
        if (host.empty())
            return;

        m_host = host;
        logger().debug("Config", fmt::format("Setting Server Host to {}", host));
    }

    int MantisBase::poolSize() const {
        return m_poolSize;
    }

    void MantisBase::setPoolSize(const int &pool_size) {
        if (pool_size <= 0)
            return;

        m_poolSize = pool_size;
    }

    std::string MantisBase::publicDir() const {
        return m_publicDir;
    }

    void MantisBase::setPublicDir(const std::string &dir) {
        if (dir.empty())
            return;

        m_publicDir = dir;
    }

    std::string MantisBase::dataDir() const {
        return m_dataDir;
    }

    void MantisBase::setDataDir(const std::string &dir) {
        if (dir.empty())
            return;

        m_dataDir = dir;
    }

    std::string MantisBase::scriptsDir() const {
        return m_scriptsDir;
    }

    void MantisBase::setScriptsDir(const std::string &dir) {
        if (dir.empty())
            return;

        m_scriptsDir = dir;
    }

    std::string MantisBase::templatesDir() const {
        return m_templatesDir;
    }

    void MantisBase::setTemplatesDir(const std::string &dir) {
        if (dir.empty())
            return;

        m_templatesDir = dir;
    }

    std::string MantisBase::migrationsDir() const {
        return m_migrationsDir;
    }

    void MantisBase::setMigrationsDir(const std::string &dir) {
        if (dir.empty())
            return;

        m_migrationsDir = dir;
    }

    bool MantisBase::skipAdminSetup() const {
        if (m_skipAdminSetup)
            return true;

        return getEnvOrDefault("MB_SKIP_ADMIN_SETUP", "0") == "1";
    }

    void MantisBase::setSkipAdminSetup(const bool skip) {
        m_skipAdminSetup = skip;
    }

    bool MantisBase::metricsEnabled() const {
        return m_metricsEnabled;
    }

    void MantisBase::setMetricsEnabled(const bool enabled) {
        m_metricsEnabled = enabled;
    }

    inline bool MantisBase::ensureDirsAreCreated() const {
        // Data Directory
        if (!createDirs(resolvePath(m_dataDir)))
            return false;

        if (!createDirs(resolvePath(m_publicDir)))
            return false;

        if (!createDirs(resolvePath(m_scriptsDir)))
            return false;

        if (!createDirs(resolvePath(m_migrationsDir)))
            return false;

        return true;
    }

#ifdef MB_SCRIPTING_ENABLED
    void MantisBase::initJSEngine() {
        if (m_scripting)
            return;
        m_migrationSchemas = std::make_unique<MbMigrationSchemas>(*this);
        m_scripting = std::make_unique<MbScriptingEngine>(*this);
        m_scripting->init();
    }

    void MantisBase::loadStartScript() const {
        if (m_scripting) {
            m_scripting->loadStartScript();
        }
    }

    void MantisBase::loadAndExecuteScript(const std::string &filePath) const {
        if (m_scripting) {
            m_scripting->loadScript(filePath);
        }
    }

    void MantisBase::loadScript(const std::string &relativePath) const {
        if (m_scripting) {
            m_scripting->loadScript(relativePath);
        }
    }

    void MantisBase::quit_JSWrapper(const int code, const std::string &msg) {
        quit(code, msg);
    }

    MbDatabase *MantisBase::duk_db() const {
        return m_database.get();
    }

    MbRouter *MantisBase::duk_router() const {
        return m_router.get();
    }

    MbKVStore *MantisBase::duk_settings() const {
        return m_kvStore.get();
    }

    MbAuth *MantisBase::duk_auth() const {
        return m_auth.get();
    }

    MbFilesMgr *MantisBase::duk_files() const {
        return m_files.get();
    }

    MbLogger *MantisBase::duk_logs() const {
        return m_logger.get();
    }

    MbRealtimeDB *MantisBase::duk_rt() const {
        return m_realtime.get();
    }

    MbMailer *MantisBase::duk_mailer() const {
        return m_mailer.get();
    }

    MbMigrationSchemas *MantisBase::duk_schemas() const {
        return m_migrationSchemas.get();
    }

    std::shared_ptr<MbScriptEntity> MantisBase::duk_entity(const std::string &entity_name) const {
        (void) entity(entity_name);
        // dukglue keeps the wrapper, and the methods it calls, keyed by this
        // address. A thread-local handle died with the request thread while the
        // wrapper could still be reached from a later call.
        return std::make_shared<MbScriptEntity>(*this, entity_name);
    }

    void MantisBase::loadScriptJs(const std::string &relativePath) const {
        if (m_scripting) {
            m_scripting->loadScript(relativePath);
        }
    }
#endif
}
