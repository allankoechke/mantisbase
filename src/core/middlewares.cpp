#include "../include/mantisbase/core/middlewares.h"
#include "../include/mantisbase/mantis.h"
#include "../include/mantisbase/core/models/entity.h"
#include "../include/mantisbase/core/models/entity_schema.h"
#include "../include/mantisbase/core/models/access_rules.h"
#include "../include/mantisbase/core/api_keys.h"
#include "../include/mantisbase/core/api_key_permissions.h"
#include "../include/mantisbase/core/expr_evaluator.h"
#include "../include/mantisbase/core/metrics.h"
#include "../include/mantisbase/utils/crypto_utils.h"
#include "models/list_rule.h"
#include <unordered_map>
#include <deque>
#include <chrono>
#include <mutex>
#include <optional>

namespace mb {
    namespace {
        json entityRouteNotFoundResponse(const std::string &method, const std::string &path) {
            return {
                {"status", 404},
                {"error", std::format("{} {} Route Not Found", method, path)},
                {"data", json::object()}
            };
        }

        MbHandlerResponse sendAccessDenied(const MbResponse &res) {
            res.sendJSON(403, {
                             {"status", 403},
                             {"data", json::object()},
                             {"error", "Access denied!"}
                         });
            return MbHandlerResponse::Handled;
        }

        std::optional<json> requireAuthenticatedUser(MbRequest &req, const MbResponse &res) {
            const auto &verification = req.get<json>("verification", json::object());

            if (verification.empty()) {
                res.sendJSON(401, {
                                 {"data", json::object()},
                                 {"status", 401},
                                 {"error", "Auth required to access this resource!"}
                             });
                return std::nullopt;
            }

            if (!verification.contains("verified") ||
                !verification["verified"].is_boolean() ||
                !verification["verified"].get<bool>()) {
                const auto err_str = verification["error"].empty()
                                         ? "Token Verification Error"
                                         : verification["error"].get<std::string>();
                res.sendJSON(401, {
                                 {"data", json::object()},
                                 {"status", 401},
                                 {"error", err_str}
                             });
                return std::nullopt;
            }

            auto auth = req.get<json>("auth", json::object());
            if (auth["user"].is_null() || !auth["user"].is_object()) {
                res.sendJSON(401, {
                                 {"data", json::object()},
                                 {"status", 401},
                                 {"error", "Auth user not found!"}
                             });
                return std::nullopt;
            }

            return auth;
        }

        // Stored row for `@record`, or null. Handlers trim ids the same way.
        json loadRuleRecord(const MbEntity &entity, const std::string &raw_id) {
            const auto id = trim(raw_id);
            if (id.empty()) return nullptr;
            auto record = entity.read(id);
            return record.has_value() ? std::move(*record) : json(nullptr);
        }

        // Items of a batch request, or an empty array when the handler will reject the body.
        json batchRuleItems(const MbRequest &req) {
            const auto &[parsed, err] = req.bodyAsJson();
            json items = json::array();
            if (!err.empty()) return items;
            if (parsed.is_array()) {
                items = parsed;
            } else if (parsed.is_object() && parsed.contains("records") && parsed["records"].is_array()) {
                items = parsed["records"];
            } else if (parsed.is_object() && parsed.contains("ids") && parsed["ids"].is_array()) {
                items = parsed["ids"];
            }
            return static_cast<int>(items.size()) <= MAX_BATCH_SIZE ? items : json::array();
        }

        MbHandlerResponse checkEntityAccess(MbRequest &req, const MbResponse &res, const std::string &entity_name,
                                            const std::string &trace_msg, const bool filters_rows = false) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);
                const auto &auth = req.get<json>("auth", json::object());
                const auto method = req.method();

                if (!(method == "GET"
                      || method == "POST"
                      || method == "PATCH"
                      || method == "DELETE")) {
                    res.sendJSON(400, {
                                     {"status", 400},
                                     {"data", json::object()},
                                     {"error", "Unsupported method `" + method + "`"}
                                 });
                    return MbHandlerResponse::Handled;
                }

                const MbAccessRule rule = method == "GET"
                                            ? (req.hasPathParam("id")
                                                   ? entity->getRule()
                                                   : entity->listRule())
                                            : method == "POST"
                                                  ? entity->addRule()
                                                  : method == "PATCH"
                                                        ? entity->updateRule()
                                                        : entity->deleteRule();

