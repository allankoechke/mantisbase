#include "../include/mbs/script.hpp"

#include "builtins.hpp"
#include "evaluator.hpp"
#include "parser.hpp"
#include "text.hpp"

#include <algorithm>
#include <limits>

namespace mbs {

namespace {

using ast::BinOp;
using ast::Expr;
using ast::Segment;
using Kind = Expr::Kind;

std::size_t edit_distance(std::string_view a, std::string_view b) {
  std::vector<std::size_t> row(b.size() + 1);
  for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
  for (std::size_t i = 1; i <= a.size(); ++i) {
    std::size_t diag = row[0];
    row[0] = i;
    for (std::size_t j = 1; j <= b.size(); ++j) {
      const std::size_t up = row[j];
      row[j] = std::min({row[j] + 1, row[j - 1] + 1, diag + (a[i - 1] == b[j - 1] ? 0 : 1)});
      diag = up;
    }
  }
  return row[b.size()];
}

std::optional<std::string> nearest(std::string_view name, const std::vector<std::string>& candidates) {
  if (name.size() > 64) return std::nullopt;
  const std::string lower = text::to_lower(name);
  std::size_t best = std::max<std::size_t>(1, name.size() / 3) + 1;
  std::optional<std::string> out;
  for (const auto& c : candidates) {
    const auto d = edit_distance(lower, text::to_lower(c));
    if (d < best) {
      best = d;
      out = c;
    }
  }
  return out;
}

SourceSpan sp(ast::Span s) { return SourceSpan{s.begin, s.end}; }

struct Type {
  std::string name{"any"};
  bool nullable{false};
  const json* schema{nullptr};
  bool from_context{false};
};

std::string schema_type(const json& s) {
  if (s.is_string()) return s.get<std::string>();
  if (s.is_object()) {
    if (s.contains("type") && s["type"].is_string()) return s["type"].get<std::string>();
    if (s.contains("fields")) return "object";
    if (s.contains("items")) return "array";
  }
  return "any";
}

Type of_schema(const json& s) {
  Type t;
  t.name = schema_type(s);
  t.schema = &s;
  t.from_context = true;
  t.nullable = true;
  if (s.is_object() && s.contains("nullable") && s["nullable"].is_boolean()) t.nullable = s["nullable"].get<bool>();
  return t;
}

Type plain(std::string name, bool nullable = false) {
  Type t;
  t.name = name.empty() || name.find('|') != std::string::npos ? "any" : std::move(name);
  t.nullable = nullable;
  return t;
}

class Checker {
 public:
  Checker(const Program& p, std::string_view src, const CheckOptions& o) : p_(p), src_(src), o_(o) {}

  std::vector<Diagnostic> run() {
    const auto limit = std::min<std::size_t>(p_.options.max_source_length, std::numeric_limits<std::uint32_t>::max());
    if (src_.size() > limit) {
      add(Severity::Error, "source-too-long", "source exceeds maximum length", SourceSpan{0, src_.size()});
      return std::move(out_);
    }
    try {
      const auto root = parse(src_, p_.options);
      const Type t = walk(*root);
      if (o_.expect_boolean && t.name != "any" && t.name != "boolean")
        add(Severity::Warning, "non-boolean-result", "this expression returns " + t.name + ", but a boolean is expected",
            sp(root->span));
    } catch (const ParseError& ex) {
      syntax_error(ex);
    }
    return std::move(out_);
  }

 private:
  const Program& p_;
  std::string_view src_;
  const CheckOptions& o_;
  std::vector<Diagnostic> out_;
  std::vector<Type> locals_;

  void add(Severity sev, std::string code, std::string msg, SourceSpan span, std::optional<Fix> fix = std::nullopt) {
    if (out_.size() >= 100) return;
    out_.push_back(Diagnostic{sev, std::move(code), std::move(msg), span, locate(src_, span.begin), std::move(fix)});
  }

