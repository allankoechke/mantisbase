#include "../../include/mantisbase/core/router.h"
#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/core/files.h"
#include "../../include/mantisbase/core/http.h"
#ifdef MB_SCRIPTING_ENABLED
#include "../../include/mantisbase/scripting/scripting_engine.h"
#endif
#include "../../include/mantisbase/core/kv_store.h"

#include <cmrc/cmrc.hpp>
#include <cctype>
#include <chrono>
#include <fstream>
#include <thread>
#include <unordered_map>
#include <drogon/drogon.h>

// For thread logger
#include <memory>
#include <shared_mutex>
#include <spdlog/sinks/stdout_color_sinks-inl.h>
#include <spdlog/sinks/ansicolor_sink.h>

#include "../include/mantisbase/core/exceptions.h"
#include "../include/mantisbase/core/expr_evaluator.h"
#include "../include/mantisbase/core/metrics.h"
#include "../include/mantisbase/core/middlewares.h"
#include "../include/mantisbase/core/models/access_rules.h"
#include "../include/mantisbase/core/models/entity_schema.h"
#include "../include/mantisbase/core/models/entity_routes.h"
#include "../include/mantisbase/core/models/entity_schema_routes.h"
#include "../include/mantisbase/core/logger/log_database.h"
#include "../include/mantisbase/core/realtime.h"
#include "../include/mantisbase/core/sse.h"
#include "../include/mantisbase/core/ws.h"
#include "../include/mantisbase/core/oauth.h"
#include "../include/mantisbase/core/api_keys.h"
#include "../include/mantisbase/utils/snowflake.hpp"

// Declare a mantis namespace for the embedded FS
CMRC_DECLARE(mantis);

namespace mb {
    namespace {
        // Reads a file rule from the request, falling back to the stored one.
        json fileRuleUpdate(const json &rules, const json &catalog, const char *key, const char *stored_key) {
            const bool has_stored = catalog.contains(stored_key) && catalog[stored_key].is_string();
            if (!rules.contains(key))
                return has_stored ? json::parse(catalog[stored_key].get<std::string>()) : json::object();

            const auto rule = MbAccessRule::fromJSON(rules[key]);
            if (rule.mode() == "custom") {
                bool unchanged = false;
                if (has_stored) {
                    const auto stored = json::parse(catalog[stored_key].get<std::string>(), nullptr, false);
                    unchanged = stored.is_object() && stored.contains("mode") && stored["mode"] == "custom" &&
                                stored.contains("expr") && stored["expr"] == rule.expr();
                }
                if (!unchanged) {
                    if (const auto err = Expr::validate(rule.expr(), true))
                        throw MbException(400, fmt::format("Invalid {} rule expression: {}", key, *err));
                }
            }
            return rule.toJSON();
        }

        // Sanitize the stored name and force a download unless the type is safe
        // to render in the origin. Images (except SVG), video, and audio stay inline.
        void setServedFileHeaders(MbResponse &res, const std::string &file_name, std::string content_type) {
            if (content_type.empty()) {
                const fs::path served_path{file_name};
                const std::string ext = served_path.has_extension() ? served_path.extension().string() : std::string{};
                content_type = safeContentType(ext);
            }

            std::string safe_name;
            safe_name.reserve(file_name.size());
            for (const unsigned char c: file_name) {
                safe_name += (std::isalnum(c) || c == '.' || c == '_' || c == '-')
                                 ? static_cast<char>(c)
                                 : '_';
            }
            if (safe_name.empty()) safe_name = "download";

            const bool inline_safe = (content_type.starts_with("image/")
                                      && content_type != "image/svg+xml")
                                     || content_type.starts_with("video/")
                                     || content_type.starts_with("audio/");

            res.setHeader("Content-Disposition",
                          std::format("{}; filename=\"{}\"",
                                      inline_safe ? "inline" : "attachment", safe_name));
            res.setHeader("X-Content-Type-Options", "nosniff");
        }
    }

    MbRouter::MbRouter(const MantisBase &app)
        : MbAppMixin(app),
          m_sseMgr(std::make_unique<MbSSEMgr>(app)),
          m_corsAllowedOrigins(std::make_shared<const std::set<std::string>>()) {
        // Add global middlewares to work across all routes
        m_preRoutingMiddlewares.push_back(getAuthToken());
        m_preRoutingMiddlewares.push_back(hydrateContextData());
        m_preRoutingMiddlewares.push_back(enforceApiKeyPermissions());

        m_sfId.init(1, 1);
    }

    MbRouter::~MbRouter() {
        if (m_running.load())
            close();
    }

    bool MbRouter::init() {
        {
            // Runs before the server starts listening (single-threaded), but we
            // take the exclusive lock anyway to keep all m_entityMap access
            // uniformly synchronized and future-proof.
            std::unique_lock lock(m_entityMapMutex);

            const auto &sql = mbApp().db().session();
            const soci::rowset rows = (sql->prepare << "SELECT schema FROM mb_tables");

            for (const auto &row: rows) {
                const auto schema = row.get<nlohmann::json>("schema");

                // Create entity based on the schema, bound to this application
                // so its CRUD ops can reach db/realtime without the singleton.
                MbEntity entity{mbApp(), schema};

                // Store this object to keep alive function pointers
                // if not, possible access violation error
                const auto entity_name = entity.name();
                m_entityMap.emplace(entity_name, std::make_shared<MbEntity>(std::move(entity)));
            }

            // Add admin routes
            MbEntitySchema admin_schema{mbApp(), "mb_admins", "auth"};
            admin_schema.removeField("name");
            admin_schema.removeField("email_verified");
            admin_schema.setSystem(true);
            auto admin_entity = admin_schema.toEntity();
            const auto admin_name = admin_entity.name();
            m_entityMap.emplace(admin_name, std::make_shared<MbEntity>(std::move(admin_entity)));

            // Service Schema [No routes]
            MbEntitySchema service_schema{mbApp(), "mb_service_acc", "base"};
            service_schema.setHasApi(false);
            service_schema.setSystem(true);
            auto service_entity = service_schema.toEntity();
            const auto service_name = service_entity.name();
            m_entityMap.emplace(service_name, std::make_shared<MbEntity>(std::move(service_entity)));
        }

        try {
            mbApp().files().backfillCatalog();
        } catch (const std::exception &e) {
            mbApp().logger().warn("File Catalog", fmt::format("Backfill failed: {}", e.what()));
        }

        // Misc Endpoints [admin, auth, etc]
        generateMiscEndpoints();

        return true;
    }

