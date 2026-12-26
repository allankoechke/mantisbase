/**
 * @file entity_expand.h
 * @brief Expand foreign-key fields on entity get and list responses.
 */

#ifndef MANTISBASE_ENTITY_EXPAND_H
#define MANTISBASE_ENTITY_EXPAND_H

#include <string>
#include <vector>

#include "access_rules.h"
#include "entity.h"

namespace mb {
    class MantisBase;
    class MbRequest;

    /// Upper bound on unique related keys loaded for one expand field.
    /// Matches @ref MAX_LIST_PAGE_SIZE so a list expand cannot pull more
    /// related rows than a single list page.
    inline constexpr int MAX_EXPAND_RELATED = MAX_LIST_PAGE_SIZE;

    /** Whether the parent read was a single-record GET or a list. */
    enum class ExpandParentOp {
        Get,  ///< Apply the related entity `get` rule.
        List  ///< Apply the related entity `list` and `get` rules.
    };

    /**
     * @brief Parse `expand` into foreign-key field names declared on @p entity.
     *
     * Names are comma-separated. Script and Python callers may also pass a JSON
     * list, which is joined before this parser. Duplicates are ignored. Nested
     * paths are not supported (depth 1).
     *
     * @throws MbException 400 when a token is empty, unknown, or not a foreign key.
     */
    [[nodiscard]] MANTISBASE_API std::vector<std::string> parseExpandParam(const MbEntity &entity,
                                                                         const std::string &expand);

    /**
     * @brief Replace expandable FK values with related records when the caller may read them.
     *
     * Loads each related entity with one `WHERE <field> IN (...)` query. Related
     * rows are redacted (password and hidden fields omitted, secrets masked).
     * When the caller fails the related get/list rule, or the related row is
     * missing, the original id is left in place.
     */
    MANTISBASE_API void expandEntityRecords(const MantisBase &app, const MbEntity &entity, Records &records,
                                            const std::string &expand, const MbAccessEvalContext &ctx,
                                            ExpandParentOp parent_op);

    /**
     * @brief Expand related rows without evaluating HTTP access rules.
     *
     * Used by in-process `list`/`read` callers (scripts, Python, C++). Related
     * records are still redacted: password and hidden fields are omitted and
     * secrets are masked. Missing related rows leave the original key in place.
     */
    MANTISBASE_API void expandEntityRecordsTrusted(const MantisBase &app, const MbEntity &entity, Records &records,
                                                   const std::string &expand);

    /**
     * @brief Expand records using the `expand` query parameter when it is present.
     */
    MANTISBASE_API void expandEntityRecordsFromRequest(MbRequest &req, const MbEntity &entity, Records &records,
                                                      ExpandParentOp parent_op);
} // namespace mb

#endif // MANTISBASE_ENTITY_EXPAND_H
