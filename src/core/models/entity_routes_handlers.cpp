#include "../../include/mantisbase/core/models/entity_routes.h"
#include "../../include/mantisbase/core/models/entity.h"
#include "../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../include/mantisbase/core/models/entity_expand.h"
#include "../../include/mantisbase/core/auth.h"
#include "../../include/mantisbase/core/files.h"
#include "../../include/mantisbase/core/http.h"
#include "../../include/mantisbase/core/middlewares.h"
#include "../../include/mantisbase/mantisbase.h"
#include "mantisbase/core/models/entity_query.h"

namespace mb {
    namespace {
        std::string authString(const json &auth, const char *key) {
            if (!auth.contains(key) || !auth[key].is_string()) return {};
            return auth[key].get<std::string>();
        }

        json authWriteRecord(MbRequest &req, json body, const MbEntity &entity, const json &existing = json{}) {
            if (entity.type() != "auth" || entity.isSystem() || !entity.field("email_verified").has_value())
                return body;

            const bool admin = req.isAdminAuth();
            if (!admin)
                body.erase("email_verified");
            else if (body.contains("email_verified") && !body["email_verified"].is_boolean())
                throw MbException(400, "Expected `email_verified` to be a boolean.");

            if (!existing.is_object() || existing.empty())
                return body;
            if (!body.contains("email") || !body["email"].is_string())
                return body;

            const auto previous = existing.contains("email") && existing["email"].is_string()
                                      ? trim(existing["email"].get<std::string>())
                                      : std::string{};
            auto next = trim(body["email"].get<std::string>());
            auto previous_key = previous;
            auto next_key = next;
            toLowerCase(previous_key);
            toLowerCase(next_key);
            if (!next_key.empty() && previous_key != next_key && !(admin && body.contains("email_verified")))
                body["email_verified"] = false;
            return body;
        }

        json authWriteBody(MbRequest &req, const MbEntity &entity, const json &existing = json{}) {
            return authWriteRecord(req, req.jsonBody(), entity, existing);
        }

        void maybeSendVerification(const MbRequest &req, const MbEntity &entity, const json &record) {
            if (entity.type() != "auth" || entity.isSystem() || !record.contains("id") || !record["id"].is_string())
                return;
            if (record.contains("email_verified") && record["email_verified"].is_boolean() &&
                record["email_verified"].get<bool>())
                return;
            req.mbApp().auth().notifyEmailVerification(entity.name(), record["id"].get<std::string>());
        }

        void handleGetOne(MbRequest &req, const MbResponse &res, const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);

                const auto entity_id = trim(req.pathParamValue("id"));
                if (entity_id.empty())
                    throw MbException(400, "Entity `id` is required!");