    bool MbRouter::listen() {
        try {
            const auto host = mbApp().host();
            const auto port = mbApp().port();

            // Get admin entity, query all admins
            const auto admin_entity = mbApp().entity("mb_admins");

            // If we don't have admin accounts, spin up admin dashboard
            bool launch_admin_setup = !mbApp().skipAdminSetup() && admin_entity.isEmpty();

            m_sseMgr->start();

            // Configure Drogon
            drogon::app()
                    .addListener(host, port)
                    .setThreadNum(4);

            // Disable max body size to avoid the dropping of requestions
            // containing files due to size limitation
            Json::Value config;
            config["app"]["client_max_body_size"] = ""; // no body limit
            drogon::app().loadConfigJson(config);

            // Keep Drogon's upload spool dir out of the document root.
            // loadConfigJson() above resets the upload path to the default
            // "uploads", resolved against the document root set in
            // generateMiscEndpoints(), i.e. <publicDir>/uploads. Drogon then
            // pre-creates <uploadPath>/tmp/00..FF on run() and stages large
            // request bodies there, which would otherwise litter public/ with
            // 256 dirs and briefly expose in-flight bodies under a served path.
            try {
                const auto spool_dir = fs::temp_directory_path() / "mantisbase-uploads";
                std::error_code ec;
                fs::create_directories(spool_dir, ec);
                if (!ec) {
                    drogon::app().setUploadPath(spool_dir.string());
                } else {
                    logger().warn("Server",
                                  fmt::format("Failed to create upload spool dir `{}`, "
                                              "falling back to `<dataDir>/uploads`.", spool_dir.string()));
                    drogon::app().setUploadPath((fs::path(mbApp().dataDir()) / "uploads").string());
                }
            } catch (const std::exception &e) {
                logger().warn("Server",
                              fmt::format("Failed to resolve system temp dir ({}), "
                                          "falling back to `<dataDir>/uploads`.", e.what()));
                drogon::app().setUploadPath((fs::path(mbApp().dataDir()) / "uploads").string());
            }

            // Register hook to generate request IDs
            drogon::app().registerSyncAdvice(reqIdSyncAdvice());

            // Register logger func for all responses (including 404/static)
            drogon::app().registerPreSendingAdvice(loggerPreSendingAdvice());

            // Reload CORS allowed origins
            reloadCorsOrigins();

            // Register CORS pre-routing advice
            drogon::app().registerPreRoutingAdvice(corsPreRoutingAdvice());

            // Register pre-sending advice for CORS headers on all responses
            drogon::app().registerPreSendingAdvice(corsPreSendingAdvice());

            // Register default 404 handler
            drogon::app().setCustom404Page(default404Response());

            m_running.store(true);

            // Log API endpoints
            logger().info(
                "Server",
                fmt::format(
                    "Starting Servers: \n\t"
                    "├── API Endpoints: http://{0}:{1}/api/v1/ \n\t"
                    "└── Admin Dashboard: http://{0}:{1}/mb\n",
                    host, port));

            if (launch_admin_setup) {
                // Launch logging/browser in separate thread after listen starts
                std::thread notifier([this]() -> void {
                    // Wait a little for the server to be fully ready
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));

                    mbApp().openBrowserOnStart();
                });

                notifier.detach();
            }

            // drogon::app().run() blocks until quit() is called
            drogon::app().run();