  std::optional<Fix> suggest(const std::string& name, const std::vector<std::string>& cands, SourceSpan span,
                             const std::string& prefix = "") {
    const auto n = nearest(name, cands);
    if (!n) return std::nullopt;
    return Fix{"Replace with " + prefix + *n, span, prefix + *n};
  }

  std::vector<std::string> context_names() const {
    std::vector<std::string> v;
    if (o_.schema.is_object())
      for (auto it = o_.schema.begin(); it != o_.schema.end(); ++it) v.push_back(it.key());
    return v;
  }

  void syntax_error(const ParseError& ex) {
    SourceSpan span{ex.begin, ex.end};
    const std::string msg = ex.what();
    if (msg.rfind("bare identifiers", 0) == 0) {
      const std::string name(src_.substr(ex.begin, ex.end - ex.begin));
      add(Severity::Error, "bare-identifier", "context variables need an @ prefix: @" + name, span,
          Fix{"Use @" + name, span, "@" + name});
      return;
    }
    // === and !== show up as a stray '=' after the operator.
    if (ex.begin >= 2 && ex.begin < src_.size() && src_[ex.begin] == '=') {
      const auto prev = src_.substr(ex.begin - 2, 2);
      if (prev == "==" || prev == "!=") {
        SourceSpan whole{ex.begin - 2, ex.begin + 1};
        add(Severity::Error, "strict-equality", "use " + std::string(prev) + " instead of " + std::string(prev) + "=",
            whole, Fix{"Use " + std::string(prev), whole, std::string(prev)});
        return;
      }
    }
    add(Severity::Error, "syntax", msg, span);
  }

  void arity(const std::string& name, std::size_t count, int lo, int hi, SourceSpan span) {
    const int n = static_cast<int>(count);
    if (n >= lo && (hi < 0 || n <= hi)) return;
    std::string want = hi < 0 ? "at least " + std::to_string(lo)
                              : lo == hi ? std::to_string(lo) : std::to_string(lo) + "-" + std::to_string(hi);
    add(Severity::Error, "arity", name + "() expects " + want + " argument(s), got " + std::to_string(n), span);
  }

  Type context_var(const Expr& e) {
    if (!o_.schema.is_object()) {
      Type t = plain("any", true);
      t.from_context = true;
      return t;
    }
    const auto it = o_.schema.find(e.name);
    if (it == o_.schema.end()) {
      const auto at = src_.find("@" + e.name, e.span.begin);
      SourceSpan s{at, at + e.name.size() + 1};
      add(Severity::Error, "unknown-variable", "unknown context variable @" + e.name, sp(e.span),
          suggest(e.name, context_names(), s, "@"));
      return plain("any", true);
    }
    return of_schema(*it);
  }

  Type field(const Type& base, const std::string& name, SourceSpan span, bool quoted) {
    Type unknown = plain("any", true);
    unknown.from_context = base.from_context;
    if (!base.schema || !base.schema->is_object()) {
      if (base.name != "any" && base.name != "object" && base.from_context)
        add(Severity::Warning, "no-fields", "cannot read field '" + name + "' on " + base.name, span);
      return unknown;
    }
    const json& s = *base.schema;
    const bool open = s.contains("open") && s["open"].is_boolean() && s["open"].get<bool>();
    const json* fields = s.contains("fields") && s["fields"].is_object() ? &s["fields"] : nullptr;
    if (fields) {
      const auto it = fields->find(name);
      if (it != fields->end()) {
        Type t = of_schema(*it);
        t.nullable = t.nullable || base.nullable;
        return t;
      }
    }
    if (fields && !open) {
      std::vector<std::string> cands;
      for (auto it = fields->begin(); it != fields->end(); ++it) cands.push_back(it.key());
      add(Severity::Error, "unknown-field", "unknown field '" + name + "'", span,
          quoted ? std::nullopt : suggest(name, cands, span));
    }
    return unknown;
  }

