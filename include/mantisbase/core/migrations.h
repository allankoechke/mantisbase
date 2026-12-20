/**
 * @file migrations.h
 * @brief Apply and roll back JSON schema migrations.
 */

#ifndef MANTISBASE_MIGRATIONS_H
#define MANTISBASE_MIGRATIONS_H

#include <string>

#include "mantisbase/export.h"

namespace mb {
    class MantisBase;

    /**
     * @brief Apply pending `*.json` migrations from `migrationsDir()`.
     *
     * Already-applied ids are skipped. Each successful step is recorded in
     * `mb_migrations`. Irreversible steps fail before they run unless the
     * file declares a `down` section.
     */
    MANTISBASE_API void applyMigrationsUp(MantisBase &app);

    /**
     * @brief Reverse the last applied migration, or `id` when provided.
     *
     * `id` may be the filename (`001_users.json`) or the stem (`001_users`).
     * A missing or unapplied id is an error and does not drop tables.
     */
    MANTISBASE_API void applyMigrationsDown(MantisBase &app, const std::string &id = "");
}
#endif // MANTISBASE_MIGRATIONS_H