            m_running.store(false);
            return true;
        } catch (const std::exception &e) {
            m_running.store(false);
            logger().critical("Server", fmt::format("Failed to start server: {}", e.what()));
        } catch (...) {
            m_running.store(false);
            logger().critical("Server", "Failed to start server: Unknown Error");
        }

        return false;
    }

    void MbRouter::close() {
        // Stop SSE manager first before the router
        if (m_sseMgr->isRunning())
            m_sseMgr->stop();

        // Stop router and clear out objects
        if (m_running.load()) {
            drogon::app().quit(); // Stop running drogon app
            m_running.store(false); // Reset running flag
            m_entityMap.clear(); // Clear entity map
#ifdef MB_SCRIPTING_ENABLED
            // Route handlers own DukValues. The hook thread and any in-flight
            // script call must finish before those values are destroyed, and
            // the destruction itself has to hold the script lock.
            if (auto *engine = mbApp().scripting()) {
                engine->stopWorkers();
                engine->stopRecordHooks();
                engine->withLock([&] { m_routeRegistry.clear(); });
            } else {
                m_routeRegistry.clear();
            }
#else
            m_routeRegistry.clear(); // Clear all routes registered
#endif
            logger().info("Server", "HTTP Server Stopped.");
        }
    }

    bool MbRouter::isRunning() const {
        return m_running.load();
    }

    MbSSEMgr &MbRouter::sseMgr() const {
        return *m_sseMgr;
    }

    json MbRouter::schemaCache(const std::string &table_name) const {
        std::shared_lock lock(m_entityMapMutex);
        if (!m_entityMap.contains(table_name)) {
            throw MbException(404, "Entity schema for " + table_name + " was not found!");
        }

        return m_entityMap.at(table_name)->schema();
    }

    bool MbRouter::hasSchemaCache(const std::string &table_name) const {
        std::shared_lock lock(m_entityMapMutex);
        return m_entityMap.contains(table_name);
    }

    MbEntity MbRouter::schemaCacheEntity(const std::string &table_name) const {
        std::shared_lock lock(m_entityMapMutex);
        if (!m_entityMap.contains(table_name)) {
            throw MbException(404, "Entity schema for `" + table_name + "` was not found!");
        }

        // Returns a copy, so it stays valid after the lock is released.
        return *m_entityMap.at(table_name);
    }

    std::shared_ptr<MbEntity> MbRouter::schemaCacheEntityPtr(const std::string &table_name) const {
        std::shared_lock lock(m_entityMapMutex);
        if (!m_entityMap.contains(table_name)) {
            throw MbException(404, "Entity schema for `" + table_name + "` was not found!");
        }

        return m_entityMap.at(table_name);
    }

    void MbRouter::addSchemaCache(const nlohmann::json &entity_schema) const {
        std::unique_lock lock(m_entityMapMutex);
        addSchemaCacheLocked(entity_schema);
    }

    void MbRouter::updateSchemaCache(const std::string &old_entity_name, const json &new_schema) const {
        std::unique_lock lock(m_entityMapMutex);

        if (!m_entityMap.contains(old_entity_name))
            throw MbException(404, "Cannot update, schema not found for entity " + old_entity_name);

        // Clean up old entity, then insert the new one, all under a single
        // exclusive lock so readers never observe the intermediate state.
        removeSchemaCacheLocked(old_entity_name);
        addSchemaCacheLocked(new_schema);
    }

    void MbRouter::removeSchemaCache(const std::string &entity_name) const {
        std::unique_lock lock(m_entityMapMutex);
        removeSchemaCacheLocked(entity_name);
    }

    void MbRouter::addSchemaCacheLocked(const nlohmann::json &entity_schema) const {
        const auto entity_name = entity_schema.at("name").get<std::string>();
        if (m_entityMap.contains(entity_name)) {
            throw MbException(500, "An entity exists with given entity_name");
        }

        // Create entity and cache it, bound to this application. Unified entity
        // routes resolve entities dynamically.
        // auto entity = MbEntity(mApp, entity_schema);
        m_entityMap.try_emplace(entity_name, std::make_shared<MbEntity>(mbApp(), entity_schema));
    }

    void MbRouter::removeSchemaCacheLocked(const std::string &entity_name) const {
        if (!m_entityMap.contains(entity_name)) {
            throw MbException(404, "Could not find EntitySchema for " + entity_name);
        }

        m_entityMap.erase(entity_name);
    }

    void MbRouter::reloadSchemaCache() const {
        std::unique_lock lock(m_entityMapMutex);

        std::unordered_map<std::string, nlohmann::json> stored;
        const auto sql = mbApp().db().session();
        const soci::rowset<soci::row> rows = (sql->prepare << "SELECT schema FROM mb_tables");
        for (const auto &row: rows) {
            const auto schema = row.get<nlohmann::json>("schema");
            stored.emplace(schema.at("name").get<std::string>(), schema);
        }

        for (auto it = m_entityMap.begin(); it != m_entityMap.end();) {
            const auto &name = it->first;
            if (name == "mb_admins" || name == "mb_service_acc" || stored.contains(name))
                ++it;
            else
                it = m_entityMap.erase(it);
        }

        for (const auto &[name, schema]: stored) {
            if (m_entityMap.contains(name)) {
                m_entityMap.erase(name);
            }
            m_entityMap.try_emplace(name, std::make_shared<MbEntity>(mbApp(), schema));
        }
    }

    void MbRouter::registerAuthRoutes() {
        const MbMiddlewares authEntityMiddleware = {resolveAuthEntity()};
        const MbMiddlewares authLoginMiddleware = {resolveAuthEntity(), rateLimit(5, 60, false)};

        // Verify that the logged in user is valid or still
        Get("/api/v1/auth/verify", handleAuthVerify(), {rateLimit(5, 60, false)});
        Get("/api/v1/auth/:entity_name/methods", handleAuthMethods(), authEntityMiddleware);
        Post("/api/v1/auth/:entity_name/login", handleAuthLogin(), authLoginMiddleware);
        Post("/api/v1/auth/:entity_name/otp/request", handleAuthOtpRequest(), authLoginMiddleware);
        Post("/api/v1/auth/:entity_name/otp/login", handleAuthOtpLogin(), authLoginMiddleware);
        Post("/api/v1/auth/:entity_name/verify-email/request", handleAuthVerifyEmailRequest(), authLoginMiddleware);
        Post("/api/v1/auth/:entity_name/verify-email", handleAuthVerifyEmail(), authEntityMiddleware);
        Get("/api/v1/auth/:entity_name/verify-email", handleAuthVerifyEmail(), authEntityMiddleware);
        Post("/api/v1/auth/:entity_name/password-reset/request", handleAuthPasswordResetRequest(), authLoginMiddleware);
        Post("/api/v1/auth/:entity_name/password-reset", handleAuthPasswordReset(), authEntityMiddleware);
        Get("/api/v1/auth/:entity_name/password-reset", handleAuthPasswordReset(), authEntityMiddleware);
        Post("/api/v1/auth/:entity_name/refresh", handleAuthRefresh(), authEntityMiddleware);
        Post("/api/v1/auth/:entity_name/logout", handleAuthLogout(), authEntityMiddleware);
    }

    void MbRouter::registerSchemaRoutes() {
        const MbMiddlewares adminAuth = {requireAdminAuth()};
        const MbMiddlewares schemaMutateMiddleware = {
            requireAdminAuth(),
            settingsFeatureGate("disableSchemaMutations")
        };
        const MbMiddlewares schemaItemMutateMiddleware = {
            requireAdminAuth(),
            resolveSchema(),
            settingsFeatureGate("disableSchemaMutations")
        };
        const MbMiddlewares schemaItemReadMiddleware = {requireAdminAuth(), resolveSchema()};

        Get("/api/v1/schemas", schemaGetManyHandler(), adminAuth);
        Post("/api/v1/schemas", schemaPostHandler(), schemaMutateMiddleware);
        Get("/api/v1/schemas/:schema_name_or_id", schemaGetOneHandler(), schemaItemReadMiddleware);
        Patch("/api/v1/schemas/:schema_name_or_id", schemaPatchHandler(), schemaItemMutateMiddleware);
        Delete("/api/v1/schemas/:schema_name_or_id", schemaDeleteHandler(), schemaItemMutateMiddleware);
        Post("/api/v1/rules/check", ruleCheckHandler(), adminAuth);
    }

    void MbRouter::registerEntityRoutes() {
        const MbMiddlewares readMiddleware = {resolveEntity(), hasEntityAccess(true)};
        const MbMiddlewares mutateMiddleware = {resolveEntity(), rejectViewMutations(), hasEntityAccess()};

        Get("/api/v1/entities/:entity_name", entityGetManyHandler(), readMiddleware);
        Get("/api/v1/entities/:entity_name/:id", entityGetOneHandler(), readMiddleware);
        Post("/api/v1/entities/:entity_name", entityPostHandler(), mutateMiddleware);
        Patch("/api/v1/entities/:entity_name/:id", entityPatchHandler(), mutateMiddleware);
        Delete("/api/v1/entities/:entity_name/:id", entityDeleteHandler(), mutateMiddleware);

        Post("/api/v1/batch/entities/:entity_name", entityBatchPostHandler(), mutateMiddleware);
        Patch("/api/v1/batch/entities/:entity_name", entityBatchPatchHandler(), mutateMiddleware);
        Delete("/api/v1/batch/entities/:entity_name", entityBatchDeleteHandler(), mutateMiddleware);
    }

    void MbRouter::generateMiscEndpoints() {
        auto &router = mbApp().router();

        // Admin dashboard route - use Drogon regex handler
        auto adminHandler = handleAdminDashboardRoute();
        drogon::app().registerHandlerViaRegex(
            R"(/mb(/.*)?)",
            [adminHandler, this](const drogon::HttpRequestPtr &req,
                                 std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
                const MbRequest ma_req{mbApp(), req};
                MbResponse ma_res{mbApp()};
                adminHandler(ma_req, ma_res);
                callback(ma_res.drogonResponse());
            },
            {drogon::Get});

        // Check if favicon is provided in the public dir, if not, get the favicon from the mb admin dir
        if (!fs::exists(fs::path(mbApp().publicDir()) / "favicon.ico")) {
            router.redirect("/favicon.ico", "/mb/favicon.ico");

            // Get the svg file from the mantisbase admin files
            router.redirect("/mantisbase.svg", "/mb/mantisbase.svg", 301);
        }

        // Health check endpoint registration
        router.Get("/api/v1/health", healthCheckHandler());
        router.Get("/api/v1/metrics", metricsHandler());

        // /api/v1/sys/*
        router.Get("/api/v1/sys/logs", handleLogs(), {requireAdminAuth()});
        router.Post("/api/v1/sys/admins/login", handleAdminLogin(), {rateLimit(5, 60, false)});
        router.Post("/api/v1/sys/admins/refresh", handleAuthRefresh());
        router.Post("/api/v1/sys/admins/logout", handleAuthLogout());
        router.Post("/api/v1/sys/admins/setup", handleSetupAdmin(),
                    {settingsFeatureGate("disableAdminRegistration"), rateLimit(3, 3600, false)});

        // /api/v1/auth/<entity>/*
        registerAuthRoutes();

        // /api/v1/files/*
        router.Post("/api/v1/files", customFileUploadHandler());
        router.Get("/api/v1/files", customFileListHandler());
        router.Get("/api/v1/files/@scripts/:file", customFileServeHandler());
        router.Delete("/api/v1/files/@scripts/:file", customFileDeleteHandler());
        router.Patch("/api/v1/files/@scripts/:file", customFilePatchHandler());
        router.Get("/api/v1/files/:entity/:file", fileServingHandler());
        router.Patch("/api/v1/files/:entity/:file", fileRulePatchHandler());

        if (!mbApp().settings().setupRoutes()) {
            throw std::runtime_error("Failed to initialize settings routes");
        }

        m_sseMgr->createRoutes();

        registerSchemaRoutes();
        registerEntityRoutes();
        registerAdminEntityRoutes(mbApp());
        registerApiKeyRoutes();
        registerOAuthRoutes();
        registerBackupRoutes();
        registerUpdateRoutes();

        // Static file serving: register a catch-all for the public directory
        const auto publicDir = mbApp().publicDir();
        if (fs::exists(publicDir)) {
            drogon::app().setDocumentRoot(publicDir);
        }
    }

    std::function<void(const MbRequest &, MbResponse &)> MbRouter::handleAdminDashboardRoute() {
        return [](const MbRequest &req, MbResponse &res) {
            try {
                const auto fs = cmrc::mantis::get_filesystem();

                // Extract path after /mb
                const std::string full_path = req.path();
                std::string path;
                if (full_path.size() > 3) {
                    path = full_path.substr(3); // strip "/mb"
                }

                // Normalize the path
                if (path.empty() || path == "/") {
                    path = "/public/index.html";
                } else {
                    path = std::format("/public{}", path);
                }

                const auto looksLikeFile = path.find('.') != std::string::npos;
                if (!fs.is_file(path)) {
                    req.mbApp().logger().trace("Path Missing", fmt::format("{} path does not exist", path));
                    if (looksLikeFile) {
                        res.setStatus(404);
                        res.setContent("Not found", 9, "text/plain; charset=utf-8");
                        return;
                    }
                    // SPA fallback for extensionless dashboard routes such as /mb/setup.
                    path = "/public/index.html";
                }

                try {
                    const auto file = fs.open(path);
                    const auto mime = MbRouter::getMimeType(path);
                    if (path == "/public/index.html" && strToBool(getEnvOrDefault("MB_DEMO", "0"))) {
                        static const std::string demo_html = [&file] {
                            std::string html(file.begin(), file.size());
                            if (const auto head = html.find("</head>"); head != std::string::npos) {
                                html.insert(head, "  <meta name=\"mb-demo\" content=\"1\" />\n  ");
                            }
                            return html;
                        }();
                        res.setContent(demo_html, mime);
                        res.setStatus(200);
                        return;
                    }
                    res.setContent(file.begin(), file.size(), mime);
                    res.setStatus(200);
                } catch (const std::exception &e) {
                    res.setStatus(404);
                    res.setContent("Not found", 9, "text/plain; charset=utf-8");
                    req.mbApp().logger().critical("Admin Response Error",
                                                  fmt::format("Error processing /admin response: {}", e.what()));
                }
            } catch (const std::exception &e) {
                res.setStatus(500);
                req.mbApp().logger().critical("Admin Request Error",
                                              fmt::format("Error processing /admin request: {}", e.what()));
            }
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::fileServingHandler() {
        return [](MbRequest &req, MbResponse &res) {
            const auto table_name = req.pathParamValue("entity");
            const auto file_name = req.pathParamValue("file");

            if (!MbEntitySchema::isValidEntityName(table_name)) {
                res.sendJSON(400, {
                    {"error", "Invalid entity name."},
                    {"status", 400},
                    {"data", json::object()}
                });
                return;
            }

            if (table_name.empty() || file_name.empty()) {
                res.sendJSON(400, {
                    {"error", "Both entity name and file name are required!"},
                    {"status", 400},
                    {"data", json::object()}
                });
                return;
            }

            if (!isSafeStoredFilename(file_name)) {
                res.sendJSON(400, {
                    {"error", "Invalid file name."},
                    {"status", 400},
                    {"data", json::object()}
                });
                return;
            }

            if (!req.mbApp().hasEntity(table_name)) {
                res.sendJSON(404, {
                    {"error", "Entity not found."},
                    {"status", 404},
                    {"data", json::object()}
                });
                return;
            }

            const auto catalog = req.mbApp().files().findCatalogFile(table_name, file_name);
            if (!catalog.has_value()) {
                res.sendJSON(404, {
                    {"error", "File not found!"},
                    {"status", 404},
                    {"data", json::object()}
                });
                return;
            }

            const auto entity = req.mbApp().entity(table_name);
            const auto &auth = req.get<json>("auth", json::object());
            const auto &verification = req.get<json>("verification", json::object());

            const bool overridden = catalog->contains("rules_overridden") &&
                                    (((*catalog)["rules_overridden"].is_number() &&
                                      (*catalog)["rules_overridden"].get<long long>() != 0) ||
                                     ((*catalog)["rules_overridden"].is_boolean() &&
                                      (*catalog)["rules_overridden"].get<bool>()));
            bool field_protected = false;
            if (catalog->contains("field_name") && (*catalog)["field_name"].is_string()) {
                if (const auto field = entity.field((*catalog)["field_name"].get<std::string>()); field.has_value())
                    field_protected = field->value("protected", false);
            }

            MbAccessRule rule = entity.getRule();
            if (overridden || field_protected) {
                try {
                    if (catalog->contains("get_rule") && (*catalog)["get_rule"].is_string()) {
                        const auto stored = json::parse((*catalog)["get_rule"].get<std::string>());
                        rule = MbAccessRule::fromJSON(stored);
                    }
                } catch (...) {
                    rule = entity.getRule();
                }
            }

            json record = json::object();
            if (catalog->contains("record_id") && (*catalog)["record_id"].is_string()) {
                const auto record_id = (*catalog)["record_id"].get<std::string>();
                if (!record_id.empty()) {
                    if (const auto loaded = entity.read(record_id); loaded.has_value()) {
                        record = *loaded;
                        entity.omitHiddenFields(record);
                    }
                }
            }

            if (!req.isAdminAuth()) {
                if (field_protected && req.isGuestAuth()) {
                    res.sendJSON(401, {
                        {"error", "Authentication required to access this file."},
                        {"status", 401},
                        {"data", json::object()}
                    });
                    return;
                }
                MbAccessEvalContext ctx{auth, verification, const_cast<MbRequest *>(&req), &record};
                const auto result = evaluateAccessRule(rule, ctx);
                if (result != MbAccessEvalResult::Allow) {
                    const auto [status, error] = accessEvalHttpError(result, rule);
                    const std::string message = result == MbAccessEvalResult::DenyUnauthenticated
                                                    ? "Authentication required to access this file."
                                                    : (rule.mode().empty()
                                                           ? "Admin auth required to access this file."
                                                           : error);
                    res.sendJSON(status, {
                        {"error", message},
                        {"status", status},
                        {"data", json::object()}
                    });
                    return;
                }
            }

            if (const auto path_opt = req.mbApp().files().getFilePath(table_name, file_name);
                path_opt.has_value()) {
                const fs::path served_path{file_name};
                const std::string ext = served_path.has_extension()
                    ? served_path.extension().string() : std::string{};
                auto content_type = catalog->value("content_type", "");
                if (content_type.empty())
                    content_type = safeContentType(ext);

                res.setStatus(200);
                res.setFileContent(path_opt.value(), content_type);
                setServedFileHeaders(res, file_name, content_type);
                return;
            }

            res.sendJSON(404, {
                {"error", "File not found!"},
                {"status", 404},
                {"data", json::object()}
            });
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::fileRulePatchHandler() {
        return [](MbRequest &req, MbResponse &res) {
            const auto table_name = req.pathParamValue("entity");
            const auto file_name = req.pathParamValue("file");

            if (!MbEntitySchema::isValidEntityName(table_name) || !isSafeStoredFilename(file_name)) {
                res.sendJSON(400, {
                    {"error", "Invalid entity or file name."},
                    {"status", 400},
                    {"data", json::object()}
                });
                return;
            }

            const auto catalog = req.mbApp().files().findCatalogFile(table_name, file_name);
            if (!catalog.has_value()) {
                res.sendJSON(404, {
                    {"error", "File not found!"},
                    {"status", 404},
                    {"data", json::object()}
                });
                return;
            }

            const auto &auth = req.get<json>("auth", json::object());
            const auto owner_id = catalog->value("owner_id", "");
            const bool owner = !owner_id.empty() && auth.contains("id") && auth["id"].is_string() &&
                               auth["id"].get<std::string>() == owner_id;
            if (!req.isAdminAuth() && !owner) {
                res.sendJSON(req.isGuestAuth() ? 401 : 403, {
                    {"error", req.isGuestAuth() ? "Authentication required to update this file."
                                                : "Access denied!"},
                    {"status", req.isGuestAuth() ? 401 : 403},
                    {"data", json::object()}
                });
                return;
            }

            try {
                const auto &body = req.jsonBody();
                const json &rules = body.contains("rules") && body["rules"].is_object() ? body["rules"] : body;
                auto parse_rule = [&](const char *key, const char *stored_key) {
                    return fileRuleUpdate(rules, *catalog, key, stored_key);
                };
                const auto get_rule = parse_rule("get", "get_rule");
                const auto update_rule = parse_rule("update", "update_rule");
                const auto delete_rule = parse_rule("delete", "delete_rule");
                req.mbApp().files().updateCatalogRules(table_name, file_name, get_rule, update_rule, delete_rule);
                res.sendJSON(200, {
                    {"data", {
                        {"filename", file_name},
                        {"rules", {{"get", get_rule}, {"update", update_rule}, {"delete", delete_rule}}}
                    }},
                    {"error", ""},
                    {"status", 200}
                });
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                    {"error", e.what()},
                    {"status", e.code()},
                    {"data", json::object()}
                });
            } catch (const std::exception &e) {
                res.sendJSON(400, {
                    {"error", e.what()},
                    {"status", 400},
                    {"data", json::object()}
                });
            }
        };
    }

    namespace {
        bool requireFileAuth(MbRequest &req, MbResponse &res) {
            if (!req.isGuestAuth()) {
                const auto &auth = req.get<json>("auth", json::object());
                if (auth.contains("id") && auth["id"].is_string() && !auth["id"].get<std::string>().empty())
                    return true;
            }
            res.sendJSON(401, {
                {"error", "Authentication required to access this file."},
                {"status", 401},
                {"data", json::object()}
            });
            return false;
        }

        std::string authId(MbRequest &req) {
            const auto &auth = req.get<json>("auth", json::object());
            if (auth.contains("id") && auth["id"].is_string())
                return auth["id"].get<std::string>();
            return {};
        }

        std::string authEntity(MbRequest &req) {
            const auto &auth = req.get<json>("auth", json::object());
            if (auth.contains("entity") && auth["entity"].is_string())
                return auth["entity"].get<std::string>();
            return {};
        }

        bool catalogOwnerOrAdmin(MbRequest &req, const json &catalog) {
            if (req.isAdminAuth()) return true;
            const auto owner = catalog.value("owner_id", "");
            return !owner.empty() && owner == authId(req);
        }
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::customFileUploadHandler() {
        return [](MbRequest &req, MbResponse &res) {
            if (!requireFileAuth(req, res)) return;
            try {
                if (getEnvOrDefault("MB_DISABLE_FILE_UPLOADS", "0") == "1")
                    throw MbException(503, "File uploads are disabled.");
                if (!req.isMultipartFormData())
                    throw MbException(400, "Expected a multipart file upload.");

                const MbFormDataItem *upload = nullptr;
                for (const auto &part: req.formData()) {
                    if (!part.filename.empty()) {
                        upload = &part;
                        break;
                    }
                }
                if (upload == nullptr)
                    throw MbException(400, "Missing file upload.");

                const fs::path upload_path{upload->filename};
                const std::string ext = upload_path.has_extension() ? upload_path.extension().string() : std::string{};
                if (!ext.empty() && !isAllowedFileExtension(ext))
                    throw MbException(415, fmt::format("File extension `{}` is not allowed.", ext));
                if (!fileContentMatchesExtension(ext, upload->content))
                    throw MbException(415, fmt::format("File `{}` content does not match extension `{}`.",
                                                       upload->filename, ext.empty() ? "(none)" : ext));

                const auto max_file_size = req.mbApp().settings().configs().value("maxFileSize", 10 * 1024 * 1024);
                if (max_file_size > 0 && upload->content.size() > static_cast<size_t>(max_file_size))
                    throw MbException(413, fmt::format("File `{}` exceeds the maximum allowed size of {} bytes.",
                                                       upload->filename, max_file_size));

                std::string ext_lower = ext;
                toLowerCase(ext_lower);
                const auto stored = req.mbApp().files().saveCustomFile(
                    authEntity(req), authId(req), upload->filename, upload->content, safeContentType(ext_lower));
                res.sendJSON(201, {{"data", stored}, {"error", ""}, {"status", 201}});
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {{"error", e.what()}, {"status", e.code()}, {"data", json::object()}});
            }
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::customFileListHandler() {
        return [](MbRequest &req, MbResponse &res) {
            if (!requireFileAuth(req, res)) return;
            const auto items = req.isAdminAuth()
                                   ? req.mbApp().files().listCustomFiles()
                                   : req.mbApp().files().listCustomFiles(authId(req));
            res.sendJSON(200, {{"data", items}, {"error", ""}, {"status", 200}});
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::customFileServeHandler() {
        return [](MbRequest &req, MbResponse &res) {
            if (!requireFileAuth(req, res)) return;
            const auto file_name = req.pathParamValue("file");
            if (!isSafeStoredFilename(file_name)) {
                res.sendJSON(400, {{"error", "Invalid file name."}, {"status", 400}, {"data", json::object()}});
                return;
            }
            const auto catalog = req.mbApp().files().findCatalogFile("@scripts", file_name);
            if (!catalog.has_value()) {
                res.sendJSON(404, {{"error", "File not found!"}, {"status", 404}, {"data", json::object()}});
                return;
            }

            if (!catalogOwnerOrAdmin(req, *catalog)) {
                MbAccessRule rule;
                try {
                    if (catalog->contains("get_rule") && (*catalog)["get_rule"].is_string())
                        rule = MbAccessRule::fromJSON(json::parse((*catalog)["get_rule"].get<std::string>()));
                } catch (...) {
                }
                const auto &auth = req.get<json>("auth", json::object());
                const auto &verification = req.get<json>("verification", json::object());
                json record = *catalog;
                MbAccessEvalContext ctx{auth, verification, &req, &record};
                if (evaluateAccessRule(rule, ctx) != MbAccessEvalResult::Allow) {
                    res.sendJSON(403, {{"error", "Access denied!"}, {"status", 403}, {"data", json::object()}});
                    return;
                }
            }

            const auto owner_id = catalog->value("owner_id", "");
            const auto path = req.mbApp().files().customFilePath(owner_id, file_name);
            if (!path.has_value()) {
                res.sendJSON(404, {{"error", "File not found!"}, {"status", 404}, {"data", json::object()}});
                return;
            }
            auto content_type = catalog->value("content_type", "");
            if (content_type.empty()) {
                const fs::path served_path{file_name};
                const std::string ext = served_path.has_extension() ? served_path.extension().string() : std::string{};
                content_type = safeContentType(ext);
            }
            res.setStatus(200);
            res.setFileContent(*path, content_type);
            setServedFileHeaders(res, file_name, content_type);
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::customFileDeleteHandler() {
        return [](MbRequest &req, MbResponse &res) {
            if (!requireFileAuth(req, res)) return;
            const auto file_name = req.pathParamValue("file");
            if (!isSafeStoredFilename(file_name)) {
                res.sendJSON(400, {{"error", "Invalid file name."}, {"status", 400}, {"data", json::object()}});
                return;
            }
            const auto catalog = req.mbApp().files().findCatalogFile("@scripts", file_name);
            if (!catalog.has_value()) {
                res.sendJSON(404, {{"error", "File not found!"}, {"status", 404}, {"data", json::object()}});
                return;
            }
            if (!catalogOwnerOrAdmin(req, *catalog)) {
                res.sendJSON(403, {{"error", "Access denied!"}, {"status", 403}, {"data", json::object()}});
                return;
            }
            req.mbApp().files().removeCustomFile(catalog->value("owner_id", ""), file_name);
            res.sendJSON(200, {{"data", {{"filename", file_name}}}, {"error", ""}, {"status", 200}});
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::customFilePatchHandler() {
        return [](MbRequest &req, MbResponse &res) {
            if (!requireFileAuth(req, res)) return;
            const auto file_name = req.pathParamValue("file");
            if (!isSafeStoredFilename(file_name)) {
                res.sendJSON(400, {{"error", "Invalid file name."}, {"status", 400}, {"data", json::object()}});
                return;
            }
            const auto catalog = req.mbApp().files().findCatalogFile("@scripts", file_name);
            if (!catalog.has_value()) {
                res.sendJSON(404, {{"error", "File not found!"}, {"status", 404}, {"data", json::object()}});
                return;
            }
            if (!catalogOwnerOrAdmin(req, *catalog)) {
                res.sendJSON(403, {{"error", "Access denied!"}, {"status", 403}, {"data", json::object()}});
                return;
            }
            try {
                const auto &body = req.jsonBody();
                const json &rules = body.contains("rules") && body["rules"].is_object() ? body["rules"] : body;
                auto parse_rule = [&](const char *key, const char *stored_key) {
                    return fileRuleUpdate(rules, *catalog, key, stored_key);
                };
                const auto get_rule = parse_rule("get", "get_rule");
                const auto update_rule = parse_rule("update", "update_rule");
                const auto delete_rule = parse_rule("delete", "delete_rule");
                req.mbApp().files().updateCatalogRules("@scripts", file_name, get_rule, update_rule, delete_rule);
                res.sendJSON(200, {
                    {"data", {{"filename", file_name},
                              {"rules", {{"get", get_rule}, {"update", update_rule}, {"delete", delete_rule}}}}},
                    {"error", ""},
                    {"status", 200}
                });
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {{"error", e.what()}, {"status", e.code()}, {"data", json::object()}});
            }
        };
    }

    std::function<void(const MbRequest &, MbResponse &)> MbRouter::healthCheckHandler() {
        return [](const MbRequest &req, const MbResponse &res) {
            res.setHeader("Cache-Control", "no-cache");

            // Disk: data directory must be writable (no path leaked in response).
            try {
                const auto data_dir = fs::path(req.mbApp().dataDir());
                if (!fs::exists(data_dir) || !fs::is_directory(data_dir)) {
                    res.sendJSON(503, {{"status", "unavailable"}, {"reason", "disk"}});
                    return;
                }
                const auto probe = data_dir / (".mb_ready_" + generateShortId(8));
                {
                    std::ofstream out(probe, std::ios::trunc | std::ios::binary);
                    if (!out) {
                        res.sendJSON(503, {{"status", "unavailable"}, {"reason", "disk"}});
                        return;
                    }
                    out << "ok";
                    if (!out) {
                        res.sendJSON(503, {{"status", "unavailable"}, {"reason", "disk"}});
                        return;
                    }
                }
                std::error_code ec;
                fs::remove(probe, ec);
            } catch (...) {
                res.sendJSON(503, {{"status", "unavailable"}, {"reason", "disk"}});
                return;
            }

            // Database: SELECT 1 with a short timeout (see MbDatabase::readyCheck).
            if (const auto db_err = req.mbApp().db().readyCheck(); db_err.has_value()) {
                res.sendJSON(503, {{"status", "unavailable"}, {"reason", *db_err}});
                return;
            }

            res.send(200, R"({"status":"OK"})", "application/json");
        };
    }

    std::function<void(MbRequest &, MbResponse &)> MbRouter::metricsHandler() {
        return [](MbRequest &req, MbResponse &res) {
            if (!metricsEnabled(req.mbApp())) {
                res.sendJSON(404, {
                                 {"status", 404},
                                 {"error", "Not found"},
                                 {"data", json::object()}
                             });
                return;
            }

            // Use the TCP peer. remoteAddr() honors X-Forwarded-For.
            const auto peer = req.drogonRequest()->peerAddr().toIp();
            if (!metricsPeerIsLoopback(peer)) {
                if (requireAdminAuth()(req, res) == MbHandlerResponse::Handled)
                    return;
            }

            // Reads in-process counters and the SSE session table. No database session.
            res.setHeader("Cache-Control", "no-store, no-cache");
            res.send(200, renderMetrics(req.mbApp()), "text/plain; version=0.0.4; charset=utf-8");
        };
    }

    std::string MbRouter::getMimeType(const std::string &path) {
        if (path.ends_with(".js")) return "application/javascript";
        if (path.ends_with(".css")) return "text/css";
        if (path.ends_with(".html")) return "text/html";
        if (path.ends_with(".json") || path.ends_with(".map")) return "application/json";
        if (path.ends_with(".png")) return "image/png";
        if (path.ends_with(".svg")) return "image/svg+xml";
        if (path.ends_with(".ico")) return "image/x-icon";
        if (path.ends_with(".webp")) return "image/webp";
        if (path.ends_with(".woff")) return "font/woff";
        if (path.ends_with(".woff2")) return "font/woff2";
        if (path.ends_with(".txt")) return "text/plain; charset=utf-8";
        return "application/octet-stream";
    }

    std::function<void(const MbRequest &, MbResponse &)> MbRouter::handleLogs() {
        return [&](const MbRequest &req, MbResponse &res) {
            try {
                if (!MbLogger::isDbInitialized) {
                    json response;
                    response["error"] = "Log database not initialized";
                    response["status"] = 503;
                    response["data"] = json::object();
                    res.sendJSON(503, response);
                    return;
                }

                // Parse query parameters
                int limit = 50;
                std::string after;
                std::string level_filter;
                std::string min_level_filter;
                std::string search_filter;
                std::string start_date;
                std::string end_date;
                std::string admin_filter;

                if (req.hasQueryParam("after")) {
                    after = req.queryParamValue("after");
                }

                if (req.hasQueryParam("limit")) {
                    try {
                        limit = std::stoi(req.queryParamValue("limit"));
                        if (limit < 1) limit = 1;
                        if (limit > 1000) limit = 1000;
                    } catch (...) {
                        limit = 50;
                    }
                }

                if (req.hasQueryParam("level")) {
                    level_filter = req.queryParamValue("level");

                    if (level_filter != "trace" && level_filter != "debug" &&
                        level_filter != "info" && level_filter != "warn" &&
                        level_filter != "critical") {
                        level_filter.clear();
                    }
                }

                if (req.hasQueryParam("min_level")) {
                    min_level_filter = req.queryParamValue("min_level");

                    if (min_level_filter != "trace" && min_level_filter != "debug" &&
                        min_level_filter != "info" && min_level_filter != "warn" &&
                        min_level_filter != "critical") {
                        min_level_filter.clear();
                    }
                }

                if (req.hasQueryParam("search")) {
                    search_filter = req.queryParamValue("search");
                }

                if (req.hasQueryParam("start_date")) {
                    start_date = req.queryParamValue("start_date");
                }
                if (req.hasQueryParam("end_date")) {
                    end_date = req.queryParamValue("end_date");
                }

                if (req.hasQueryParam("admin")) {
                    admin_filter = req.queryParamValue("admin");
                    if (admin_filter != "hide" && admin_filter != "only") {
                        admin_filter.clear();
                    }
                }

                if (!min_level_filter.empty()) level_filter = ">" + min_level_filter;

                // Get log database instance
                auto &logsDb = req.mbApp().logs().logsDb();
                json result = logsDb.getLogs(after, limit, level_filter,
                                             search_filter, start_date, end_date,
                                             admin_filter);

                json response;
                response["error"] = "";
                response["status"] = 200;
                response["data"] = result;
                res.sendJSON(200, result);
            } catch (const MbException &e) {
                json response;
                response["error"] = e.what();
                response["status"] = 500;
                response["data"] = json::object();
                res.sendJSON(500, response);
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("Logs", "Fetch Logs Error", fmt::format("Failed to fetch logs: {}", e.what()));
                json response;
                response["error"] = "An internal error occurred.";
                response["status"] = 500;
                response["data"] = json::object();
                res.sendJSON(500, response);
            }
        };
    }

    MbRouter::Constraints MbRouter::validateConstraints(const std::vector<std::string> &constraints) {
        // Allow: Get, Post, Head, Put, Delete, Options, Patch
        Constraints result{};

        if (constraints.empty()) {
            return result;
        }

        for (auto constraint: constraints) {
            mb::toUpperCase(constraint);
            if (constraint.empty()) throw MbException(400, "Invalid redirect constraint");

            if (constraint == "GET") result.emplace_back(drogon::Get);
            else if (constraint == "POST") result.emplace_back(drogon::Post);
            else if (constraint == "HEAD") result.emplace_back(drogon::Head);
            else if (constraint == "PUT") result.emplace_back(drogon::Put);
            else if (constraint == "DELETE") result.emplace_back(drogon::Delete);
            else if (constraint == "OPTIONS") result.emplace_back(drogon::Options);
            else if (constraint == "PATCH") result.emplace_back(drogon::Patch);
            else
                throw MbException(400,
                                      std::format(
                                          "Invalid constraint. Expected '{}' to be one of: Get, Post, Head, Put, Delete, Options, Patch",
                                          constraint));
        }

        return result;
    }
}
