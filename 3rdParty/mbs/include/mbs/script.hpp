#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace mbs {

namespace ast { struct Expr; }
struct ScriptState;

struct SourceLocation {
    std::size_t line{1};
    std::size_t column{1};
};

/// Byte offsets into the source, [begin, end).
struct SourceSpan {
    std::size_t begin{0};
    std::size_t end{0};
};

struct Options {
    std::size_t max_source_length{64 * 1024};
    std::size_t max_depth{256};
    std::size_t max_string_size{1024 * 1024};
    std::size_t max_memory{16 * 1024 * 1024};
    std::size_t max_work{10'000'000};

    /// Type errors abort evaluation and eval_true requires a boolean.
    bool strict{false};
    bool fold_constants{true};
    /// Built-in names to disable. "string_repeat" disables string * integer.
    std::unordered_set<std::string> disabled;
    /// Returns the current time in epoch milliseconds.
    std::function<std::int64_t()> clock;
};

struct TestResult {
    bool ok{false};
    std::string error;
    std::optional<SourceLocation> loc;
    std::optional<SourceSpan> span;
};

/// Lex + parse + static checks (unknown methods / bad arity).
/// A max_source_length of 0 selects the default limit.
TestResult test(std::string_view source, std::size_t max_source_length = 0);

struct EvalOk {
    nlohmann::json value;
};

struct EvalErr {
    std::string error;
    std::optional<SourceLocation> loc;
    std::optional<SourceSpan> span;
};

/// Thrown by Script::compile.
class Error : public std::runtime_error {
public:
    explicit Error(EvalErr err) : std::runtime_error(err.error), info_(std::move(err)) {}
    const EvalErr& info() const { return info_; }
private:
    EvalErr info_;
};

using EvalValueResult = std::variant<EvalOk, EvalErr>;

EvalValueResult eval_val(std::string_view source, const nlohmann::json &context,
                         std::size_t max_source_length = 0);

struct EvalBoolResult {
    bool ok{false};
    bool value{false};
    std::string error;
    std::optional<SourceLocation> loc;
    std::optional<SourceSpan> span;
};

EvalBoolResult eval_true(std::string_view source, const nlohmann::json &context,
                         std::size_t max_source_length = 0);

/// Custom method: target.method(args).
using FunctionDef = std::function<nlohmann::json(
    const nlohmann::json& target,
    const std::vector<nlohmann::json>& args)>;

/// Custom free function: name(args).
using GlobalFunctionDef = std::function<nlohmann::json(const std::vector<nlohmann::json>& args)>;

using FunctionRegistry = std::unordered_map<std::string, FunctionDef>;

/// Metadata for a custom method or function. Type hints use the names
/// returned by .type(); an empty hint accepts anything.
struct FunctionSpec {
    int min_args{0};
    int max_args{-1};  // -1 means unlimited
    std::string receiver_type;
    std::vector<std::string> arg_types;
    std::string return_type;
    std::string doc;
};

/// Resolves a top-level context variable on demand. Return nullopt if absent.
using ContextResolver = std::function<std::optional<nlohmann::json>(std::string_view name)>;

struct TraceEntry {
    SourceSpan span;
    nlohmann::json value;
};
using Trace = std::vector<TraceEntry>;

class CompiledExpr {
public:
    CompiledExpr() = default;
    explicit operator bool() const { return static_cast<bool>(ast_); }

    const std::string& source() const { return source_; }
    /// Context paths read by the expression, such as "auth.user.id".
    const std::vector<std::string>& paths() const { return paths_; }
private:
    friend class Script;
    std::shared_ptr<const ast::Expr> ast_;
    std::string source_;
    std::vector<std::string> paths_;
    std::uint64_t owner_{0};
};

using CompileResult = std::variant<CompiledExpr, EvalErr>;

enum class Severity { Error, Warning, Hint };

struct Fix {
    std::string title;
    SourceSpan span;
    std::string replacement;
};

struct Diagnostic {
    Severity severity{Severity::Error};
    std::string code;
    std::string message;
    SourceSpan span;
    SourceLocation loc;
    std::optional<Fix> fix;
};

struct CheckOptions {
    /// Map of context variable names to field schemas. Null disables schema checks.
    nlohmann::json schema;
    /// Warn when the result is statically not a boolean.
    bool expect_boolean{false};
};

struct CatalogEntry {
    std::string name;
    bool method{true};
    std::string signature;
    std::string receiver;
    std::string returns;
    std::string doc;
};

class Script {
public:
    Script();
    explicit Script(Options options);
    Script(const Script& other);
    Script& operator=(const Script& other);
    Script(Script&&) noexcept;
    Script& operator=(Script&&) noexcept;
    ~Script();

    const Options& options() const;

    CompiledExpr compile(std::string_view source, std::size_t max_source_length = 0) const;
    CompileResult try_compile(std::string_view source, std::size_t max_source_length = 0) const;
    TestResult test(std::string_view source, std::size_t max_source_length = 0) const;

    std::vector<Diagnostic> check(std::string_view source, const nlohmann::json& schema = nullptr) const;
    std::vector<Diagnostic> check(std::string_view source, const CheckOptions& options) const;
    /// Available built-in and custom methods and functions.
    std::vector<CatalogEntry> catalog() const;

    EvalValueResult eval_val(const CompiledExpr& compiled, const nlohmann::json& context) const;
    EvalBoolResult  eval_true(const CompiledExpr& compiled, const nlohmann::json& context) const;

    EvalValueResult eval_val(const CompiledExpr& compiled, const ContextResolver& resolver) const;
    EvalBoolResult  eval_true(const CompiledExpr& compiled, const ContextResolver& resolver) const;

    /// Evaluate and record the value of each subexpression.
    EvalValueResult eval_traced(const CompiledExpr& compiled, const nlohmann::json& context, Trace& trace) const;

    EvalValueResult eval_val(std::string_view source, const nlohmann::json& context,
                             std::size_t max_source_length = 0) const;
    EvalBoolResult  eval_true(std::string_view source, const nlohmann::json& context,
                              std::size_t max_source_length = 0) const;

    /// Register a custom method. Throws std::invalid_argument on bad input.
    void register_function(std::string name, FunctionDef fn, FunctionSpec spec = {});
    /// Register a custom free function. Throws std::invalid_argument on bad input.
    void register_global(std::string name, GlobalFunctionDef fn, FunctionSpec spec = {});

private:
    std::unique_ptr<ScriptState> state_;
};
} // namespace mbs
