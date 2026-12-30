#include "mantisbase/core/models/entity_query.h"

#include "../../../include/mantisbase/core/exceptions.h"
#include "../../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../../include/mantisbase/core/models/int_precision.h"
#include "../../../include/mantisbase/utils/utils.h"

#include <cctype>
#include <format>
#include <sstream>
#include <unordered_set>

namespace mb {
    namespace {
        constexpr int kMaxSortKeys = 5;
        constexpr int kMaxInValues = 100;
        constexpr int kMaxLikeLength = 128;
        constexpr int kMaxLikeWildcards = 8;

        bool isOperatorName(const std::string &name) {
            return name == "eq" || name == "ne" || name == "gt" || name == "gte" || name == "lt" ||
                   name == "lte" || name == "in" || name == "like" || name == "null";
        }

        std::string fieldType(const json &field_def) {
            return field_def.value("type", std::string{"string"});
        }

        bool isPasswordOrSecret(const json &field_def) {
            const auto type = fieldType(field_def);
            return type == "password" || type == "secret" || field_def.value("name", "") == "password";
        }

        bool supportsRange(const std::string &type) {
            return type == "string" || type == "int" || type == "double" || type == "date" || type == "file";
        }

        bool supportsLike(const json &field_def) {
            const auto type = fieldType(field_def);
            if (type == "string") {
                return true;
            }
            return type == "file" && !MbEntitySchemaField::allowsMultipleFiles(field_def);
        }

        bool supportsIn(const json &field_def) {
            const auto type = fieldType(field_def);
            if (type == "json" || type == "password" || type == "secret") {
                return false;
            }
            if (type == "file" && MbEntitySchemaField::allowsMultipleFiles(field_def)) {
                return false;
            }
            return type == "string" || type == "int" || type == "double" || type == "date" || type == "bool" ||
                   type == "file";
        }

        bool supportsEq(const json &field_def) {
            const auto type = fieldType(field_def);
            if (isPasswordOrSecret(field_def)) {
                return false;
            }
            if (type == "file" && MbEntitySchemaField::allowsMultipleFiles(field_def)) {
                return false;
            }
            return type == "string" || type == "int" || type == "double" || type == "date" || type == "bool" ||
                   type == "json" || type == "file";
        }

        void requireOperatorSupport(const std::string &field, const json &field_def, const std::string &op) {
            const auto type = fieldType(field_def);
            bool ok = false;
            if (op == "eq" || op == "ne") {
                ok = supportsEq(field_def);
            } else if (op == "gt" || op == "gte" || op == "lt" || op == "lte") {
                ok = supportsEq(field_def) && supportsRange(type);
            } else if (op == "in") {
                ok = supportsIn(field_def);
            } else if (op == "like") {
                ok = supportsLike(field_def);
            } else if (op == "null") {
                ok = !isPasswordOrSecret(field_def);
            }
            if (!ok) {
                throw MbException(400, std::format("Operator `{}` is not supported for `{}` (type `{}`).", op, field,
                                                    type));
            }
        }

        std::string nextBind(int &counter) {
            return "b" + std::to_string(counter++);
        }

        void bindFilterValue(soci::values &vals, const std::string &bind, const json &value, const json &field_def) {
            const auto type = fieldType(field_def);
            try {
                if (type == "string" ||
                    (type == "file" && !MbEntitySchemaField::allowsMultipleFiles(field_def))) {
                    if (!value.is_string()) {
                        throw MbException(400, std::format("Filter value for `{}` must be a string.",
                                                            field_def.value("name", bind)));
                    }
                    vals.set(bind, value.get<std::string>());
                } else if (type == "double") {
                    if (!value.is_number()) {
                        throw MbException(400, std::format("Filter value for `{}` must be a number.",
                                                            field_def.value("name", bind)));
                    }
                    vals.set(bind, value.get<double>());
                } else if (type == "date") {
                    if (!value.is_string()) {
                        throw MbException(400, std::format("Filter value for `{}` must be a date/time string.",
                                                            field_def.value("name", bind)));
                    }
                    vals.set(bind, parseEntityDateTime(value.get<std::string>()));
                } else if (type == "int") {
                    bindIntFieldValue(vals, bind, value, intPrecisionFromField(field_def));
                } else if (type == "bool") {
                    // SQLite view rows expose booleans as 0/1, and the dashboard
                    // infers those columns as integers.
                    if (field_def.value("from_view", false) && value.is_number_integer()) {
                        const auto numeric = value.get<long long>();
                        if (numeric != 0 && numeric != 1) {
                            throw MbException(400, std::format("Filter value for `{}` must be a boolean.",
                                                                field_def.value("name", bind)));
                        }
                        vals.set(bind, numeric != 0);
                        return;
                    }
                    if (!value.is_boolean()) {
                        throw MbException(400, std::format("Filter value for `{}` must be a boolean.",
                                                            field_def.value("name", bind)));
                    }
                    vals.set(bind, value.get<bool>());
                } else if (type == "json") {
                    vals.set(bind, value);
                } else {
                    throw MbException(400, std::format("Filtering by `{}` (type `{}`) is not supported.",
                                                        field_def.value("name", bind), type));
                }
            } catch (const MbException &) {
                throw;
            } catch (const std::exception &) {
                throw MbException(400, std::format("Invalid filter value for `{}`.", field_def.value("name", bind)));
            }
        }

