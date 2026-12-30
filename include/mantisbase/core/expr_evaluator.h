/**
 * @file expr_evaluator.h
 * @brief Expression Evaluator Unit for database access rules.
 */

#ifndef EXPR_EVALUATOR_H
#define EXPR_EVALUATOR_H

#include <cstdint>
#include <optional>
#include <string>
#include <nlohmann/json_fwd.hpp>
#include "../utils/utils.h"
#include "types.h"

namespace mb
{
    /**
     * @brief Struct instance for handling evaluation of database access rules.
     *
     * All rules share one strict mbs engine. Compiled expressions are cached.
     */
    struct MANTISBASE_API Expr
    {
        /**
         * @brief Evaluates a given expression in a context of the given TokenMap variables.
         *
         * @param expr Access rule expression
         * @param vars Parameter tokens
         * @return True or False
         */
        static bool eval(const std::string& expr, const nlohmann::json& vars = {});

        /** @return `true` when the expression reads the context variable @p name, such as `record`. */
        static bool reads(const std::string& expr, const std::string& name);

        /** Number of times an expression source was compiled. Cache hits do not increment it. */
        static std::uint64_t compileCount();

        /**
         * @brief Context schema available to access rule expressions.
         *
         * @param record Whether `@record` is available
         * @param fields Entity fields offered as suggestions on `@req.body` and `@record`
         * @param userFields Auth entity fields offered as suggestions on `@auth.user`
         */
        static nlohmann::json schema(bool record = false, const nlohmann::json& fields = {},
                                     const nlohmann::json& userFields = {});

        /**
         * @brief Validates an expression before it is stored.
         *
         * Empty expressions are accepted; they always evaluate to false.
         *
         * @return The first error, or nullopt when the expression is valid
         */
        static std::optional<std::string> validate(const std::string& expr, bool record = false);

        /**
         * @brief Checks an expression for editors.
         *
         * @return `{valid, diagnostics, catalog, schema}`. Spans are UTF-16 offsets.
         */
        static nlohmann::json check(const std::string& expr, bool record = false,
                                    const nlohmann::json& fields = {},
                                    const nlohmann::json& userFields = {});
    };
} // mb

#endif //EXPR_EVALUATOR_H
