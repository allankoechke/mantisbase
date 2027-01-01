#include "../../../include/mantisbase/core/models/entity.h"
#include "../../../include/mantisbase/core/models/entity_schema.h"
#include "../../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../../include/mantisbase/core/models/int_precision.h"
#include "../../../include/mantisbase/core/exceptions.h"
#include "../../../include/mantisbase/utils/utils.h"
#include "../../../include/mantisbase/utils/uuidv7.h"
#include "mantisbase/core/models/entity_query.h"
#include "list_rule.h"
#include "mantisbase/core/models/entity_expand.h"
#include "mantisbase/utils/soci_wrappers.h"
#include "mantisbase/utils/field_crypto.h"
#include "mantisbase/core/realtime.h"
#include "mantisbase/core/auth.h"
#include "mantisbase/core/api_keys.h"

#include <sstream>

namespace mb {
    // --------------------------------------------------------------------------- //
    // CRUD OPS                                                                    //
    // --------------------------------------------------------------------------- //

    namespace {
        // Snowflake / UUIDv7 collisions are vanishingly rare; prefer insert-first
        // and only regenerate the id when the DB reports a PK/id unique violation.
        constexpr int kMaxCreateInsertAttempts = 3;

        bool isRetryableIdCollision(const soci::soci_error &e) {
            if (e.get_error_category() != soci::soci_error::constraint_violation) {
                return false;
            }

            std::string msg = e.get_error_message();
            toLowerCase(msg);

            // SQLite: "unique constraint failed: table.id"
            // PostgreSQL: "Key (id)=(...)" / constraint "pk_<table>_id"
            if (msg.find("primary key") != std::string::npos) return true;
            if (msg.find("(id)") != std::string::npos) return true;
            if (msg.find(".id") != std::string::npos) return true;
            if (msg.find("pk_") != std::string::npos && msg.find("_id") != std::string::npos) {
                return true;
            }
            return false;
        }

        void rejectNonWritableFields(const MbEntity &entity, const json &data) {
            for (const auto &[key, _]: data.items()) {
                if (key == "id" || key == "created" || key == "updated")
                    continue;
                const auto field = entity.findField(key);
                if (!field.has_value())
                    continue;
                if (!MbEntity::fieldIsWritable(*field)) {
                    throw MbException(400, std::format("Field `{}` is not writable.", key));
                }
            }
        }

        json stripSensitiveKeepMasks(const MbEntity &entity, const json &data) {
            json out = data;
            if (!out.is_object())
                return out;
            std::vector<std::string> drop;
            for (const auto &[key, val]: data.items()) {
                const auto field = entity.findField(key);
                if (!field.has_value())
                    continue;
                if (!isPasswordField(*field) && !isSecretField(*field))
                    continue;
                if (val.is_string() && isSensitiveKeepMask(val.get<std::string>()))
                    drop.push_back(key);
            }
            for (const auto &key: drop)
                out.erase(key);
            return out;
        }

        bool optsFlag(const json &opts, const char *key) {
            return opts.contains(key) && opts[key].is_boolean() && opts[key].get<bool>();
        }

        std::string expandFromOpts(const json &opts) {
            if (!opts.contains("expand") || opts["expand"].is_null()) {
                return {};
            }
            if (opts["expand"].is_string()) {
                return opts["expand"].get<std::string>();
            }
            if (opts["expand"].is_array()) {
                std::string joined;
                for (const auto &item: opts["expand"]) {
                    if (!item.is_string()) {
                        throw MbException(400, "expand must be a string or list of field names.");
                    }
                    if (!joined.empty()) {
                        joined += ",";
                    }
                    joined += item.get<std::string>();
                }
                return joined;
            }
            throw MbException(400, "expand must be a string or list of field names.");
        }
    }