        int countLikeWildcards(const std::string &pattern) {
            int count = 0;
            for (const char ch: pattern) {
                if (ch == '%' || ch == '_') {
                    ++count;
                }
            }
            return count;
        }

        void appendScalarCondition(std::vector<std::string> &conditions, soci::values &binds, int &counter,
                                   const std::string &field, const json &field_def, const std::string &op,
                                   const json &value) {
            requireOperatorSupport(field, field_def, op);
            const auto bind = nextBind(counter);
            const auto column = sqlIdentifier(field);
            if (op == "eq") {
                conditions.push_back(column + " = :" + bind);
            } else if (op == "ne") {
                conditions.push_back(column + " <> :" + bind);
            } else if (op == "gt") {
                conditions.push_back(column + " > :" + bind);
            } else if (op == "gte") {
                conditions.push_back(column + " >= :" + bind);
            } else if (op == "lt") {
                conditions.push_back(column + " < :" + bind);
            } else if (op == "lte") {
                conditions.push_back(column + " <= :" + bind);
            } else if (op == "like") {
                if (!value.is_string()) {
                    throw MbException(400, std::format("`like` for `{}` must be a string.", field));
                }
                const auto pattern = value.get<std::string>();
                if (pattern.size() > static_cast<size_t>(kMaxLikeLength)) {
                    throw MbException(400, std::format("`like` for `{}` exceeds {} characters.", field, kMaxLikeLength));
                }
                if (countLikeWildcards(pattern) > kMaxLikeWildcards) {
                    throw MbException(400, std::format("`like` for `{}` has too many wildcards.", field));
                }
                conditions.push_back(column + " LIKE :" + bind);
                binds.set(bind, pattern);
                return;
            }
            bindFilterValue(binds, bind, value, field_def);
        }

        void appendInCondition(std::vector<std::string> &conditions, soci::values &binds, int &counter,
                               const std::string &field, const json &field_def, const json &value) {
            requireOperatorSupport(field, field_def, "in");
            if (!value.is_array() || value.empty()) {
                throw MbException(400, std::format("`in` for `{}` must be a non-empty array.", field));
            }
            if (static_cast<int>(value.size()) > kMaxInValues) {
                throw MbException(400, std::format("`in` for `{}` exceeds {} values.", field, kMaxInValues));
            }

            std::ostringstream in_list;
            in_list << sqlIdentifier(field) << " IN (";
            for (size_t i = 0; i < value.size(); ++i) {
                const auto bind = nextBind(counter);
                if (i > 0) {
                    in_list << ", ";
                }
                in_list << ":" << bind;
                bindFilterValue(binds, bind, value[i], field_def);
            }
            in_list << ")";
            conditions.push_back(in_list.str());
        }

        void appendFieldFilter(std::vector<std::string> &conditions, soci::values &binds, int &counter,
                               const MbEntity &entity, const std::string &field, const json &value) {
            const auto field_def = entity.queryField(field);
            if (!field_def.has_value()) {
                throw MbException(400, std::format("Unknown filter field `{}`.", field));
            }

            if (value.is_null()) {
                requireOperatorSupport(field, *field_def, "null");
                conditions.push_back(sqlIdentifier(field) + " IS NULL");
                return;
            }

            if (value.is_object()) {
                if (value.empty()) {
                    throw MbException(400, std::format("Filter operators for `{}` cannot be empty.", field));
                }
                for (const auto &[op, op_value]: value.items()) {
                    if (!isOperatorName(op)) {
                        throw MbException(400, std::format("Unknown filter operator `{}`.", op));
                    }
                    if (op == "null") {
                        requireOperatorSupport(field, *field_def, "null");
                        if (!op_value.is_boolean()) {
                            throw MbException(400, std::format("`null` for `{}` must be a boolean.", field));
                        }
                        conditions.push_back(sqlIdentifier(field) + (op_value.get<bool>() ? " IS NULL" : " IS NOT NULL"));
                        continue;
                    }
                    if (op == "in") {
                        appendInCondition(conditions, binds, counter, field, *field_def, op_value);
                        continue;
                    }
                    if (op_value.is_null()) {
                        throw MbException(400, std::format("Operator `{}` for `{}` cannot use null.", op, field));
                    }
                    appendScalarCondition(conditions, binds, counter, field, *field_def, op, op_value);
                }
                return;
            }

            appendScalarCondition(conditions, binds, counter, field, *field_def, "eq", value);
        }