  Type chain(const Expr& e) {
    Type t = walk(*e.kids[0]);
    for (const auto& seg : e.segments) {
      switch (seg.kind) {
        case Segment::Kind::Member: t = field(t, seg.name, sp(seg.span), false); break;
        case Segment::Kind::Index: {
          const Expr& key = *seg.args[0];
          walk(key);
          if (key.kind == Kind::Literal && key.literal.is_string()) {
            t = field(t, key.literal.get<std::string>(), sp(key.span), true);
          } else if (t.schema && t.schema->is_object() && t.schema->contains("items")) {
            t = of_schema((*t.schema)["items"]);
            t.nullable = true;
          } else {
            Type n = plain(t.name == "string" ? "string" : "any", true);
            n.from_context = t.from_context;
            t = n;
          }
          break;
        }
        case Segment::Kind::Method: t = method(t, seg); break;
      }
    }
    return t;
  }

  Type method(const Type& recv, const Segment& seg) {
    const SourceSpan span = sp(seg.span);
    const int id = find_builtin(seg.name);
    if (id >= 0) {
      const Builtin& b = builtins()[static_cast<std::size_t>(id)];
      if (!p_.enabled(seg.name)) add(Severity::Error, "disabled", "method is disabled: " + seg.name, span);
      arity(seg.name, seg.args.size(), b.min_args, b.max_args, span);
      const std::string accepts = b.receiver;
      if (recv.name != "any" && accepts != "any" &&
          ("|" + accepts + "|").find("|" + recv.name + "|") == std::string::npos)
        add(Severity::Warning, "type-mismatch", seg.name + "() expects " + accepts + ", got " + recv.name, span);
      for (const auto& a : seg.args) {
        if ((a->kind == Kind::Lambda) != b.takes_lambda()) {
          add(Severity::Error, "lambda",
              b.takes_lambda() ? seg.name + "() expects a lambda such as item => item > 0"
                               : "lambdas are only allowed in collection methods",
              sp(a->span));
          if (a->kind != Kind::Lambda) walk(*a);
          continue;
        }
        if (a->kind == Kind::Lambda) {
          Type item = plain("any");
          if (recv.schema && recv.schema->is_object() && recv.schema->contains("items"))
            item = of_schema((*recv.schema)["items"]);
          bind_local(a->slot, item);
          walk(*a->kids[0]);
        } else {
          walk(*a);
        }
      }
      Type out = plain(b.returns, !p_.options.strict);
      if (seg.name == "filter" || seg.name == "slice") out = recv;
      if (seg.name == "find" || seg.name == "first" || seg.name == "last") {
        out = recv.schema && recv.schema->is_object() && recv.schema->contains("items")
                  ? of_schema((*recv.schema)["items"])
                  : plain("any");
        out.nullable = true;
      }
      return out;
    }
    for (const auto& a : seg.args) {
      if (a->kind == Kind::Lambda)
        add(Severity::Error, "lambda", "lambdas are only allowed in collection methods", sp(a->span));
      else
        walk(*a);
    }
    const auto it = p_.methods.find(seg.name);
    if (it == p_.methods.end()) {
      std::vector<std::string> cands;
      for (const auto& b : builtins())
        if (p_.enabled(b.name)) cands.emplace_back(b.name);
      for (const auto& m : p_.methods) cands.push_back(m.first);
      add(Severity::Error, "unknown-method", "unknown method: " + seg.name, span, suggest(seg.name, cands, span));
      return plain("any", true);
    }
    const auto& spec = it->second.spec;
    arity(seg.name, seg.args.size(), spec.min_args, spec.max_args, span);
    return plain(spec.return_type, true);
  }

  void bind_local(int slot, const Type& t) {
    const auto i = static_cast<std::size_t>(slot);
    if (i >= locals_.size()) locals_.resize(i + 1);
    locals_[i] = t;
  }

  static bool is_literal(const Expr& e) { return e.kind == Kind::Literal; }
  static bool is_null_lit(const Expr& e) { return is_literal(e) && e.literal.is_null(); }

