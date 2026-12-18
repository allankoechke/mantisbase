//
// Created by codeart on 12/11/2025.
//

#include "../../../include/mantisbase/core/models/entity_schema.h"
#include "../../../include/mantisbase/core/models/int_precision.h"
#include "../../../include/mantisbase/utils/utils.h"

#include <soci/soci.h>

#include <unordered_map>
#include <unordered_set>

#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/realtime.h"

namespace mb {
    namespace {
        bool relationHasColumn(soci::session &sql, const std::string &db_type,
                               const std::string &relation, const std::string &column) {
            std::string wanted = column;
            toLowerCase(wanted);

            if (db_type == "sqlite3") {
                const soci::rowset<soci::row> rows =
                        (sql.prepare << "PRAGMA table_info(" + sqlIdentifier(relation) + ")");
                for (const auto &row: rows) {
                    auto name = row.get<std::string>(1);
                    toLowerCase(name);
                    if (name == wanted)
                        return true;
                }
                return false;
            }

            int count = 0;
            if (db_type == "mysql") {
                sql << "SELECT COUNT(*) FROM information_schema.columns "
                       "WHERE table_schema = DATABASE() AND table_name = :table "
                       "AND LOWER(column_name) = :column",
                        soci::use(relation), soci::use(wanted), soci::into(count);
            } else {
                sql << "SELECT COUNT(*) FROM information_schema.columns "
                       "WHERE table_schema = 'public' AND table_name = :table "
                       "AND LOWER(column_name) = :column",
                        soci::use(relation), soci::use(wanted), soci::into(count);
            }
            return count > 0;
        }

        void ensureViewHasIdColumn(soci::session &sql, const std::string &db_type,
                                   const std::string &view_name) {
            if (!relationHasColumn(sql, db_type, view_name, "id")) {
                throw MbException(
                    400,
                    "View query must return an `id` column (select `id` or alias a column `AS id`).");
            }
        }

        int storageRank(const std::string &type) {
            if (type == "bool") return 1;
            if (type == "int") return 2;
            if (type == "double") return 3;
            return 4;
        }

        int precisionBits(const MbIntPrecision precision) {
            switch (precision) {
                case MbIntPrecision::I8:
                case MbIntPrecision::U8:
                    return 8;
                case MbIntPrecision::I16:
                case MbIntPrecision::U16:
                    return 16;
                case MbIntPrecision::I32:
                case MbIntPrecision::U32:
                    return 32;
                case MbIntPrecision::I64:
                case MbIntPrecision::U64:
                    return 64;
            }
            return 32;
        }

        bool intPrecisionNarrows(const MbIntPrecision from, const MbIntPrecision to) {
            if (precisionBits(to) < precisionBits(from))
                return true;
            if (!isUnsignedIntPrecision(from) && isUnsignedIntPrecision(to))
                return true;
            if (isUnsignedIntPrecision(from) && !isUnsignedIntPrecision(to) &&
                precisionBits(to) <= precisionBits(from))
                return true;
            return false;
        }

        bool typeChangeNarrows(const MbEntitySchemaField &from, const MbEntitySchemaField &to) {
            if (from.type() == to.type()) {
                return from.type() == "int" && intPrecisionNarrows(from.intPrecision(), to.intPrecision());
            }
            if (storageRank(from.type()) == 4 && storageRank(to.type()) == 4)
                return false;
            return storageRank(to.type()) < storageRank(from.type());
        }

        std::string sqliteAffinity(const MbEntitySchemaField &field) {
            if (field.type() == "double")
                return "real";
            if (field.type() == "int" || field.type() == "bool")
                return "integer";
            return "text";
        }

        bool foreignKeysMatch(const MbEntitySchemaField &left, const MbEntitySchemaField &right) {
            if (left.isForeignKey() != right.isForeignKey())
                return false;
            if (!left.isForeignKey())
                return true;
            return left.foreignKeyTable() == right.foreignKeyTable() &&
                   left.foreignKeyColumn() == right.foreignKeyColumn() &&
                   left.foreignKeyOnUpdate() == right.foreignKeyOnUpdate() &&
                   left.foreignKeyOnDelete() == right.foreignKeyOnDelete();
        }

        bool defaultsMatch(const MbEntitySchemaField &left, const MbEntitySchemaField &right) {
            const auto left_default = left.constraints().contains("default_value")
                                          ? left.constraints()["default_value"]
                                          : json(nullptr);
            const auto right_default = right.constraints().contains("default_value")
                                           ? right.constraints()["default_value"]
                                           : json(nullptr);
            return left_default == right_default;
        }

        bool defaultIsNull(const MbEntitySchemaField &field) {
            return !field.constraints().contains("default_value") || field.constraints()["default_value"].is_null();
        }

        struct SqliteRebuildPlan {
            bool rebuild = false;
            /// New column name -> source column name. Missing keys are new columns.
            std::unordered_map<std::string, std::string> new_to_old;
        };

        bool patchDropsField(const json &field) {
            if (!field.contains("op") || !field["op"].is_string())
                return false;
            const auto op = field["op"].get<std::string>();
            return op == "delete" || op == "remove";
        }

