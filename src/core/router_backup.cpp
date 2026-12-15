#include <format>

#include "mantisbase/core/backup.h"
#include "mantisbase/core/http.h"
#include "mantisbase/core/middlewares.h"
#include "mantisbase/core/router.h"
#include "mantisbase/mantisbase.h"

namespace mb {
    namespace {
        BackupOptions optionsFromBody(const json &body) {
            auto requireBool = [&](const char *key, bool fallback) {
                if (!body.contains(key))
                    return fallback;
                if (!body[key].is_boolean())
                    throw MbException(400, std::format("`{}` must be a boolean", key));
                return body[key].get<bool>();
            };

            BackupOptions options;
            options.include_files = requireBool("include_files", true);
            options.include_logs = requireBool("include_logs", false);
            options.background = requireBool("background", false);
            if (body.contains("background") && !options.background)
                options.reject_if_over_sync_limit = true;
            return options;
        }

        void sendJob(const MbResponse &res, const BackupJob &job) {
            int status = 201;
            if (job.state == "running")
                status = 202;
            else if (job.state == "failed")
                status = 500;
            res.sendJSON(status, {{"status", status}, {"data", job.toJson()}, {"error", job.error}});
        }
    } // namespace

    void MbRouter::registerBackupRoutes() {
        const MbMiddlewares adminAuth = {requireAdminAuth()};

        Post("/api/v1/sys/backups", [](MbRequest &req, const MbResponse &res) {
            try {
                const auto &[body, err] = req.bodyAsJson();
                if (!err.empty()) {
                    res.sendJSON(400, {{"status", 400}, {"data", json::object()}, {"error", "Request body must be JSON"}});
                    return;
                }
                sendJob(res, req.mbApp().backup().create(optionsFromBody(body)));
            } catch (const MbException &ex) {
                res.sendJSON(ex.code(), {{"status", ex.code()}, {"data", json::object()}, {"error", ex.what()}});
            } catch (const std::exception &ex) {
                req.mbApp().logger().critical("Backup", "Handler Error", ex.what());
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Get("/api/v1/sys/backups", [](const MbRequest &req, const MbResponse &res) {
            try {
                json jobs = json::array();
                for (const auto &job: req.mbApp().backup().list())
                    jobs.push_back(job.toJson());
                res.sendJSON(200, {{"status", 200}, {"data", jobs}, {"error", ""}});
            } catch (const MbException &ex) {
                res.sendJSON(ex.code(), {{"status", ex.code()}, {"data", json::object()}, {"error", ex.what()}});
            } catch (const std::exception &ex) {
                req.mbApp().logger().critical("Backup", "Handler Error", ex.what());
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);

        Get("/api/v1/sys/backups/:id", [](MbRequest &req, const MbResponse &res) {
            try {
                const auto id = trim(req.pathParamValue("id"));
                const auto job = req.mbApp().backup().find(id);
                if (!job.has_value()) {
                    res.sendJSON(404, {{"status", 404}, {"data", json::object()}, {"error", "Backup not found"}});
                    return;
                }
                const int status = job->state == "failed" ? 500 : 200;
                res.sendJSON(status, {{"status", status}, {"data", job->toJson()}, {"error", job->error}});
            } catch (const MbException &ex) {
                res.sendJSON(ex.code(), {{"status", ex.code()}, {"data", json::object()}, {"error", ex.what()}});
            } catch (const std::exception &ex) {
                req.mbApp().logger().critical("Backup", "Handler Error", ex.what());
                res.sendJSON(500, {{"status", 500}, {"data", json::object()}, {"error", "An internal error occurred."}});
            }
        }, adminAuth);
    }
} // namespace mb
