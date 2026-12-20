//
// Created by codeart on 10/11/2025.
//

#include "../include/mantisbase/mantisbase.h"
#include "../include/mantisbase/core/logger/logger.h"
#include "../include/mantisbase/mantis.h"

#include <argparse/argparse.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <exception>

#include "mantisbase/core/realtime.h"
#include "mantisbase/core/migrations.h"
#include "mantisbase/core/update.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/models/validators.h"

namespace mb {
    namespace {
        MbLogLevel logLevelFromString(std::string level) {
            toLowerCase(level);
            if (level == "trace") return MbLogLevel::TRACE;
            if (level == "debug") return MbLogLevel::DEBUG;
            if (level == "info") return MbLogLevel::INFO;
            if (level == "warn" || level == "warning") return MbLogLevel::WARN;
            if (level == "critical" || level == "error") return MbLogLevel::CRITICAL;
            throw MbException(400, std::format("Unsupported log level `{}`", level));
        }

        std::string resolveDbType(const std::optional<std::string> &cli_db) {
            const auto env_db = getEnvOrDefault("MB_DATABASE_TYPE", "");
            const auto db = !env_db.empty() ? env_db : cli_db.value_or("sqlite3");
            std::string normalized = db;
            toLowerCase(normalized);

            if (normalized == "sqlite" || normalized == "sqlite3")
                return "sqlite3";
            if (normalized == "psql" || normalized == "postgresql" || normalized == "postgres")
                return "postgresql";

            throw MbException(500, std::format("Backend Database `{}` is unsupported!", db));
        }

        std::string resolveDbUrl(const std::optional<std::string> &cli_url) {
            const auto env_url = getEnvOrDefault("MB_DATABASE_URL", "");
            return !env_url.empty() ? env_url : cli_url.value_or("");
        }

        void expandAdminAddFromEnv(std::vector<std::string> &args) {
            for (size_t i = 0; i + 1 < args.size(); ++i) {
                if (args[i] != "admins" || args[i + 1] != "--add")
                    continue;

                const bool has_email = i + 2 < args.size() && !args[i + 2].starts_with('-');
                if (has_email)
                    break;

                const auto email = getEnvOrDefault("MB_DEFAULT_ADMIN_EMAIL", "");
                const auto password = getEnvOrDefault("MB_DEFAULT_ADMIN_PASSWORD", "");
                if (email.empty() || password.empty()) {
                    throw MbException(400, "admins --add requires email/password arguments or "
                                          "MB_DEFAULT_ADMIN_EMAIL/MB_DEFAULT_ADMIN_PASSWORD env vars.");
                }

                args.insert(args.begin() + static_cast<std::ptrdiff_t>(i + 2), {email, password});
                break;
            }
        }

        std::pair<json, std::string> loadJsonInput(const std::string &value) {
            if (const fs::path path = value; fs::exists(path) && fs::is_regular_file(path)) {
                std::ifstream file(path);
                if (!file.is_open())
                    throw MbException(400, std::format("Could not open JSON file `{}`", value));

                try {
                    json body;
                    file >> body;
                    return make_pair(body, "");
                } catch (const std::exception &e) {
                    return make_pair(json::object(), e.what());
                }
            }

            return tryParseJsonStr(value);
        }

        std::string schemaIdFromNameOrId(const std::string &entity_name_or_id) {
            if (entity_name_or_id.starts_with("mbt_"))
                return entity_name_or_id;

            if (!MbEntitySchema::isValidEntityName(entity_name_or_id))
                throw MbException(400, std::format("Invalid entity name `{}`", entity_name_or_id));

            return MbEntitySchema::genEntityId(entity_name_or_id);
        }

