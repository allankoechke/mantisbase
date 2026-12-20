#include "mantisbase/core/migrations.h"

#include "mantisbase/core/database.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/logger/logger.h"
#include "mantisbase/core/models/entity_schema.h"
#include "mantisbase/core/router.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#ifdef MB_SCRIPTING_ENABLED
#include "mantisbase/scripting/scripting_engine.h"
#endif

#include <fmt/format.h>
#include <soci/soci.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace mb {
    namespace {
        struct AppliedMigration {
            std::string id;
            std::string applied_at;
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

        std::vector<fs::path> listMigrationFiles(const fs::path &dir) {
            std::vector<fs::path> files;
            if (!fs::exists(dir))
                return files;

            for (const auto &entry: fs::directory_iterator(dir)) {
                if (entry.is_regular_file() && entry.path().extension() == ".js")
                    files.push_back(entry.path());
            }
            std::ranges::sort(files);
            return files;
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
            *sql << "SELECT id, applied_at FROM mb_migrations WHERE id = :id",
                    soci::use(id), soci::into(row);

            if (!sql->got_data())
                return std::nullopt;

            AppliedMigration applied;
            applied.id = row.get<std::string>(0);
            applied.applied_at = row.get<std::string>(1);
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

        void recordApplied(const MantisBase &app, const std::string &id) {
            const auto sql = app.db().session();
            const auto applied_at = utcNowIso();
            *sql << "INSERT INTO mb_migrations (id, applied_at) VALUES (:id, :applied_at)",
                    soci::use(id), soci::use(applied_at);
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

            const auto with_ext = requested.ends_with(".js") ? requested : requested + ".js";
            if (with_ext != requested && isApplied(app, with_ext))
                return with_ext;

            if (requested.ends_with(".js")) {
                const auto stem = requested.substr(0, requested.size() - 3);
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

        void requireScripting(MantisBase &app) {
#ifdef MB_SCRIPTING_ENABLED
            if (app.scripting() && app.scripting()->isActive())
                return;
            throw MbException(500,
                "JavaScript migrations require scripting. Rebuild with MB_SCRIPTING_ENABLED=ON "
                "and do not pass --disable-scripting.");
#else
            (void) app;
            throw MbException(500,
                "JavaScript migrations require scripting. Rebuild with MB_SCRIPTING_ENABLED=ON.");
#endif
        }

        void runMigrationFile(MantisBase &app, const fs::path &path, bool down) {
            requireScripting(app);
#ifdef MB_SCRIPTING_ENABLED
            auto *engine = app.scripting();
            engine->evalMigrationFile(path.string());
            if (down && !engine->hasMigrationDown()) {
                throw MbException(400, fmt::format(
                    "Migration `{}` has no down function; nothing was changed.",
                    path.filename().string()));
            }

            const auto id = path.filename().string();
            app.db().beginMigrationTx();
            try {
                if (down)
                    engine->callMigrationDown(&app);
                else
                    engine->callMigrationUp(&app);

                if (down)
                    forgetApplied(app, id);
                else
                    recordApplied(app, id);

                app.db().commitMigrationTx();
                engine->clearMigrationHandlers();
            } catch (const MbException &) {
                app.db().rollbackMigrationTx();
                engine->clearMigrationHandlers();
                try {
                    app.router().reloadSchemaCache();
                } catch (const std::exception &) {
                }
                throw;
            } catch (const std::exception &e) {
                app.db().rollbackMigrationTx();
                engine->clearMigrationHandlers();
                try {
                    app.router().reloadSchemaCache();
                } catch (const std::exception &) {
                }
                throw MbException(400, e.what());
            } catch (...) {
                app.db().rollbackMigrationTx();
                engine->clearMigrationHandlers();
                try {
                    app.router().reloadSchemaCache();
                } catch (const std::exception &) {
                }
                throw;
            }
#else
            (void) app;
            (void) path;
            (void) down;
#endif
        }
    }

    bool hasJsMigrations(const MantisBase &app) {
        return !listMigrationFiles(fs::path(app.migrationsDir())).empty();
    }

    void applyMigrationsUp(MantisBase &app) {
        const auto dir = fs::path(app.migrationsDir());
        if (fs::exists(dir)) {
            const auto files = listMigrationFiles(dir);
            if (!files.empty()) {
                requireScripting(app);

                int applied = 0;
                for (const auto &path: files) {
                    const auto id = path.filename().string();
                    if (isApplied(app, id)) {
                        app.logger().info("Migrations", fmt::format("Skipping already applied migration `{}`", id));
                        continue;
                    }

                    app.logger().info("Migrations", fmt::format("Applying migration `{}`", id));
                    runMigrationFile(app, path, false);
                    app.logger().info("Migrations", fmt::format("Applied migration `{}`", id));
                    ++applied;
                }

                if (applied > 0)
                    app.logger().info("Migrations", fmt::format("Applied {} migration(s).", applied));
            }
        }

        if (app.automigrateEnabled())
            syncMigrationSnapshot(app);
    }

    void applyMigrationsDown(MantisBase &app, const std::string &id) {
        requireScripting(app);

        const auto last = lastApplied(app);
        if (!last.has_value())
            throw MbException(400, "No applied migrations to roll back.");

        AppliedMigration target = *last;
        if (!id.empty()) {
            const auto resolved = resolveAppliedId(app, id);
            const auto found = findApplied(app, resolved);
            if (!found.has_value()) {
                throw MbException(400, fmt::format(
                    "Migration `{}` is not applied; nothing was changed.", id));
            }
            if (found->id != last->id) {
                throw MbException(400, fmt::format(
                    "Migration `{}` is not the last applied migration. Roll back `{}` first.",
                    found->id, last->id));
            }
            target = *found;
        }

        const auto path = findMigrationPath(app, target.id);
        if (!path.has_value()) {
            throw MbException(400, fmt::format(
                "Migration file `{}` is missing; nothing was changed.", target.id));
        }

        app.logger().info("Migrations", fmt::format("Rolling back migration `{}`", target.id));
        runMigrationFile(app, *path, true);
        app.logger().info("Migrations", fmt::format("Rolled back migration `{}`", target.id));

        if (app.automigrateEnabled())
            syncMigrationSnapshot(app);
    }

    void requireJsMigrations(MantisBase &app) {
        requireScripting(app);
    }

    namespace {
        constexpr const char *kSchemaSnapshotName = ".mb_schema_snapshot.json";

        json portableSchema(json schema) {
            schema.erase("id");
            if (schema.contains("fields") && schema["fields"].is_array()) {
                for (auto &field: schema["fields"])
                    field.erase("id");
            }
            return schema;
        }

        json normalizeSchema(json schema) {
            schema = portableSchema(std::move(schema));
            if (schema.contains("fields") && schema["fields"].is_array()) {
                auto fields = schema["fields"].get<std::vector<json>>();
                std::ranges::sort(fields, [](const json &a, const json &b) {
                    return a.value("name", "") < b.value("name", "");
                });
                schema["fields"] = fields;
            }
            if (schema.contains("indexes") && schema["indexes"].is_array()) {
                auto indexes = schema["indexes"].get<std::vector<json>>();
                std::ranges::sort(indexes, [](const json &a, const json &b) {
                    return a.value("name", "") < b.value("name", "");
                });
                schema["indexes"] = indexes;
            }
            return schema;
        }

        std::unordered_map<std::string, json> schemasByName(const json &list) {
            std::unordered_map<std::string, json> out;
            if (!list.is_array())
                throw MbException(400, "Schema snapshot must be a JSON array");
            for (const auto &entry: list) {
                json schema = entry.contains("schema") ? entry.at("schema") : entry;
                if (!schema.is_object())
                    throw MbException(400, "Each snapshot entry must be a schema object");
                if (schema.value("system", false))
                    continue;
                const auto name = schema.value("name", "");
                if (name.empty())
                    throw MbException(400, "Snapshot schema is missing `name`");
                out[name] = schema;
            }
            return out;
        }

        json loadSnapshotFile(const fs::path &path) {
            std::ifstream in(path);
            if (!in)
                throw MbException(400, std::format("Could not open schema snapshot `{}`", path.string()));
            json dump;
            in >> dump;
            return dump;
        }

        json currentUserSchemas(const MantisBase &app) {
            json dump = json::array();
            for (const auto &row: MbEntitySchema::listTables(app)) {
                const auto &schema = row.at("schema");
                if (schema.value("system", false))
                    continue;
                dump.push_back(schema);
            }
            return dump;
        }

        std::string jsLiteral(const json &value) {
            return value.dump(4);
        }

        std::unordered_set<std::string> fieldNames(const json &schema) {
            std::unordered_set<std::string> names;
            if (!schema.contains("fields") || !schema["fields"].is_array())
                return names;
            for (const auto &field: schema["fields"]) {
                const auto name = field.value("name", "");
                if (!name.empty())
                    names.insert(name);
            }
            return names;
        }

        json updatePatch(const json &previous, const json &current) {
            json patch = portableSchema(current);
            json fields = patch.contains("fields") && patch["fields"].is_array()
                              ? patch["fields"]
                              : json::array();
            const auto current_names = fieldNames(current);
            for (const auto &name: fieldNames(previous)) {
                if (!current_names.contains(name))
                    fields.push_back({{"name", name}, {"op", "delete"}});
            }
            patch["fields"] = std::move(fields);
            return patch;
        }

        std::vector<std::string> referencedEntities(const json &schema) {
            std::vector<std::string> refs;
            if (!schema.contains("fields") || !schema["fields"].is_array())
                return refs;
            for (const auto &field: schema["fields"]) {
                if (!field.contains("foreign_key") || !field["foreign_key"].is_object())
                    continue;
                const auto entity = field["foreign_key"].value("entity", "");
                if (!entity.empty())
                    refs.push_back(entity);
            }
            return refs;
        }

        std::vector<std::string> createOrder(const std::vector<std::string> &names,
                                             const std::unordered_map<std::string, json> &schemas) {
            std::unordered_map<std::string, int> indegree;
            std::unordered_map<std::string, std::vector<std::string>> edges;
            std::unordered_set<std::string> wanted(names.begin(), names.end());
            for (const auto &name: names)
                indegree[name] = 0;

            for (const auto &name: names) {
                for (const auto &ref: referencedEntities(schemas.at(name))) {
                    if (ref == name || !wanted.contains(ref))
                        continue;
                    edges[ref].push_back(name);
                    indegree[name] += 1;
                }
            }

            std::vector<std::string> ready;
            for (const auto &name: names) {
                if (indegree[name] == 0)
                    ready.push_back(name);
            }
            std::ranges::sort(ready);

            std::vector<std::string> ordered;
            while (!ready.empty()) {
                const auto name = ready.front();
                ready.erase(ready.begin());
                ordered.push_back(name);
                auto next = edges[name];
                std::ranges::sort(next);
                for (const auto &child: next) {
                    indegree[child] -= 1;
                    if (indegree[child] == 0)
                        ready.push_back(child);
                }
                std::ranges::sort(ready);
            }

            if (ordered.size() != names.size()) {
                auto leftover = names;
                std::ranges::sort(leftover);
                for (const auto &name: leftover) {
                    if (std::ranges::find(ordered, name) == ordered.end())
                        ordered.push_back(name);
                }
            }
            return ordered;
        }

        std::string sanitizeStem(std::string name) {
            if (name.empty())
                name = "diff";
            for (char &c: name) {
                const auto ch = static_cast<unsigned char>(c);
                if (!std::isalnum(ch) && c != '_')
                    c = '_';
            }
            return name;
        }

        int nextMigrationNumber(const fs::path &dir) {
            int max_n = 0;
            if (!fs::exists(dir))
                return 1;
            for (const auto &entry: fs::directory_iterator(dir)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".js")
                    continue;
                const auto stem = entry.path().stem().string();
                std::size_t i = 0;
                while (i < stem.size() && std::isdigit(static_cast<unsigned char>(stem[i])))
                    ++i;
                if (i == 0)
                    continue;
                try {
                    max_n = std::max(max_n, std::stoi(stem.substr(0, i)));
                } catch (...) {
                }
            }
            return max_n + 1;
        }

    }

    namespace {
        std::recursive_mutex &migrationDiffMutex() {
            static std::recursive_mutex mutex;
            return mutex;
        }
    }

    MigrationDiffResult generateMigrationDiff(MantisBase &app, const MigrationDiffOptions &options) {
        std::lock_guard lock(migrationDiffMutex());
        const auto dir = fs::path(app.migrationsDir());
        fs::create_directories(dir);

        const auto current_list = currentUserSchemas(app);
        const auto current = schemasByName(current_list);

        json previous_list = json::array();
        if (!options.from_path.empty()) {
            previous_list = loadSnapshotFile(options.from_path);
        } else {
            const auto snapshot = dir / kSchemaSnapshotName;
            if (fs::exists(snapshot))
                previous_list = loadSnapshotFile(snapshot);
        }
        const auto previous = schemasByName(previous_list);

        std::vector<std::string> created;
        std::vector<std::string> dropped;
        std::vector<std::string> updated;
        std::vector<std::string> created_views;
        std::vector<std::string> dropped_views;

        for (const auto &[name, schema]: current) {
            if (!previous.contains(name)) {
                if (schema.value("type", "base") == "view")
                    created_views.push_back(name);
                else
                    created.push_back(name);
                continue;
            }
            if (normalizeSchema(previous.at(name)) != normalizeSchema(schema))
                updated.push_back(name);
        }
        for (const auto &[name, schema]: previous) {
            if (current.contains(name))
                continue;
            if (schema.value("type", "base") == "view")
                dropped_views.push_back(name);
            else
                dropped.push_back(name);
        }

        MigrationDiffResult result;
        result.destructive = !dropped.empty() || !dropped_views.empty();
        if (!result.destructive) {
            for (const auto &name: updated) {
                const auto old_fields = fieldNames(previous.at(name));
                const auto new_fields = fieldNames(current.at(name));
                for (const auto &field: old_fields) {
                    if (!new_fields.contains(field)) {
                        result.destructive = true;
                        break;
                    }
                }
                if (result.destructive)
                    break;
            }
        }

        if (created.empty() && created_views.empty() && dropped.empty() && dropped_views.empty() &&
            updated.empty()) {
            std::ofstream snap(dir / kSchemaSnapshotName);
            snap << current_list.dump(2);
            return result;
        }

        if (result.destructive && !options.allow_destructive) {
            throw MbException(400,
                              "Schema diff drops an entity or field. Re-run with --allow-destructive to write that migration.");
        }

        std::ranges::sort(dropped_views);
        std::ranges::sort(created_views);
        std::ranges::sort(updated);
        auto drop_bases = createOrder(dropped, previous);
        std::ranges::reverse(drop_bases);
        const auto created_bases = createOrder(created, current);
        const auto restore_bases = createOrder(dropped, previous);

        std::ostringstream up_body;
        std::ostringstream down_body;
        for (const auto &name: dropped_views)
            up_body << "    app.schemas.drop(" << json(name).dump() << ");\n";
        for (const auto &name: drop_bases)
            up_body << "    app.schemas.drop(" << json(name).dump() << ");\n";
        for (const auto &name: created_bases)
            up_body << "    app.schemas.create(" << jsLiteral(portableSchema(current.at(name))) << ");\n";
        for (const auto &name: created_views)
            up_body << "    app.schemas.create(" << jsLiteral(portableSchema(current.at(name))) << ");\n";
        for (const auto &name: updated) {
            up_body << "    app.schemas.update(" << json(previous.at(name).value("name", name)).dump()
                    << ", " << jsLiteral(updatePatch(previous.at(name), current.at(name))) << ");\n";
        }

        for (auto it = updated.rbegin(); it != updated.rend(); ++it) {
            const auto &prev = previous.at(*it);
            const auto &cur = current.at(*it);
            down_body << "    app.schemas.update(" << json(cur.value("name", *it)).dump()
                      << ", " << jsLiteral(updatePatch(cur, prev)) << ");\n";
        }
        for (auto it = created_views.rbegin(); it != created_views.rend(); ++it)
            down_body << "    app.schemas.drop(" << json(*it).dump() << ");\n";
        for (auto it = created_bases.rbegin(); it != created_bases.rend(); ++it)
            down_body << "    app.schemas.drop(" << json(*it).dump() << ");\n";
        for (const auto &name: restore_bases)
            down_body << "    app.schemas.create(" << jsLiteral(portableSchema(previous.at(name))) << ");\n";
        for (const auto &name: dropped_views)
            down_body << "    app.schemas.create(" << jsLiteral(portableSchema(previous.at(name))) << ");\n";

        std::ostringstream file;
        file << "migrate(function (app) {\n";
        file << up_body.str();
        file << "}, function (app) {\n";
        file << down_body.str();
        file << "});\n";

        const auto number = nextMigrationNumber(dir);
        const auto filename = fmt::format("{:03d}_{}.js", number, sanitizeStem(options.name));
        const auto path = dir / filename;
        if (fs::exists(path))
            throw MbException(400, std::format("Migration file `{}` already exists", filename));

        std::ofstream out(path);
        if (!out)
            throw MbException(500, std::format("Could not write `{}`", path.string()));
        out << file.str();
        out.close();

        std::ofstream snap(dir / kSchemaSnapshotName);
        if (!snap)
            throw MbException(500, "Could not write the schema snapshot");
        snap << current_list.dump(2);

        if (!isApplied(app, filename))
            recordApplied(app, filename);

        app.logger().info("Migrations", fmt::format("Wrote migration `{}`", filename));

        result.path = path;
        result.id = filename;
        result.changed = true;
        return result;
    }

    void syncMigrationSnapshot(MantisBase &app) {
        std::lock_guard lock(migrationDiffMutex());
        const auto dir = fs::path(app.migrationsDir());
        fs::create_directories(dir);

        const auto current_list = currentUserSchemas(app);
        std::ofstream snap(dir / kSchemaSnapshotName);
        if (!snap)
            throw MbException(500, "Could not write the schema snapshot");
        snap << current_list.dump(2);
    }

    void maybeAutomigrateSchemaChange(const MantisBase &app, const std::string &name, const bool is_system) {
        if (is_system || !app.automigrateEnabled())
            return;
        if (app.db().hasMigrationSession())
            return;

        thread_local bool busy = false;
        if (busy)
            return;
        busy = true;
        struct BusyGuard {
            bool &flag;
            ~BusyGuard() { flag = false; }
        } guard{busy};

        auto &mut = const_cast<MantisBase &>(app);
        try {
            MigrationDiffOptions options;
            options.name = name.empty() ? "auto" : name;
            options.allow_destructive = true;
            generateMigrationDiff(mut, options);
        } catch (const std::exception &e) {
            app.logger().critical("Migrations", "Automigrate Failed", e.what());
        }
    }
}