    Record MbEntity::create(const json &record, const json &opts) const {
        (void)opts;

        rejectNonWritableFields(*this, record);

        // Clone record and force system fields; build SQL once outside the retry loop.
        json new_record = record;
        new_record["id"] = "";
        new_record["created"] = nullptr;
        new_record["updated"] = nullptr;

        std::string columns = "id, created, updated";
        std::string placeholders = ":id, :created, :updated";

        for (const auto &[field_name, _]: record.items()) {
            if (auto field_schema = findField(field_name); !field_schema.has_value()) continue;

            new_record[field_name] = record[field_name];
            const auto col = sqlIdentifier(field_name);
            columns += ", " + col;
            placeholders += ", :" + col;
        }

        // RETURNING * reads the stored row in the same round-trip
        // (SQLite >= 3.35 and PostgreSQL).
        const std::string sql_query = std::format(
            "INSERT INTO {} ({}) VALUES ({}) RETURNING *",
            sqlIdentifier(name()), columns, placeholders);

        for (int attempt = 0; attempt < kMaxCreateInsertAttempts; ++attempt) {
            const auto sql = mbApp().db().session();
            soci::transaction tr(*sql);

            try {
                const std::string id = mbApp().snowflakeId();
                const std::time_t current_t = time(nullptr);
                std::tm created_tm = toUtcTime(current_t);

                auto vals = json2SociValue(new_record, fields(), mbApp().isDevMode());
                const SociValuesCleaner cleaner(vals);
                vals.set("id", id, soci::i_ok);
                vals.set("created", created_tm, soci::i_ok);
                vals.set("updated", created_tm, soci::i_ok);

                soci::row r;
                *sql << sql_query, soci::use(vals), soci::into(r);
                tr.commit();

                mbApp().rt().notifyChange();

                auto added_row = sociRow2Json(mbApp().dbType(), r, fields());
                mbApp().files().syncRecordFiles(*this, added_row);
                redactSensitiveFields(added_row);
#ifdef MB_SCRIPTING_ENABLED
                mbApp().notifyScriptRecordCreated(name(), added_row.value("id", std::string{}));
#endif
                return added_row;
            } catch (const soci::soci_error &e) {
                // Transaction rolls back when `tr` leaves scope.
                if (!isRetryableIdCollision(e)) {
                    throw;
                }
                if (attempt + 1 >= kMaxCreateInsertAttempts) {
                    throw MbException(
                        500,
                        "Failed to create record after id collision retries.",
                        e.what());
                }
                mbApp().logger().trace(
                    "MbEntity", "Id Collision Retry",
                    fmt::format("Retrying create for `{}` after id collision (attempt {})",
                                name(), attempt + 1));
            }
        }

        throw MbException(500, "Failed to create record after id collision retries.");
    }

