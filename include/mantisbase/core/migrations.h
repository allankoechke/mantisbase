/**
 * @file migrations.h
 * @brief Apply and roll back JavaScript schema migrations.
 */

#ifndef MANTISBASE_MIGRATIONS_H
#define MANTISBASE_MIGRATIONS_H

#include <string>

#include "mantisbase/export.h"

namespace mb {
    class MantisBase;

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
}
#endif // MANTISBASE_MIGRATIONS_H
