/**
 * @file entity_query.h
 * @brief List/get query parsing, filter SQL, sort keyset paging, and field projection.
 */

#ifndef MANTISBASE_ENTITY_QUERY_H
#define MANTISBASE_ENTITY_QUERY_H

#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <soci/soci.h>

#include "mantisbase/core/models/entity.h"

namespace mb {
    struct EntitySortKey {
        std::string field;
        bool desc = false;
    };

    /** Parse list `filter`: JSON object or JSON string. Scalar values are equality; objects use operators. */
    nlohmann::json parseFilterOpt(const nlohmann::json &opts);
    /** Parse list `sort` as comma-separated `field` or `field:asc|desc`. At most 5 keys; `id` is the tie-break. */
    std::vector<EntitySortKey> parseSortOpt(const MbEntity &entity, const nlohmann::json &opts);
    /** Parse list `fields` as a comma-separated string or JSON list. `id` is always kept. */
    std::vector<std::string> parseFieldsOpt(const MbEntity &entity, const nlohmann::json &opts);

    bool isDefaultIdSort(const std::vector<EntitySortKey> &sort);

    /**
     * Column list for a read. Empty `projected` means every column.
     * Otherwise `id`, the projected names, and `extra` are selected once each.
     */
    std::string buildSelectSql(const std::vector<std::string> &projected,
                               const std::vector<std::string> &extra = {});
    /**
     * Columns for one entity read. A projection selects those names plus `extra`.
     * With no projection, schema entities select their declared fields and views
     * select every column.
     */
    std::string buildEntitySelectSql(const MbEntity &entity, const std::vector<std::string> &projected,
                                     const std::vector<std::string> &extra = {});
    /** Columns needed to rebuild a keyset cursor: `id` plus each sort field. */
    std::string buildCursorSelectSql(const std::vector<EntitySortKey> &sort);

    /** Bind @p value using the column type of @p field_def. Throws when the value does not fit. */
    void bindQueryValue(soci::values &binds, const std::string &bind, const nlohmann::json &value,
                        const nlohmann::json &field_def);

    std::string buildFilterWhere(const MbEntity &entity, const nlohmann::json &filter_obj, soci::values &binds);
    std::string buildKeysetWhere(const MbEntity &entity, const std::vector<EntitySortKey> &sort,
                                 const nlohmann::json &cursor_row, soci::values &binds);
    std::string buildOrderBySql(const std::vector<EntitySortKey> &sort);
    std::string combineWhere(const std::string &left, const std::string &right);

    void projectRecordFields(nlohmann::json &record, const std::vector<std::string> &fields,
                             const std::vector<std::string> &keep_extra = {});
    void projectRecordsFields(Records &records, const std::vector<std::string> &fields,
                              const std::vector<std::string> &keep_extra = {});
} // namespace mb

#endif // MANTISBASE_ENTITY_QUERY_H