    EntityListPage MbEntity::listPage(const json &opts, const MbListRuleFilter *rule) const {
        const auto &sql = mbApp().db().session();
        int limit = 50;
        std::string after;

        if (opts.contains("pagination") && opts["pagination"].is_object()) {
            const auto &pagination = opts["pagination"];

            if (pagination.contains("limit") && pagination["limit"].is_number()) {
                limit = pagination["limit"].get<int>();
                if (limit < 1) limit = 1;
                if (limit > MAX_LIST_PAGE_SIZE) limit = MAX_LIST_PAGE_SIZE;
            }
            if (pagination.contains("after") && pagination["after"].is_string()) {
                after = pagination["after"].get<std::string>();
            }
        }

        const auto filter_obj = parseFilterOpt(opts);
        const auto sort = parseSortOpt(*this, opts);
        const auto expand = expandFromOpts(opts);
        const auto expand_fields = expand.empty() ? std::vector<std::string>{} : parseExpandParam(*this, expand);
        const auto projected = parseFieldsOpt(*this, opts);
        const int fetch_limit = limit + 1;

        soci::values binds;
        const SociValuesCleaner binds_cleaner(binds);
        auto where_clause = buildFilterWhere(*this, filter_obj, binds);
        if (rule != nullptr) {
            const auto visible = buildListRuleWhere(*this, rule->expr, rule->vars, binds);
            if (visible.never) return {};
            where_clause = combineWhere(where_clause, visible.where);
        }

        if (!after.empty()) {
            std::string keyset;
            if (sort.size() == 1 && sort.front().field == "id") {
                keyset = sqlIdentifier("id") + (sort.front().desc ? " < :after" : " > :after");
                binds.set("after", after);
            } else {
                // The cursor row must be visible too, or its sort values could be probed.
                soci::row cursor_row;
                soci::values cursor_binds;
                const SociValuesCleaner cursor_cleaner(cursor_binds);
                std::string cursor_where = " WHERE id = :cursor";
                if (rule != nullptr) {
                    cursor_where = combineWhere(
                        cursor_where, buildListRuleWhere(*this, rule->expr, rule->vars, cursor_binds).where);
                }
                cursor_binds.set("cursor", after);
                *sql << std::format("SELECT {} FROM {}{}", buildCursorSelectSql(sort), sqlIdentifier(name()), cursor_where),
                        soci::use(cursor_binds), soci::into(cursor_row);
                if (!sql->got_data()) {
                    throw MbException(400, "Invalid cursor.");
                }
                const auto cursor = sociRow2Json(mbApp().dbType(), cursor_row, fields());
                keyset = buildKeysetWhere(*this, sort, cursor, binds);
            }
            where_clause = combineWhere(where_clause, keyset);
        }

        std::string query = "SELECT " + buildEntitySelectSql(*this, projected, expand_fields) + " FROM " + sqlIdentifier(name()) +
                            where_clause + buildOrderBySql(sort) + " LIMIT :limit";
        binds.set("limit", fetch_limit);

        const soci::rowset<soci::row> rs = (sql->prepare << query, soci::use(binds));

        EntityListPage page;
        for (const auto &row: rs) {
            auto row_json = sociRow2Json(mbApp().dbType(), row, fields());
            // Drop hidden columns after the row is built so a fields projection
            // cannot add them back into the response.
            redactSensitiveFields(row_json, false, optsFlag(opts, "decrypt_secrets"));
            if (expand_fields.empty()) {
                projectRecordFields(row_json, projected);
            }
            page.items.push_back(std::move(row_json));
        }

        if (static_cast<int>(page.items.size()) > limit) {
            page.has_more = true;
            page.items.resize(static_cast<size_t>(limit));
        }

        if (!expand_fields.empty()) {
            expandEntityRecordsTrusted(mbApp(), *this, page.items, expand);
            if (!projected.empty()) {
                projectRecordsFields(page.items, projected, expand_fields);
            }
        }

        return page;
    }

    Records MbEntity::list(const json &opts) const {
        return listPage(opts).items;
    }

    std::optional<Record> MbEntity::read(const std::string &id, const json &opts) const {
        // Get a soci::session from the pool
        const auto sql = mbApp().db().session();

        const auto expand = expandFromOpts(opts);
        const auto expand_fields = expand.empty() ? std::vector<std::string>{} : parseExpandParam(*this, expand);
        const auto projected = parseFieldsOpt(*this, opts);

        soci::row r; // To hold read data
        *sql << std::format("SELECT {} FROM {} WHERE id = :id", buildEntitySelectSql(*this, projected, expand_fields),
                            sqlIdentifier(name())),
                soci::use(id), soci::into(r);

        // If no data was found, return a std::nullopt
        if (!sql->got_data()) return std::nullopt; // 404

        // Parse returned record to JSON
        auto record = sociRow2Json(mbApp().dbType(), r, fields());

        const bool keep_password = optsFlag(opts, "keep_passwords");
        redactSensitiveFields(record, keep_password, optsFlag(opts, "decrypt_secrets"));
        if (!expand_fields.empty()) {
            Records expanded{record};
            expandEntityRecordsTrusted(mbApp(), *this, expanded, expand);
            record = std::move(expanded.front());
        }
        projectRecordFields(record, projected, expand_fields);
        return record;
    }