        SqliteRebuildPlan planSqliteRebuild(MbEntitySchema &old_schema, MbEntitySchema &new_schema,
                                            const json &patch) {
            SqliteRebuildPlan plan;
            if (old_schema.type() == "view" || new_schema.type() == "view")
                return plan;

            std::unordered_set<std::string> consumed_old;
            if (patch.contains("fields") && patch["fields"].is_array()) {
                for (const auto &field: patch["fields"]) {
                    if (!field.contains("id") || !field["id"].is_string())
                        continue;
                    const auto id = field["id"].get<std::string>();
                    if (!old_schema.hasFieldById(id))
                        continue;
                    const auto &old_field = old_schema.fieldById(id);
                    consumed_old.insert(old_field.name());
                    if (patchDropsField(field))
                        continue;
                    const auto new_name = field.contains("name") && field["name"].is_string()
                                              ? field["name"].get<std::string>()
                                              : old_field.name();
                    if (new_schema.hasField(new_name))
                        plan.new_to_old[new_name] = old_field.name();
                }
            }

            for (const auto &field: new_schema.fields()) {
                if (plan.new_to_old.contains(field.name()))
                    continue;
                if (old_schema.hasField(field.name()) && !consumed_old.contains(field.name())) {
                    plan.new_to_old[field.name()] = field.name();
                    consumed_old.insert(field.name());
                }
            }

            for (const auto &field: new_schema.fields()) {
                const auto mapped = plan.new_to_old.find(field.name());
                if (mapped == plan.new_to_old.end()) {
                    if (field.isPrimaryKey() || field.isUnique() || field.isForeignKey() ||
                        (field.required() && defaultIsNull(field)))
                        plan.rebuild = true;
                    continue;
                }

                const auto &old_field = old_schema.field(mapped->second);
                const bool carries_constraint = field.isPrimaryKey() || field.isUnique() || field.isForeignKey() ||
                                                old_field.isPrimaryKey() || old_field.isUnique() ||
                                                old_field.isForeignKey();
                if (old_field.name() != field.name() && carries_constraint)
                    plan.rebuild = true;
                if (old_field.required() != field.required())
                    plan.rebuild = true;
                if (old_field.isPrimaryKey() != field.isPrimaryKey())
                    plan.rebuild = true;
                if (old_field.isUnique() != field.isUnique())
                    plan.rebuild = true;
                if (!foreignKeysMatch(old_field, field))
                    plan.rebuild = true;
                if (!defaultsMatch(old_field, field))
                    plan.rebuild = true;
                if (sqliteAffinity(old_field) != sqliteAffinity(field))
                    plan.rebuild = true;
            }

            return plan;
        }

        int sqliteRowCount(soci::session &sql, const std::string &table) {
            int count = 0;
            sql << "SELECT COUNT(*) FROM " + sqlIdentifier(table), soci::into(count);
            return count;
        }

        int sqliteNullCount(soci::session &sql, const std::string &table, const std::string &column) {
            int count = 0;
            sql << "SELECT COUNT(*) FROM " + sqlIdentifier(table) + " WHERE " + sqlIdentifier(column) + " IS NULL",
                    soci::into(count);
            return count;
        }

        bool sqliteHasDuplicateValues(soci::session &sql, const std::string &table, const std::string &column) {
            int found = 0;
            sql << "SELECT COUNT(*) FROM (SELECT 1 FROM " + sqlIdentifier(table) + " WHERE " + sqlIdentifier(column) +
                        " IS NOT NULL GROUP BY " + sqlIdentifier(column) + " HAVING COUNT(*) > 1 LIMIT 1)",
                    soci::into(found);
            return found > 0;
        }

        void rejectUnsafeSqliteRebuild(soci::session &sql, MbEntitySchema &old_schema, MbEntitySchema &new_schema,
                                       const SqliteRebuildPlan &plan) {
            const int rows = sqliteRowCount(sql, old_schema.name());
            if (rows == 0)
                return;

            for (const auto &field: new_schema.fields()) {
                const auto mapped = plan.new_to_old.find(field.name());
                if (mapped == plan.new_to_old.end()) {
                    if (field.required() && defaultIsNull(field)) {
                        throw MbException(400, std::format(
                                              "Column `{}` cannot be required: existing rows have no value.",
                                              field.name()));
                    }
                    if ((field.isUnique() || field.isPrimaryKey()) && !defaultIsNull(field) && rows > 1) {
                        throw MbException(400, std::format(
                                              "Column `{}` cannot be unique: existing rows would share the default value.",
                                              field.name()));
                    }
                    if (field.isPrimaryKey() && defaultIsNull(field)) {
                        throw MbException(400, std::format(
                                              "Column `{}` cannot be a primary key: existing rows contain null.",
                                              field.name()));
                    }
                    continue;
                }

                const auto &old_field = old_schema.field(mapped->second);
                if (typeChangeNarrows(old_field, field)) {
                    if (old_field.type() == "int" && field.type() == "int") {
                        throw MbException(400, std::format(
                                              "Column `{}` cannot be narrowed from `{}` to `{}`.",
                                              field.name(), intPrecisionToString(old_field.intPrecision()),
                                              intPrecisionToString(field.intPrecision())));
                    }
                    throw MbException(400, std::format("Column `{}` cannot change from `{}` to `{}`.",
                                                          field.name(), old_field.type(), field.type()));
                }

                if (!old_field.required() && field.required() &&
                    sqliteNullCount(sql, old_schema.name(), old_field.name()) > 0) {
                    throw MbException(400, std::format(
                                          "Column `{}` cannot be required: existing rows contain null.",
                                          field.name()));
                }

                const bool gains_unique = !old_field.isUnique() && field.isUnique();
                const bool gains_pk = !old_field.isPrimaryKey() && field.isPrimaryKey();
                if (gains_pk && sqliteNullCount(sql, old_schema.name(), old_field.name()) > 0) {
                    throw MbException(400, std::format(
                                          "Column `{}` cannot be a primary key: existing rows contain null.",
                                          field.name()));
                }
                if ((gains_unique || gains_pk) &&
                    sqliteHasDuplicateValues(sql, old_schema.name(), old_field.name())) {
                    throw MbException(400, gains_pk
                                              ? std::format(
                                                    "Column `{}` cannot be a primary key: existing values are not unique.",
                                                    field.name())
                                              : std::format(
                                                    "Column `{}` cannot be unique: existing values are not unique.",
                                                    field.name()));
                }
            }
        }