        void printSchemaList(MantisBase &app) {
            const auto tables = MbEntitySchema::listTables(app);
            std::cout << std::left
                    << std::setw(24) << "NAME"
                    << std::setw(10) << "TYPE"
                    << std::setw(8) << "SYSTEM"
                    << std::setw(8) << "HAS_API"
                    << "ID"
                    << std::endl;

            for (const auto &row: tables) {
                const auto &schema = row.at("schema");
                std::cout << std::left
                        << std::setw(24) << schema.value("name", "")
                        << std::setw(10) << schema.value("type", "")
                        << std::setw(8) << (schema.value("system", false) ? "true" : "false")
                        << std::setw(8) << (schema.value("has_api", true) ? "true" : "false")
                        << row.at("id").get<std::string>()
                        << std::endl;
            }
        }

        void runMigrationsUp(MantisBase &app) {
            applyMigrationsUp(app);
        }

        void runMigrationsDown(MantisBase &app, const std::string &id) {
            applyMigrationsDown(app, id);
        }

        int countExclusiveFlags(const std::initializer_list<bool> flags) {
            return static_cast<int>(std::ranges::count(flags, true));
        }

        void runMigrateDump(MantisBase &app, const std::string &output_path) {
            fs::path dump_path(output_path);

            const auto tables = MbEntitySchema::listTables(app);
            json dump = json::array();

            for (const auto &row: tables) {
                const auto &schema = row.at("schema");
                if (schema.value("system", false))
                    continue;

                dump.push_back({
                    {"schema", schema}
                });
            }

            std::ofstream out(dump_path);
            if (!out.is_open())
                throw MbException(500,
                    std::format("Could not open output file `{}` for migration dump", dump_path.string()));

            out << dump.dump(2);
            out.close();

            app.logger().info("Migrate", fmt::format("Dumped {} entity schemas to `{}`",
                                                     dump.size(), output_path));
        }

        void runMigrateUp(MantisBase &app, const std::string &input_path) {
            const fs::path path = input_path;
            if (!fs::exists(path) || !fs::is_regular_file(path))
                throw MbException(400, std::format("Dump file `{}` does not exist", input_path));

            std::ifstream in(path);
            if (!in.is_open())
                throw MbException(500, std::format("Could not open dump file `{}`", input_path));

            json dump;
            in >> dump;
            in.close();

            if (!dump.is_array())
                throw MbException(400, "Dump file must contain a JSON array");

            // Separate base/auth entities from view entities for dependency ordering
            std::vector<json> base_entities;
            std::vector<json> view_entities;

            for (const auto &entry: dump) {
                if (!entry.contains("schema"))
                    throw MbException(400, "Each dump entry must contain a `schema` key");

                const auto &schema = entry.at("schema");
                const auto type = schema.value("type", "base");
                if (type == "view")
                    view_entities.push_back(schema);
                else
                    base_entities.push_back(schema);
            }

            int restored = 0;

            // Restore base/auth entities first
            for (const auto &schema: base_entities) {
                const auto name = schema.value("name", "");
                if (MbEntitySchema::tableExists(app, name)) {
                    app.logger().info("Migrate", fmt::format("Skipping existing entity `{}`", name));
                    continue;
                }

                const auto eSchema = MbEntitySchema::fromSchema(app, schema);
                if (const auto err = eSchema.validate(); err.has_value())
                    throw MbException(400, std::format("Validation failed for `{}`: {}", name, err.value()));

                MbEntitySchema::createTable(eSchema);
                app.logger().info("Migrate", fmt::format("Restored entity `{}`", name));
                ++restored;
            }

            // Then restore view entities
            for (const auto &schema: view_entities) {
                const auto name = schema.value("name", "");
                if (MbEntitySchema::tableExists(app, name)) {
                    app.logger().info("Migrate", fmt::format("Skipping existing entity `{}`", name));
                    continue;
                }

                const auto eSchema = MbEntitySchema::fromSchema(app, schema);
                if (const auto err = eSchema.validate(); err.has_value())
                    throw MbException(400, std::format("Validation failed for `{}`: {}", name, err.value()));

                MbEntitySchema::createTable(eSchema);
                app.logger().info("Migrate", fmt::format("Restored view entity `{}`", name));
                ++restored;
            }

            app.logger().info("Migrate", fmt::format("Restored {} entity schemas from `{}`",
                                                     restored, input_path));
        }
    }

