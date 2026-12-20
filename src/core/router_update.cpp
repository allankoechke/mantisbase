#include "mantisbase/core/http.h"
#include "mantisbase/core/middlewares.h"
#include "mantisbase/core/router.h"
#include "mantisbase/core/update.h"
#include "mantisbase/mantisbase.h"

namespace mb {
    void MbRouter::registerUpdateRoutes() {
        const MbMiddlewares adminAuth = {requireAdminAuth()};

        Get("/api/v1/sys/update", [](const MbRequest &req, const MbResponse &res) {
            try {
                UpdateOptions options;
                options.check_only = true;
                const auto pre = req.queryParamValue("pre");
                options.include_prerelease = pre == "1" || pre == "true";
                const auto check = checkForUpdate(options);
                res.sendJSON(200, {{"status", 200}, {"data", check.toJson()}, {"error", ""}});
            } catch (const MbException &ex) {
                res.sendJSON(ex.code(), {{"status", ex.code()}, {"data", json::object()}, {"error", ex.what()}});
            } catch (const std::exception &ex) {
                req.mbApp().logger().critical("Update", "Handler Error", ex.what());
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Post("/api/v1/sys/update", [](MbRequest &req, const MbResponse &res) {
            try {
                UpdateOptions options;
                options.assume_yes = true;
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty() && !req.body().empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "Request body must be JSON"}});
                    return;
                }
                if (body.is_object()) {
                    if (body.contains("pre") && !body["pre"].is_boolean())
                        throw MbException(400, "`pre` must be a boolean");
                    if (body.contains("force") && !body["force"].is_boolean())
                        throw MbException(400, "`force` must be a boolean");
                    options.include_prerelease = body.value("pre", false);
                    options.force = body.value("force", false);
                }

                const auto check = checkForUpdate(options);
                json data = check.toJson();
                data["applied"] = false;
                data["restart_required"] = false;
                if (!check.update_available && !options.force) {
                    res.sendJSON(200, {{"status", 200}, {"data", data}, {"error", ""}});
                    return;
                }

                const auto path = applyUpdate(check, options);
                data["applied"] = true;
                data["path"] = path.string();
                data["restart_required"] = true;
                res.sendJSON(200, {{"status", 200}, {"data", data}, {"error", ""}});
            } catch (const MbException &ex) {
                res.sendJSON(ex.code(), {{"status", ex.code()}, {"data", json::object()}, {"error", ex.what()}});
            } catch (const std::exception &ex) {
                req.mbApp().logger().critical("Update", "Handler Error", ex.what());
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);
    }
} // namespace mb