        std::string sqliteRebuildTempName(const std::string &final_name) {
            const std::string prefix = "mb_rb_";
            if (prefix.size() + final_name.size() <= 64)
                return prefix + final_name;
            return prefix + final_name.substr(0, 64 - prefix.size());
        }

        void rebuildSqliteTable(const std::shared_ptr<soci::session> &sql, const MbEntitySchema &source,
                                const MbEntitySchema &target, const SqliteRebuildPlan &plan) {
            const auto source_name = sqlIdentifier(source.name());
            const auto final_name = sqlIdentifier(target.name());
            const auto temp_name = sqlIdentifier(sqliteRebuildTempName(target.name()));

            MbRealtimeDB::dropDbHooks(source.name(), sql);
            if (source.name() != target.name())
                MbRealtimeDB::dropDbHooks(target.name(), sql);

            *sql << "DROP TABLE IF EXISTS " + temp_name;
            *sql << target.toCreateTableDDL(temp_name, false);

            std::string insert_cols;
            std::string select_cols;
            for (const auto &field: target.fields()) {
                const auto mapped = plan.new_to_old.find(field.name());
                if (mapped == plan.new_to_old.end())
                    continue;
                if (!insert_cols.empty()) {
                    insert_cols += ", ";
                    select_cols += ", ";
                }
                insert_cols += sqlIdentifier(field.name());
                select_cols += sqlIdentifier(mapped->second);
            }

            if (!insert_cols.empty()) {
                *sql << std::format("INSERT INTO {} ({}) SELECT {} FROM {}", temp_name, insert_cols, select_cols,
                                    source_name);
            } else if (sqliteRowCount(*sql, source.name()) > 0) {
                throw MbException(400, std::format(
                                      "Rebuilding `{}` would drop every column while rows still exist.",
                                      source.name()));
            }

            *sql << "DROP TABLE " + source_name;
            *sql << "ALTER TABLE " + temp_name + " RENAME TO " + final_name;

            for (const auto &index_sql: target.indexDDL())
                *sql << index_sql;
        }
    }

    nlohmann::json MbEntitySchema::listTables(const MantisBase &app, const json &) {
        const auto sql = app.db().session();
        const soci::rowset rs = (sql->prepare <<
                                 "SELECT id, schema, created, updated FROM mb_tables");

        auto response = json::array();
        for (const auto &row: rs) {
            const auto id = row.get<std::string>(0);
            const auto schema = row.get<json>(1);
            const auto created = dbDateToString(app.dbType(), row, 2);
            const auto updated = dbDateToString(app.dbType(), row, 3);

            response.push_back({
                {"id", id},
                {"schema", schema},
                {"created", created},
                {"updated", updated}
            });
        }

        return response;
    }

    nlohmann::json MbEntitySchema::getTable(const MantisBase &app, const std::string &table_id) {
        if (table_id.empty())
            throw MbException(400, "Required table id/name is empty!");

        const auto sql = app.db().session();

        soci::row row;
        *sql << "SELECT id, schema, created, updated FROM mb_tables WHERE id = :id", soci::use(table_id),
                soci::into(row);

        if (!sql->got_data())
            throw MbException(404, "No table for given id/name `" + table_id + "`");

        const auto schema = row.get<json>(1);
        const auto created = dbDateToString(app.dbType(), row, 2);
        const auto updated = dbDateToString(app.dbType(), row, 3);

        return {
            {"id", table_id},
            {"schema", schema},
            {"created", created},
            {"updated", updated}
        };
    }

    nlohmann::json MbEntitySchema::createTable(const MbEntitySchema &new_table) {
        // MbDatabase session & transaction instance
        const auto sql = new_table.mbApp().db().session();
        soci::transaction tr(*sql);

        try {
            if (const auto err = new_table.validate(); err.has_value())
                throw MbException(400, err.value());

            const auto id = new_table.id();
            const auto schema = new_table.toJSON();

            // Check if item exits already in db
            if (tableExists(new_table.mbApp(), schema.at("name").get<std::string>())) {
                throw MbException(500, "Table with similar name exists.");
            }

            // Create default time values
            const std::time_t t = time(nullptr);
            std::tm created_tm = toUtcTime(t);

            // Execute DDL & Save to DB
            *sql << "INSERT INTO mb_tables (id, schema, created, updated) VALUES (:id, :schema, :created, :updated)",
                    soci::use(id), soci::use(schema), soci::use(created_tm), soci::use(created_tm);

            // Create actual SQL table or view
            *sql << new_table.toDDL();

            // Views must expose an `id` column for list/get pagination.
            if (new_table.type() == "view") {
                ensureViewHasIdColumn(*sql, new_table.mbApp().dbType(), new_table.name());
            }

            // Create indexes
            for (const auto &idx_ddl: new_table.indexDDL()) {
                *sql << idx_ddl;
            }

            // Add hooks for this table (not for views)
            if (new_table.type() != "view") {
                mb::MbRealtimeDB::addDbHooks(MbEntity{new_table.mbApp(), schema}, sql);
            }

            // Commit changes
            tr.commit();

            // Create response object
            json obj;

            try {
                obj["id"] = id;
                obj["schema"] = schema;
                obj["created"] = tmToStr(created_tm);
                obj["updated"] = tmToStr(created_tm);

                // Create files directory (not for views)
                if (new_table.type() != "view") {
                    new_table.mbApp().files().createDir(new_table.name());
                }

                // Add created table to the routes
                new_table.mbApp().router().addSchemaCache(schema);
            } catch (const std::exception &e) {
                new_table.mbApp().logger().critical("MbEntitySchema", "Parse Error",
                                                    fmt::format("Could not parse entity after creation\n\t- {}",
                                                                e.what()));
            }

            return obj;
        } catch (const MbException &) {
            tr.rollback();
            throw;
        } catch (const soci::soci_error &e) {
            tr.rollback();
            throw MbException(400, e.what());
        } catch (const std::exception &e) {
            tr.rollback();
            throw MbException(500, e.what());
        }
    }

