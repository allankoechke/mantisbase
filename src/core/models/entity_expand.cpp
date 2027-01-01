#include "../../../include/mantisbase/core/models/entity_expand.h"

#include "../../../include/mantisbase/core/exceptions.h"
#include "../../../include/mantisbase/core/http.h"
#include "../../../include/mantisbase/core/models/int_precision.h"
#include "../../../include/mantisbase/mantisbase.h"
#include "../../../include/mantisbase/utils/utils.h"
#include "mantisbase/utils/soci_wrappers.h"

#include <format>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <soci/soci.h>

namespace mb {
    namespace {
        std::string lookupKey(const json &value) {
            if (value.is_null()) {
                return {};
            }
            if (value.is_string()) {
                return value.get<std::string>();
            }
            if (value.is_boolean()) {
                return value.get<bool>() ? "true" : "false";
            }
            if (value.is_number_unsigned()) {
                return std::to_string(value.get<unsigned long long>());
            }
            if (value.is_number_integer()) {
                return std::to_string(value.get<long long>());
            }
            if (value.is_number_float()) {
                return value.dump();
            }
            return {};
        }

        bool fieldHasForeignKey(const json &field) {
            return field.contains("foreign_key") && field["foreign_key"].is_object() &&
                   field["foreign_key"].contains("entity") && field["foreign_key"]["entity"].is_string() &&
                   !field["foreign_key"]["entity"].get<std::string>().empty();
        }

        std::string foreignKeyEntity(const json &field) {
            return field["foreign_key"]["entity"].get<std::string>();
        }

        std::string foreignKeyColumn(const json &field) {
            if (field["foreign_key"].contains("field") && field["foreign_key"]["field"].is_string()) {
                const auto column = field["foreign_key"]["field"].get<std::string>();
                if (!column.empty()) {
                    return column;
                }
            }
            return "id";
        }

        bool ruleAllows(const MbAccessRule &rule, const MbAccessEvalContext &ctx) {
            return evaluateAccessRule(rule, ctx) == MbAccessEvalResult::Allow;
        }

        bool callerMayExpand(const MbEntity &related, const MbAccessEvalContext &ctx, const ExpandParentOp parent_op) {
            // Rules that read the related row are decided per row in rowMayExpand().
            const auto allows = [&ctx](const MbAccessRule &rule) {
                return ruleReadsRecord(rule) || ruleAllows(rule, ctx);
            };
            if (parent_op == ExpandParentOp::List && !allows(related.listRule())) {
                return false;
            }
            return allows(related.getRule());
        }

        bool rowMayExpand(const MbEntity &related, const MbAccessEvalContext &ctx, const ExpandParentOp parent_op,
                          const json &row) {
            const MbAccessEvalContext row_ctx{
                .auth = ctx.auth, .verification = ctx.verification, .req = ctx.req, .record = &row
            };
            const auto allows = [&row_ctx](const MbAccessRule &rule) {
                return !ruleReadsRecord(rule) || ruleAllows(rule, row_ctx);
            };
            return (parent_op != ExpandParentOp::List || allows(related.listRule())) && allows(related.getRule());
        }

        void bindLookupValue(soci::values &vals, const std::string &name, const json &value, const json &field_def) {
            const auto field_type = field_def.value("type", std::string{"string"});
            if (field_type == "int") {
                bindIntFieldValue(vals, name, value, intPrecisionFromField(field_def));
                return;
            }
            if (field_type == "double") {
                if (value.is_number()) {
                    vals.set(name, value.get<double>());
                    return;
                }
                if (value.is_string()) {
                    vals.set(name, std::stod(value.get<std::string>()));
                    return;
                }
                throw MbException(400, std::format("Cannot expand using non-numeric key for `{}`.", name));
            }
            if (field_type == "bool") {
                if (value.is_boolean()) {
                    vals.set(name, value.get<bool>());
                    return;
                }
                throw MbException(400, std::format("Cannot expand using non-boolean key for `{}`.", name));
            }
            if (value.is_string()) {
                vals.set(name, value.get<std::string>());
                return;
            }
            if (value.is_number() || value.is_boolean()) {
                vals.set(name, lookupKey(value));
                return;
            }
            throw MbException(400, std::format("Cannot expand using key type for `{}`.", name));
        }

        json relatedFieldDef(const MbEntity &related, const std::string &column) {
            if (const auto field = related.field(column); field.has_value()) {
                return *field;
            }
            return json{{"name", column}, {"type", "string"}};
        }

        std::unordered_map<std::string, json> loadRelatedRows(const MantisBase &app, const MbEntity &related,
                                                              const std::string &column,
                                                              const std::vector<json> &keys) {
            std::unordered_map<std::string, json> rows;
            if (keys.empty()) {
                return rows;
            }

            const auto field_def = relatedFieldDef(related, column);
            soci::values binds;
            const SociValuesCleaner cleaner(binds);
            std::ostringstream in_list;
            for (size_t i = 0; i < keys.size(); ++i) {
                const auto bind_name = "v" + std::to_string(i);
                if (i > 0) {
                    in_list << ", ";
                }
                in_list << ":" << bind_name;
                bindLookupValue(binds, bind_name, keys[i], field_def);
            }

            const std::string query = "SELECT * FROM " + sqlIdentifier(related.name()) + " WHERE " +
                                      sqlIdentifier(column) + " IN (" + in_list.str() + ")";

            const auto sql = app.db().session();
            const soci::rowset<soci::row> rs = (sql->prepare << query, soci::use(binds));
            for (const auto &row: rs) {
                auto record = sociRow2Json(app.dbType(), row, related.fields());
                related.redactSensitiveFields(record);
                if (!record.contains(column)) {
                    continue;
                }
                const auto key = lookupKey(record[column]);
                if (key.empty() || rows.contains(key)) {
                    continue;
                }
                rows.emplace(key, std::move(record));
            }
            return rows;
        }