    Record MbEntity::update(const std::string &id, const json &data, const json &opts) const {
        (void)opts;
        const json write_data = stripSensitiveKeepMasks(*this, data);
        rejectNonWritableFields(*this, write_data);

        bool has_writable_field = false;
        for (const auto &[key, _]: write_data.items()) {
            if (key == "id" || key == "created" || key == "updated")
                continue;
            if (findField(key).has_value()) {
                has_writable_field = true;
                break;
            }
        }
        if (!has_writable_field) {
            auto current = read(id);
            if (!current.has_value())
                throw MbException(404, "Resource not found!");
            return *current;
        }

        // MbDatabase session & transaction instance
        auto sql = mbApp().db().session();
        soci::transaction tr(*sql);

        try {
            // Create default time values
            std::time_t current_t = time(nullptr);
            std::tm created_tm = toUtcTime(current_t);
            std::string columns, placeholders;

            // Store files to delete by filename
            std::vector<std::string> files_to_delete{};
            std::vector<json> file_fields{};

            // Create a temporary container to track fields we intend to update.
            // Why? We'll limit to the fields we have in our schema, that way, we
            // don't have any surprises.
            std::vector<std::string> updateFields;
            updateFields.reserve(data.size());

            // Create the field cols and value cols as concatenated strings
            for (const auto &[key, val]: write_data.items()) {
                // For system fields, let's ignore them for now.
                if (key == "id" || key == "created" || key == "updated") continue;

                // First, ensure the key exists in our schema fields
                auto schema = findField(key);
                if (!schema.has_value()) continue;

                const auto col = sqlIdentifier(key);
                columns += columns.empty() ? std::format("{0} = :{0}", col) : std::format(", {0} = :{0}", col);
                updateFields.push_back(key);

                // Track file fields for use later on
                if (MbEntitySchemaField::isFileField(schema.value())) {
                    file_fields.push_back(
                        json{
                            {"name", key},
                            {"value", val},
                            {"multiple", MbEntitySchemaField::allowsMultipleFiles(schema.value())}
                        });
                }
            }

            if (columns.empty())
                throw MbException(
                    400, data.empty()
                             ? "No column data provided for updating."
                             : "No matching column in schema to update."
                );

            // Add Updated field as an extra field for updates ...
            columns += columns.empty() ? ("updated = :updated") : (", updated = :updated");
            updateFields.emplace_back("updated");

            // Check for file(s) being saved from the request, determine if there is
            // need to delete/overwrite existing files
            if (!file_fields.empty()) {
                std::string fields_to_query{};

                for (const auto &file: file_fields) {
                    const auto col = sqlIdentifier(file["name"].get<std::string>());
                    if (fields_to_query.empty()) fields_to_query = col;
                    else fields_to_query += ", " + col;
                }

                const std::string sql_str = std::format("SELECT {} FROM {} WHERE id = :id LIMIT 1",
                                                        fields_to_query, sqlIdentifier(name()));

                soci::row r;
                *sql << sql_str, soci::use(id), soci::into(r);

                if (!sql->got_data()) {
                    throw std::runtime_error(std::format("Could not find record with id = {}", id));
                }

                // Parse soci::row to JSON object
                auto record = sociRow2Json(mbApp().dbType(), r, fields());

                // From the record, check for changes in files
                // Assuming record order is maintained on query ...
                for (const auto &file_field: file_fields) {
                    const auto field_name = file_field["name"].get<std::string>();

                    // For null values in db, continue
                    if (record[field_name].is_null()) continue;

                    const auto files_in_db = file_field.value("multiple", false)
                                                 ? (record[field_name].is_array()
                                                        ? record[field_name]
                                                        : json::array({record[field_name]}))
                                                 : json::array({record[field_name]});

                    if (file_field["value"] == nullptr ||
                        (file_field["value"].is_array() && file_field["value"].empty()) ||
                        (file_field["value"].is_string() && file_field["value"].empty())) {
                        // If value set is null, add all file(s) to delete array
                        files_to_delete.insert(files_to_delete.end(), files_in_db.begin(), files_in_db.end());
                        continue;
                    }

                    const auto new_files = file_field.value("multiple", false)
                                               ? (file_field["value"].is_array()
                                                      ? file_field["value"]
                                                      : json::array({file_field["value"]}))
                                               : json::array({file_field["value"]});

                    for (const auto &file: files_in_db) {
                        if (std::ranges::find(new_files, file) == new_files.end()) {
                            // The new list/file is missing the file named in the db, so delete it
                            files_to_delete.push_back(file);
                        }
                    }
                }
            }

            // Create the SQL Query. RETURNING * reads the updated row back in
            // the same round-trip instead of a separate SELECT (supported by
            // SQLite >= 3.35 and PostgreSQL).
            std::string sql_query = std::format("UPDATE {} SET {} WHERE id = :old_id RETURNING *",
                                                sqlIdentifier(name()), columns);

            // Bind soci::values to entity values, throws an error if it fails
            auto vals = json2SociValue(write_data, fields(), mbApp().isDevMode());
            const SociValuesCleaner cleaner(vals);
            vals.set("old_id", id);
            vals.set("updated", created_tm);

            // Bind values, execute, and fetch the updated row in one go
            soci::row r;
            *sql << sql_query, soci::use(vals), soci::into(r);
            tr.commit();

            // Wake the realtime worker to deliver the change immediately.
            mbApp().rt().notifyChange();

            // Delete files, if any were removed ...
            mbApp().files().removeFiles(name(), files_to_delete);
            mbApp().files().removeCatalogFiles(name(), files_to_delete);

            Record new_record = sociRow2Json(mbApp().dbType(), r, fields());
            mbApp().files().syncRecordFiles(*this, new_record);
            redactSensitiveFields(new_record);
#ifdef MB_SCRIPTING_ENABLED
            mbApp().notifyScriptRecordUpdated(name(), new_record.value("id", std::string{}));
#endif
            return new_record;
        } catch (const MbException &) {
            throw;
        } catch (const std::exception &e) {
            throw MbException(500, e.what());
        }
    }