    nlohmann::json MbEntitySchema::updateTable(const MantisBase &app, const std::string &table_id,
                                             const nlohmann::json &new_schema) {
        if (new_schema.empty())
            throw MbException(400, "Schema body is empty!");

        const auto sql = app.db().session();
        soci::transaction tr(*sql);

        try {
            // Get saved database record
            nlohmann::json old_schema; // Original MbEntity Schema
            std::tm created_tm; // Created timestamp
            *sql << "SELECT schema, created FROM mb_tables WHERE id = :id",
                    soci::use(table_id), soci::into(old_schema), soci::into(created_tm);

            if (!sql->got_data()) {
                throw MbException(404, "Entity resource for given name/id was not found!");
            }

            MbEntitySchema old_entity = MbEntitySchema::fromSchema(app, old_schema); // Old table data
            MbEntitySchema new_entity{old_entity}; // New table data (copy carries the app)
            assert(old_entity == new_entity); // These two objects should be same
            new_entity.updateWith(new_schema);


            // Validate new object
            if (auto err = new_entity.validate(); err.has_value())
                throw MbException(400, err.value());

            // --------- Handle Field(s) Changes ---------------- //
            const auto db_type = app.dbType();
            bool sqlite_rebuilt = false;
            if (db_type == "sqlite3" && old_entity.type() != "view" && new_entity.type() != "view") {
                const auto plan = planSqliteRebuild(old_entity, new_entity, new_schema);
                rejectUnsafeSqliteRebuild(*sql, old_entity, new_entity, plan);
                if (plan.rebuild) {
                    rebuildSqliteTable(sql, old_entity, new_entity, plan);
                    sqlite_rebuilt = true;
                }
            }

            if (!sqlite_rebuilt && new_schema.contains("fields")) {
                for (const auto &field: new_schema["fields"]) {
                    if (field.contains("op") && field["op"].is_string() && !field["op"].empty()) {
                        auto id = field.contains("id") ? field["id"].get<std::string>() : "";
                        // logEntry::trace("Field id: {}", id);

                        if (id.empty()) {
                            throw MbException(400, "Expected an `id` in field for `op` operations.");
                        }

                        if (!old_entity.hasFieldById(id)) {
                            throw MbException(400, "No field found with id `" + id + "` for `op` operations.");
                        }

                        const auto op = field["op"].get<std::string>();
                        if (op == "delete" || op == "remove") {
                            auto &f = old_entity.fieldById(id);

                            // If the field is valid, generate drop colum statement and execute!
                            *sql << sql->get_backend()->drop_column(old_entity.name(), trim(f.name()));
                            continue;
                        }

                        throw MbException(400, "Field `op` expected `remove` or `delete` value only.");
                    }
                }
            }

            if (!sqlite_rebuilt) {
            const auto new_schema_fields = new_schema.contains("fields") && new_schema["fields"].is_array()
                                               ? new_schema["fields"]
                                               : json::array();

            for (const auto &entity_field_schema: new_schema_fields) {
                // Check if the field exists in the database already, then:
                //  > If it exists: Update its particulars
                //  > Else, create the field

                if (entity_field_schema.contains("id")
                    && old_entity.hasFieldById(entity_field_schema["id"].get<std::string>())) {
                    // Extract `id` from the schema JSON
                    auto e_id = entity_field_schema["id"].get<std::string>();

                    // Extract old field by `id`
                    auto &old_field = old_entity.fieldById(e_id);

                    // Create and update a copy
                    auto new_field = MbEntitySchemaField(old_field).updateWith(entity_field_schema);

                    // Check if field name was changed
                    if (old_field.name() != new_field.name()) {
                        auto entity_name = old_entity.name();
                        auto old_name = old_field.name();
                        auto new_name = new_field.name();

                        // Rename the column
                        *sql << "ALTER TABLE :table_name RENAME COLUMN :old_field_name TO :new_field_name",
                                soci::use(entity_name), soci::use(old_name), soci::use(new_name);

                        // Rename constraints to match the new field name
                        // ------------- SQLite ----------------- //
                        if (db_type == "sqlite3") {
                            // SQLite doesn't support renaming constraints directly
                            // Constraints will need to be dropped and recreated if needed
                            app.logger().warn("MbEntitySchema", "Field Renamed", fmt::format(
                                                  "Field renamed from `{}` to `{}` in SQLite. Constraint names may not match. "
                                                  "Consider recreating constraints if needed.", old_name,
                                                  new_name));
                        }

                        // ------------- POSTGRESQL ----------------- //
                        else if (db_type == "postgresql") {
                            // Rename PRIMARY KEY constraint
                            if (old_field.isPrimaryKey()) {
                                std::string oldConstraint = std::format("pk_{}_{}", entity_name, old_name);
                                std::string newConstraint = std::format("pk_{}_{}", entity_name, new_name);

                                try {
                                    *sql << "ALTER TABLE :table RENAME CONSTRAINT :old_constraint TO :new_constraint;",
                                            soci::use(entity_name), soci::use(oldConstraint), soci::use(newConstraint);
                                } catch (...) {
                                    // Constraint might not exist with that name, ignore
                                }
                            }

                            // Rename UNIQUE constraint
                            if (old_field.isUnique()) {
                                std::string oldConstraint = std::format("uniq_{}_{}", entity_name, old_name);
                                std::string newConstraint = std::format("uniq_{}_{}", entity_name, new_name);

                                try {
                                    *sql << "ALTER TABLE :table RENAME CONSTRAINT :old_constraint TO :new_constraint;",
                                            soci::use(entity_name), soci::use(oldConstraint), soci::use(newConstraint);
                                } catch (...) {
                                    // Constraint might not exist with that name, ignore
                                }
                            }

                            // Rename FOREIGN KEY constraint
                            if (old_field.isForeignKey()) {
                                std::string oldConstraint = std::format("fk_{}_{}", entity_name, old_name);
                                std::string newConstraint = std::format("fk_{}_{}", entity_name, new_name);

                                try {
                                    *sql << "ALTER TABLE :table RENAME CONSTRAINT :old_constraint TO :new_constraint;",
                                            soci::use(entity_name), soci::use(oldConstraint), soci::use(newConstraint);
                                } catch (...) {
                                    // Constraint might not exist with that name, ignore
                                }
                            }
                        }

                        // ------------- MYSQL ----------------- //
                        else if (db_type == "mysql") {
                            // MySQL doesn't support RENAME CONSTRAINT directly
                            // We need to drop and recreate constraints
                            // For PRIMARY KEY, MySQL uses a special syntax
                            if (old_field.isPrimaryKey()) {
                                // MySQL PRIMARY KEY doesn't have a name we can rename
                                // The constraint is automatically updated when column is renamed
                                // But we should note this for consistency
                            }

                            // For UNIQUE and FOREIGN KEY, we need to drop and recreate
                            // This will be handled by the constraint change detection logic below
                            // which will see the field name change and update accordingly
                            app.logger().warn("MbEntitySchema", "Field Renamed", fmt::format(
                                                  "Field renamed from `{}` to `{}` in MySQL. UNIQUE and FOREIGN KEY constraints "
                                                  "will be recreated with new names.", old_name, new_name));
                        }
                    }

                    // Check if `required` flag was updated
                    if (old_field.required() != new_field.required()) {
                        // ------------- SQLite -----------------
                        // SQLite requires recreating the table afresh to get the changes
                        if (db_type == "sqlite3")
                            throw MbException(500, "SQLite schema change was not rebuilt before ALTER.");

                        // Get the state
                        bool is_required = new_field.required();

                        // ------------- POSTGRESQL -----------------
                        if (db_type == "postgresql") {
                            const auto &entity_name = old_entity.name();
                            const auto &field_name = new_field.name();

                            if (is_required) {
                                *sql << "ALTER TABLE :table ALTER COLUMN :column SET NOT NULL;",
                                        soci::use(entity_name), soci::use(field_name);
                            } else {
                                *sql << "ALTER TABLE :table ALTER COLUMN :column DROP NOT NULL;",
                                        soci::use(entity_name), soci::use(field_name);
                            }
                        }

                        // ------------- MYSQL -----------------
                        else if (db_type == "mysql") {
                            auto table = old_entity.name();
                            auto column = new_field.name();
                            auto d_type = sql->get_backend()->create_column_type(new_field.toSociType(), 0, 0);

                            if (new_field.required()) {
                                *sql << "ALTER TABLE :table MODIFY :column :datatype NOT NULL;",
                                        soci::use(table), soci::use(column), soci::use(d_type);
                            } else {
                                *sql << "ALTER TABLE :table MODIFY :column :datatype NULL;",
                                        soci::use(table), soci::use(column), soci::use(column);
                            }
                        } else {
                            throw MbException(500, "Database type not supported.");
                        }
                    }

                    if (old_field.isPrimaryKey() != new_field.isPrimaryKey()) {
                        // ------------- SQLite ----------------- //
                        if (db_type == "sqlite3")
                            throw MbException(500, "SQLite schema change was not rebuilt before ALTER.");

                        // ------------- POSTGRESQL ----------------- //
                        if (db_type == "postgresql") {
                            auto table = old_entity.name();
                            auto column = new_field.name();

                            if (new_field.isPrimaryKey()) {
                                *sql << "ALTER TABLE :table ADD CONSTRAINT pk_:table1_:column PRIMARY KEY (:column1);",
                                        soci::use(table), soci::use(table),
                                        soci::use(column), soci::use(column);
                            } else {
                                *sql << "ALTER TABLE :table DROP CONSTRAINT pk_:table1_:column;",
                                        soci::use(table), soci::use(table), soci::use(column);
                            }
                        }

                        // ------------- MYSQL ----------------- //
                        else {
                            auto table = old_entity.name();
                            auto column = new_field.name();
                            if (new_field.isPrimaryKey()) {
                                *sql << "ALTER TABLE :table ADD PRIMARY KEY (:column);",
                                        soci::use(table), soci::use(column);
                            } else {
                                *sql << "ALTER TABLE :table DROP PRIMARY KEY;",
                                        soci::use(table);
                            }
                        }
                    }

                    if (old_field.isUnique() != new_field.isUnique()) {
                        // ------------- SQLite ----------------- //
                        if (db_type == "sqlite3")
                            throw MbException(500, "SQLite schema change was not rebuilt before ALTER.");

                        // ------------- POSTGRESQL ----------------- //
                        if (db_type == "postgresql") {
                            auto table = old_entity.name();
                            auto column = new_field.name();
                            if (new_field.isUnique()) {
                                *sql << "ALTER TABLE :table ADD CONSTRAINT uniq_:column UNIQUE (:column);",
                                        soci::use(table), soci::use(column), soci::use(column);
                            } else {
                                *sql << "ALTER TABLE :table DROP CONSTRAINT uniq_:column;",
                                        soci::use(table), soci::use(column);
                            }
                        }

                        // ------------- MYSQL ----------------- //
                        else {
                            auto table = old_entity.name();
                            auto column = new_field.name();
                            if (new_field.isUnique()) {
                                *sql << "ALTER TABLE :table ADD CONSTRAINT uniq_:column UNIQUE (:column);",
                                        soci::use(table), soci::use(column), soci::use(column);
                            } else {
                                *sql << "ALTER TABLE :table DROP INDEX uniq_:column;",
                                        soci::use(table), soci::use(column);
                            }
                        }
                    }

                    if (old_field.constraint("default_value") != new_field.constraint("default_value")) {
                        // ------------- SQLite ----------------- //
                        if (db_type == "sqlite3")
                            throw MbException(500, "SQLite schema change was not rebuilt before ALTER.");

                        // ------------- POSTGRESQL ----------------- //
                        if (db_type == "postgresql") {
                            // If value is empty, reset default value
                            if (new_field.constraint("default_value").is_null()) {
                                auto table = old_entity.name();
                                auto column = new_field.name();
                                *sql << "ALTER TABLE :table ALTER COLUMN :column DROP DEFAULT;",
                                        soci::use(table), soci::use(column);
                            } else {
                                auto table = old_entity.name();
                                auto column = new_field.name();
                                auto def_val =
                                        toDefaultSqlValue(new_field.type(), new_field.constraint("default_value"));
                                *sql << "ALTER TABLE :table ALTER COLUMN :column SET DEFAULT :default;",
                                        soci::use(table), soci::use(column), soci::use(def_val);
                            }
                        }

                        // ------------- MYSQL ----------------- //
                        if (db_type == "mysql") {
                            // If value is empty, reset default value
                            if (new_field.constraint("default_value").is_null()) {
                                auto table = old_entity.name();
                                auto column = new_field.name();
                                *sql << "ALTER TABLE :table ALTER :column DROP DEFAULT;",
                                        soci::use(table), soci::use(column);
                            } else {
                                auto table = old_entity.name();
                                auto column = new_field.name();
                                auto def_val = toDefaultSqlValue(
                                    new_field.type(),
                                    new_field.constraint("default_value"));
                                *sql << "ALTER TABLE :table ALTER :column SET DEFAULT :default;",
                                        soci::use(table), soci::use(column), soci::use(def_val);
                            }
                        }
                    }

                    // Handle foreign key changes
                    bool fkChanged = false;
                    if (old_field.isForeignKey() != new_field.isForeignKey()) {
                        fkChanged = true;
                    } else if (old_field.isForeignKey() && new_field.isForeignKey()) {
                        // Check if foreign key properties changed
                        if (old_field.foreignKeyTable() != new_field.foreignKeyTable() ||
                            old_field.foreignKeyColumn() != new_field.foreignKeyColumn() ||
                            old_field.foreignKeyOnUpdate() != new_field.foreignKeyOnUpdate() ||
                            old_field.foreignKeyOnDelete() != new_field.foreignKeyOnDelete()) {
                            fkChanged = true;
                        }
                    }

                    if (fkChanged) {
                        // ------------- SQLite ----------------- //
                        if (db_type == "sqlite3")
                            throw MbException(500, "SQLite schema change was not rebuilt before ALTER.");

                        auto table = old_entity.name();
                        auto column = new_field.name();
                        std::string constraintName = std::format("uniq_{}_{}", table, column);

                        // ------------- POSTGRESQL ----------------- //
                        if (db_type == "postgresql") {
                            // Drop existing constraint if it exists
                            if (old_field.isForeignKey()) {
                                try {
                                    std::string dropQuery =
                                            std::format("ALTER TABLE {} DROP CONSTRAINT IF EXISTS {};",
                                                        table, constraintName);
                                    *sql << dropQuery;
                                } catch (...) {
                                    // Constraint might not exist, ignore
                                }
                            }

                            // Add new constraint if foreign key is set
                            if (new_field.isForeignKey()) {
                                std::string refTable = new_field.foreignKeyTable();
                                std::string refColumn = new_field.foreignKeyColumn();
                                std::string onUpdate = new_field.foreignKeyOnUpdate();
                                std::string onDelete = new_field.foreignKeyOnDelete();

                                std::ostringstream fkQuery;
                                fkQuery << "ALTER TABLE " << table << " ADD CONSTRAINT " << constraintName
                                        << " FOREIGN KEY (" << column << ") REFERENCES " << refTable
                                        << "(" << refColumn << ")";

                                if (onUpdate != "NO ACTION" && !onUpdate.empty()) {
                                    fkQuery << " ON UPDATE " << onUpdate;
                                }
                                if (onDelete != "NO ACTION" && !onDelete.empty()) {
                                    fkQuery << " ON DELETE " << onDelete;
                                }
                                fkQuery << ";";

                                *sql << fkQuery.str();
                            }
                        }

                        // ------------- MYSQL ----------------- //
                        else if (db_type == "mysql") {
                            // Drop existing constraint if it exists
                            if (old_field.isForeignKey()) {
                                try {
                                    std::string dropQuery = std::format("ALTER TABLE {} DROP FOREIGN KEY {};",
                                                                        table, constraintName);
                                    *sql << dropQuery;
                                } catch (...) {
                                    // Constraint might not exist, ignore
                                }
                            }

                            // Add new constraint if foreign key is set
                            if (new_field.isForeignKey()) {
                                std::string refTable = new_field.foreignKeyTable();
                                std::string refColumn = new_field.foreignKeyColumn();
                                std::string onUpdate = new_field.foreignKeyOnUpdate();
                                std::string onDelete = new_field.foreignKeyOnDelete();

                                std::ostringstream fkQuery;
                                fkQuery << "ALTER TABLE " << table << " ADD CONSTRAINT " << constraintName
                                        << " FOREIGN KEY (" << column << ") REFERENCES " << refTable
                                        << "(" << refColumn << ")";

                                if (onUpdate != "NO ACTION" && !onUpdate.empty()) {
                                    fkQuery << " ON UPDATE " << onUpdate;
                                }
                                if (onDelete != "NO ACTION" && !onDelete.empty()) {
                                    fkQuery << " ON DELETE " << onDelete;
                                }
                                fkQuery << ";";

                                *sql << fkQuery.str();
                            }
                        }
                    }
                }
                // Field does not exist in the entity yet, create one.
                else {
                    MbEntitySchemaField new_field(entity_field_schema);

                    // Create item
                    std::string query = sql->get_backend()->add_column(
                        old_entity.name(), new_field.name(),
                        new_field.toSociType(), 0, 0);

                    if (new_field.isPrimaryKey()) query += " PRIMARY KEY";
                    if (new_field.required()) query += " NOT NULL";
                    if (new_field.isUnique()) query += " UNIQUE";
                    if (auto def_val = new_field.constraint("default_value"); !def_val.is_null()) {
                        query += " DEFAULT ";
                        query += toDefaultSqlValue(new_field.type(), def_val);
                    }
                    *sql << query;

                    // Add foreign key constraint if present
                    if (new_field.isForeignKey()) {
                        // ------------- SQLite ----------------- //
                        if (db_type == "sqlite3")
                            throw MbException(500, "SQLite schema change was not rebuilt before ALTER.");

                        auto table = old_entity.name();
                        auto column = new_field.name();

                        std::string constraintName = std::format("fk_{}_{}", table, column);
                        std::string refTable = new_field.foreignKeyTable();
                        std::string refColumn = new_field.foreignKeyColumn();
                        std::string onUpdate = new_field.foreignKeyOnUpdate();
                        std::string onDelete = new_field.foreignKeyOnDelete();

                        // ------------- POSTGRESQL ----------------- //
                        if (db_type == "postgresql") {
                            std::ostringstream fkQuery;
                            fkQuery << "ALTER TABLE " << table << " ADD CONSTRAINT " << constraintName
                                    << " FOREIGN KEY (" << column << ") REFERENCES " << refTable
                                    << "(" << refColumn << ")";

                            if (onUpdate != "NO ACTION" && !onUpdate.empty()) {
                                fkQuery << " ON UPDATE " << onUpdate;
                            }
                            if (onDelete != "NO ACTION" && !onDelete.empty()) {
                                fkQuery << " ON DELETE " << onDelete;
                            }
                            fkQuery << ";";

                            *sql << fkQuery.str();
                        }

                        // ------------- MYSQL ----------------- //
                        else if (db_type == "mysql") {
                            std::ostringstream fkQuery;
                            fkQuery << "ALTER TABLE " << table << " ADD CONSTRAINT " << constraintName
                                    << " FOREIGN KEY (" << column << ") REFERENCES " << refTable
                                    << "(" << refColumn << ")";

                            if (onUpdate != "NO ACTION" && !onUpdate.empty()) {
                                fkQuery << " ON UPDATE " << onUpdate;
                            }
                            if (onDelete != "NO ACTION" && !onDelete.empty()) {
                                fkQuery << " ON DELETE " << onDelete;
                            }
                            fkQuery << ";";

                            *sql << fkQuery.str();
                        }
                    }
                }
            }
            }

            // --------- Handle View Query Changes -------------- //
            if (old_entity.type() == "view" && old_entity.viewQuery() != new_entity.viewQuery()) {
                *sql << "DROP VIEW IF EXISTS " + old_entity.name();
                *sql << "CREATE VIEW " + new_entity.name() + " AS " + new_entity.viewQuery();
                ensureViewHasIdColumn(*sql, db_type, new_entity.name());
            }

            // --------- Handle Type Changes -------------------- //
            if (old_entity.type() != new_entity.type()) {
                throw MbException(500, "Changing entity type is currently not supported.");
            }

            // --------- Handle Name Changes -------------------- //
            // A SQLite rebuild already creates the table under the new name.
            if (!sqlite_rebuilt && old_entity.name() != new_entity.name()) {
                std::string old_table_name = old_entity.name();
                std::string new_table_name = new_entity.name();

                // Rename the table
                *sql << "ALTER TABLE " + old_table_name + " RENAME TO " + new_table_name;

                // Rename foreign key constraints in this table to match the new table name
                // ------------- SQLite ----------------- //
                if (db_type == "sqlite3") {
                    // SQLite doesn't support renaming constraints directly
                    app.logger().warn("MbEntitySchema", "Table Renamed",
                                      fmt::format(
                                          "Table renamed from `{}` to `{}` in SQLite. Foreign key constraint names may not match. "
                                          "Consider recreating constraints if needed.",
                                          old_table_name, new_table_name));
                }

                // ------------- POSTGRESQL ----------------- //
                else if (db_type == "postgresql") {
                    // Rename all foreign key constraints in the renamed table
                    for (const auto &field: new_entity.fields()) {
                        if (field.isForeignKey()) {
                            std::string oldConstraint = std::format("fk_{}_{}", old_table_name, field.name());
                            std::string newConstraint = std::format("fk_{}_{}", new_table_name, field.name());

                            try {
                                *sql << "ALTER TABLE :table RENAME CONSTRAINT :old_constraint TO :new_constraint;",
                                        soci::use(new_table_name), soci::use(oldConstraint), soci::use(newConstraint);
                            } catch (...) {
                                // Constraint might not exist with that name (e.g., legacy table), ignore
                            }
                        }
                    }
                }

                // ------------- MYSQL ----------------- //
                else if (db_type == "mysql") {
                    // MySQL doesn't support RENAME CONSTRAINT directly
                    // Foreign key constraints will need to be dropped and recreated
                    // However, MySQL automatically updates REFERENCES clauses when referenced table is renamed
                    // The constraint names in this table (fk_<table>_<column>) will be outdated
                    // but MySQL will still work. For consistency, we could drop and recreate them,
                    // but that's complex and might fail if there are data integrity issues.
                    app.logger().warn("MbEntitySchema", "Table Renamed",
                                      fmt::format(
                                          "Table renamed from `{}` to `{}` in MySQL. Foreign key constraint names (`fk_{}_{}`) will be outdated but will still function. Consider recreating constraints for consistency.",
                                          old_table_name, new_table_name, old_table_name, "{column}"));
                }

                // Note: Foreign keys in OTHER tables that reference this renamed table
                // are automatically updated by the database when the table is renamed.
                // The REFERENCES clause is updated, but constraint names in those other tables
                // (which follow pattern fk_<referencing_table>_<column>) don't need to change.
            }

            // Get updated timestamp
            std::time_t t = time(nullptr);
            std::tm updated_tm = toUtcTime(t);

            // Update table record, if all went well.
            std::string query = "UPDATE mb_tables SET id = :id, schema = :schema,";
            query += " updated = :updated WHERE id = :old_id";

            std::string old_id = old_entity.id();
            std::string new_id = new_entity.id();
            json updated_schema = new_entity.toJSON();
            *sql << query, soci::use(new_id), soci::use(updated_schema),
                    soci::use(updated_tm), soci::use(old_id);

            // Write out any pending changes ...
            tr.commit();


            json record;
            record["id"] = new_entity.id();
            record["schema"] = updated_schema;
            record["created"] = tmToStr(created_tm);
            record["updated"] = tmToStr(updated_tm);

            // Wrap in new try catch block to suppress any errors here to avoid rollbacks
            try {
                // Update cache & subsequently the routes ...
                app.router().updateSchemaCache(old_entity.name(), updated_schema);

                // Add hooks for this table
                app.rt().addDbHooks(new_entity.toEntity(), sql);

                // Only trigger routes to be reloaded if table name changes.
                if (old_entity.name() != new_entity.name()) {
                    // Add hooks for this table
                    app.rt().dropDbHooks(old_entity.name(), sql);

                    // Update file table folder name
                    app.files().renameDir(old_entity.name(), new_entity.name());
                }
            } catch (std::exception &e) {
                app.logger().critical("MbEntitySchema", "Cache Update Error",
                                      fmt::format("Error updating entity schema cache\n\t- {}", e.what()));
            }

            return record;
        } catch (const MbException &e) {
            tr.rollback();
            app.logger().critical("MbEntitySchema", "Update Error",
                                  fmt::format("Error Updating MbEntitySchema\n\t- {}", e.what()));
            throw;
        } catch (const soci::soci_error &e) {
            tr.rollback();
            app.logger().critical("MbEntitySchema", "Update Error",
                                  fmt::format("Error Updating MbEntitySchema\n\t- {}", e.what()));
            throw MbException(400, e.what());
        } catch (const std::exception &e) {
            tr.rollback();
            app.logger().critical("MbEntitySchema", "Update Error",
                                  fmt::format("Error Updating MbEntitySchema\n\t- {}", e.what()));
            throw MbException(500, e.what());
        }
    }

