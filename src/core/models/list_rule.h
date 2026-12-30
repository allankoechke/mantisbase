/**
 * @file list_rule.h
 * @brief Compiles list rules that read `@record` into SQL predicates.
 */

#ifndef MANTISBASE_LIST_RULE_H
#define MANTISBASE_LIST_RULE_H

#include <functional>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>
#include <soci/soci.h>

#include "mantisbase/core/models/access_rules.h"
#include "mantisbase/core/models/entity.h"

namespace mb {
    /** Finds a field definition by name. A `type` of `any` skips type checks. */
    using ListRuleFields = std::function<std::optional<nlohmann::json>(const std::string &)>;

    struct ListRuleSql {
        std::string where;  ///< Predicate without the `WHERE` keyword
        bool never = false; ///< The caller cannot match any row
    };

    /**
     * @brief Checks that a list expression can be translated to SQL.
     * @return The first problem, or nullopt when the expression is supported
     */
    std::optional<std::string> validateListExpr(const std::string &expr, const ListRuleFields &fields);

    /**
     * @brief Builds the row predicate for one caller.
     *
     * The predicate matches a row only when evaluating the expression against
     * that row would allow it. Bind names start with `r`.
     *
     * @throws MbException 403 when the expression cannot be translated
     */
    ListRuleSql buildListRuleWhere(const MbEntity &entity, const std::string &expr, const nlohmann::json &vars,
                                   soci::values &binds);

    /**
     * @brief Decides whether a caller may list @p entity at all.
     *
     * An allowed caller still needs the predicate from @ref buildListRuleWhere
     * when the rule reads `@record`.
     */
    MbAccessEvalResult evaluateListAccess(const MbEntity &entity, const MbAccessRule &rule,
                                          const MbAccessEvalContext &ctx);
} // namespace mb

#endif // MANTISBASE_LIST_RULE_H
