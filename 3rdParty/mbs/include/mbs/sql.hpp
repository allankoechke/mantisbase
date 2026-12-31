#pragma once

#include "script.hpp"

namespace mbs {

enum class SqlDialect { SQLite, Postgres };

struct SqlOptions {
    SqlDialect dialect{SqlDialect::SQLite};
    /// Maps context paths such as "record.price" to column names.
    std::unordered_map<std::string, std::string> columns;
    /// Values for context paths that are not columns, such as "auth.id".
    nlohmann::json params = nlohmann::json::object();
};

struct SqlQuery {
    std::string where;
    std::vector<nlohmann::json> bindings;
};

using SqlResult = std::variant<SqlQuery, EvalErr>;

/// Translate a filter expression into a parameterized WHERE clause.
SqlResult to_sql(std::string_view source, const SqlOptions& options);

}  // namespace mbs