    void MbEntitySchema::dropTable(const MbEntitySchema &original_table) {
        return dropTable(original_table.mbApp(), original_table.id());
    }

    void MbEntitySchema::dropTable(const MantisBase &app, const std::string &table_id) {
        const auto &sql = app.db().session();
        soci::transaction tr(*sql);

        try {
            // Check if item exists of given id
            nlohmann::json schema;
            *sql << "SELECT schema FROM mb_tables WHERE id = :id",
                    soci::use(table_id), soci::into(schema);

            if (!sql->got_data()) {
                throw MbException(404, "EntitySchema with given id `" + table_id + "` was not found!");
            }

            const auto entity_name = schema.at("name").get<std::string>();

            const auto entity_type = schema.value("type", "base");

            // Remove from DB
            *sql << "DELETE FROM mb_tables WHERE id = :id", soci::use(table_id);

            if (entity_type == "view") {
                *sql << "DROP VIEW IF EXISTS " + entity_name;
            } else {
                *sql << "DROP TABLE IF EXISTS " + entity_name;

                // Drop hooks for this table
                app.rt().dropDbHooks(entity_name, sql);

                // Delete files directory
                app.files().deleteDir(entity_name);
            }

            // Remove route for this MbEntity
            app.router().removeSchemaCache(entity_name);

            tr.commit();
        } catch (const MbException &e) {
            tr.rollback();
            app.logger().critical("MbEntitySchema", "Drop Error",
                                  fmt::format("Error dropping table schema: {}", e.what()));
            throw;
        } catch (const std::exception &e) {
            tr.rollback();
            app.logger().critical("MbEntitySchema", "Drop Error",
                                  fmt::format("Error dropping table schema: {}", e.what()));
            throw MbException(500, e.what());
        }
    }

    bool MbEntitySchema::tableExists(const MantisBase &app, const std::string &table_name) {
        try {
            const auto db_type = app.dbType();
            if (!(db_type == "sqlite3" || db_type == "postgresql" || db_type == "mysql")) {
                throw std::runtime_error("The database `" + db_type + "` is not supported yet!");
            }

            const std::string query = db_type == "sqlite3"
                                          ? "SELECT EXISTS (SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = :name);"
                                          : db_type == "postgresql"
                                                ? "SELECT EXISTS (SELECT 1 FROM information_schema.tables WHERE table_schema = 'public' AND table_name = :name);"
                                                : "SELECT EXISTS (SELECT 1 FROM information_schema.tables WHERE table_schema = DATABASE() AND table_name = :name);";

            bool exists = false;
            const auto &sql = app.db().session();
            *sql << query, soci::use(table_name, "name"), soci::into(exists);
            return exists;
        } catch (const std::exception &e) {
            app.logger().critical("MbEntitySchema", "Table Check Error",
                                  fmt::format("Error checking table in database: {}", e.what()));
            throw MbException(500, e.what());
        }
    }

    bool MbEntitySchema::tableExists(const MbEntitySchema &table) {
        return tableExists(table.mbApp(), table.name());
    }
} // mantis
