#include "mantisbase/core/router.h"
#include "mantisbase/core/api_keys.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/http.h"
#include "mantisbase/mantisbase.h"

namespace mb {
    void MbRouter::registerApiKeyRoutes() {
        const MbMiddlewares authEntityMiddleware = {resolveAuthEntity()};

        // MbEntity-scoped API key routes
        Post("/api/v1/auth/:entity_name/api-keys", [](MbRequest &req, const MbResponse &res) {
            try {
                auto auth = req.get<json>("auth", json::object());
                auto verification = req.get<json>("verification", json::object());

                if (!verification.contains("verified") || !verification["verified"].get<bool>()) {
                    res.sendJSON(401, {{"status", 401}, {"data", json::object()}, {"error", "Authentication required"}});
                    return;
                }

                auto user_id = auth["id"].get<std::string>();
                auto entity_name = trim(req.pathParamValue("entity_name"));

                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                if (!body.is_object()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "Expected a JSON object."}});
                    return;
                }

                std::string requested_user;
                if (body.contains("user_id") && !body["user_id"].is_null()) {
                    if (!body["user_id"].is_string()) {
                        res.sendJSON(400, {{"status", 400}, {"data", json::object()},
                                           {"error", "`user_id` must be a string."}});
                        return;
                    }
                    requested_user = trim(body["user_id"].get<std::string>());
                }

                if (req.isAdminAuth()) {
                    if (requested_user.empty()) {
                        res.sendJSON(400, {{"status", 400}, {"data", json::object()},
                                           {"error", "Admins must provide the `user_id` that owns this API key."}});
                        return;
                    }
                    if (!req.mbApp().entity(entity_name).read(requested_user).has_value()) {
                        res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "User not found"}});
                        return;
                    }
                    user_id = requested_user;
                } else if (auth.value("entity", "") != entity_name ||
                           (!requested_user.empty() && requested_user != user_id)) {
                    res.sendJSON(403, {{"status", 403}, {"data", json::object()},
                                       {"error", "You can only manage your own API keys."}});
                    return;
                }

                const auto label = body.value("label", "API Key");
                const auto permissions = body.value("permissions", json::array());
                const auto expires_at = body.value("expires_at", "");

                auto result = req.mbApp().auth().apiKey().create(entity_name, user_id, label, permissions, expires_at);
                result["user_id"] = user_id;
                res.sendJSON(201, {{"status", 201}, {"data", result}, {"error", ""}});
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {{"status", e.code()}, {"data", json::object()}, {"error", e.what()}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("API Keys", "Handler Error", fmt::format("API key error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, authEntityMiddleware);

        Get("/api/v1/auth/:entity_name/api-keys", [](MbRequest &req, const MbResponse &res) {
            try {
                auto& auth = req.get<json>("auth", json::object());
                auto& verification = req.get<json>("verification", json::object());

                if (!verification.contains("verified") || !verification["verified"].get<bool>()) {
                    res.sendJSON(401, {{"status", 401}, {"data", json::object()}, {"error", "Authentication required"}});
                    return;
                }

                auto user_id = auth["id"].get<std::string>();
                const auto entity_name = trim(req.pathParamValue("entity_name"));
                const auto requested_user = req.hasQueryParam("user_id")
                                                ? trim(req.queryParamValue("user_id"))
                                                : std::string{};

                if (req.isAdminAuth()) {
                    user_id = requested_user;
                } else if (auth.value("entity", "") != entity_name || user_id.empty() ||
                           (!requested_user.empty() && requested_user != user_id)) {
                    res.sendJSON(403, {{"status", 403}, {"data", json::object()},
                                       {"error", "You can only manage your own API keys."}});
                    return;
                }

                auto keys = req.mbApp().auth().apiKey().list(entity_name, user_id);
                res.sendJSON(200, {{"status", 200}, {"data", keys}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("API Keys", "Handler Error", fmt::format("API key error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, authEntityMiddleware);

        Delete("/api/v1/auth/:entity_name/api-keys/:id", [this](MbRequest &req, const MbResponse &res) {
            try {
                auto auth = req.get<json>("auth", json::object());
                auto verification = req.get<json>("verification", json::object());

                if (!verification.contains("verified") || !verification["verified"].get<bool>()) {
                    res.sendJSON(401, {{"status", 401}, {"data", json::object()}, {"error", "Authentication required"}});
                    return;
                }

                const auto user_id = auth["id"].get<std::string>();
                const auto auth_entity = auth["entity"].get<std::string>();
                const auto entity_name = trim(req.pathParamValue("entity_name"));
                auto key_id = trim(req.pathParamValue("id"));

                const auto &api_keys = req.mbApp().auth().apiKey();
                const bool revoked = auth_entity == "mb_admins"
                                         ? api_keys.revoke(key_id, entity_name, "")
                                         : api_keys.revoke(key_id, entity_name, user_id);

                if (revoked) {
                    res.sendJSON(200, {{"status", 200}, {"data", {{"deleted", true}}}, {"error", ""}});
                } else {
                    res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "API key not found"}});
                }
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("API Keys", "Handler Error", fmt::format("API key error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, authEntityMiddleware);

        // System-scoped API key routes (admin)
        const MbMiddlewares adminAuth = {requireAdminAuth()};

        Post("/api/v1/sys/api-keys", [](MbRequest &req, const MbResponse &res) {
            try {
                auto auth = req.get<json>("auth", json::object());
                auto user_id = auth["id"].get<std::string>();

                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                const auto label = body.value("label", "Admin API Key");
                const auto permissions = body.value("permissions", json::array());
                const auto expires_at = body.value("expires_at", "");
                if (body.contains("user_id") && body["user_id"].is_string() &&
                    !body["user_id"].get<std::string>().empty()) {
                    user_id = body["user_id"].get<std::string>();
                }
                if (!req.mbApp().entity("mb_admins").read(user_id).has_value()) {
                    res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "Admin not found"}});
                    return;
                }

                auto result = req.mbApp().auth().apiKey().createAdmin(user_id, label, permissions, expires_at);
                result["user_id"] = user_id;
                res.sendJSON(201, {{"status", 201}, {"data", result}, {"error", ""}});
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {{"status", e.code()}, {"data", json::object()}, {"error", e.what()}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("API Keys", "Handler Error", fmt::format("API key error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Get("/api/v1/sys/api-keys", [](const MbRequest &req, const MbResponse &res) {
            try {
                auto keys = req.mbApp().auth().apiKey().listAdmin();
                res.sendJSON(200, {{"status", 200}, {"data", keys}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("API Keys", "Handler Error", fmt::format("API key error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Delete("/api/v1/sys/api-keys/:id", [](MbRequest &req, const MbResponse &res) {
            try {
                auto key_id = trim(req.pathParamValue("id"));

                if (req.mbApp().auth().apiKey().revokeById(key_id)) {
                    res.sendJSON(200, {{"status", 200}, {"data", {{"deleted", true}}}, {"error", ""}});
                } else {
                    res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "API key not found"}});
                }
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("API Keys", "Handler Error", fmt::format("API key error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);
    }
} // mb