        struct ExpandField {
            std::string name;
            std::string related_entity;
            std::string related_column;
        };

        std::vector<ExpandField> resolveExpandFields(const MbEntity &entity, const std::vector<std::string> &names) {
            std::vector<ExpandField> fields;
            fields.reserve(names.size());
            for (const auto &name: names) {
                const auto field = entity.field(name);
                if (!field.has_value() || !fieldHasForeignKey(*field)) {
                    throw MbException(400, std::format("Unknown expand name `{}`.", name));
                }
                fields.push_back(ExpandField{name, foreignKeyEntity(*field), foreignKeyColumn(*field)});
            }
            return fields;
        }
    } // namespace

    std::vector<std::string> parseExpandParam(const MbEntity &entity, const std::string &expand) {
        std::vector<std::string> names;
        if (trim(expand).empty()) {
            return names;
        }

        std::unordered_set<std::string> seen;
        std::stringstream ss(expand);
        std::string part;
        while (std::getline(ss, part, ',')) {
            const auto name = trim(part);
            if (name.empty()) {
                throw MbException(400, "Expand names cannot be empty.");
            }
            const auto field = entity.field(name);
            if (!field.has_value() || !fieldHasForeignKey(*field)) {
                throw MbException(400, std::format("Unknown expand name `{}`.", name));
            }
            if (!seen.insert(name).second) {
                continue;
            }
            names.push_back(name);
        }
        return names;
    }

    void expandEntityRecordsImpl(const MantisBase &app, const MbEntity &entity, Records &records, const std::string &expand,
                                 const MbAccessEvalContext *ctx, const ExpandParentOp parent_op) {
        const auto names = parseExpandParam(entity, expand);
        if (names.empty() || records.empty()) {
            return;
        }

        const auto fields = resolveExpandFields(entity, names);
        for (const auto &expand_field: fields) {
            if (!app.hasEntity(expand_field.related_entity)) {
                continue;
            }

            const auto related = app.entity(expand_field.related_entity);
            if (ctx != nullptr && !callerMayExpand(related, *ctx, parent_op)) {
                continue;
            }

            std::vector<json> keys;
            std::unordered_set<std::string> seen;
            keys.reserve(records.size());
            for (const auto &record: records) {
                if (!record.is_object() || !record.contains(expand_field.name)) {
                    continue;
                }
                const auto &value = record[expand_field.name];
                const auto key = lookupKey(value);
                if (key.empty() || !seen.insert(key).second) {
                    continue;
                }
                keys.push_back(value);
                if (static_cast<int>(keys.size()) >= MAX_EXPAND_RELATED) {
                    break;
                }
            }

            auto related_rows = loadRelatedRows(app, related, expand_field.related_column, keys);
            if (ctx != nullptr) {
                std::erase_if(related_rows, [&](const auto &item) {
                    return !rowMayExpand(related, *ctx, parent_op, item.second);
                });
            }
            if (related_rows.empty()) {
                continue;
            }

            for (auto &record: records) {
                if (!record.is_object() || !record.contains(expand_field.name)) {
                    continue;
                }
                const auto key = lookupKey(record[expand_field.name]);
                const auto it = related_rows.find(key);
                if (it == related_rows.end()) {
                    continue;
                }
                record[expand_field.name] = it->second;
            }
        }
    }

    void expandEntityRecords(const MantisBase &app, const MbEntity &entity, Records &records, const std::string &expand,
                             const MbAccessEvalContext &ctx, const ExpandParentOp parent_op) {
        expandEntityRecordsImpl(app, entity, records, expand, &ctx, parent_op);
    }

    void expandEntityRecordsTrusted(const MantisBase &app, const MbEntity &entity, Records &records,
                                    const std::string &expand) {
        expandEntityRecordsImpl(app, entity, records, expand, nullptr, ExpandParentOp::List);
    }

    void expandEntityRecordsFromRequest(MbRequest &req, const MbEntity &entity, Records &records,
                                        const ExpandParentOp parent_op) {
        if (!req.hasQueryParam("expand")) {
            return;
        }

        const auto expand = req.queryParamValue("expand");
        if (trim(expand).empty()) {
            return;
        }

        const auto &auth = req.get<json>("auth", json::object());
        const auto &verification = req.get<json>("verification", json::object());
        const MbAccessEvalContext ctx{.auth = auth, .verification = verification, .req = &req};
        expandEntityRecords(req.mbApp(), entity, records, expand, ctx, parent_op);
    }
} // namespace mb