    void MbEntity::remove(const std::string &id) const {
        if (type() == "view")
            throw MbException(400, "Views are read-only");

        const auto &sql = mbApp().db().session();
        soci::transaction tr(*sql);

        // Check if item exists of given id
        soci::row row;
        const std::string sqlStr = std::format("SELECT * FROM {} WHERE id = :id LIMIT 1", sqlIdentifier(name()));
        *sql << sqlStr, soci::use(id), soci::into(row);

        if (!sql->got_data()) {
            throw MbException(404, std::format("Resource not found for given id `{}`", id));
        }

        // Remove from DB
        *sql << std::format("DELETE FROM {} WHERE id = :id", sqlIdentifier(name())), soci::use(id);
        tr.commit();

        if (type() == "auth" || name() == "mb_admins") {
            mbApp().auth().apiKey().revokeOwner(name(), id);
        }

        // Wake the realtime worker to deliver the change immediately.
        mbApp().rt().notifyChange();

        // Parse row to JSON
        const auto record = sociRow2Json(mbApp().dbType(), row, fields());

        // Extract filenames from file fields so the stored assets can be removed.
        std::vector<std::string> files_in_fields;
        std::ranges::for_each(fields(), [&](const json &field) {
            if (!MbEntitySchemaField::isFileField(field))
                return;
            const auto &name = field["name"].get<std::string>();
            if (record[name].is_null())
                return;
            if (MbEntitySchemaField::allowsMultipleFiles(field) && record[name].is_array()) {
                for (const auto &file: record[name]) {
                    if (file.is_string() && !file.get<std::string>().empty())
                        files_in_fields.emplace_back(file.get<std::string>());
                }
                return;
            }
            if (record[name].is_string()) {
                const auto file = record[name].get<std::string>();
                if (!file.empty())
                    files_in_fields.emplace_back(file);
            }
        });

        // For each file field, remove it in the filesystem
        mbApp().files().removeFiles(name(), files_in_fields);
        mbApp().files().removeCatalogFiles(name(), files_in_fields);
    }

