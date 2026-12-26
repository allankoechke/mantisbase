/**
 * @file entity_routes.h
 * @brief Unified entity CRUD route handlers and registration.
 *
 * Factory functions return handlers wired to `/api/v1/entities/:entity_name` and
 * `/api/v1/batch/entities/:entity_name`. List/get accept `limit`, `after`, `filter`,
 * `sort`, `fields`, and `expand`. Batch calls accept at most @ref MAX_BATCH_SIZE
 * records and reject file fields. Admin-only entity routes are registered separately
 * via @ref registerAdminEntityRoutes.
 */

#ifndef MANTISBASE_ENTITY_ROUTES_H
#define MANTISBASE_ENTITY_ROUTES_H

#include "../types.h"

namespace mb {
    /** `GET /api/v1/entities/:entity_name` — cursor-paginated list. */
    MbHandlerFn entityGetManyHandler();

    /** `GET /api/v1/entities/:entity_name/:id` — read one record. */
    MbHandlerFn entityGetOneHandler();

    /** `POST /api/v1/entities/:entity_name` — create (supports multipart/file fields). */
    MbHandlerFn entityPostHandler();

    /** `PATCH /api/v1/entities/:entity_name/:id` — partial update (supports multipart). */
    MbHandlerFn entityPatchHandler();

    /** `DELETE /api/v1/entities/:entity_name/:id` — delete one record. */
    MbHandlerFn entityDeleteHandler();

    /** `POST /api/v1/batch/entities/:entity_name` — create many records. */
    MbHandlerFn entityBatchPostHandler();

    /** `PATCH /api/v1/batch/entities/:entity_name` — update many records. */
    MbHandlerFn entityBatchPatchHandler();

    /** `DELETE /api/v1/batch/entities/:entity_name` — delete many records. */
    MbHandlerFn entityBatchDeleteHandler();

    /** Register built-in admin entity routes (`mb_admins`, etc.) on the app router. */
    void registerAdminEntityRoutes(const MantisBase& app);
}

#endif // MANTISBASE_ENTITY_ROUTES_H