                json read_opts = json::object();
                if (req.isAdminAuth() && req.hasQueryParam("decrypt_secrets")) {
                    const auto flag = req.queryParamValue("decrypt_secrets");
                    if (flag == "1" || flag == "true")
                        read_opts["decrypt_secrets"] = true;
                }
                // REST expand is rule-checked after read; do not pass `expand` into read().
                std::vector<std::string> expand_fields;
                if (req.hasQueryParam("expand")) {
                    expand_fields = parseExpandParam(*entity, req.queryParamValue("expand"));
                }
                const bool has_fields = req.hasQueryParam("fields");
                if (has_fields && expand_fields.empty()) {
                    read_opts["fields"] = req.queryParamValue("fields");
                } else if (has_fields) {
                    parseFieldsOpt(*entity, json{{"fields", req.queryParamValue("fields")}});
                }
                if (auto record = entity->read(entity_id, read_opts); record.has_value()) {
                    Records expanded{*record};
                    expandEntityRecordsFromRequest(req, *entity, expanded, ExpandParentOp::Get);
                    Record out = std::move(expanded.front());
                    if (has_fields && !expand_fields.empty()) {
                        projectRecordFields(out, parseFieldsOpt(*entity, json{{"fields", req.queryParamValue("fields")}}),
                                            expand_fields);
                    }
                    res.sendJSON(200, {
                                     {"data", out},
                                     {"error", ""},
                                     {"status", 200}
                                 });
                } else {
                    res.sendJSON(404, {
                                     {"data", json::object()},
                                     {"error", "Resource not found!"},
                                     {"status", 404}
                                 });
                }
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("MbEntity", "Handler Error", fmt::format("MbEntity handler error: {}", e.what()));
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."},
                                 {"status", 500}
                             });
            }
        }

        void handleGetMany(MbRequest &req, const MbResponse &res, const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);

                int limit = req.hasQueryParam("limit")
                                ? safe_stoi(req.queryParamValue("limit"), 50)
                                : 50;

                std::string after = req.hasQueryParam("after")
                                        ? req.queryParamValue("after")
                                        : "";

                std::string filter = req.hasQueryParam("filter")
                                         ? req.queryParamValue("filter")
                                         : "";

                nlohmann::json opts;
                opts["pagination"] = {
                    {"limit", limit},
                    {"after", after}
                };
                opts["filter"] = filter;
                if (req.hasQueryParam("sort")) {
                    opts["sort"] = req.queryParamValue("sort");
                }
                if (req.isAdminAuth() && req.hasQueryParam("decrypt_secrets")) {
                    const auto flag = req.queryParamValue("decrypt_secrets");
                    if (flag == "1" || flag == "true")
                        opts["decrypt_secrets"] = true;
                }
                // REST expand is rule-checked after listPage; do not pass `expand` into list opts.
                std::vector<std::string> expand_fields;
                if (req.hasQueryParam("expand")) {
                    expand_fields = parseExpandParam(*entity, req.queryParamValue("expand"));
                }
                const bool has_fields = req.hasQueryParam("fields");
                if (has_fields && expand_fields.empty()) {
                    opts["fields"] = req.queryParamValue("fields");
                } else if (has_fields) {
                    parseFieldsOpt(*entity, json{{"fields", req.queryParamValue("fields")}});
                }

                std::optional<MbListRuleFilter> row_rule;
                if (const auto rule = entity->listRule(); !req.isAdminAuth() && ruleReadsRecord(rule)) {
                    row_rule = MbListRuleFilter{
                        rule.expr(), buildAccessExprVars(req, req.get<json>("auth", json::object()))
                    };
                }

                auto page = entity->listPage(opts, row_rule ? &*row_rule : nullptr);
                expandEntityRecordsFromRequest(req, *entity, page.items, ExpandParentOp::List);
                if (has_fields && !expand_fields.empty()) {
                    projectRecordsFields(page.items, parseFieldsOpt(*entity, json{{"fields", req.queryParamValue("fields")}}),
                                         expand_fields);
                }

                std::string cursor;
                if (!page.items.empty()) {
                    const auto &last = page.items.back();
                    if (last.contains("id") && last["id"].is_string())
                        cursor = last["id"].get<std::string>();
                }

                res.sendJSON(200, {
                                 {
                                     "data", {
                                         {"items_count", page.items.size()},
                                         {"limit", limit},
                                         {"has_more", page.has_more},
                                         {"cursor", cursor},
                                         {"items", page.items}
                                     }
                                 },
                                 {"error", ""},
                                 {"status", 200}
                             });
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("MbEntity", "Handler Error", fmt::format("MbEntity handler error: {}", e.what()));
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."},
                                 {"status", 500}
                             });
            }
        }

        void handlePost(MbRequest &req, const MbResponse &res,
                        const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);

                req.parseFormDataToEntity(*entity);
                req.applyFileFieldModifiers(*entity);

                if (const auto &val_err = MbValidators::validateRequestBody(*entity, req.jsonBody());
                    val_err.has_value()) {
                    res.sendJSON(400, {
                                     {"data", json::object()},
                                     {"error", val_err.value()},
                                     {"status", 400}
                                 });
                    return;
                }

                req.writeFiles(entity_name);
                auto record = entity->create(authWriteBody(req, *entity));
                const auto auth = req.get<json>("auth", json::object());
                req.mbApp().files().applyUploadMetadata(
                    entity_name, req.filesMetadata(),
                    authString(auth, "entity"), authString(auth, "id"));
                entity->omitHiddenFields(record);
                maybeSendVerification(req, *entity, record);

                res.sendJSON(201, {
                                 {"data", record},
                                 {"error", ""},
                                 {"status", 201}
                             });
            } catch (const MbException &e) {
                req.undoWrittenFiles(entity_name);
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.undoWrittenFiles(entity_name);
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", 500}
                             });
            }
        }

        void handlePatch(MbRequest &req, const MbResponse &res,
                         const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);

                const auto entity_id = trim(req.pathParamValue("id"));
                if (entity_id.empty())
                    throw MbException(400, "Entity `id` is required!");

                req.parseFormDataToEntity(*entity);

                json existing = json::object();
                if (const auto current = entity->read(entity_id); current.has_value())
                    existing = *current;
                req.applyFileFieldModifiers(*entity, existing);

                if (const auto &val_err = MbValidators::validateUpdateRequestBody(*entity, req.jsonBody());
                    val_err.has_value()) {
                    res.sendJSON(400, {
                                     {"data", json::object()},
                                     {"error", val_err.value()},
                                     {"status", 400}
                                 });
                    return;
                }

                req.writeFiles(entity_name);
                auto record = entity->update(entity_id, authWriteBody(req, *entity, existing));
                const auto auth = req.get<json>("auth", json::object());
                req.mbApp().files().applyUploadMetadata(
                    entity_name, req.filesMetadata(),
                    authString(auth, "entity"), authString(auth, "id"));
                entity->omitHiddenFields(record);
                if (existing.contains("email") && record.contains("email") &&
                    existing["email"] != record["email"])
                    maybeSendVerification(req, *entity, record);

                res.sendJSON(200, {
                                 {"data", record},
                                 {"error", ""},
                                 {"status", 200}
                             });
            } catch (const MbException &e) {
                req.undoWrittenFiles(entity_name);
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.undoWrittenFiles(entity_name);
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", 500}
                             });
            }
        }

        json parseBatchArray(MbRequest &req) {
            if (req.isMultipartFormData()) {
                throw MbException(415, "Batch endpoints accept JSON only.");
            }
            const auto &body = req.jsonBody();
            json items = json::array();
            if (body.is_array()) {
                items = body;
            } else if (body.is_object() && body.contains("records") && body["records"].is_array()) {
                items = body["records"];
            } else if (body.is_object() && body.contains("ids") && body["ids"].is_array()) {
                items = body["ids"];
            } else {
                throw MbException(400, "Batch body must be a JSON array.");
            }
            if (items.empty()) {
                throw MbException(400, "Batch body cannot be empty.");
            }
            if (static_cast<int>(items.size()) > MAX_BATCH_SIZE) {
                throw MbException(400, std::format("Batch size exceeds {} records.", MAX_BATCH_SIZE));
            }
            return items;
        }

        void rejectBatchFileFields(const MbEntity &entity, const json &item) {
            if (!item.is_object()) {
                return;
            }
            for (const auto &field: entity.fields()) {
                if (!MbEntitySchemaField::isFileField(field)) {
                    continue;
                }
                const auto name = field.value("name", "");
                if (!name.empty() && item.contains(name)) {
                    throw MbException(400, "Batch endpoints do not accept file fields.");
                }
            }
        }

        json batchResult(int http_status, json items) {
            int ok = 0;
            int failed = 0;
            for (const auto &item: items) {
                const int status = item.value("status", 500);
                if (status >= 200 && status < 300) {
                    ++ok;
                } else {
                    ++failed;
                }
            }
            const int status = failed == 0 ? http_status : (ok == 0 ? 400 : 207);
            return {
                {"data", {{"items", std::move(items)}, {"ok", ok}, {"failed", failed}}},
                {"error", failed == 0 ? "" : "One or more batch items failed."},
                {"status", status}
            };
        }

        void handleBatchPost(MbRequest &req, const MbResponse &res, const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);
                const auto items = parseBatchArray(req);
                json results = json::array();

                for (const auto &item: items) {
                    if (!item.is_object()) {
                        throw MbException(400, "Each batch create item must be an object.");
                    }
                    rejectBatchFileFields(*entity, item);
                    if (const auto &val_err = MbValidators::validateRequestBody(*entity, item); val_err.has_value()) {
                        throw MbException(400, val_err.value());
                    }
                }

                for (const auto &item: items) {
                    try {
                        auto record = entity->create(authWriteRecord(req, item, *entity));
                        entity->omitHiddenFields(record);
                        maybeSendVerification(req, *entity, record);
                        results.push_back({{"status", 201}, {"data", record}, {"error", ""}});
                    } catch (const MbException &e) {
                        results.push_back({{"status", e.code()}, {"data", json::object()}, {"error", e.what()}});
                    }
                }

                const auto payload = batchResult(201, std::move(results));
                res.sendJSON(payload["status"].get<int>(), payload);
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("MbEntity", "Handler Error",
                                              fmt::format("MbEntity handler error: {}", e.what()));
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."},
                                 {"status", 500}
                             });
            }
        }

        void handleBatchPatch(MbRequest &req, const MbResponse &res, const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);
                const auto items = parseBatchArray(req);
                json results = json::array();

                for (const auto &item: items) {
                    if (!item.is_object() || !item.contains("id") || !item["id"].is_string() ||
                        trim(item["id"].get<std::string>()).empty()) {
                        throw MbException(400, "Each batch update item must include a string `id`.");
                    }
                    rejectBatchFileFields(*entity, item);
                    json patch = item;
                    patch.erase("id");
                    if (const auto &val_err = MbValidators::validateUpdateRequestBody(*entity, patch); val_err.has_value()) {
                        throw MbException(400, val_err.value());
                    }
                }

                for (const auto &item: items) {
                    const auto entity_id = trim(item["id"].get<std::string>());
                    json patch = item;
                    patch.erase("id");
                    try {
                        json existing = json::object();
                        if (entity->type() == "auth" && !entity->isSystem()) {
                            if (const auto current = entity->read(entity_id); current.has_value())
                                existing = *current;
                        }
                        auto record = entity->update(entity_id, authWriteRecord(req, patch, *entity, existing));
                        entity->omitHiddenFields(record);
                        if (existing.contains("email") && record.contains("email") &&
                            existing["email"] != record["email"])
                            maybeSendVerification(req, *entity, record);
                        results.push_back({{"status", 200}, {"data", record}, {"error", ""}});
                    } catch (const MbException &e) {
                        results.push_back(
                            {{"status", e.code()}, {"data", json::object()}, {"error", e.what()}, {"id", entity_id}});
                    }
                }

                const auto payload = batchResult(200, std::move(results));
                res.sendJSON(payload["status"].get<int>(), payload);
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("MbEntity", "Handler Error",
                                              fmt::format("MbEntity handler error: {}", e.what()));
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."},
                                 {"status", 500}
                             });
            }
        }

        void handleBatchDelete(MbRequest &req, const MbResponse &res, const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);
                const auto items = parseBatchArray(req);
                std::vector<std::string> ids;
                ids.reserve(items.size());
                for (const auto &item: items) {
                    std::string entity_id;
                    if (item.is_string()) {
                        entity_id = trim(item.get<std::string>());
                    } else if (item.is_object() && item.contains("id") && item["id"].is_string()) {
                        entity_id = trim(item["id"].get<std::string>());
                    }
                    if (entity_id.empty()) {
                        throw MbException(400, "Each batch delete item must be an id string or `{id}` object.");
                    }
                    ids.push_back(entity_id);
                }

                json results = json::array();
                for (const auto &entity_id: ids) {
                    try {
                        entity->remove(entity_id);
                        results.push_back({{"status", 204}, {"id", entity_id}, {"error", ""}});
                    } catch (const MbException &e) {
                        results.push_back({{"status", e.code()}, {"id", entity_id}, {"error", e.what()}});
                    }
                }

                const auto payload = batchResult(200, std::move(results));
                res.sendJSON(payload["status"].get<int>(), payload);
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("MbEntity", "Handler Error",
                                              fmt::format("MbEntity handler error: {}", e.what()));
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."},
                                 {"status", 500}
                             });
            }
        }

        void handleDelete(const MbRequest &req, const MbResponse &res, const std::string &entity_name) {
            try {
                const auto entity = req.mbApp().entityPtr(entity_name);

                const auto entity_id = trim(req.pathParamValue("id"));
                if (entity_id.empty())
                    throw MbException(400, "Entity `id` is required!");

                entity->remove(entity_id);
                res.sendEmpty();
            } catch (const MbException &e) {
                res.sendJSON(e.code(), {
                                 {"data", json::object()},
                                 {"error", e.what()},
                                 {"status", e.code()}
                             });
            } catch (const std::exception &e) {
                req.mbApp().logger().critical("MbEntity", "Handler Error", fmt::format("MbEntity handler error: {}", e.what()));
                res.sendJSON(500, {
                                 {"data", json::object()},
                                 {"error", "An internal error occurred."},
                                 {"status", 500}
                             });
            }
        }
    }

    MbHandlerFn entityGetOneHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handleGetOne(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityGetManyHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handleGetMany(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityPostHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handlePost(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityPatchHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handlePatch(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityDeleteHandler() {
        return [](const MbRequest &req, const MbResponse &res) {
            handleDelete(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityBatchPostHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handleBatchPost(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityBatchPatchHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handleBatchPatch(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    MbHandlerFn entityBatchDeleteHandler() {
        return [](MbRequest &req, const MbResponse &res) {
            handleBatchDelete(req, res, trim(req.pathParamValue("entity_name")));
        };
    }

    void registerAdminEntityRoutes(const MantisBase &app) {
        auto &router = app.router();
        const std::string admin_entity = "mb_admins";

        router.Get("/api/v1/sys/admins",
                   [admin_entity](MbRequest &req, const MbResponse &res) {
                       handleGetMany(req, res, admin_entity);
                   },
                   {requireAdminAuth()});
        router.Get("/api/v1/sys/admins/:id",
                   [admin_entity](MbRequest &req, const MbResponse &res) {
                       handleGetOne(req, res, admin_entity);
                   },
                   {requireAdminAuth()});
        router.Post("/api/v1/sys/admins",
                    [admin_entity](MbRequest &req, const MbResponse &res) {
                        handlePost(req, res, admin_entity);
                    },
                    {
                        requireAdminAuth(),
                        settingsFeatureGate("disableAdminRegistration"),
                        envGateMiddleware("MB_DISABLE_ADMIN_MUTATIONS", true)
                    });
        router.Patch("/api/v1/sys/admins/:id",
                     [admin_entity](MbRequest &req, const MbResponse &res) {
                         handlePatch(req, res, admin_entity);
                     },
                     {requireAdminAuth(), envGateMiddleware("MB_DISABLE_ADMIN_MUTATIONS", true)});
        router.Delete("/api/v1/sys/admins/:id",
                      [admin_entity](const MbRequest &req, const MbResponse &res) {
                          handleDelete(req, res, admin_entity);
                      },
                      {requireAdminAuth(), envGateMiddleware("MB_DISABLE_ADMIN_MUTATIONS", true)});
    }
}