    // --------------------------------------------------------------------------- //
    // UTILS OPS                                                                   //
    // --------------------------------------------------------------------------- //

    int MbEntity::countRecords(const json &filter) const {
        try {
            const auto sql = mbApp().db().session();
            const json opts = filter.empty() ? json::object() : json{{"filter", filter}};
            const auto filter_obj = parseFilterOpt(opts);

            soci::values binds;
            const SociValuesCleaner cleaner(binds);
            const auto where_clause = buildFilterWhere(*this, filter_obj, binds);

            int count = 0;
            *sql << std::format("SELECT COUNT(*) FROM {}{}", sqlIdentifier(name()), where_clause),
                soci::use(binds), soci::into(count);
            return count;
        } catch (const MbException &) {
            throw;
        } catch (std::exception &e) {
            throw MbException(500, e.what());
        }
    }

    bool MbEntity::isEmpty() const {
        try {
            const auto &sql = mbApp().db().session();
            int dummy = 0;
            soci::indicator ind = soci::i_null;
            *sql << std::format("SELECT 1 FROM {} LIMIT 1", sqlIdentifier(name())),
                    soci::into(dummy, ind);
            return ind == soci::i_null;
        } catch (const std::exception &e) {
            throw MbException(500, e.what());
        }
    }

    std::optional<json> MbEntity::queryFromCols(const std::string &value, const std::vector<std::string> &columns) const {
        // Get a session object
        const auto sql = mbApp().db().session();

        // Validate all column names against entity schema
        std::vector<std::string> valid_columns;
        for (const auto &col_name: columns) {
            if (hasField(col_name).has_value()) {
                valid_columns.push_back(col_name);
            } else {
                mbApp().logger().warn("MbEntity", "Invalid Column",
                                      fmt::format("Invalid column name '{}' in queryFromCols for entity '{}'", col_name,
                                                  name()));
            }
        }

        if (valid_columns.empty()) {
            throw MbException(400, "No valid columns provided");
        }

        // Build dynamic WHERE clause
        std::string where_clause;
        soci::values bind_values;
        const SociValuesCleaner cleaner(bind_values);
        for (size_t i = 0; i < valid_columns.size(); ++i) {
            const auto col = sqlIdentifier(valid_columns[i]);
            if (i > 0) where_clause += " OR ";
            where_clause += std::format("{0} = :{0}{1}", col, i);
            bind_values.set(std::format("{0}{1}", col, i), value);
        }

        const std::string query = std::format("SELECT * FROM {} WHERE {} LIMIT 1", sqlIdentifier(name()), where_clause);

        // Run query
        soci::row r;
        *sql << query, soci::use(bind_values), soci::into(r);

        if (sql->got_data())
            return sociRow2Json(mbApp().dbType(), r, fields());

        return std::nullopt;
    }

    bool MbEntity::recordExists(const std::string &id) const {
        try {
            std::string _nid;
            const auto sql = mbApp().db().session();
            *sql << std::format("SELECT id FROM {} WHERE id = :id LIMIT 1", sqlIdentifier(name())),
                    soci::use(id), soci::into(_nid);
            return sql->got_data();
        } catch (soci::soci_error &e) {
            mbApp().logger().trace("MbEntity", "Record Exists Error", e.what());
            return false;
        }
    }
}
