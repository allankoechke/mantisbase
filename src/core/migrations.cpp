#include "mantisbase/core/migrations.h"

#include "mantisbase/core/database.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/logger/logger.h"
#include "mantisbase/core/router.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#ifdef MB_SCRIPTING_ENABLED
#include "mantisbase/scripting/scripting_engine.h"
#endif

#include <fmt/format.h>
#include <soci/soci.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <optional>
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
        if (!fs::exists(dir))
            return;

        const auto files = listMigrationFiles(dir);
        if (files.empty())
            return;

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
    }

    void requireJsMigrations(MantisBase &app) {
        requireScripting(app);
    }
}