                if (req.isAdminAuth()) {
                    return MbHandlerResponse::Unhandled;
                }

                const auto &verification = req.get<json>("verification", json::object());
                const bool reads_record = ruleReadsRecord(rule);

                // Form fields are written like JSON fields, so the rule has to see them.
                std::optional<json> form_body;
                if (rule.mode() == "custom" && req.isMultipartFormData()) {
                    try {
                        req.parseFormDataToEntity(*entity);
                        form_body = req.jsonBody();
                    } catch (const std::exception &) {
                        // The route handler rejects the malformed form.
                    }
                }

                const auto evaluate = [&](const json *record, const json *body) {
                    return evaluateAccessRule(rule, {
                                                  .auth = auth, .verification = verification, .req = &req,
                                                  .record = record, .body = body
                                              });
                };

                auto result = MbAccessEvalResult::DenyForbidden;
                const bool batch_route = req.path().rfind("/api/v1/batch/entities/", 0) == 0;
                const auto items = batch_route && rule.mode() == "custom" ? batchRuleItems(req) : json::array();
                if (!items.empty()) {
                    result = MbAccessEvalResult::Allow;
                    for (const auto &item: items) {
                        const json body = item.is_string() ? json{{"id", item}} : item.is_object() ? item : json::object();
                        json record;
                        if (reads_record && method != "POST") {
                            const auto id = body.contains("id") && body["id"].is_string()
                                                ? body["id"].get<std::string>()
                                                : std::string{};
                            record = loadRuleRecord(*entity, id);
                            // The handler reports missing rows for each item.
                            if (record.is_null() && !req.isGuestAuth()) continue;
                        }
                        result = evaluate(&record, &body);
                        if (result != MbAccessEvalResult::Allow) break;
                    }
                } else if (reads_record && method == "GET" && !req.hasPathParam("id")) {
                    result = filters_rows
                                 ? evaluateListAccess(*entity, rule,
                                                      {.auth = auth, .verification = verification, .req = &req})
                                 : deniedResult(auth);
                } else if (reads_record && method != "POST" && !batch_route) {
                    const auto id = req.hasPathParam("id") ? trim(req.pathParamValue("id")) : std::string{};
                    const auto record = loadRuleRecord(*entity, id);
                    if (!record.is_null()) {
                        result = evaluate(&record, form_body ? &*form_body : nullptr);
                    } else if (id.empty() || req.isGuestAuth()) {
                        result = deniedResult(auth);
                    } else {
                        res.sendJSON(404, {
                                         {"data", json::object()},
                                         {"status", 404},
                                         {"error", "Resource not found!"}
                                     });
                        return MbHandlerResponse::Handled;
                    }
                } else {
                    result = evaluate(nullptr, form_body ? &*form_body : nullptr);
                }
                if (result == MbAccessEvalResult::Allow) {
                    return MbHandlerResponse::Unhandled;
                }

