#include "../include/mbs/script.hpp"

#include "builtins.hpp"
#include "evaluator.hpp"
#include "parser.hpp"
#include "text.hpp"

#include <algorithm>
#include <atomic>
#include <limits>

namespace mbs {

namespace {

std::uint64_t next_id() {
  static std::atomic<std::uint64_t> id{1};
  return id++;
}

const Program& default_program() {
  static const Program p;
  return p;
}

ast::ExprPtr build(std::string_view source, const Program& p, std::size_t max_source_length) {
  std::size_t limit = max_source_length > 0 ? max_source_length : p.options.max_source_length;
  limit = std::min<std::size_t>(limit, std::numeric_limits<std::uint32_t>::max());
  if (source.size() > limit) throw std::runtime_error("source exceeds maximum length");
  auto root = parse(source, p.options);
  resolve(*root, p);
  fold_constants(root, p);
  return root;
}

EvalErr to_err(const std::exception& ex, std::string_view source) {
  if (const auto* pe = dynamic_cast<const ParseError*>(&ex))
    return EvalErr{pe->what(), locate(source, pe->begin), SourceSpan{pe->begin, pe->end}};
  if (const auto* ee = dynamic_cast<const EvalError*>(&ex))
    return EvalErr{ee->what(), locate(source, ee->span.begin), SourceSpan{ee->span.begin, ee->span.end}};
  return EvalErr{ex.what(), std::nullopt, std::nullopt};
}

template <typename F>
EvalValueResult guarded(std::string_view source, F&& f) {
  try {
    return EvalOk{f()};
  } catch (const std::exception& ex) {
    return to_err(ex, source);
  } catch (...) {
    return EvalErr{"unknown error during evaluation", std::nullopt, std::nullopt};
  }
}

EvalValueResult run(std::string_view source, const json& context, const Program& p, std::size_t limit) {
  return guarded(source, [&] {
    const auto root = build(source, p, limit);
    return evaluate(*root, EvalInput{&context}, p);
  });
}

EvalBoolResult to_bool(const EvalValueResult& r, bool strict) {
  if (const auto* err = std::get_if<EvalErr>(&r)) return EvalBoolResult{false, false, err->error, err->loc, err->span};
  const json& v = std::get<EvalOk>(r).value;
  if (strict && !v.is_boolean())
    return EvalBoolResult{false, false, std::string("expected a boolean result, got ") + type_name(v), std::nullopt,
                          std::nullopt};
  return EvalBoolResult{true, json_truthy(v), {}, std::nullopt, std::nullopt};
}

TestResult test_with(std::string_view source, const Program& p, std::size_t limit) {
  try {
    build(source, p, limit);
    return TestResult{true, {}, std::nullopt, std::nullopt};
  } catch (const std::exception& ex) {
    auto err = to_err(ex, source);
    return TestResult{false, std::move(err.error), err.loc, err.span};
  } catch (...) {
    return TestResult{false, "unknown error", std::nullopt, std::nullopt};
  }
}

void validate_registration(const std::string& name, bool has_fn, const FunctionSpec& spec) {
  if (name.empty() || !text::is_ident_start(name[0]) || !std::all_of(name.begin(), name.end(), text::is_ident))
    throw std::invalid_argument("invalid function name: " + name);
  if (!has_fn) throw std::invalid_argument("empty function: " + name);
  if (spec.min_args < 0 || (spec.max_args >= 0 && spec.max_args < spec.min_args))
    throw std::invalid_argument("invalid arity for function: " + name);
}

}  // namespace

TestResult test(std::string_view source, std::size_t max_source_length) {
  return test_with(source, default_program(), max_source_length);
}

EvalValueResult eval_val(std::string_view source, const json& context, std::size_t max_source_length) {
  return run(source, context, default_program(), max_source_length);
}

EvalBoolResult eval_true(std::string_view source, const json& context, std::size_t max_source_length) {
  return to_bool(eval_val(source, context, max_source_length), false);
}

Script::Script() : Script(Options{}) {}

Script::Script(Options options) : state_(std::make_unique<ScriptState>()) {
  state_->options = std::move(options);
  state_->id = next_id();
}

Script::Script(const Script& other) : state_(std::make_unique<ScriptState>(*other.state_)) { state_->id = next_id(); }

Script& Script::operator=(const Script& other) {
  if (this != &other) {
    state_ = std::make_unique<ScriptState>(*other.state_);
    state_->id = next_id();
  }
  return *this;
}

Script::Script(Script&&) noexcept = default;
Script& Script::operator=(Script&&) noexcept = default;
Script::~Script() = default;

const Options& Script::options() const { return state_->options; }

CompiledExpr Script::compile(std::string_view source, std::size_t max_source_length) const {
  auto r = try_compile(source, max_source_length);
  if (auto* err = std::get_if<EvalErr>(&r)) throw Error(std::move(*err));
  return std::move(std::get<CompiledExpr>(r));
}

CompileResult Script::try_compile(std::string_view source, std::size_t max_source_length) const {
  try {
    CompiledExpr compiled;
    compiled.ast_ = build(source, *state_, max_source_length);
    compiled.source_ = std::string(source);
    compiled.paths_ = referenced_paths(*compiled.ast_);
    compiled.owner_ = state_->id;
    return compiled;
  } catch (const std::exception& ex) {
    return to_err(ex, source);
  } catch (...) {
    return EvalErr{"unknown error during compilation", std::nullopt, std::nullopt};
  }
}

TestResult Script::test(std::string_view source, std::size_t max_source_length) const {
  return test_with(source, *state_, max_source_length);
}

namespace {
std::optional<EvalErr> check_owner(const ast::Expr* root, std::uint64_t owner, std::uint64_t id) {
  if (!root) return EvalErr{"expression not compiled", std::nullopt, std::nullopt};
  if (owner != id) return EvalErr{"expression was compiled by a different Script", std::nullopt, std::nullopt};
  return std::nullopt;
}
}  // namespace

EvalValueResult Script::eval_val(const CompiledExpr& c, const json& context) const {
  if (auto err = check_owner(c.ast_.get(), c.owner_, state_->id)) return *err;
  return guarded(c.source_, [&] { return evaluate(*c.ast_, EvalInput{&context}, *state_); });
}

EvalBoolResult Script::eval_true(const CompiledExpr& c, const json& context) const {
  return to_bool(eval_val(c, context), state_->options.strict);
}

EvalValueResult Script::eval_val(const CompiledExpr& c, const ContextResolver& resolver) const {
  if (auto err = check_owner(c.ast_.get(), c.owner_, state_->id)) return *err;
  if (!resolver) return EvalErr{"empty context resolver", std::nullopt, std::nullopt};
  return guarded(c.source_, [&] { return evaluate(*c.ast_, EvalInput{nullptr, &resolver}, *state_); });
}

EvalBoolResult Script::eval_true(const CompiledExpr& c, const ContextResolver& resolver) const {
  return to_bool(eval_val(c, resolver), state_->options.strict);
}

EvalValueResult Script::eval_traced(const CompiledExpr& c, const json& context, Trace& trace) const {
  if (auto err = check_owner(c.ast_.get(), c.owner_, state_->id)) return *err;
  return guarded(c.source_, [&] { return evaluate(*c.ast_, EvalInput{&context, nullptr, &trace}, *state_); });
}

EvalValueResult Script::eval_val(std::string_view source, const json& context, std::size_t max_source_length) const {
  return run(source, context, *state_, max_source_length);
}

EvalBoolResult Script::eval_true(std::string_view source, const json& context, std::size_t max_source_length) const {
  return to_bool(eval_val(source, context, max_source_length), state_->options.strict);
}

void Script::register_function(std::string name, FunctionDef fn, FunctionSpec spec) {
  validate_registration(name, static_cast<bool>(fn), spec);
  if (find_builtin(name) >= 0) throw std::invalid_argument("reserved method name: " + name);
  state_->methods[std::move(name)] = CustomMethod{std::move(fn), std::move(spec)};
}

void Script::register_global(std::string name, GlobalFunctionDef fn, FunctionSpec spec) {
  validate_registration(name, static_cast<bool>(fn), spec);
  if (name == "true" || name == "false" || name == "null" || name == "in" || name == "let" || find_global(name) >= 0)
    throw std::invalid_argument("reserved function name: " + name);
  state_->globals[std::move(name)] = CustomGlobal{std::move(fn), std::move(spec)};
}

}  // namespace mbs