  Type binary(const Expr& e) {
    const Expr& l = *e.kids[0];
    const Expr& r = *e.kids[1];
    const Type lt = walk(l);
    const Type rt = walk(r);
    const BinOp op = e.bin();
    switch (op) {
      case BinOp::And:
      case BinOp::Or:
        if (is_literal(l)) {
          const bool truthy = json_truthy(l.literal);
          if ((op == BinOp::And) != truthy)
            add(Severity::Warning, "unreachable", "this operand is never evaluated", sp(r.span));
          else
            add(Severity::Warning, "constant-condition", "this operand is always " + std::string(truthy ? "true" : "false"),
                sp(l.span));
        }
        return plain("boolean");
      case BinOp::NullCoalesce: {
        Type t = lt;
        if (lt.name == "null") t = rt;
        else if (lt.name != rt.name) t.name = "any";
        t.nullable = rt.nullable;
        return t;
      }
      case BinOp::Eq:
        // Strict mode already treats null == null as false.
        if (!p_.options.strict && lt.from_context && rt.from_context && lt.nullable && rt.nullable)
          add(Severity::Warning, "nullable-equality",
              "both sides may be null; check that one of them is present first", sp(e.span));
        return plain("boolean");
      case BinOp::Ne:
        if (!is_null_lit(l) && !is_null_lit(r) &&
            ((lt.from_context && lt.nullable && is_literal(r)) || (rt.from_context && rt.nullable && is_literal(l))))
          add(Severity::Warning, "nullable-inequality", "this is also true when the value is missing", sp(e.span));
        return plain("boolean");
      case BinOp::Lt:
      case BinOp::Le:
      case BinOp::Gt:
      case BinOp::Ge:
        if (lt.name != "any" && rt.name != "any" && (lt.name != rt.name || (lt.name != "number" && lt.name != "string")))
          add(Severity::Warning, "type-mismatch", "cannot compare " + lt.name + " with " + rt.name, sp(e.span));
        return plain("boolean", lt.nullable || rt.nullable);
      case BinOp::In:
      case BinOp::NotIn: return plain("boolean", rt.nullable);
      default: {
        if (lt.name == "string" && rt.name == "string" && op == BinOp::Add) return plain("string", lt.nullable || rt.nullable);
        if (op == BinOp::Mul && (lt.name == "string" || rt.name == "string")) {
          if (!p_.enabled("string_repeat"))
            add(Severity::Warning, "disabled", "string repeat is disabled", sp(e.span));
          return plain("string", lt.nullable || rt.nullable);
        }
        if (lt.name != "any" && rt.name != "any" && (lt.name != "number" || rt.name != "number"))
          add(Severity::Warning, "type-mismatch", "arithmetic expects numbers, got " + lt.name + " and " + rt.name,
              sp(e.span));
        return plain("number", lt.nullable || rt.nullable);
      }
    }
  }