    void MantisBase::parseArgs() {
        expandAdminAddFromEnv(m_cmdArgs);

        argparse::ArgumentParser program("mantisbase", appVersion());
        program.add_description("MantisBase backend CLI");

        program.add_argument("--migrations-dir", "--migrationsDir")
                .nargs(1)
                .metavar("PATH")
                .help("Migrations directory (default: ./migrations)");
        program.add_argument("--data-dir", "--dataDir")
                .nargs(1)
                .metavar("PATH")
                .help("Data directory (default: ./data)");
        program.add_argument("--public-dir", "--publicDir")
                .nargs(1)
                .metavar("PATH")
                .help("Static files directory (default: ./public)");
        program.add_argument("--scripts-dir", "--scriptsDir")
                .nargs(1)
                .metavar("PATH")
                .help("JavaScript scripts directory (default: ./scripts)");
        program.add_argument("--templates-dir", "--templatesDir")
                .nargs(1)
                .metavar("PATH")
                .help("Email templates directory (default: ./templates)");
        program.add_argument("--dev")
                .flag()
                .help("Enable verbose development logging (overridden by MB_LOG_LEVEL)");
        program.add_argument("--automigrate")
                .flag()
                .help("Write a JS migration after each schema change (default on with --dev)");
        program.add_argument("--no-automigrate")
                .flag()
                .help("Disable writing migrations after schema changes");
#ifdef MB_SCRIPTING_ENABLED
        program.add_argument("--disable-scripting", "--no-scripting")
                .flag()
                .help("Disable JavaScript scripting at runtime (also MB_SCRIPTING_DISABLED=1)");
#endif
        program.add_argument("--db")
                .nargs(1)
                .metavar("TYPE")
                .help("Database type: sqlite3, postgresql (overridden by MB_DATABASE_TYPE)");
        program.add_argument("--db-url")
                .nargs(1)
                .metavar("URL")
                .help("Database connection URL (overridden by MB_DATABASE_URL)");

        argparse::ArgumentParser serve_command("serve");
        serve_command.add_description("Start the HTTP server");
        serve_command.add_argument("--host")
                .default_value(std::string("0.0.0.0"))
                .help("Server host address (default: 0.0.0.0)");
        serve_command.add_argument("--port")
                .default_value(7070)
                .scan<'i', int>()
                .help("Server port (default: 7070)");
        serve_command.add_argument("--skip-admin-setup")
                .flag()
                .help("Skip first-boot admin browser setup (also MB_SKIP_ADMIN_SETUP=1)");
        serve_command.add_argument("--metrics")
                .flag()
                .help("Expose GET /api/v1/metrics (also MB_METRICS=1). Off by default.");
        serve_command.add_argument("--pool-size", "--poolSize")
                .scan<'i', int>()
                .help("Database connection pool size (default: 4 for sqlite3, 10 for postgresql)");

        // `mantisbase admin` subcommand
        argparse::ArgumentParser admins_command("admins");
        admins_command.add_description("Manage admin accounts");
        admins_command.add_argument("--add")
                .nargs(2)
                .help(
                    "Add admin account (or use MB_DEFAULT_ADMIN_EMAIL/PASSWORD with `--add` alone via env expansion)");
        admins_command.add_argument("--ls")
                .flag()
                .help("List admin accounts");
        admins_command.add_argument("--rm")
                .nargs(1)
                .metavar("IDENTIFIER")
                .help("Remove admin by email or id");

        // `mantisbase schema [OPTIONS]` subcommand
        argparse::ArgumentParser schema_command("schema");
        schema_command.add_description("Manage entity schemas");
        schema_command.add_argument("--ls")
                .flag()
                .help("List entity schemas");
        schema_command.add_argument("--rm")
                .nargs(1)
                .metavar("ENTITY")
                .help("Remove an entity schema");
        schema_command.add_argument("--add")
                .nargs(1)
                .metavar("JSON_OR_FILE")
                .help("Create schema from JSON string or file path");
        schema_command.add_argument("--update")
                .nargs(2)
                .help("Update schema from JSON string or file path");

        // `mantisbase migrate [subcommand]`
        argparse::ArgumentParser migrate_schema_command("schema");
        migrate_schema_command.add_description("Dump or restore entity schema");
        migrate_schema_command.add_argument("--to")
                .nargs(1)
                .metavar("FILE")
                .help("Dump all entity schemas to a JSON file");
        migrate_schema_command.add_argument("--from")
                .nargs(1)
                .metavar("FILE")
                .help("Restore entity schemas from a JSON dump file");

        argparse::ArgumentParser migrate_diff_command("diff");
        migrate_diff_command.add_description("Write the next JS migration from the live schema");
        migrate_diff_command.add_argument("--name")
                .nargs(1)
                .metavar("STEM")
                .help("Filename stem after the numeric prefix (default: diff)");
        migrate_diff_command.add_argument("--from")
                .nargs(1)
                .metavar("FILE")
                .help("Previous schema snapshot JSON (default: migrations/.mb_schema_snapshot.json)");
        migrate_diff_command.add_argument("--allow-destructive")
                .flag()
                .help("Allow dropping entities or fields in the generated migration");

        // `mantisbase migrate apply [--up/--down]`
        argparse::ArgumentParser migrations_command("apply");
        migrations_command.add_description("Apply or rollback database migrations");
        migrations_command.add_argument("--up")
                .flag()
                .help("Apply pending JS migrations from the migrations directory");
        migrations_command.add_argument("--down")
                .flag()
                .help("Rollback the last applied migration, or --id when given");
        migrations_command.add_argument("--id")
                .nargs(1)
                .metavar("ID")
                .help("Migration id (filename or stem) to roll back with --down");

        // `mantisbase migrate [subcommand]`
        argparse::ArgumentParser migrate_command("migrate");
        migrate_command.add_description("Handle migration and schema ops");

        // Migrate subcommand parsers
        migrate_command.add_subparser(migrations_command);
        migrate_command.add_subparser(migrate_schema_command);
        migrate_command.add_subparser(migrate_diff_command);

        argparse::ArgumentParser backup_command("backup");
        backup_command.add_description("Write a consistent snapshot of the data directory");
        backup_command.add_argument("--out")
                .required()
                .nargs(1)
                .metavar("FILE")
                .help("Zip archive to write");
        backup_command.add_argument("--with-logs")
                .flag()
                .help("Include mantis_logs.db in the archive");
        backup_command.add_argument("--no-files")
                .flag()
                .help("Omit uploaded files under data/files");

        argparse::ArgumentParser update_command("update");
        update_command.add_description("Check GitHub Releases and replace this binary");
        update_command.add_argument("--check")
                .flag()
                .help("Only report whether a newer release exists");
        update_command.add_argument("--pre")
                .flag()
                .help("Include GitHub pre-releases");
        update_command.add_argument("--force")
                .flag()
                .help("Download and replace even when the current version is not older");
        update_command.add_argument("--yes")
                .flag()
                .help("Apply without a confirmation prompt");
        update_command.add_argument("--json")
                .flag()
                .help("Print machine-readable JSON");
        update_command.add_argument("--target")
                .nargs(1)
                .metavar("PATH")
                .help("Replace this file instead of the running executable");

        // Program sub parsers
        program.add_subparser(serve_command);
        program.add_subparser(admins_command);
        program.add_subparser(schema_command);
        program.add_subparser(migrate_command);
        program.add_subparser(backup_command);
        program.add_subparser(update_command);

        try {
            std::vector<const char *> argv;
            argv.reserve(m_cmdArgs.size());
            for (const auto &arg: m_cmdArgs)
                argv.push_back(arg.c_str());

            program.parse_args(static_cast<int>(argv.size()), argv.data());
        } catch (const std::exception &err) {
            std::cerr << std::endl << err.what() << std::endl;
            std::cout << program << std::endl;
            quit(500, err.what());
        }

        if (program.is_subcommand_used("update")) {
            UpdateOptions options;
            options.check_only = update_command.get<bool>("--check");
            options.include_prerelease = update_command.get<bool>("--pre");
            options.force = update_command.get<bool>("--force");
            options.assume_yes = update_command.get<bool>("--yes");
            options.json_output = update_command.get<bool>("--json");
            if (update_command.is_used("--target"))
                options.executable = update_command.get<std::string>("--target");
            try {
                quit(runUpdateCommand(options), "");
            } catch (const MbException &e) {
                quit(e.code() > 0 ? e.code() : 1, e.what());
            } catch (const std::exception &e) {
                quit(1, e.what());
            }
        }

        std::string db_type;
        try {
            db_type = resolveDbType(program.present<std::string>("--db"));
        } catch (const MbException &e) {
            quit(e.code(), e.what());
        }
        const auto conn_string = resolveDbUrl(program.present<std::string>("--db-url"));
        const auto _dataDir = program.present<std::string>("--data-dir").value_or("data");
        const auto _pubDir = program.present<std::string>("--public-dir").value_or("public");
        const auto _scriptsDir = program.present<std::string>("--scripts-dir").value_or("scripts");
        const auto _migrationsDir = program.present<std::string>("--migrations-dir").value_or("migrations");
        const auto _templatesDir = program.present<std::string>("--templates-dir").value_or("templates");
        const auto dev_flag = program.get<bool>("--dev");
        const auto automigrate_on = program.get<bool>("--automigrate");
        const auto automigrate_off = program.get<bool>("--no-automigrate");
        if (automigrate_on && automigrate_off)
            quit(400, "Use only one of --automigrate or --no-automigrate.");
        if (automigrate_on)
            setAutomigrateOverride(true);
        else if (automigrate_off)
            setAutomigrateOverride(false);
#ifdef MB_SCRIPTING_ENABLED
        m_scriptingDisabled = program.get<bool>("--disable-scripting");
#endif

        const auto env_level = getEnvOrDefault("MB_LOG_LEVEL", "");
        if (!env_level.empty()) {
            MbLogger::setLogLevel(logLevelFromString(env_level));
            const auto level = logLevelFromString(env_level);
            if (level == MbLogLevel::TRACE || level == MbLogLevel::DEBUG)
                m_isDevMode = true;
        } else if (dev_flag) {
            MbLogger::setLogLevel(MbLogLevel::TRACE);
            m_isDevMode = true;
        }

        const auto pub_dir = dirFromPath(_pubDir);
        setPublicDir(pub_dir.empty() ? dirFromPath("public") : pub_dir);

        const auto data_dir = dirFromPath(_dataDir);
        setDataDir(data_dir.empty() ? dirFromPath("data") : data_dir);

        const auto scripts_dir = dirFromPath(_scriptsDir);
        setScriptsDir(scripts_dir.empty() ? dirFromPath("scripts") : scripts_dir);

        const auto migrations_dir = dirFromPath(_migrationsDir);
        setMigrationsDir(migrations_dir.empty() ? dirFromPath("migrations") : migrations_dir);

        const auto templates_dir = dirFromPath(_templatesDir);
        setTemplatesDir(templates_dir.empty() ? dirFromPath("templates") : templates_dir);

        // Start logger database thread
        logger().initDb(dataDir());

        // Initialize all modules and start them
        init_units();

        // Set database type
        setDbType(db_type);

        // Set pool size for the db pool
        int pool_size = m_dbType == "sqlite3" ? 4 : 10;
        if (program.is_subcommand_used("serve") && serve_command.is_used("--pool-size")) {
            pool_size = serve_command.get<int>("--pool-size");
        }
        setPoolSize(pool_size);

        // Check if database is connected
        if (!m_database->connect(conn_string)) {
            quit(500, "Database connection failed, exiting!");
        }

        //Check that system tables were created
        if (!m_database->createSysTables()) {
            quit(500, "Database migration failed, exiting!");
        }

        // Check that database connection was established
        if (!m_database->isConnected()) {
            logger().critical("MbDatabase", "MbDatabase Not Opened", "MbDatabase was not opened!");
            quit(500, "Database opening failed!");
        }

        // Check that realtime database was started
        if (!m_realtime->init()) {
            logger().critical("MbDatabase", "MbDatabase Not Opened", "Realtime Db Mgr failed to instantiate.");
            quit(500, "Realtime Db Mgr failed to instantiate.");
        }

        // Check that the router was initialized
        if (!m_router->init()) {
            quit(500, "Failed to initialize router!");
        }

        // Run settings migrations
        settings().migrate();

#ifdef MB_SCRIPTING_ENABLED
        initJSEngine();
#endif

        const bool migrate_down = program.is_subcommand_used("migrate")
                                  && migrate_command.is_subcommand_used("apply")
                                  && migrations_command.get<bool>("--down");
        if (!migrate_down) {
            try {
                applyMigrationsUp(*this);
            } catch (const MbException &e) {
                quit(e.code(), e.what());
            } catch (const std::exception &e) {
                quit(500, e.what());
            }
        }

        if (automigrateEnabled()) {
            try {
                syncMigrationSnapshot(*this);
            } catch (const MbException &e) {
                quit(e.code(), e.what());
            } catch (const std::exception &e) {
                quit(500, e.what());
            }
        }

        // If we passed the `serve` sub command, set its options
        if (program.is_subcommand_used("serve")) {
            setHost(serve_command.get<std::string>("--host"));
            setPort(serve_command.get<int>("--port"));
            if (serve_command.get<bool>("--skip-admin-setup"))
                setSkipAdminSetup(true);
            if (serve_command.get<bool>("--metrics"))
                setMetricsEnabled(true);
            m_toStartServer = true;
            return;
        }

        if (program.is_subcommand_used("admins")) {
            const bool do_add = admins_command.is_used("--add");
            const bool do_ls = admins_command.get<bool>("--ls");
            const bool do_rm = admins_command.is_used("--rm");

            if (countExclusiveFlags({do_add, do_ls, do_rm}) != 1) {
                quit(400, "admins requires exactly one of --add, --ls, or --rm.");
            }

            auto admin_entity = entity("mb_admins");

            if (do_add) {
                const auto creds = admins_command.get<std::vector<std::string> >("--add");
                std::string email = creds.at(0);
                std::string password = creds.at(1);

                if (const auto val_err = MbValidators::validatePreset("email", email); val_err.has_value()) {
                    logger().critical("MbAuth", "Email Validation Failed",
                                      fmt::format("Error validating admin email: {}", val_err.value()));
                    quit(-1, "Email validation failed!");
                }
                if (const auto val_pswd_err = MbValidators::validatePreset("password", password);
                    val_pswd_err.has_value()) {
                    logger().critical("MbAuth", "Password Validation Failed",
                                      fmt::format("Error validating password: {}", val_pswd_err.value()));
                    quit(-1, "Password validation failed!");
                }

                try {
                    const auto admin_user = admin_entity.create({{"email", email}, {"password", password}});
                    logger().info("MbAuth", "Admin Created", fmt::format(
                                      "Admin account created, use '{}' to access the `/mb` dashboard.",
                                      admin_user.at("email").get<std::string>()));
                    quit(0, "");
                } catch (const std::exception &e) {
                    logger().critical("MbAuth", "Admin Creation Failed",
                                      fmt::format("Failed to created Admin user: {}", e.what()));
                    quit(500, e.what());
                }
            }

            if (do_ls) {
                const auto admins = admin_entity.list();
                std::cout << std::left << std::setw(40) << "ID" << "EMAIL" << std::endl;
                for (const auto &admin: admins) {
                    std::cout << std::left << std::setw(40) << admin.value("id", "")
                            << admin.value("email", "")
                            << std::endl;
                }
                quit(0, "");
            }

            if (do_rm) {
                const auto identifier = admins_command.get<std::string>("--rm");
                if (identifier.empty()) {
                    logger().critical("MbAuth", "Invalid Admin Identifier", "Invalid admin `email` or `id` provided!");
                    quit(400, "");
                }

                auto resp = admin_entity.queryFromCols(identifier, {"id", "email"});
                if (!resp.has_value()) {
                    logger().critical("MbAuth", "Admin Not Found",
                                      fmt::format("Admin not found matching id/email on '{}'", identifier));
                    quit(404, "");
                }

                try {
                    admin_entity.remove(resp.value().at("id").get<std::string>());
                    logger().info("MbAuth", "Admin Removed", "Admin removed successfully.");
                    quit(0, "");
                } catch (const std::exception &e) {
                    logger().critical("MbAuth", "Admin Removal Failed",
                                      fmt::format("Failed to remove admin account: {}", e.what()));
                    quit(500, e.what());
                }
            }
        }

        if (program.is_subcommand_used("schema")) {
            const bool do_ls = schema_command.get<bool>("--ls");
            const bool do_rm = schema_command.is_used("--rm");
            const bool do_add = schema_command.is_used("--add");
            const bool do_update = schema_command.is_used("--update");

            if (countExclusiveFlags({do_ls, do_rm, do_add, do_update}) != 1) {
                quit(400, "schema requires exactly one of --ls, --rm, --add, or --update.");
            }

            try {
                if (do_ls) {
                    printSchemaList(*this);
                    quit(0);
                }

                if (do_rm) {
                    const auto entity_name = schema_command.get<std::string>("--rm");
                    const auto schema_id = schemaIdFromNameOrId(entity_name);
                    MbEntitySchema::dropTable(*this, schema_id);
                    logger().info("Schema",
                        fmt::format("Removed schema `{}`", entity_name));
                    quit(0);
                }

                if (do_add) {
                    const auto [body, parse_err] = loadJsonInput(schema_command.get<std::string>("--add"));

                    if (!parse_err.empty()) {
                        throw MbException(400, std::format("Failed to parse schema: {}", parse_err));
                    }

                    auto eSchema = MbEntitySchema::fromSchema(*this, body);
                    if (const auto err = eSchema.validate(); err.has_value())
                        throw MbException(400, err.value());

                    const auto created = MbEntitySchema::createTable(eSchema);
                    std::cout << created.dump(2) << std::endl;
                    quit(0, "");
                }

                if (do_update) {
                    const auto parts = schema_command.get<std::vector<std::string> >("--update");

                    // Extract and validate entity name
                    const auto& entity_name = parts.at(0);
                    if (entity_name.empty() || !MbEntitySchema::isValidEntityName(entity_name)) {
                        throw MbException(400, "Invalid entity name");
                    }

                    // Extract and validate the JSON body
                    if (parts.at(1).empty()) {
                        throw MbException(400, "Cannot update entity with an empty schema!");
                    }

                    const auto [body, parse_err] = loadJsonInput(parts.at(1));
                    if (!parse_err.empty()) {
                        throw MbException(400,
                            std::format("Failed to parse update schema: {}", parse_err));
                    }

                    const auto schema_id = schemaIdFromNameOrId(entity_name);
                    const auto updated = MbEntitySchema::updateTable(*this, schema_id, body);
                    std::cout << updated.dump(2) << std::endl;
                    quit(0);
                }
            } catch (const MbException &e) {
                quit(e.code(), e.what());
            } catch (const json::parse_error &e) {
                quit(400, std::string("Invalid JSON: ") + e.what());
            } catch (const std::exception &e) {
                quit(500, e.what());
            }
        }

        // `migrate` takes `apply`, `schema`, or `diff`
        if (program.is_subcommand_used("migrate")) {
            //Check if `apply` subcommand was invoked
            if (migrate_command.is_subcommand_used("apply")) {
                const bool up = migrations_command.get<bool>("--up");
                const bool down = migrations_command.get<bool>("--down");

                if (countExclusiveFlags({up, down}) != 1) {
                    quit(400, "`migrate apply` requires exactly one of --up or --down.");
                }

                try {
                    requireJsMigrations(*this);
                    if (up) {
                        if (migrations_command.is_used("--id"))
                            quit(400, "`--id` is only valid with `migrate apply --down`.");
                        runMigrationsUp(*this);
                    } else {
                        const auto id = migrations_command.present<std::string>("--id").value_or("");
                        runMigrationsDown(*this, id);
                    }
                    quit(0, "");
                } catch (const MbException &e) {
                    quit(e.code(), e.what());
                } catch (const std::exception &e) {
                    quit(500, e.what());
                }
            }

            //Check if `schema` subcommand was invoked
            if (migrate_command.is_subcommand_used("schema")) {
                const bool do_dump = migrate_schema_command.is_used("--to");
                const bool do_load = migrate_schema_command.is_used("--from");

                if (countExclusiveFlags({do_dump, do_load}) != 1) {
                    quit(400, "`migrate schema` requires exactly one of --to <file> or --from <file>.");
                }

                try {
                    if (do_dump)
                        runMigrateDump(*this, migrate_schema_command.get<std::string>("--to"));
                    else if (do_load)
                        runMigrateUp(*this, migrate_schema_command.get<std::string>("--from"));
                    else
                        throw MbException(400,
                            "`migrate schema` requires exactly one of --to <file> or --from <file>.");

                    quit(0);
                } catch (const MbException &e) {
                    quit(e.code(), e.what());
                } catch (const json::parse_error &e) {
                    quit(400, std::string("Invalid JSON in dump file: ") + e.what());
                } catch (const std::exception &e) {
                    quit(500, e.what());
                }
            }

            if (migrate_command.is_subcommand_used("diff")) {
                try {
                    MigrationDiffOptions options;
                    options.name = migrate_diff_command.present<std::string>("--name").value_or("diff");
                    if (migrate_diff_command.is_used("--from"))
                        options.from_path = migrate_diff_command.get<std::string>("--from");
                    options.allow_destructive = migrate_diff_command.get<bool>("--allow-destructive");
                    const auto result = generateMigrationDiff(*this, options);
                    if (!result.changed) {
                        logger().info("Migrate", "No schema changes to write.");
                    } else {
                        logger().info("Migrate", fmt::format("Wrote `{}`", result.path.string()));
                    }
                    quit(0);
                } catch (const MbException &e) {
                    quit(e.code(), e.what());
                } catch (const std::exception &e) {
                    quit(500, e.what());
                }
            }

            else {
                throw MbException(400, "`migrate` command expected `apply`, `schema`, or `diff` subcommand!");
            }
        }

        if (program.is_subcommand_used("backup")) {
            BackupOptions options;
            options.output_path = backup_command.get<std::string>("--out");
            options.include_logs = backup_command.get<bool>("--with-logs");
            options.include_files = !backup_command.get<bool>("--no-files");
            options.force_sync = true;
            try {
                const auto job = backup().create(options);
                if (job.state != "completed")
                    quit(500, job.error.empty() ? "Backup failed" : job.error);
                quit(0, "");
            } catch (const MbException &e) {
                quit(e.code(), e.what());
            } catch (const std::exception &e) {
                quit(500, e.what());
            }
        }

        logger().info("", "No subcommand specified. Try: "
                          "\n\t - `mantisbase --help` to see all available commands."
                          "\n\t - `mantisbase serve` to start http server"
                          "\n\t - `mantisbase admins [options]` for admin account management"
                          "\n\t - `mantisbase backup --out <file.zip>` for a consistent snapshot"
                          "\n\t - `mantisbase update --check` to look for a GitHub release");
        quit(0);
    }

    bool MantisBase::isCreated() const {
        return m_isCreated.load();
    }
}
