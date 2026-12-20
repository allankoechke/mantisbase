#include "mantisbase/core/migrations.h"

#include "mantisbase/core/database.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/logger/logger.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#include <fmt/format.h>
#include <soci/soci.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace mb {
    namespace {
        struct MigrationFile {
            fs::path path;
            std::string id;
            json body;
            json up_schema;
            json down;
            bool has_down = false;
        };

        struct AppliedMigration {
            std::string id;
            std::string entity_name;
            std::string applied_at;
            json previous_schema;
            bool had_previous = false;
        };

        std::string utcNowIso() {
            const auto now = std::chrono::system_clock::now();
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
            const std::time_t t = std::chrono::system_clock::to_time_t(now);
            std::tm utc = toUtcTime(t);
            return fmt::format("{:04d}-{:02d}-{:02d}T{:02d}:{:02d}:{:02d}.{:03d}Z",
                               utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
                               utc.tm_hour, utc.tm_min, utc.tm_sec, static_cast<int>(ms.count()));
        }

        json loadMigrationJson(const fs::path &path) {
            std::ifstream file(path);
            if (!file.is_open())
                throw MbException(400, fmt::format("Could not open migration file `{}`", path.string()));

            try {
                json body;
                file >> body;
                return body;
            } catch (const std::exception &e) {
                throw MbException(400, fmt::format("Invalid JSON in migration `{}`: {}",
                                                   path.filename().string(), e.what()));
            }
        }

        MigrationFile parseMigrationFile(const fs::path &path) {
            MigrationFile file;
            file.path = path;
            file.id = path.filename().string();
            file.body = loadMigrationJson(path);

            if (!file.body.is_object())
                throw MbException(400, fmt::format("Migration `{}` must be a JSON object", file.id));

            if (file.body.contains("up")) {
                if (!file.body["up"].is_object())
                    throw MbException(400, fmt::format("Migration `{}` has a non-object `up` section", file.id));
                file.up_schema = file.body["up"];
            } else {
                file.up_schema = file.body;
                file.up_schema.erase("down");
            }

            if (file.body.contains("down")) {
                file.has_down = true;
                file.down = file.body["down"];
            }

            if (!file.up_schema.contains("name") || !file.up_schema["name"].is_string()
                || file.up_schema["name"].get<std::string>().empty()) {
                throw MbException(400, fmt::format("Migration `{}` is missing entity `name`", file.id));
            }

            const auto name = file.up_schema["name"].get<std::string>();
            if (name.starts_with("mb_"))
                throw MbException(400, fmt::format("Migration `{}` cannot change system entity `{}`", file.id, name));

            return file;
        }

        std::vector<fs::path> listMigrationFiles(const fs::path &dir) {
            std::vector<fs::path> files;
            if (!fs::exists(dir))
                return files;

            for (const auto &entry: fs::directory_iterator(dir)) {
                if (entry.is_regular_file() && entry.path().extension() == ".json")
                    files.push_back(entry.path());
            }
            std::ranges::sort(files);
            return files;
        }

        bool entityExists(const MantisBase &app, const std::string &name) {
            try {
                MbEntitySchema::getTable(app, MbEntitySchema::genEntityId(name));
                return true;
            } catch (const MbException &e) {
                if (e.code() == 404)
                    return false;
                throw;
            }
        }

        json currentSchema(const MantisBase &app, const std::string &name) {
            return MbEntitySchema::getTable(app, MbEntitySchema::genEntityId(name)).at("schema");
        }

        bool isApplied(const MantisBase &app, const std::string &id) {
            const auto sql = app.db().session();
            int count = 0;
            *sql << "SELECT COUNT(*) FROM mb_migrations WHERE id = :id",
                    soci::use(id), soci::into(count);
            return count > 0;
        }

        std::optional<AppliedMigration> findApplied(const MantisBase &app, const std::string &id) {
            const auto sql = app.db().session();
            soci::row row;
            *sql << "SELECT id, entity_name, applied_at, previous_schema FROM mb_migrations WHERE id = :id",
                    soci::use(id), soci::into(row);

            if (!sql->got_data())
                return std::nullopt;

            AppliedMigration applied;
            applied.id = row.get<std::string>(0);
            applied.entity_name = row.get<std::string>(1);
            applied.applied_at = row.get<std::string>(2);
            const auto schema_ind = row.get_indicator(3);
            if (schema_ind != soci::i_null) {
                const auto raw = row.get<std::string>(3);
                if (!trim(raw).empty() && raw != "null") {
                    applied.previous_schema = json::parse(raw);
                    applied.had_previous = applied.previous_schema.is_object();
                }
            }
            return applied;
        }

        std::optional<AppliedMigration> lastApplied(const MantisBase &app) {
            const auto sql = app.db().session();
            soci::rowset<soci::row> rows = (sql->prepare
                    << "SELECT id FROM mb_migrations ORDER BY applied_at DESC, id DESC LIMIT 1");
            for (const auto &row: rows) {
                return findApplied(app, row.get<std::string>(0));
            }
            return std::nullopt;
        }

        void recordApplied(const MantisBase &app, const std::string &id, const std::string &entity_name,
                           const json &previous_schema, bool had_previous) {
            const auto sql = app.db().session();
            const auto applied_at = utcNowIso();
            if (had_previous) {
                const auto dumped = previous_schema.dump();
                *sql << "INSERT INTO mb_migrations (id, entity_name, applied_at, previous_schema) "
                        "VALUES (:id, :entity_name, :applied_at, :previous_schema)",
                        soci::use(id), soci::use(entity_name), soci::use(applied_at), soci::use(dumped);
            } else {
                *sql << "INSERT INTO mb_migrations (id, entity_name, applied_at, previous_schema) "
                        "VALUES (:id, :entity_name, :applied_at, NULL)",
                        soci::use(id), soci::use(entity_name), soci::use(applied_at);
            }
        }

        void forgetApplied(const MantisBase &app, const std::string &id) {
            const auto sql = app.db().session();
            *sql << "DELETE FROM mb_migrations WHERE id = :id", soci::use(id);
        }

        std::string resolveAppliedId(const MantisBase &app, const std::string &requested) {
            if (requested.empty())
                return {};

            if (isApplied(app, requested))
                return requested;

            const auto with_ext = requested.ends_with(".json") ? requested : requested + ".json";
            if (with_ext != requested && isApplied(app, with_ext))
                return with_ext;

            if (requested.ends_with(".json")) {
                const auto stem = requested.substr(0, requested.size() - 5);
                if (isApplied(app, stem))
                    return stem;
            }

            return requested;
        }

        std::optional<fs::path> findMigrationPath(const MantisBase &app, const std::string &id) {
            const auto dir = fs::path(app.migrationsDir());
            for (const auto &path: listMigrationFiles(dir)) {
                const auto filename = path.filename().string();
                if (filename == id || path.stem().string() == id)
                    return path;
            }
            return std::nullopt;
        }

        std::string fieldTypeByName(const MbEntitySchema &schema, const std::string &name) {
            for (const auto &field: schema.fields()) {
                if (field.name() == name)
                    return field.type();
            }
            return {};
        }

        bool fieldDroppedOrRetyped(const MbEntitySchema &current, const MbEntitySchema &desired) {
            for (const auto &field: current.fields()) {
                if (field.isSystem())
                    continue;
                if (!desired.hasField(field.name()))
                    return true;
                if (fieldTypeByName(desired, field.name()) != field.type())
                    return true;
            }
            return false;
        }

        bool patchDropsOrRetypes(const json &up_schema, const MbEntitySchema &current) {
            if (!up_schema.contains("fields") || !up_schema["fields"].is_array())
                return false;

            for (const auto &field: up_schema["fields"]) {
                const auto op = field.value("op", "");
                if (op == "delete" || op == "remove")
                    return true;

                std::string name = field.value("name", "");
                if (name.empty() && field.contains("id") && field["id"].is_string()) {
                    const auto id = field["id"].get<std::string>();
                    for (const auto &existing: current.fields()) {
                        if (existing.id() == id) {
                            name = existing.name();
                            break;
                        }
                    }
                }
                if (name.empty() || !current.hasField(name))
                    continue;
                if (field.contains("type") && field["type"].is_string()
                    && fieldTypeByName(current, name) != field["type"].get<std::string>())
                    return true;
            }
            return false;
        }

        json withExistingFieldIds(const json &up_schema, const json &current) {
            json patch = up_schema;
            if (!patch.contains("fields") || !patch["fields"].is_array())
                return patch;
            if (!current.contains("fields") || !current["fields"].is_array())
                return patch;

            std::unordered_map<std::string, std::string> ids_by_name;
            for (const auto &field: current["fields"]) {
                if (field.contains("name") && field.contains("id"))
                    ids_by_name[field["name"].get<std::string>()] = field["id"].get<std::string>();
            }

            for (auto &field: patch["fields"]) {
                if (field.contains("id") || !field.contains("name") || !field["name"].is_string())
                    continue;
                const auto name = field["name"].get<std::string>();
                if (ids_by_name.contains(name))
                    field["id"] = ids_by_name[name];
            }
            return patch;
        }

        void ensureReversibleOrDeclared(MantisBase &app, const MigrationFile &file) {
            if (file.has_down)
                return;

            const auto name = file.up_schema.at("name").get<std::string>();
            if (!entityExists(app, name))
                return;

            auto current = MbEntitySchema::fromSchema(app, currentSchema(app, name));
            auto desired = current;
            desired.updateWith(file.up_schema);

            if (current.type() != desired.type()) {
                throw MbException(400, fmt::format(
                    "Migration `{}` changes entity type and must declare a `down` section", file.id));
            }

            if (current.type() != "view"
                && (fieldDroppedOrRetyped(current, desired) || patchDropsOrRetypes(file.up_schema, current))) {
                throw MbException(400, fmt::format(
                    "Migration `{}` is not automatically reversible and must declare a `down` section. "
                    "Data migrations that delete rows or drop columns are not undone automatically.",
                    file.id));
            }
        }

        json restorePatch(const json &previous, const json &current) {
            json patch = previous;
            if (!patch.contains("fields") || !patch["fields"].is_array())
                patch["fields"] = json::array();

            std::unordered_set<std::string> keep;
            for (const auto &field: previous.value("fields", json::array())) {
                if (field.contains("name") && field["name"].is_string())
                    keep.insert(field["name"].get<std::string>());
            }

            if (current.contains("fields") && current["fields"].is_array()) {
                for (const auto &field: current["fields"]) {
                    const auto name = field.value("name", "");
                    if (name.empty() || keep.contains(name) || field.value("system", false))
                        continue;
                    patch["fields"].push_back({
                        {"id", field.value("id", "")},
                        {"name", name},
                        {"op", "delete"}
                    });
                }
            }
            return patch;
        }

        void restoreSchema(MantisBase &app, const std::string &entity_name, const json &previous) {
            if (!entityExists(app, entity_name)) {
                auto schema = MbEntitySchema::fromSchema(app, previous);
                if (const auto err = schema.validate(); err.has_value())
                    throw MbException(400, err.value());
                MbEntitySchema::createTable(schema);
                return;
            }

            const auto current = currentSchema(app, entity_name);
            const auto patch = restorePatch(previous, current);
            MbEntitySchema::updateTable(app, MbEntitySchema::genEntityId(entity_name), patch);
        }

        void dropEntityIfPresent(MantisBase &app, const std::string &entity_name) {
            if (!entityExists(app, entity_name))
                return;
            MbEntitySchema::dropTable(app, MbEntitySchema::genEntityId(entity_name));
        }

        bool downDeclaresDrop(const json &down) {
            if (down.is_boolean())
                return down.get<bool>() == false;
            if (!down.is_object())
                return false;
            if (down.value("drop", false))
                return true;
            return down.value("action", "") == "drop";
        }

        void applyDownSection(MantisBase &app, const MigrationFile &file, const AppliedMigration &applied) {
            if (downDeclaresDrop(file.down)) {
                dropEntityIfPresent(app, applied.entity_name);
                return;
            }

            if (!file.down.is_object())
                throw MbException(400, fmt::format("Migration `{}` has an invalid `down` section", file.id));

            json down_schema = file.down;
            if (!down_schema.contains("name"))
                down_schema["name"] = applied.entity_name;
            restoreSchema(app, applied.entity_name, down_schema);
        }

        void applyAutoDown(MantisBase &app, const AppliedMigration &applied) {
            if (!applied.had_previous) {
                dropEntityIfPresent(app, applied.entity_name);
                return;
            }
            restoreSchema(app, applied.entity_name, applied.previous_schema);
        }

        void applyOneUp(MantisBase &app, const MigrationFile &file) {
            const auto name = file.up_schema.at("name").get<std::string>();
            ensureReversibleOrDeclared(app, file);

            json previous = nullptr;
            bool had_previous = false;
            if (entityExists(app, name)) {
                previous = currentSchema(app, name);
                had_previous = true;
                const auto patch = withExistingFieldIds(file.up_schema, previous);
                MbEntitySchema::updateTable(app, MbEntitySchema::genEntityId(name), patch);
            } else {
                auto schema = MbEntitySchema::fromSchema(app, file.up_schema);
                if (const auto err = schema.validate(); err.has_value())
                    throw MbException(400, err.value());
                MbEntitySchema::createTable(schema);
            }

            recordApplied(app, file.id, name, previous, had_previous);
        }
    }

    void applyMigrationsUp(MantisBase &app) {
        const auto dir = fs::path(app.migrationsDir());
        if (!fs::exists(dir)) {
            app.logger().info("Migrations",
                              fmt::format("No migrations directory at `{}`, nothing to apply.", dir.string()));
            return;
        }

        const auto files = listMigrationFiles(dir);
        if (files.empty()) {
            app.logger().info("Migrations", "No migration JSON files found.");
            return;
        }

        int applied = 0;
        for (const auto &path: files) {
            const auto file = parseMigrationFile(path);
            if (isApplied(app, file.id)) {
                app.logger().info("Migrations", fmt::format("Skipping already applied migration `{}`", file.id));
                continue;
            }

            app.logger().info("Migrations", fmt::format("Applying migration `{}`", file.id));
            applyOneUp(app, file);
            ++applied;
        }

        app.logger().info("Migrations", fmt::format("Applied {} migration(s).", applied));
    }

    void applyMigrationsDown(MantisBase &app, const std::string &id) {
        const auto last = lastApplied(app);
        if (!last.has_value())
            throw MbException(400, "No applied migrations to roll back.");

        AppliedMigration target = *last;
        if (!id.empty()) {
            const auto resolved = resolveAppliedId(app, id);
            const auto found = findApplied(app, resolved);
            if (!found.has_value()) {
                throw MbException(400, fmt::format(
                    "Migration `{}` is not applied; nothing was dropped.", id));
            }
            if (found->id != last->id) {
                throw MbException(400, fmt::format(
                    "Migration `{}` is not the last applied migration. Roll back `{}` first.",
                    found->id, last->id));
            }
            target = *found;
        }

        app.logger().info("Migrations", fmt::format("Rolling back migration `{}`", target.id));

        if (const auto path = findMigrationPath(app, target.id); path.has_value()) {
            const auto file = parseMigrationFile(*path);
            if (file.has_down) {
                applyDownSection(app, file, target);
                forgetApplied(app, target.id);
                app.logger().info("Migrations", fmt::format("Rolled back migration `{}`", target.id));
                return;
            }
        }

        applyAutoDown(app, target);
        forgetApplied(app, target.id);
        app.logger().info("Migrations", fmt::format("Rolled back migration `{}`", target.id));
    }
}