        json cursorValue(const json &row, const std::string &field) {
            if (!row.contains(field)) {
                return nullptr;
            }
            return row[field];
        }

        std::string equalSql(const std::string &field, const json &value, const std::string &bind) {
            if (value.is_null()) {
                return sqlIdentifier(field) + " IS NULL";
            }
            return sqlIdentifier(field) + " = :" + bind;
        }

        std::string afterSql(const EntitySortKey &key, const json &value, const std::string &bind) {
            const auto column = sqlIdentifier(key.field);
            if (key.field == "id") {
                return column + (key.desc ? " < :" : " > :") + bind;
            }
            if (value.is_null()) {
                // NULLS LAST: nothing in this column sorts after a NULL cursor value.
                return "0 = 1";
            }
            if (key.desc) {
                return "(" + column + " IS NULL OR " + column + " < :" + bind + ")";
            }
            return "(" + column + " IS NULL OR " + column + " > :" + bind + ")";
        }

        void bindCursorValue(soci::values &binds, const std::string &bind, const json &value, const json &field_def) {
            if (value.is_null()) {
                return;
            }
            bindFilterValue(binds, bind, value, field_def);
        }
    } // namespace

    json parseFilterOpt(const json &opts) {
        if (!opts.contains("filter")) {
            return json::object();
        }

        const auto &filter = opts["filter"];
        if (filter.is_null()) {
            return json::object();
        }
        if (filter.is_object()) {
            return filter;
        }
        if (filter.is_string()) {
            const auto trimmed = trim(filter.get<std::string>());
            if (trimmed.empty()) {
                return json::object();
            }
            try {
                const auto parsed = json::parse(trimmed);
                if (!parsed.is_object()) {
                    throw MbException(400, "Filter must be a JSON object.");
                }
                return parsed;
            } catch (const json::parse_error &) {
                throw MbException(400, "Invalid filter JSON.");
            }
        }

        throw MbException(400, "Invalid filter parameter.");
    }

