#include "mantisbase/core/router.h"
#include "mantisbase/core/oauth.h"
#include "mantisbase/core/http.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/mantisbase.h"

namespace mb {
    namespace {
        bool rejectDisabledOAuth(const MbRequest &req, const MbResponse &res) {
            const auto entity_name = trim(req.pathParamValue("entity_name"));
            const auto reason = req.mbApp().entity(entity_name).authMethodDisabledReason("oauth");
            if (reason.empty())
                return false;
            res.sendJSON(403, {
                             {"status", 403},
                             {"data", json::object()},
                             {"error", reason}
                         });
            return true;
        }
    }

    void MbRouter::registerOAuthRoutes() {
        const MbMiddlewares authEntityMiddleware = {resolveAuthEntity()};

        // User-facing OAuth routes
        Get("/api/v1/auth/:entity_name/oauth/authorize/:provider",
            [](const MbRequest &req, const MbResponse &res) {
                try {
                    if (rejectDisabledOAuth(req, res))
                        return;

                    const auto entity_name = trim(req.pathParamValue("entity_name"));
                    const auto provider = trim(req.pathParamValue("provider"));
                    auto redirect_uri = req.queryParamValue("redirect_uri");

                    if (redirect_uri.empty()) {
                        auto base = req.mbApp().settings().configs().value("siteDomain", std::string{});
                        if (base.empty()) {
                            base = std::format("http://{}", req.headerValue("Host"));
                        }
                        while (!base.empty() && base.back() == '/')
                        {
                            base.pop_back();
                        }
                        redirect_uri = std::format("{}/api/v1/auth/{}/oauth/callback/{}",
                                                   base, entity_name, provider);
                    }

                    auto result = req.mbApp().auth().oauth().buildAuthorizeUrl(entity_name, provider, redirect_uri);
                    res.setRedirect(result["authorize_url"].get<std::string>());
                } catch (const std::exception &e) {
                    req.mbApp().logger().critical("OAuth", "Request Error", fmt::format("OAuth request error: {}", e.what()));
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "OAuth request failed."}});
                }
            }, authEntityMiddleware);

        Get("/api/v1/auth/:entity_name/oauth/callback/:provider",
            [](const MbRequest &req, const MbResponse &res) {
                try {
                    if (rejectDisabledOAuth(req, res))
                        return;

                    const auto entity_name = trim(req.pathParamValue("entity_name"));
                    const auto provider = trim(req.pathParamValue("provider"));
                    const auto code = req.queryParamValue("code");
                    const auto state = req.queryParamValue("state");

                    if (code.empty() || state.empty()) {
                        auto error = req.queryParamValue("error");
                        res.sendJSON(400, {
                                         {"status", 400},
                                         {"data", json::object()},
                                         {"error", error.empty() ? "Missing code or state parameter" : error}
                                     });
                        return;
                    }

                    auto result = req.mbApp().auth().oauth().handleCallback(entity_name, provider, code, state);
                    res.sendJSON(200, {{"status", 200}, {"data", result}, {"error", ""}});
                } catch (const MbException &e) {
                    res.sendJSON(e.code(), {{"status", e.code()}, {"data", json::object()}, {"error", e.what()}});
                } catch (const std::exception &e) {
                    req.mbApp().logger().critical("OAuth", "Request Error", fmt::format("OAuth request error: {}", e.what()));
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "OAuth request failed."}});
                }
            }, authEntityMiddleware);

        Post("/api/v1/auth/:entity_name/oauth/link/:provider",
            [](MbRequest &req, const MbResponse &res) {
            try {
                if (rejectDisabledOAuth(req, res))
                    return;

                auto auth = req.get<json>("auth", json::object());
                auto verification = req.get<json>("verification", json::object());

                if (!verification.contains("verified") || !verification["verified"].get<bool>()) {
                    res.sendJSON(401, {
                                     {"status", 401}, {"data", json::object()}, {"error", "Authentication required"}
                                 });
                    return;
                }

                auto entity_name = trim(req.pathParamValue("entity_name"));
                auto provider = trim(req.pathParamValue("provider"));
                auto user_id = auth["id"].get<std::string>();
                if (auth.value("entity", "") != entity_name) {
                    res.sendJSON(403, {
                                     {"status", 403}, {"data", json::object()},
                                     {"error", "You can only link accounts for your own user."}
                                 });
                    return;
                }

                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                const auto code = body.value("code", "");
                const auto state = body.value("state", "");

                auto result = req.mbApp().auth().oauth().linkAccount(entity_name, user_id, provider, code, state);
                res.sendJSON(200, {{"status", 200}, {"data", result}, {"error", ""}});
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {{"status", e.code()}, {"data", json::object()}, {"error", e.what()}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Request Error", fmt::format("OAuth request error: {}", e.what()));
                res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "OAuth request failed."}});
            }
        }, authEntityMiddleware);

        Delete("/api/v1/auth/:entity_name/oauth/link/:provider",
               [](MbRequest &req, const MbResponse &res) {
                   try {
                       auto auth = req.get<json>("auth", json::object());
                       auto verification = req.get<json>("verification", json::object());

                       if (!verification.contains("verified") || !verification["verified"].get<bool>()) {
                           res.sendJSON(401, {
                                            {"status", 401}, {"data", json::object()},
                                            {"error", "Authentication required"}
                                        });
                           return;
                       }

                       auto entity_name = trim(req.pathParamValue("entity_name"));
                       auto provider = trim(req.pathParamValue("provider"));
                       auto user_id = auth["id"].get<std::string>();

                       if (req.mbApp().auth().oauth().unlinkAccount(entity_name, user_id, provider)) {
                           res.sendJSON(200, {{"status", 200}, {"data", {{"unlinked", true}}}, {"error", ""}});
                       } else {
                           res.sendJSON(404, {
                                            {"status", 404}, {"data", json::object()},
                                            {"error", "Linked account not found"}
                                        });
                       }
                   } catch (const std::exception &e) {
                       req.mbApp().logger().critical("OAuth", "Handler Error", fmt::format("OAuth error: {}", e.what()));
                       res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
                   }
               }, authEntityMiddleware);

        Get("/api/v1/auth/:entity_name/oauth/accounts",
            [](MbRequest &req, const MbResponse &res) {
            try {
                auto auth = req.get<json>("auth", json::object());
                auto verification = req.get<json>("verification", json::object());

                if (!verification.contains("verified") || !verification["verified"].get<bool>()) {
                    res.sendJSON(401, {
                                     {"status", 401}, {"data", json::object()}, {"error", "Authentication required"}
                                 });
                    return;
                }

                auto entity_name = trim(req.pathParamValue("entity_name"));
                auto user_id = auth["id"].get<std::string>();

                auto accounts = req.mbApp().auth().oauth().getLinkedAccounts(entity_name, user_id);
                res.sendJSON(200, {{"status", 200}, {"data", accounts}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Handler Error", fmt::format("OAuth error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, authEntityMiddleware);

        Get("/api/v1/auth/:entity_name/oauth/providers",
            [](const MbRequest &req, const MbResponse &res) {
            try {
                if (rejectDisabledOAuth(req, res))
                    return;

                const auto entity_name = trim(req.pathParamValue("entity_name"));
                auto providers = req.mbApp().auth().oauth().getProviders(entity_name);
                res.sendJSON(200, {{"status", 200}, {"data", providers}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Handler Error", fmt::format("OAuth error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, authEntityMiddleware);

        // Admin OAuth provider management routes
        const MbMiddlewares adminAuth = {requireAdminAuth()};

        Post("/api/v1/sys/oauth/providers",
            [](MbRequest &req, const MbResponse &res) {
            try {
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                for (const auto &key: {"name", "client_id", "client_secret"}) {
                    if (!body.contains(key)) {
                        res.sendJSON(400, {
                                         {"status", 400}, {"data", json::object()},
                                         {"error", std::string("Missing required field: ") + key}
                                     });
                        return;
                    }
                }

                auto result = req.mbApp().auth().oauth().addProvider(body);
                res.sendJSON(201, {{"status", 201}, {"data", result}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Handler Error", fmt::format("OAuth error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Get("/api/v1/sys/oauth/providers",
            [](const MbRequest &req, const MbResponse &res) {
            try {
                auto providers = req.mbApp().auth().oauth().listProviders();
                res.sendJSON(200, {{"status", 200}, {"data", providers}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Handler Error", fmt::format("OAuth error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Patch("/api/v1/sys/oauth/providers/:id",
            [](const MbRequest &req, const MbResponse &res) {
            try {
                const auto provider_id = trim(req.pathParamValue("id"));
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                auto result = req.mbApp().auth().oauth().updateProvider(provider_id, body);
                res.sendJSON(200, {{"status", 200}, {"data", result}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Handler Error", fmt::format("OAuth error: {}", e.what()));
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Delete("/api/v1/sys/oauth/providers/:id",
            [](const MbRequest &req, const MbResponse &res) {
            try {
                const auto provider_id = trim(req.pathParamValue("id"));
                if (req.mbApp().auth().oauth().removeProvider(provider_id)) {
                    res.sendJSON(200, {{"status", 200}, {"data", {{"deleted", true}}}, {"error", ""}});
                } else {
                    res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "Provider not found"}});
                }
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Request Error", fmt::format("OAuth request error: {}", e.what()));
                res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "OAuth request failed."}});
            }
        }, adminAuth);

        Post("/api/v1/sys/oauth/entity-config",
            [](const MbRequest &req, const MbResponse &res) {
            try {
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                auto entity_name = body.at("entity_name").get<std::string>();
                auto provider_id = body.at("provider_id").get<std::string>();

                auto result = req.mbApp().auth().oauth().enableProviderForEntity(entity_name, provider_id);
                res.sendJSON(200, {{"status", 200}, {"data", result}, {"error", ""}});
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Request Error", fmt::format("OAuth request error: {}", e.what()));
                res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "OAuth request failed."}});
            }
        }, adminAuth);

        Delete("/api/v1/sys/oauth/entity-config",
            [](const MbRequest &req, const MbResponse &res) {
            try {
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", err}});
                    return;
                }

                const auto entity_name = body.at("entity_name").get<std::string>();
                const auto provider_id = body.at("provider_id").get<std::string>();

                if (req.mbApp().auth().oauth().disableProviderForEntity(entity_name, provider_id)) {
                    res.sendJSON(200, {{"status", 200}, {"data", {{"disabled", true}}}, {"error", ""}});
                } else {
                    res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "Config not found"}});
                }
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("OAuth", "Request Error", fmt::format("OAuth request error: {}", e.what()));
                res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "OAuth request failed."}});
            }
        }, adminAuth);
    }
} // mb