  Type walk(const Expr& e) {
    switch (e.kind) {
      case Kind::Literal: return plain(type_name(e.literal), e.literal.is_null());
      case Kind::ContextVar: return context_var(e);
      case Kind::Chain: return chain(e);
      case Kind::Binary: return binary(e);
      case Kind::Unary: {
        const Expr& c = *e.kids[0];
        const Type t = walk(c);
        if (e.un() == ast::UnOp::Neg) return plain("number", t.nullable);
        if (t.nullable && (t.from_context || c.kind == Kind::Binary || c.kind == Kind::Chain))
          add(Severity::Warning, "negated-nullable", "this is also true when the operand is missing or invalid",
              sp(e.span));
        return plain("boolean");
      }
      case Kind::Ternary: {
        const Expr& c = *e.kids[0];
        walk(c);
        if (is_literal(c)) {
          add(Severity::Warning, "constant-condition", "this condition is constant", sp(c.span));
          add(Severity::Warning, "unreachable", "this branch is never evaluated",
              sp(e.kids[json_truthy(c.literal) ? 2 : 1]->span));
        }
        Type a = walk(*e.kids[1]);
        const Type b = walk(*e.kids[2]);
        if (a.name != b.name) a.name = "any";
        a.nullable = a.nullable || b.nullable;
        return a;
      }
      case Kind::Array:
        for (const auto& k : e.kids) walk(*k);
        return plain("array");
      case Kind::Object:
        for (const auto& k : e.key_exprs)
          if (k) walk(*k);
        for (const auto& k : e.kids) walk(*k);
        return plain("object");
      case Kind::Template:
        for (const auto& k : e.kids) walk(*k);
        return plain("string");
      case Kind::Local: {
        const auto i = static_cast<std::size_t>(e.slot);
        return i < locals_.size() ? locals_[i] : plain("any");
      }
      case Kind::Let:
        bind_local(e.slot, walk(*e.kids[0]));
        return walk(*e.kids[1]);
      case Kind::Lambda: return walk(*e.kids[0]);
      case Kind::Call: {
        for (const auto& k : e.kids) walk(*k);
        const auto at = src_.find(e.name, e.span.begin);
        SourceSpan span{at, at + e.name.size()};
        const int id = find_global(e.name);
        if (id >= 0) {
          const Global& g = globals()[static_cast<std::size_t>(id)];
          if (!p_.enabled(e.name)) add(Severity::Error, "disabled", "function is disabled: " + e.name, span);
          arity(e.name, e.kids.size(), g.min_args, g.max_args, span);
          return plain(g.returns, !p_.options.strict);
        }
        const auto it = p_.globals.find(e.name);
        if (it == p_.globals.end()) {
          std::vector<std::string> cands;
          for (const auto& g : globals())
            if (p_.enabled(g.name)) cands.emplace_back(g.name);
          for (const auto& g : p_.globals) cands.push_back(g.first);
          add(Severity::Error, "unknown-function", "unknown function: " + e.name, span, suggest(e.name, cands, span));
          return plain("any", true);
        }
        arity(e.name, e.kids.size(), it->second.spec.min_args, it->second.spec.max_args, span);
        return plain(it->second.spec.return_type, true);
      }
    }
    return plain("any");
  }
};

}  // namespace

std::vector<Diagnostic> Script::check(std::string_view source, const json& schema) const {
  CheckOptions o;
  o.schema = schema;
  o.expect_boolean = state_->options.strict;
  return check(source, o);
}

std::vector<Diagnostic> Script::check(std::string_view source, const CheckOptions& options) const {
  try {
    return Checker(*state_, source, options).run();
  } catch (const std::exception& ex) {
    return {Diagnostic{Severity::Error, "internal", ex.what(), SourceSpan{0, source.size()}, {}, std::nullopt}};
  }
}

std::vector<CatalogEntry> Script::catalog() const {
  std::vector<CatalogEntry> out;
  for (const auto& b : builtins()) {
    if (!state_->enabled(b.name)) continue;
    out.push_back({b.name, true, std::string(b.name) + "(" + b.params + ")", b.receiver, b.returns, b.doc});
  }
  for (const auto& g : globals()) {
    if (!state_->enabled(g.name)) continue;
    std::string params = g.params;
    if (g.method >= 0) params = params.empty() ? "value" : "value, " + params;
    out.push_back({g.name, false, std::string(g.name) + "(" + params + ")", "", g.returns, g.doc});
  }
  auto custom = [&](const std::string& name, const FunctionSpec& s, bool method) {
    std::string params;
    const int n = s.max_args >= 0 ? s.max_args : s.min_args;
    for (int i = 0; i < n && i < 16; ++i) {
      if (i) params += ", ";
      params += static_cast<std::size_t>(i) < s.arg_types.size() ? s.arg_types[static_cast<std::size_t>(i)] : "arg";
      if (i >= s.min_args) params += "?";
    }
    if (s.max_args < 0) params += params.empty() ? "..." : ", ...";
    out.push_back({name, method, name + "(" + params + ")", method ? (s.receiver_type.empty() ? "any" : s.receiver_type) : "",
                   s.return_type.empty() ? "any" : s.return_type, s.doc});
  };
  for (const auto& [name, m] : state_->methods) custom(name, m.spec, true);
  for (const auto& [name, g] : state_->globals) custom(name, g.spec, false);
  return out;
}

}  // namespace mbs