                const auto [status, error] = accessEvalHttpError(result, rule);
                if (result == MbAccessEvalResult::DenyUnauthenticated && !verification.empty() &&
                    verification.contains("error") && verification["error"].is_string() &&
                    !verification["error"].get<std::string>().empty()) {
                    res.sendJSON(status, {
                                     {"data", json::object()},
                                     {"status", status},
                                     {"error", verification["error"]}
                                 });
                } else {
                    res.sendJSON(status, {
                                     {"data", json::object()},
                                     {"status", status},
                                     {"error", error}
                                 });
                }
                return MbHandlerResponse::Handled;
            } catch (std::exception &e) {
                req.mbApp().logger().critical("Access", "Access Check Error",
                                              fmt::format("Access check error: {}", e.what()));
                res.sendJSON(500, {
                                 {"status", 500},
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."}
                             });
                return MbHandlerResponse::Handled;
            }
        }
    }

    MbMiddlewareFn getAuthToken() {
        return [](MbRequest &req, MbResponse &_) {
            try {
                json auth;
                auth["type"] = "guest";
                auth["mode"] = "none";
                auth["token"] = nullptr;
                auth["id"] = nullptr;
                auth["entity"] = nullptr;
                auth["user"] = nullptr;
                auth["auth_method"] = nullptr;

                const auto token = trim(req.resolveAuthToken());

                if (!token.empty()) {
                    if (token.starts_with("mb_sk_")) {
                        // Mark API key requests
                        auth["mode"] = "api";

                        // API key authentication
                        const auto key_hash = MbApiKeyMgr::hashApiKey(token);
                        auto key_info = req.mbApp().auth().apiKey().lookupByHash(key_hash);

                        if (key_info.has_value()) {
                            auto &info = key_info.value();
                            const auto entity_name = info["entity_name"].get<std::string>();
                            const auto user_id = info["user_id"].get<std::string>();
                            if (!req.mbApp().auth().apiKey().ownerExists(entity_name, user_id)) {
                                req.set("auth", auth);
                                req.set("verification", json::object());
                                return MbHandlerResponse::Unhandled;
                            }

                            auth["type"] = entity_name == "mb_admins" ? "admin" : "user";
                            auth["id"] = user_id;
                            auth["entity"] = entity_name;
                            auth["auth_method"] = "api_key";
                            auth["permissions"] = info.value("permissions", json::array());

                            try {
                                const auto user_entity = req.mbApp().entityPtr(entity_name);
                                if (auto user = user_entity->read(user_id); user.has_value()) {
                                    auto u = user.value();
                                    user_entity->omitHiddenFields(u);
                                    auth["user"] = u;
                                }
                            } catch (...) {
                            }

                            if (auth["user"].is_null() || !auth["user"].is_object()) {
                                req.set("auth", auth);
                                req.set("verification", json::object());
                                return MbHandlerResponse::Unhandled;
                            }

                            req.set("auth", auth);

                            // Fake a verified verification object for downstream middleware
                            json verification;
                            verification["verified"] = true;
                            verification["claims"] = {{"id", auth["id"]}, {"entity", auth["entity"]}};
                            verification["error"] = "";
                            req.set("verification", verification);
                            return MbHandlerResponse::Unhandled;
                        }
                    }

                    // JWT token (starts with eyJ or any other non-api-key format)
                    auth["token"] = token;
                }

                req.set("auth", auth);
                req.set("verification", json::object());
                return MbHandlerResponse::Unhandled;
            } catch (const std::exception &e) {
                std::cout << "Failed to get access token: " << e.what() << std::endl;
                throw MbException(500, "An internal error occurred.");
            }
        };
    }

    MbMiddlewareFn enforceApiKeyPermissions() {
        return [](MbRequest &req, const MbResponse &res) {
            const auto auth = req.get<json>("auth", json::object());
            if (!auth.contains("auth_method") || !auth["auth_method"].is_string() ||
                auth["auth_method"].get<std::string>() != "api_key") {
                return MbHandlerResponse::Unhandled;
            }

            const auto permissions = auth.value("permissions", json::array());
            if (const auto denied = apiKeyRequestDenied(permissions, req.method(), req.path())) {
                res.sendJSON(403, {
                                 {"status", 403},
                                 {"data", json::object()},
                                 {"error", *denied}
                             });
                return MbHandlerResponse::Handled;
            }
            return MbHandlerResponse::Unhandled;
        };
    }

    MbMiddlewareFn hydrateContextData() {
        return [](MbRequest &req, MbResponse &) {
            // Get the auth var from the context, resort to empty object if it's not set.
            auto auth = req.get<json>("auth", json::object());

            // Expand logged user if token is present and query user information if it exists
            if (auth.contains("token") && !auth["token"].is_null() && !auth["token"].empty()) {
                const auto token = auth.at("token").get<std::string>();

                // If token validation worked, lets get data from database
                const json resp = req.mbApp().auth().verifyToken(token);
                req.set("verification", resp);

                // Update context data and exit from middleware if not verified
                if (!resp.at("verified").get<bool>()) {
                    req.set("auth", auth); // Update the `auth` data
                    return MbHandlerResponse::Unhandled;
                }

                // If token is valid, try getting user record from db and populate context record
                auto claims = resp["claims"];
                const auto user_id = claims["id"].get<std::string>();
                const auto user_table = claims["entity"].get<std::string>();

                // Update auth keys ...
                auth["id"] = user_id;
                auth["entity"] = user_table;

                // Set type to user since token is valid, but user record may be invalid
                auth["type"] = user_table == "mb_admins" ? "admin" : "user";
                auth["mode"] = "jwt";
                auth["auth_method"] = "jwt";

                try {
                    const auto user_entity = req.mbApp().entityPtr(user_table);
                    if (const auto user = user_entity->read(user_id); user.has_value()) {
                        auth["user"] = user.value();
                    }
                } catch (...) {
                } // Ignore errors for now
            }

            req.set("auth", auth); // Update the `auth` data
            return MbHandlerResponse::Unhandled;
        };
    }

    MbMiddlewareFn resolveSchema() {
        return [](const MbRequest &req, const MbResponse &res) {
            const auto schema_id_or_name = trim(req.pathParamValue("schema_name_or_id"));
            if (schema_id_or_name.empty()) {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            try {
                const auto schema_id = schema_id_or_name.starts_with("mbt_")
                                           ? schema_id_or_name
                                           : (MbEntitySchema::isValidEntityName(schema_id_or_name)
                                                  ? MbEntitySchema::genEntityId(schema_id_or_name)
                                                  : throw MbException(400, "Invalid entity name/id"));

                if (!schema_id_or_name.starts_with("mbt_") &&
                    req.mbApp().hasEntity(schema_id_or_name)) {
                    return MbHandlerResponse::Unhandled;
                }

                MbEntitySchema::getTable(req.mbApp(), schema_id);
                return MbHandlerResponse::Unhandled;
            } catch (const MbException &e) {
                if (e.code() == 404 || e.code() == 400) {
                    res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                    return MbHandlerResponse::Handled;
                }

                res.sendJSON(e.code(), {
                                 {"status", e.code()},
                                 {"data", json::object()},
                                 {"error", e.code() >= 500 ? "An internal error occurred." : e.what()}
                             });
                return MbHandlerResponse::Handled;
            }
        };
    }

    MbMiddlewareFn resolveAuthEntity() {
        return [](const MbRequest &req, const MbResponse &res) {
            const auto entity_name = trim(req.pathParamValue("entity_name"));
            if (entity_name.empty() || !MbEntitySchema::isValidEntityName(entity_name)) {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            if (!req.mbApp().hasEntity(entity_name)) {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            const auto entity = req.mbApp().entityPtr(entity_name);
            if (entity->isSystem() || !entity->hasApi() || entity->type() != "auth") {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            return MbHandlerResponse::Unhandled;
        };
    }

    MbMiddlewareFn resolveEntity() {
        return [](const MbRequest &req, const MbResponse &res) {
            const auto entity_name = trim(req.pathParamValue("entity_name"));
            if (entity_name.empty() || !MbEntitySchema::isValidEntityName(entity_name)) {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            if (!req.mbApp().hasEntity(entity_name)) {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            const auto entity = req.mbApp().entityPtr(entity_name);
            if (entity->isSystem() || !entity->hasApi()) {
                res.sendJSON(404, entityRouteNotFoundResponse(req.method(), req.path()));
                return MbHandlerResponse::Handled;
            }

            return MbHandlerResponse::Unhandled;
        };
    }

    MbMiddlewareFn rejectViewMutations() {
        return [](const MbRequest &req, const MbResponse &res) {
            const auto entity_name = trim(req.pathParamValue("entity_name"));
            const auto entity = req.mbApp().entityPtr(entity_name);
            if (entity->type() == "view") {
                res.sendJSON(400, {
                                 {"status", 400},
                                 {"data", json::object()},
                                 {"error", "Views are read-only"}
                             });
                return MbHandlerResponse::Handled;
            }

            return MbHandlerResponse::Unhandled;
        };
    }

    MbMiddlewareFn hasEntityAccess(const bool filters_rows) {
        std::string msg = MB_FUNC();
        return [msg, filters_rows](MbRequest &req, const MbResponse &res) {
            const auto entity_name = trim(req.pathParamValue("entity_name"));
            return checkEntityAccess(req, res, entity_name, msg, filters_rows);
        };
    }

    MbMiddlewareFn hasAccess(const std::string &entity_name) {
        std::string msg = MB_FUNC();
        return [entity_name, msg](MbRequest &req, const MbResponse &res) {
            return checkEntityAccess(req, res, entity_name, msg);
        };
    }

    MbMiddlewareFn requireExprEval(const std::string &expr) {
        return [expr](MbRequest &req, const MbResponse &res) {
            const auto &auth = req.get<json>("auth", json::object());
            const auto vars = buildAccessExprVars(req, auth);

            bool allowed = false;
            {
                MetricsNanos timer(&metricsAddAccessRule);
                allowed = Expr::eval(expr, vars);
            }
            if (allowed) {
                return MbHandlerResponse::Unhandled;
            }

            return sendAccessDenied(res);
        };
    }

    MbMiddlewareFn requireGuestOnly() {
        return [](MbRequest &req, const MbResponse &res) {
            const auto &auth = req.get<json>("auth", json::object());
            if (req.isGuestAuth())
                return MbHandlerResponse::Unhandled;

            res.sendJSON(403, {
                             {"status", 403},
                             {"data", json::object()},
                             {"data", "Only guest users allowed to access this resource."}
                         });
            return MbHandlerResponse::Handled;
        };
    }

    MbMiddlewareFn requireAdminAuth() {
        return [](MbRequest &req, const MbResponse &res) {
            try {
                // Require admin authentication
                const auto &verification = req.get<json>("verification", json::object());

                if (verification.empty()) {
                    // Send auth error
                    res.sendJSON(401, {
                                     {"data", json::object()},
                                     {"status", 401},
                                     {"error", "Auth required to access this resource!"}
                                 });
                    return MbHandlerResponse::Handled;
                }

                const bool ok = verification.contains("verified") &&
                                verification["verified"].is_boolean() &&
                                verification["verified"].get<bool>();
                if (ok) {
                    const auto &auth = req.get<json>("auth", json::object());
                    // logEntry::trace("Ver User MbAuth: {}", auth.dump());

                    // Check if verified user object is valid, if not throw auth error
                    if (auth["user"].is_null() || !auth["user"].is_object()) {
                        res.sendJSON(401, {
                                         {"data", json::object()},
                                         {"status", 401},
                                         {"error", "Auth user not found!"}
                                     });
                        return MbHandlerResponse::Handled;
                    }

                    // logEntry::trace("MbAuth: {}", auth.dump());
                    // Ensure the auth user was for admin table
                    if (auth["entity"].get<std::string>() == "mb_admins") {
                        return MbHandlerResponse::Unhandled;
                    }

                    // Send auth error
                    res.sendJSON(403, {
                                     {"data", json::object()},
                                     {"status", 403},
                                     {"error", "Admin auth required to access this resource."}
                                 });
                    return MbHandlerResponse::Handled;
                }

                // Send auth error
                const auto err_str = verification["error"].empty() ? "Token Verification Error" : verification["error"];
                res.sendJSON(401, {
                                 {"data", json::object()},
                                 {"status", 401},
                                 {"error", err_str}
                             });
                return MbHandlerResponse::Handled;
            } catch (std::exception &e) {
                req.mbApp().logger().critical("MbAuth", "Admin Authentication Error",
                                              fmt::format("Error authenticating as admin: {}", e.what()));
                // Send auth error
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"status", 500},
                                 {"error", "An internal error occurred."}
                             });
                return MbHandlerResponse::Handled;
            }
        };
    }

    MbMiddlewareFn envGateMiddleware(const std::string &env_var, const bool block_when_truthy) {
        return [env_var, block_when_truthy](MbRequest &req, const MbResponse &res) {
            if (strToBool(getEnvOrDefault(env_var, "")) == block_when_truthy) {
                // Let the user know resource action is temporarily disabled
                res.sendJSON(503, {
                                 {"data", json::object()},
                                 {"status", 503},
                                 {"error", "Resource action temporarily disabled"}
                             }
                );
                return REQUEST_HANDLED;
            }

            return REQUEST_PENDING;
        };
    }

    MbMiddlewareFn settingsFeatureGate(const std::string &setting_key) {
        return [setting_key](const MbRequest &req, const MbResponse &res) {
            if (!req.mbApp().settings().configs().value(setting_key, false)) {
                return MbHandlerResponse::Unhandled;
            }

            res.sendJSON(503, {
                             {"data", json::object()},
                             {"status", 503},
                             {"error", "This feature has been disabled."}
                         });
            return MbHandlerResponse::Handled;
        };
    }

    MbMiddlewareFn requireAdminOrEntityAuth(const std::string &entity_name) {
        return [entity_name](MbRequest &req, const MbResponse &res) {
            const auto auth = requireAuthenticatedUser(req, res);
            if (!auth.has_value()) {
                return MbHandlerResponse::Handled;
            }

            if (!auth->contains("entity") || !(*auth)["entity"].is_string()) {
                return sendAccessDenied(res);
            }

            const auto user_entity = auth->at("entity").get<std::string>();
            if (user_entity == "mb_admins" || user_entity == entity_name) {
                return MbHandlerResponse::Unhandled;
            }

            res.sendJSON(403, {
                             {"status", 403},
                             {"data", json::object()},
                             {"error", std::format("Admin or `{}` auth required to access this resource.", entity_name)}
                         });
            return MbHandlerResponse::Handled;
        };
    }

    MbMiddlewareFn requireEntityAuth(const std::string &entity_name) {
        return [entity_name](MbRequest &req, const MbResponse &res) {
            const auto auth = requireAuthenticatedUser(req, res);
            if (!auth.has_value()) {
                return MbHandlerResponse::Handled;
            }

            if (!auth->contains("entity") || !(*auth)["entity"].is_string() ||
                auth->at("entity").get<std::string>() != entity_name) {
                res.sendJSON(403, {
                                 {"status", 403},
                                 {"data", json::object()},
                                 {"error", std::format("Auth required from entity `{}`.", entity_name)}
                             });
                return MbHandlerResponse::Handled;
            }

            return MbHandlerResponse::Unhandled;
        };
    }

    // Rate limiting storage structure
    namespace {
        struct RateLimitEntry {
            std::deque<std::chrono::steady_clock::time_point> requests;
        };

        // In-memory storage for rate limit tracking
        // Key: identifier (IP address or user ID)
        // Value: deque of request timestamps within the window
        std::unordered_map<std::string, RateLimitEntry> rate_limit_store;
        std::mutex rate_limit_mutex;
        constexpr auto CLEANUP_INTERVAL = std::chrono::minutes(5);

        // Timestamp of the last full sweep of rate_limit_store (guarded by
        // rate_limit_mutex). The sweep evicts entries for identifiers that were
        // seen once and never returned, which the per-identifier cleanup can
        // never reach.
        std::chrono::steady_clock::time_point last_global_sweep{};

        // An entry whose most recent request is older than this is stale: all of
        // its timestamps are outside every rate-limit window, so it can be
        // evicted. MUST be >= the largest window passed to rateLimit() (the
        // largest currently in use is 1 hour for admin setup).
        constexpr auto STALE_ENTRY_TTL = std::chrono::hours(1);
    }

    MbMiddlewareFn rateLimit(
        int max_requests,
        int window_seconds,
        bool use_user_id) {
        std::string msg = MB_FUNC();

        return [max_requests, window_seconds, use_user_id](
            MbRequest &req, const MbResponse &res) {
            // MB_DISABLE_RATE_LIMIT can be set in production to help with test harness
            // without which, tests fail
            if (const char *test_disable = std::getenv("MB_DISABLE_RATE_LIMIT");
                test_disable && std::string(test_disable) == "1") {
                return MbHandlerResponse::Unhandled;
            }

            try {
                // Determine the identifier for rate limiting
                std::string identifier;

                if (use_user_id) {
                    // Try to get user ID from auth context
                    const auto &auth = req.get<json>("auth", json::object());
                    if (auth.contains("id") && !auth["id"].is_null()) {
                        identifier = auth["id"].get<std::string>();
                    } else {
                        // Fallback to IP if no user ID available
                        identifier = req.remoteAddr();
                    }
                } else {
                    // Use IP address
                    identifier = req.remoteAddr();
                }

                if (identifier.empty()) {
                    // If we can't identify the client, allow the request
                    // (could also deny, but allowing is safer for legitimate users)
                    req.mbApp().logger().warn("Rate Limit Client Unknown",
                                              "Rate limit: Unable to identify client, allowing request");
                    return MbHandlerResponse::Unhandled;
                }

                const auto now = std::chrono::steady_clock::now();
                const auto window_duration = std::chrono::seconds(window_seconds);
                const auto cutoff_time = now - window_duration;

                // Lock for thread-safe access
                std::lock_guard<std::mutex> lock(rate_limit_mutex);

                // Periodically sweep the whole store so entries for identifiers
                // that were seen once and never came back (e.g. IP scans,
                // spoofed source IPs) don't accumulate without bound. Throttled
                // to once per CLEANUP_INTERVAL and piggybacked on request
                // traffic, so it costs nothing when idle.
                if (now - last_global_sweep > CLEANUP_INTERVAL) {
                    last_global_sweep = now;
                    for (auto it = rate_limit_store.begin(); it != rate_limit_store.end();) {
                        const auto &reqs = it->second.requests;
                        if (reqs.empty() || now - reqs.back() > STALE_ENTRY_TTL) {
                            it = rate_limit_store.erase(it);
                        } else {
                            ++it;
                        }
                    }
                }

                // Get or create entry for this identifier
                auto &entry = rate_limit_store[identifier];

                // Cleanup old requests outside the window
                while (!entry.requests.empty() && entry.requests.front() < cutoff_time) {
                    entry.requests.pop_front();
                }

                // Check if rate limit exceeded
                if (entry.requests.size() >= static_cast<size_t>(max_requests)) {
                    // Calculate retry-after seconds (time until oldest request expires)
                    const auto oldest_request = entry.requests.front();
                    const auto retry_after = std::chrono::duration_cast<std::chrono::seconds>(
                                                 window_duration - (now - oldest_request)
                                             ).count() + 1; // Add 1 second buffer

                    // Set rate limit headers
                    res.setHeader("X-RateLimit-Limit", std::to_string(max_requests));
                    res.setHeader("X-RateLimit-Remaining", "0");
                    // Calculate reset time (Unix timestamp when the window expires)
                    const auto reset_time = std::chrono::duration_cast<std::chrono::seconds>(
                                                std::chrono::system_clock::now().time_since_epoch()
                                            ).count() + retry_after;
                    res.setHeader("X-RateLimit-Reset", std::to_string(reset_time));
                    res.setHeader("Retry-After", std::to_string(retry_after));

                    // Send 429 Too Many Requests response
                    res.sendJSON(429, {
                                     {"status", 429},
                                     {"data", json::object()},
                                     {
                                         "error", std::format(
                                             "Rate limit exceeded. Maximum {} requests per {} seconds. Retry after {} seconds.",
                                             max_requests, window_seconds, retry_after
                                         )
                                     }
                                 });

                    req.mbApp().logger().warn("Rate Limit Exceeded", fmt::format(
                                                  "Rate limit exceeded for identifier: {} ({} requests in {}s window)",
                                                  identifier, entry.requests.size(), window_seconds));

                    return MbHandlerResponse::Handled;
                }

                // Add current request timestamp
                entry.requests.push_back(now);

                // Set rate limit headers for successful requests
                const auto remaining = max_requests - static_cast<int>(entry.requests.size());
                res.setHeader("X-RateLimit-Limit", std::to_string(max_requests));
                res.setHeader("X-RateLimit-Remaining", std::to_string(remaining));
                // Calculate reset time (Unix timestamp when the oldest request in window expires)
                if (!entry.requests.empty()) {
                    const auto time_until_reset = std::chrono::duration_cast<std::chrono::seconds>(
                        window_duration - (now - entry.requests.front())
                    ).count();
                    const auto reset_time = std::chrono::duration_cast<std::chrono::seconds>(
                                                std::chrono::system_clock::now().time_since_epoch()
                                            ).count() + time_until_reset;
                    res.setHeader("X-RateLimit-Reset", std::to_string(reset_time));
                } else {
                    const auto reset_time = std::chrono::duration_cast<std::chrono::seconds>(
                                                std::chrono::system_clock::now().time_since_epoch()
                                            ).count() + window_seconds;
                    res.setHeader("X-RateLimit-Reset", std::to_string(reset_time));
                }

                return MbHandlerResponse::Unhandled;
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("Rate Limit Middleware Error",
                                              fmt::format("Rate limit middleware error: {}", e.what()));
                // Fail closed: a broken limiter must not become a free bypass.
                res.sendJSON(429, {
                                 {"status", 429},
                                 {"data", json::object()},
                                 {"error", "Rate limiting unavailable. Please try again later."}
                             });
                return MbHandlerResponse::Handled;
            }
        };
    }
}
