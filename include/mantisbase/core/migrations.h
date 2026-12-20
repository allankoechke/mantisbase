/**
 * @file migrations.h
 * @brief Apply and roll back JavaScript schema migrations.
 */

#ifndef MANTISBASE_MIGRATIONS_H
#define MANTISBASE_MIGRATIONS_H

#include <filesystem>
#include <string>

#include "mantisbase/export.h"

namespace mb {
    class MantisBase;
    namespace fs = std::filesystem;

    /**
     * @brief Apply pending `*.js` migrations from `migrationsDir()`.
     *
     * Already-applied filenames are skipped. Each successful step is recorded
     * in `mb_migrations`. Requires JavaScript scripting.
     */
    MANTISBASE_API void applyMigrationsUp(MantisBase &app);

    /**
     * @brief Reverse the last applied migration, or `id` when provided.
     *
     * `id` may be the filename (`001_users.js`) or the stem (`001_users`).
     * A missing or unapplied id is an error and does not change the database.
     * The migration file must declare a `down` function.
     */
    MANTISBASE_API void applyMigrationsDown(MantisBase &app, const std::string &id = "");

    /** @return true when the migrations directory contains at least one `.js` file. */
    MANTISBASE_API bool hasJsMigrations(const MantisBase &app);

    /**
     * @brief Fail when JavaScript migrations cannot run.
     *
     * Used by `migrate apply` and by auto-apply when `.js` files are present.
     */
    MANTISBASE_API void requireJsMigrations(MantisBase &app);

    /**
     * @brief Options for `migrate diff`.
     *
     * An empty @ref from_path reads `migrations/.mb_schema_snapshot.json` when
     * that file exists, otherwise treats the previous schema as empty.
     */
    struct MigrationDiffOptions {
        std::string name;
        fs::path from_path;
        bool allow_destructive = false;
    };

    /**
     * @brief Result of comparing the live schema with the previous snapshot.
     */
    struct MigrationDiffResult {
        fs::path path;
        std::string id;
        bool changed = false;
        bool destructive = false;
    };

    /**
     * @brief Write the next `*.js` migration from live non-system schemas.
     *
     * The generated file is recorded in `mb_migrations` because the source
     * database already matches the new schema. Copy the file to another
     * deployment and run `migrate apply --up` there.
     *
     * Dropping an entity or a field is destructive and fails unless
     * @ref MigrationDiffOptions::allow_destructive is set.
     */
    MANTISBASE_API MigrationDiffResult generateMigrationDiff(MantisBase &app,
                                                             const MigrationDiffOptions &options = {});

    /**
     * @brief Write the live non-system schemas to the migrations snapshot.
     *
     * Used as the baseline for the next `migrate diff` or automigrate write.
     */
    MANTISBASE_API void syncMigrationSnapshot(MantisBase &app);

    /**
     * @brief Write the next migration after a live schema change when automigrate is on.
     *
     * No-ops for system entities, while a JS migration is applying, or when
     * automigrate is off. Destructive drops are allowed because the live
     * database already changed. Failures are logged and do not undo the schema
     * write.
     */
    MANTISBASE_API void maybeAutomigrateSchemaChange(const MantisBase &app,
                                                     const std::string &name,
                                                     bool is_system);
}
#endif // MANTISBASE_MIGRATIONS_H
