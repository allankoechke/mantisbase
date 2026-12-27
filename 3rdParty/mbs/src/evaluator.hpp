#pragma once

#include "ast.hpp"
#include "lexer.hpp"
#include "program.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mbs {

using json = nlohmann::json;

struct EvalError : std::runtime_error {
  ast::Span span;
  EvalError(ast::Span s, std::string msg) : std::runtime_error(std::move(msg)), span(s) {}
};

/// A value that either owns its JSON or borrows it from the context or AST.
class Value {
 public:
  Value() = default;
  Value(json v) : owned_(std::move(v)) {}  // NOLINT
  static Value borrow(const json& v) {
    Value out;
    out.ref_ = &v;
    return out;
  }

  Value(Value&& o) noexcept : owned_(std::move(o.owned_)), ref_(o.ref_) { o.ref_ = nullptr; }
  Value& operator=(Value&& o) noexcept {
    owned_ = std::move(o.owned_);
    ref_ = o.ref_;
    o.ref_ = nullptr;
    return *this;
  }
  Value(const Value&) = delete;
  Value& operator=(const Value&) = delete;

  const json& get() const { return ref_ ? *ref_ : owned_; }
  bool borrowed() const { return ref_ != nullptr; }
  /// Descend into a child of the current value without copying.
  void descend(const json& child) { ref_ = &child; }
  json release() {
    if (ref_) {
      json copy = *ref_;
      ref_ = nullptr;
      return copy;
    }
    return std::move(owned_);
  }

 private:
  json owned_;
  const json* ref_{nullptr};
};

using Program = ScriptState;

struct EvalInput {
  const json* context{nullptr};
  const ContextResolver* resolver{nullptr};
  Trace* trace{nullptr};
};

class EvalCtx {
 public:
  EvalCtx(const Program& p, const EvalInput& in);

  const Options& options() const { return prog_.options; }
  const Program& program() const { return prog_; }
  const json* lookup(const std::string& name);
  Trace* trace() const { return in_.trace; }

  void work(std::size_t n = 1) {
    if (n > work_left_) fail_limit("evaluation work limit exceeded");
    work_left_ -= n;
  }
  void alloc(std::size_t bytes) {
    if (bytes > mem_left_) fail_limit("evaluation memory limit exceeded");
    mem_left_ -= bytes;
  }
  void check_string(std::size_t bytes) {
    if (bytes > options().max_string_size) fail_limit("string size limit exceeded");
    alloc(bytes + kNodeCost);
    work(bytes / 16);
  }
  /// Charge for copying an existing value.
  void charge_copy(const json& v);
  json copy(const json& v) {
    charge_copy(v);
    return v;
  }
  json take(Value& v) {
    if (v.borrowed()) charge_copy(v.get());
    return v.release();
  }

  [[noreturn]] void fail(const std::string& msg) const { throw EvalError(span_, msg); }
  [[noreturn]] void fail_limit(const char* msg) const { throw EvalError(span_, msg); }

  /// Report an invalid operation. Returns null in lenient mode.
  json invalid(const char* why);

  ast::Span span_{};
  std::vector<const json*> locals;

  const json*& local(int slot) {
    const auto i = static_cast<std::size_t>(slot);
    if (i >= locals.size()) locals.resize(i + 1, nullptr);
    return locals[i];
  }

  static constexpr std::size_t kNodeCost = 48;

 private:
  const Program& prog_;
  EvalInput in_;
  std::unordered_map<std::string, std::unique_ptr<json>> resolved_;
  std::size_t work_left_;
  std::size_t mem_left_;
};

Value eval(EvalCtx& ctx, const ast::Expr& e);
json evaluate(const ast::Expr& e, const EvalInput& in, const Program& p);
std::vector<std::string> referenced_paths(const ast::Expr& e);

/// Validate and resolve built-ins. Throws ParseError.
void resolve(ast::Expr& e, const Program& p);
void fold_constants(ast::ExprPtr& e, const Program& p);

bool json_truthy(const json& j);
bool json_equal(EvalCtx& ctx, const json& a, const json& b);
bool is_integral(const json& j, std::int64_t& out);
bool as_int64(const json& j, std::int64_t& out);
json finite_or_invalid(EvalCtx& ctx, double d);
const char* type_name(const json& j);
int compare_numbers(const json& a, const json& b);
json add_numbers(EvalCtx& ctx, const json& a, const json& b);

}  // namespace mbs