    std::vector<EntitySortKey> parseSortOpt(const MbEntity &entity, const json &opts) {
        std::vector<EntitySortKey> keys;
        if (!opts.contains("sort") || opts["sort"].is_null()) {
            keys.push_back(EntitySortKey{"id", false});
            return keys;
        }

        const auto &sort = opts["sort"];
        std::vector<std::string> tokens;
        if (sort.is_string()) {
            const auto raw = trim(sort.get<std::string>());
            if (raw.empty()) {
                keys.push_back(EntitySortKey{"id", false});
                return keys;
            }
            std::stringstream ss(raw);
            std::string part;
            while (std::getline(ss, part, ',')) {
                tokens.push_back(trim(part));
            }
        } else if (sort.is_array()) {
            for (const auto &item: sort) {
                if (item.is_string()) {
                    tokens.push_back(trim(item.get<std::string>()));
                } else if (item.is_object() && item.contains("field") && item["field"].is_string()) {
                    auto token = item["field"].get<std::string>();
                    if (item.contains("dir") && item["dir"].is_string()) {
                        token += ":" + item["dir"].get<std::string>();
                    }
                    tokens.push_back(trim(token));
                } else {
                    throw MbException(400, "Invalid sort parameter.");
                }
            }
        } else {
            throw MbException(400, "Invalid sort parameter.");
        }

        std::unordered_set<std::string> seen;
        bool saw_id = false;
        for (const auto &token: tokens) {
            if (token.empty()) {
                throw MbException(400, "Sort fields cannot be empty.");
            }
            std::string field = token;
            bool desc = false;
            const auto colon = token.find(':');
            if (colon != std::string::npos) {
                field = trim(token.substr(0, colon));
                auto dir = trim(token.substr(colon + 1));
                for (char &ch: dir) {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                if (dir == "desc") {
                    desc = true;
                } else if (dir != "asc") {
                    throw MbException(400, std::format("Invalid sort direction `{}`.", dir));
                }
            }
            if (field.empty() || !entity.queryField(field).has_value()) {
                throw MbException(400, std::format("Unknown sort field `{}`.", field));
            }
            if (!seen.insert(field).second) {
                throw MbException(400, std::format("Duplicate sort field `{}`.", field));
            }
            if (static_cast<int>(keys.size()) >= kMaxSortKeys) {
                throw MbException(400, "Too many sort fields.");
            }
            keys.push_back(EntitySortKey{field, desc});
            if (field == "id") {
                saw_id = true;
            }
        }

        if (keys.empty()) {
            keys.push_back(EntitySortKey{"id", false});
            return keys;
        }
        if (!saw_id) {
            keys.push_back(EntitySortKey{"id", false});
        }
        return keys;
    }

    std::vector<std::string> parseFieldsOpt(const MbEntity &entity, const json &opts) {
        std::vector<std::string> fields;
        if (!opts.contains("fields") || opts["fields"].is_null()) {
            return fields;
        }

        const auto &raw = opts["fields"];
        std::vector<std::string> tokens;
        if (raw.is_string()) {
            const auto value = trim(raw.get<std::string>());
            if (value.empty()) {
                return fields;
            }
            if (!value.empty() && value.front() == '[') {
                try {
                    const auto parsed = json::parse(value);
                    if (!parsed.is_array()) {
                        throw MbException(400, "fields must be a comma-separated list or a JSON array.");
                    }
                    for (const auto &item: parsed) {
                        if (!item.is_string()) {
                            throw MbException(400, "fields must be a comma-separated list or a JSON array.");
                        }
                        tokens.push_back(trim(item.get<std::string>()));
                    }
                } catch (const json::parse_error &) {
                    throw MbException(400, "Invalid fields JSON.");
                }
            } else {
                std::stringstream ss(value);
                std::string part;
                while (std::getline(ss, part, ',')) {
                    tokens.push_back(trim(part));
                }
            }
        } else if (raw.is_array()) {
            for (const auto &item: raw) {
                if (!item.is_string()) {
                    throw MbException(400, "fields must be a comma-separated list or a JSON array.");
                }
                tokens.push_back(trim(item.get<std::string>()));
            }
        } else {
            throw MbException(400, "Invalid fields parameter.");
        }

        std::unordered_set<std::string> seen;
        for (const auto &name: tokens) {
            if (name.empty()) {
                throw MbException(400, "Field names cannot be empty.");
            }
            if (!entity.queryField(name).has_value()) {
                throw MbException(400, std::format("Unknown field `{}`.", name));
            }
            if (seen.insert(name).second) {
                fields.push_back(name);
            }
        }
        if (seen.insert("id").second) {
            fields.insert(fields.begin(), "id");
        }
        return fields;
    }

    bool isDefaultIdSort(const std::vector<EntitySortKey> &sort) {
        return sort.size() == 1 && sort.front().field == "id" && !sort.front().desc;
    }

    std::string buildSelectSql(const std::vector<std::string> &projected,
                               const std::vector<std::string> &extra) {
        if (projected.empty()) {
            return "*";
        }

        std::vector<std::string> columns;
        std::unordered_set<std::string> seen;
        const auto add = [&](const std::string &name) {
            if (seen.insert(name).second) {
                columns.push_back(sqlIdentifier(name));
            }
        };
        add("id");
        for (const auto &name: projected) {
            add(name);
        }
        for (const auto &name: extra) {
            add(name);
        }

        std::string sql = columns.front();
        for (size_t i = 1; i < columns.size(); ++i) {
            sql += ", " + columns[i];
        }
        return sql;
    }

    std::string buildEntitySelectSql(const MbEntity &entity, const std::vector<std::string> &projected,
                                     const std::vector<std::string> &extra) {
        if (!projected.empty() || entity.fields().empty()) {
            return buildSelectSql(projected, extra);
        }

        std::vector<std::string> columns;
        for (const auto &field: entity.fields()) {
            if (field.contains("name") && field["name"].is_string()) {
                columns.push_back(field["name"].get<std::string>());
            }
        }
        return buildSelectSql(columns, extra);
    }

    std::string buildCursorSelectSql(const std::vector<EntitySortKey> &sort) {
        std::vector<std::string> columns{"id"};
        for (const auto &key: sort) {
            columns.push_back(key.field);
        }
        return buildSelectSql(columns);
    }

    void bindQueryValue(soci::values &binds, const std::string &bind, const json &value, const json &field_def) {
        bindFilterValue(binds, bind, value, field_def);
    }

    std::string buildFilterWhere(const MbEntity &entity, const json &filter_obj, soci::values &binds) {
        std::vector<std::string> conditions;
        int counter = 0;
        for (const auto &[field, value]: filter_obj.items()) {
            appendFieldFilter(conditions, binds, counter, entity, field, value);
        }
        if (conditions.empty()) {
            return {};
        }
        std::string where = " WHERE ";
        for (size_t i = 0; i < conditions.size(); ++i) {
            if (i > 0) {
                where += " AND ";
            }
            where += conditions[i];
        }
        return where;
    }

    std::string buildKeysetWhere(const MbEntity &entity, const std::vector<EntitySortKey> &sort,
                                 const json &cursor_row, soci::values &binds) {
        if (sort.empty() || !cursor_row.is_object()) {
            return {};
        }

        std::vector<std::string> groups;
        int counter = 10000;
        for (size_t i = 0; i < sort.size(); ++i) {
            std::vector<std::string> parts;
            for (size_t j = 0; j < i; ++j) {
                const auto value = cursorValue(cursor_row, sort[j].field);
                const auto bind = nextBind(counter);
                parts.push_back(equalSql(sort[j].field, value, bind));
                if (!value.is_null()) {
                    const auto field_def = entity.queryField(sort[j].field).value_or(json{{"name", sort[j].field}, {"type", "string"}});
                    bindCursorValue(binds, bind, value, field_def);
                }
            }
            const auto value = cursorValue(cursor_row, sort[i].field);
            const auto bind = nextBind(counter);
            parts.push_back(afterSql(sort[i], value, bind));
            if (!value.is_null() && sort[i].field != "id") {
                const auto field_def = entity.queryField(sort[i].field).value_or(json{{"name", sort[i].field}, {"type", "string"}});
                bindCursorValue(binds, bind, value, field_def);
            } else if (sort[i].field == "id") {
                if (!value.is_string()) {
                    throw MbException(400, "Invalid cursor.");
                }
                binds.set(bind, value.get<std::string>());
            }
            std::string group = "(";
            for (size_t p = 0; p < parts.size(); ++p) {
                if (p > 0) {
                    group += " AND ";
                }
                group += parts[p];
            }
            group += ")";
            groups.push_back(std::move(group));
        }

        std::string where = "(";
        for (size_t i = 0; i < groups.size(); ++i) {
            if (i > 0) {
                where += " OR ";
            }
            where += groups[i];
        }
        where += ")";
        return where;
    }

    std::string buildOrderBySql(const std::vector<EntitySortKey> &sort) {
        std::string order = " ORDER BY ";
        for (size_t i = 0; i < sort.size(); ++i) {
            if (i > 0) {
                order += ", ";
            }
            if (sort[i].field != "id") {
                order += "(" + sqlIdentifier(sort[i].field) + " IS NULL), ";
            }
            order += sqlIdentifier(sort[i].field) + (sort[i].desc ? " DESC" : " ASC");
        }
        return order;
    }

    std::string combineWhere(const std::string &left, const std::string &right) {
        const auto strip = [](const std::string &clause) {
            if (clause.rfind(" WHERE ", 0) == 0) {
                return clause.substr(7);
            }
            return clause;
        };
        const auto a = strip(left);
        const auto b = strip(right);
        if (a.empty()) {
            return b.empty() ? std::string{} : " WHERE " + b;
        }
        if (b.empty()) {
            return " WHERE " + a;
        }
        return " WHERE (" + a + ") AND (" + b + ")";
    }

    void projectRecordFields(json &record, const std::vector<std::string> &fields,
                             const std::vector<std::string> &keep_extra) {
        if (!record.is_object() || fields.empty()) {
            return;
        }
        std::unordered_set<std::string> keep(fields.begin(), fields.end());
        keep.insert("id");
        for (const auto &name: keep_extra) {
            keep.insert(name);
        }
        std::vector<std::string> drop;
        for (const auto &[key, _]: record.items()) {
            if (!keep.contains(key)) {
                drop.push_back(key);
            }
        }
        for (const auto &key: drop) {
            record.erase(key);
        }
    }

    void projectRecordsFields(Records &records, const std::vector<std::string> &fields,
                              const std::vector<std::string> &keep_extra) {
        for (auto &record: records) {
            projectRecordFields(record, fields, keep_extra);
        }
    }
} // namespace mb
