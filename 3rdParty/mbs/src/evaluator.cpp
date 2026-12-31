#include "evaluator.hpp"

#include "builtins.hpp"
#include "parser.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mbs {

using ast::BinOp;
using ast::Expr;
using ast::Segment;
using Kind = ast::Expr::Kind;

namespace {

const json& null_json() {
  static const json n = nullptr;
  return n;
}

const std::string& str(const json& j) { return j.get_ref<const std::string&>(); }

constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();

bool add_ovf(std::int64_t a, std::int64_t b, std::int64_t& r) {
  if ((b > 0 && a > kMax - b) || (b < 0 && a < kMin - b)) return true;
  r = a + b;
  return false;
}
bool sub_ovf(std::int64_t a, std::int64_t b, std::int64_t& r) {
  if ((b < 0 && a > kMax + b) || (b > 0 && a < kMin + b)) return true;
  r = a - b;
  return false;
}
bool mul_ovf(std::int64_t a, std::int64_t b, std::int64_t& r) {
  if (a == 0 || b == 0) {
    r = 0;
    return false;
  }
  if (a > 0 ? (b > 0 ? a > kMax / b : b < kMin / a) : (b > 0 ? a < kMin / b : a < kMax / b)) return true;
  r = a * b;
  return false;
}

}  // namespace

EvalCtx::EvalCtx(const Program& p, const EvalInput& in)
    : prog_(p), in_(in), work_left_(p.options.max_work), mem_left_(p.options.max_memory) {}

const json* EvalCtx::lookup(const std::string& name) {
  if (in_.resolver) {
    auto it = resolved_.find(name);
    if (it == resolved_.end()) {
      auto v = (*in_.resolver)(name);
      std::unique_ptr<json> slot;
      if (v) {
        charge_copy(*v);
        slot = std::make_unique<json>(std::move(*v));
      }
      it = resolved_.emplace(name, std::move(slot)).first;
    }
    return it->second.get();
  }
  const json* c = in_.context;
  if (!c || !c->is_object()) return nullptr;
  const auto it = c->find(name);
  return it == c->end() ? nullptr : &*it;
}

void EvalCtx::charge_copy(const json& v) {
  // Iterative so deeply nested context values cannot overflow the stack here.
  std::vector<std::pair<const json*, std::size_t>> stack{{&v, 0}};
  const std::size_t max_depth = effective_depth(options());
  while (!stack.empty()) {
    auto [cur, depth] = stack.back();
    stack.pop_back();
    work();
    alloc(kNodeCost);
    if (cur->is_string()) {
      const auto n = str(*cur).size();
      alloc(n);
      work(n / 16);
    } else if (cur->is_structured()) {
      if (depth >= max_depth) fail_limit("value nesting limit exceeded");
      if (cur->size() > work_left_) fail_limit("evaluation work limit exceeded");
      for (auto it = cur->begin(); it != cur->end(); ++it) {
        if (cur->is_object()) alloc(it.key().size());
        stack.emplace_back(&it.value(), depth + 1);
      }
    }
  }
}

json EvalCtx::invalid(const char* why) {
  if (options().strict) fail(why);
  return nullptr;
}

bool as_int64(const json& j, std::int64_t& out) {
  if (j.is_number_unsigned()) {
    const auto u = j.get<std::uint64_t>();
    if (u > static_cast<std::uint64_t>(kMax)) return false;
    out = static_cast<std::int64_t>(u);
    return true;
  }
  if (j.is_number_integer()) {
    out = j.get<std::int64_t>();
    return true;
  }
  return false;
}

bool is_integral(const json& j, std::int64_t& out) {
  if (!j.is_number()) return false;
  if (as_int64(j, out)) return true;
  const double d = j.get<double>();
  if (!std::isfinite(d) || std::trunc(d) != d) return false;
  if (d < -9223372036854775808.0 || d >= 9223372036854775808.0) return false;
  out = static_cast<std::int64_t>(d);
  return true;
}

json finite_or_invalid(EvalCtx& ctx, double d) {
  if (!std::isfinite(d)) return ctx.invalid("numeric result is not finite");
  return d;
}

const char* type_name(const json& j) {
  if (j.is_boolean()) return "boolean";
  if (j.is_number()) return "number";
  if (j.is_string()) return "string";
  if (j.is_array()) return "array";
  if (j.is_object()) return "object";
  return "null";
}

namespace {

int cmp_int_double(std::int64_t i, double d) {
  if (d >= 9223372036854775808.0) return -1;
  if (d < -9223372036854775808.0) return 1;
  const double t = std::trunc(d);
  const auto ti = static_cast<std::int64_t>(t);
  if (i != ti) return i < ti ? -1 : 1;
  if (d > t) return -1;
  if (d < t) return 1;
  return 0;
}

}  // namespace

int compare_numbers(const json& a, const json& b) {
  std::int64_t x = 0, y = 0;
  const bool ia = as_int64(a, x), ib = as_int64(b, y);
  if (ia && ib) return x < y ? -1 : (x > y ? 1 : 0);
  if (a.is_number_unsigned() && b.is_number_unsigned()) {
    const auto ua = a.get<std::uint64_t>(), ub = b.get<std::uint64_t>();
    return ua < ub ? -1 : (ua > ub ? 1 : 0);
  }
  if (ia && b.is_number_unsigned()) return -1;
  if (ib && a.is_number_unsigned()) return 1;
  if (ia) return cmp_int_double(x, b.get<double>());
  if (ib) return -cmp_int_double(y, a.get<double>());
  const double da = a.get<double>(), db = b.get<double>();
  return da < db ? -1 : (da > db ? 1 : 0);
}

bool json_equal(EvalCtx& ctx, const json& a, const json& b) {
  std::vector<std::pair<const json*, const json*>> stack{{&a, &b}};
  while (!stack.empty()) {
    auto [x, y] = stack.back();
    stack.pop_back();
    ctx.work();
    if (x->is_number() && y->is_number()) {
      if (compare_numbers(*x, *y) != 0) return false;
      continue;
    }
    if (x->type() != y->type()) return false;
    if (x->is_string()) {
      ctx.work(str(*x).size() / 16);
      if (str(*x) != str(*y)) return false;
    } else if (x->is_array()) {
      if (x->size() != y->size()) return false;
      for (std::size_t i = 0; i < x->size(); ++i) stack.emplace_back(&(*x)[i], &(*y)[i]);
    } else if (x->is_object()) {
      if (x->size() != y->size()) return false;
      for (auto i = x->begin(), j = y->begin(); i != x->end(); ++i, ++j) {
        if (i.key() != j.key()) return false;
        stack.emplace_back(&i.value(), &j.value());
      }
    } else if (*x != *y) {
      return false;
    }
  }
  return true;
}

bool json_truthy(const json& j) {
  if (j.is_boolean()) return j.get<bool>();
  if (j.is_number()) return j.get<double>() != 0.0;
  if (j.is_string()) return !str(j).empty();
  if (j.is_structured()) return !j.empty();
  return false;
}

json add_numbers(EvalCtx& ctx, const json& a, const json& b) {
  std::int64_t x, y, r;
  if (as_int64(a, x) && as_int64(b, y) && !add_ovf(x, y, r)) return r;
  return finite_or_invalid(ctx, a.get<double>() + b.get<double>());
}

namespace {

json repeat_string(EvalCtx& ctx, const std::string& s, const json& count) {
  std::int64_t c = 0;
  if (!is_integral(count, c)) return ctx.invalid("string repeat count must be an integer");
  if (c <= 0 || s.empty()) return std::string();
  if (static_cast<std::uint64_t>(c) > ctx.options().max_string_size / s.size())
    ctx.fail_limit("string size limit exceeded");
  const std::size_t total = s.size() * static_cast<std::size_t>(c);
  ctx.check_string(total);
  std::string out;
  out.reserve(total);
  out = s;
  while (out.size() < total) {
    const std::size_t n = std::min(out.size(), total - out.size());
    out.resize(out.size() + n);
    std::copy_n(out.begin(), n, out.end() - static_cast<std::ptrdiff_t>(n));
  }
  return out;
}

json power(EvalCtx& ctx, const json& l, const json& r) {
  std::int64_t base, exp;
  if (as_int64(l, base) && as_int64(r, exp) && exp >= 0) {
    std::int64_t result = 1;
    bool ovf = false;
    while (exp > 0 && !ovf) {
      if (exp & 1) ovf = mul_ovf(result, base, result);
      exp >>= 1;
      if (exp > 0 && !ovf) ovf = mul_ovf(base, base, base);
    }
    if (!ovf) return result;
  }
  return finite_or_invalid(ctx, std::pow(l.get<double>(), r.get<double>()));
}

json arithmetic(EvalCtx& ctx, BinOp op, const json& l, const json& r) {
  if (op == BinOp::Add && l.is_string() && r.is_string()) {
    const auto& a = str(l);
    const auto& b = str(r);
    ctx.check_string(a.size() + b.size());
    std::string out;
    out.reserve(a.size() + b.size());
    out.append(a).append(b);
    return out;
  }
  if (op == BinOp::Mul && ((l.is_string() && r.is_number()) || (l.is_number() && r.is_string()))) {
    if (!ctx.program().enabled("string_repeat")) return ctx.invalid("string repeat is disabled");
    return l.is_string() ? repeat_string(ctx, str(l), r) : repeat_string(ctx, str(r), l);
  }
  if (!l.is_number() || !r.is_number()) return ctx.invalid("arithmetic expects numbers");

  std::int64_t x = 0, y = 0, res = 0;
  const bool ints = as_int64(l, x) && as_int64(r, y);
  const double a = l.get<double>(), b = r.get<double>();
  switch (op) {
    case BinOp::Add: return add_numbers(ctx, l, r);
    case BinOp::Sub:
      if (ints && !sub_ovf(x, y, res)) return res;
      return finite_or_invalid(ctx, a - b);
    case BinOp::Mul:
      if (ints && !mul_ovf(x, y, res)) return res;
      return finite_or_invalid(ctx, a * b);
    case BinOp::Div:
      if (b == 0.0) return ctx.invalid("division by zero");
      if (ints && !(x == kMin && y == -1) && x % y == 0) return x / y;
      return finite_or_invalid(ctx, a / b);
    case BinOp::Mod:
      if (b == 0.0) return ctx.invalid("modulo by zero");
      if (ints) return y == -1 ? std::int64_t{0} : x % y;
      return finite_or_invalid(ctx, std::fmod(a, b));
    case BinOp::Pow: return power(ctx, l, r);
    default: return nullptr;
  }
}

bool is_null_literal(const Expr& e) { return e.kind == Kind::Literal && !e.folded && e.literal.is_null(); }

Value eval_binary(EvalCtx& ctx, const Expr& e) {
  const BinOp op = e.bin();
  Value lv = eval(ctx, *e.kids[0]);
  switch (op) {
    case BinOp::And:
      if (!json_truthy(lv.get())) return json(false);
      return json(json_truthy(eval(ctx, *e.kids[1]).get()));
    case BinOp::Or:
      if (json_truthy(lv.get())) return json(true);
      return json(json_truthy(eval(ctx, *e.kids[1]).get()));
    case BinOp::NullCoalesce:
      if (!lv.get().is_null()) return lv;
      return eval(ctx, *e.kids[1]);
    default: break;
  }
  Value rv = eval(ctx, *e.kids[1]);
  ctx.span_ = e.span;
  const json& l = lv.get();
  const json& r = rv.get();
  switch (op) {
    case BinOp::Eq:
      if (ctx.options().strict && l.is_null() && r.is_null() && !is_null_literal(*e.kids[0]) &&
          !is_null_literal(*e.kids[1]))
        return json(false);
      return json(json_equal(ctx, l, r));
    case BinOp::Ne: return json(!json_equal(ctx, l, r));
    case BinOp::Lt:
    case BinOp::Le:
    case BinOp::Gt:
    case BinOp::Ge: {
      int c;
      if (l.is_number() && r.is_number()) {
        c = compare_numbers(l, r);
      } else if (l.is_string() && r.is_string()) {
        ctx.work(std::min(str(l).size(), str(r).size()) / 16);
        c = str(l).compare(str(r));
      } else {
        return ctx.invalid("comparison expects two numbers or two strings");
      }
      switch (op) {
        case BinOp::Lt: return json(c < 0);
        case BinOp::Le: return json(c <= 0);
        case BinOp::Gt: return json(c > 0);
        default: return json(c >= 0);
      }
    }
    case BinOp::In:
    case BinOp::NotIn: {
      const bool want = op == BinOp::In;
      if (r.is_array()) {
        for (const auto& el : r)
          if (json_equal(ctx, el, l)) return json(want);
        return json(!want);
      }
      if (r.is_object() && l.is_string()) return json(r.contains(str(l)) == want);
      return ctx.invalid("'in' expects an array, or a string key and an object");
    }
    default: return arithmetic(ctx, op, l, r);
  }
}

void member(Value& v, const std::string& name) {
  const json& cur = v.get();
  if (cur.is_object()) {
    const auto it = cur.find(name);
    if (it != cur.end()) {
      v.descend(*it);
      return;
    }
  }
  v = Value();
}

void index(EvalCtx& ctx, Value& v, const json& key) {
  const json& cur = v.get();
  if (cur.is_null()) return;
  if (cur.is_object()) {
    if (!key.is_string()) {
      v = ctx.invalid("object index must be a string");
      return;
    }
    member(v, str(key));
    return;
  }
  if (!cur.is_array() && !cur.is_string()) {
    v = ctx.invalid("indexing expects an array, string or object");
    return;
  }
  std::int64_t i = 0;
  if (!is_integral(key, i)) {
    v = ctx.invalid("index must be an integer");
    return;
  }
  std::int64_t len;
  if (cur.is_string()) {
    ctx.work(str(cur).size() / 8 + 1);
    len = static_cast<std::int64_t>(text::length(str(cur)));
  } else {
    len = static_cast<std::int64_t>(cur.size());
  }
  if (i < 0) i += len;
  if (i < 0 || i >= len) {
    v = Value();
    return;
  }
  if (cur.is_array()) {
    v.descend(cur[static_cast<std::size_t>(i)]);
    return;
  }
  ctx.check_string(4);
  v = json(text::slice(str(cur), static_cast<std::size_t>(i), static_cast<std::size_t>(i) + 1));
}

bool type_matches(const json& v, const std::string& hint) {
  return hint.empty() || hint == "any" || hint == type_name(v);
}

void runtime_arity(EvalCtx& ctx, const std::string& name, std::size_t n, const FunctionSpec& spec) {
  const int c = static_cast<int>(n);
  if (c < spec.min_args || (spec.max_args >= 0 && c > spec.max_args)) ctx.fail(name + "() called with wrong arity");
}

bool args_match(const Args& args, const FunctionSpec& spec) {
  for (std::size_t i = 0; i < args.size() && i < spec.arg_types.size(); ++i)
    if (!type_matches(args[i].get(), spec.arg_types[i])) return false;
  return true;
}

Value call_global(EvalCtx& ctx, const Expr& e) {
  Args args;
  args.reserve(e.kids.size());
  for (const auto& a : e.kids) args.push_back(eval(ctx, *a));
  ctx.span_ = e.span;
  if (e.slot >= 0) {
    const Global& g = globals()[static_cast<std::size_t>(e.slot)];
    if (g.method < 0) return g.fn(ctx, null_json(), args);
    Value self = std::move(args.front());
    args.erase(args.begin());
    return g.fn(ctx, self.get(), args);
  }
  const auto& fns = ctx.program().globals;
  const auto it = fns.find(e.name);
  if (it == fns.end()) ctx.fail("unknown function: " + e.name);
  runtime_arity(ctx, e.name, args.size(), it->second.spec);
  if (!args_match(args, it->second.spec)) return ctx.invalid("argument type mismatch");
  std::vector<json> raw;
  raw.reserve(args.size());
  for (auto& a : args) raw.push_back(ctx.take(a));
  json out = it->second.fn(raw);
  ctx.charge_copy(out);
  return out;
}

Value call_lambda_method(EvalCtx& ctx, const Segment& seg, const json& self) {
  ctx.span_ = seg.span;
  if (!self.is_array()) return ctx.invalid("collection method expects an array");
  const std::string& name = seg.name;
  if (seg.args.empty()) return json(static_cast<std::int64_t>(self.size()));
  const Expr& lambda = *seg.args[0];
  const Expr& body = *lambda.kids[0];
  json out = json::array();
  std::int64_t count = 0;
  for (const auto& item : self) {
    ctx.work();
    ctx.local(lambda.slot) = &item;
    Value res = eval(ctx, body);
    ctx.span_ = seg.span;
    if (name == "map") {
      out.push_back(ctx.take(res));
      continue;
    }
    const bool ok = json_truthy(res.get());
    if (name == "any" && ok) return json(true);
    if (name == "all" && !ok) return json(false);
    if (!ok) continue;
    if (name == "find") return ctx.copy(item);
    if (name == "filter") out.push_back(ctx.copy(item));
    if (name == "count") ++count;
  }
  if (name == "any") return json(false);
  if (name == "all") return json(true);
  if (name == "find") return json(nullptr);
  if (name == "count") return json(count);
  return out;
}

Value call_method(EvalCtx& ctx, const Segment& seg, Value& self) {
  if (seg.builtin >= 0 && builtins()[static_cast<std::size_t>(seg.builtin)].takes_lambda())
    return call_lambda_method(ctx, seg, self.get());
  Args args;
  args.reserve(seg.args.size());
  for (const auto& a : seg.args) args.push_back(eval(ctx, *a));
  ctx.span_ = seg.span;
  if (seg.builtin >= 0) return builtins()[static_cast<std::size_t>(seg.builtin)].fn(ctx, self.get(), args);
  const auto& fns = ctx.program().methods;
  const auto it = fns.find(seg.name);
  if (it == fns.end()) ctx.fail("unknown method: " + seg.name);
  const CustomMethod& m = it->second;
  runtime_arity(ctx, seg.name, args.size(), m.spec);
  if (!type_matches(self.get(), m.spec.receiver_type) || !args_match(args, m.spec))
    return ctx.invalid("argument type mismatch");
  std::vector<json> raw;
  raw.reserve(args.size());
  for (auto& a : args) raw.push_back(ctx.take(a));
  json out = m.fn(self.get(), raw);
  ctx.charge_copy(out);
  return out;
}

Value eval_chain(EvalCtx& ctx, const Expr& e) {
  Value v = eval(ctx, *e.kids[0]);
  for (const auto& seg : e.segments) {
    ctx.work();
    ctx.span_ = seg.span;
    switch (seg.kind) {
      case Segment::Kind::Member: member(v, seg.name); break;
      case Segment::Kind::Index: {
        Value key = eval(ctx, *seg.args[0]);
        ctx.span_ = seg.span;
        index(ctx, v, key.get());
        break;
      }
      case Segment::Kind::Method: {
        Value out = call_method(ctx, seg, v);
        v = std::move(out);
        break;
      }
    }
  }
  return v;
}

}  // namespace

namespace {
Value eval_node(EvalCtx& ctx, const Expr& e) {
  ctx.span_ = e.span;
  ctx.work();
  switch (e.kind) {
    case Kind::Literal: return Value::borrow(e.literal);
    case Kind::ContextVar: {
      const json* v = ctx.lookup(e.name);
      return Value::borrow(v ? *v : null_json());
    }
    case Kind::Unary: {
      Value c = eval(ctx, *e.kids[0]);
      ctx.span_ = e.span;
      if (e.un() == ast::UnOp::Not) return json(!json_truthy(c.get()));
      const json& j = c.get();
      if (!j.is_number()) return ctx.invalid("negation expects a number");
      std::int64_t x;
      if (as_int64(j, x) && x != kMin) return json(-x);
      return finite_or_invalid(ctx, -j.get<double>());
    }
    case Kind::Binary: return eval_binary(ctx, e);
    case Kind::Ternary: {
      const bool c = json_truthy(eval(ctx, *e.kids[0]).get());
      return eval(ctx, *e.kids[c ? 1 : 2]);
    }
    case Kind::Chain: return eval_chain(ctx, e);
    case Kind::Call: return call_global(ctx, e);
    case Kind::Local: {
      const json* v = ctx.local(e.slot);
      return Value::borrow(v ? *v : null_json());
    }
    case Kind::Let: {
      Value bound = eval(ctx, *e.kids[0]);
      ctx.local(e.slot) = &bound.get();
      Value body = eval(ctx, *e.kids[1]);
      ctx.local(e.slot) = nullptr;
      // The body may borrow from the binding, which is about to go away.
      if (body.borrowed() && !bound.borrowed()) return ctx.take(body);
      return body;
    }
    case Kind::Lambda: ctx.fail("lambda used outside a collection method");
    case Kind::Template: {
      std::string out;
      for (const auto& k : e.kids) {
        Value v = eval(ctx, *k);
        ctx.span_ = e.span;
        const std::string part = stringify(ctx, v.get());
        if (out.size() + part.size() > ctx.options().max_string_size) ctx.fail_limit("string size limit exceeded");
        out.append(part);
      }
      ctx.check_string(out.size());
      return json(std::move(out));
    }
    case Kind::Array: {
      json out = json::array();
      ctx.alloc(EvalCtx::kNodeCost * e.kids.size());
      out.get_ref<json::array_t&>().reserve(e.kids.size());
      for (const auto& k : e.kids) {
        Value v = eval(ctx, *k);
        out.push_back(ctx.take(v));
      }
      return out;
    }
    case Kind::Object: {
      json out = json::object();
      for (std::size_t i = 0; i < e.kids.size(); ++i) {
        std::string computed;
        const std::string* key = &e.keys[i];
        if (const auto& ke = e.key_exprs[i]) {
          Value k = eval(ctx, *ke);
          ctx.span_ = ke->span;
          if (!k.get().is_string()) return ctx.invalid("computed object key must be a string");
          computed = str(k.get());
          key = &computed;
        }
        Value v = eval(ctx, *e.kids[i]);
        ctx.alloc(EvalCtx::kNodeCost + key->size());
        out[*key] = ctx.take(v);
      }
      return out;
    }
  }
  return Value();
}

}  // namespace

Value eval(EvalCtx& ctx, const Expr& e) {
  Value v = eval_node(ctx, e);
  if (Trace* t = ctx.trace()) {
    if (t->size() < 10000) t->push_back(TraceEntry{SourceSpan{e.span.begin, e.span.end}, ctx.copy(v.get())});
  }
  return v;
}

json evaluate(const Expr& e, const EvalInput& in, const Program& p) {
  EvalCtx ctx(p, in);
  Value v = eval(ctx, e);
  ctx.span_ = e.span;
  return ctx.take(v);
}

namespace {

void check_arity(const std::string& name, int n, int lo, int hi, ast::Span span) {
  if (n >= lo && (hi < 0 || n <= hi)) return;
  std::string want;
  if (hi == 0) want = "no arguments";
  else if (hi < 0) want = "at least " + std::to_string(lo) + (lo == 1 ? " argument" : " arguments");
  else if (lo == hi) want = std::to_string(lo) + (lo == 1 ? " argument" : " arguments");
  else want = std::to_string(lo) + (hi == lo + 1 ? " or " : " to ") + std::to_string(hi) + " arguments";
  throw ParseError(span.begin, span.end, name + "() expects " + want + ", got " + std::to_string(n));
}

void collect_paths(const Expr& e, std::vector<std::string>& out) {
  if (e.kind == Kind::ContextVar) {
    out.push_back(e.name);
    return;
  }
  if (e.kind == Kind::Chain && e.kids[0]->kind == Kind::ContextVar) {
    std::string path = e.kids[0]->name;
    for (const auto& seg : e.segments) {
      if (seg.kind == Segment::Kind::Member) path += "." + seg.name;
      else if (seg.kind == Segment::Kind::Index && seg.args[0]->kind == Kind::Literal &&
               seg.args[0]->literal.is_string())
        path += "." + str(seg.args[0]->literal);
      else break;
    }
    out.push_back(std::move(path));
  } else {
    for (const auto& k : e.kids) collect_paths(*k, out);
  }
  for (const auto& seg : e.segments)
    for (const auto& a : seg.args) collect_paths(*a, out);
  for (const auto& k : e.key_exprs)
    if (k) collect_paths(*k, out);
}

}  // namespace

std::vector<std::string> referenced_paths(const Expr& e) {
  std::vector<std::string> out;
  collect_paths(e, out);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

void resolve(Expr& e, const Program& p) {
  for (auto& k : e.kids) resolve(*k, p);
  for (auto& k : e.key_exprs)
    if (k) resolve(*k, p);
  if (e.kind == Kind::Call) {
    e.slot = find_global(e.name);
    if (e.slot >= 0) {
      if (!p.enabled(e.name)) throw ParseError(e.span.begin, e.span.end, "function is disabled: " + e.name);
      const Global& g = globals()[static_cast<std::size_t>(e.slot)];
      check_arity(e.name, static_cast<int>(e.kids.size()), g.min_args, g.max_args, e.span);
      return;
    }
    const auto it = p.globals.find(e.name);
    if (it == p.globals.end()) throw ParseError(e.span.begin, e.span.end, "unknown function: " + e.name);
    const auto& spec = it->second.spec;
    check_arity(e.name, static_cast<int>(e.kids.size()), spec.min_args, spec.max_args, e.span);
  }
  for (auto& seg : e.segments) {
    for (auto& a : seg.args) resolve(*a, p);
    if (seg.kind != Segment::Kind::Method) continue;
    seg.builtin = find_builtin(seg.name);
    const int n = static_cast<int>(seg.args.size());
    const bool wants_lambda = seg.builtin >= 0 && builtins()[static_cast<std::size_t>(seg.builtin)].takes_lambda();
    for (const auto& a : seg.args) {
      if ((a->kind == Kind::Lambda) != wants_lambda)
        throw ParseError(a->span.begin, a->span.end,
                         wants_lambda ? seg.name + "() expects a lambda such as item => item > 0"
                                      : "lambdas are only allowed in collection methods");
    }
    if (seg.builtin >= 0) {
      if (!p.enabled(seg.name)) throw ParseError(seg.span.begin, seg.span.end, "method is disabled: " + seg.name);
      const Builtin& b = builtins()[static_cast<std::size_t>(seg.builtin)];
      check_arity(seg.name, n, b.min_args, b.max_args, seg.span);
      continue;
    }
    const auto it = p.methods.find(seg.name);
    if (it == p.methods.end()) throw ParseError(seg.span.begin, seg.span.end, "unknown method: " + seg.name);
    check_arity(seg.name, n, it->second.spec.min_args, it->second.spec.max_args, seg.span);
  }
}

namespace {

void fold(ast::ExprPtr& e, const Program& limited) {
  for (auto& k : e->kids) fold(k, limited);
  for (auto& seg : e->segments)
    for (auto& a : seg.args) fold(a, limited);
  for (auto& k : e->key_exprs)
    if (k) fold(k, limited);

  if (e->kind != Kind::Unary && e->kind != Kind::Binary) return;
  for (const auto& k : e->kids)
    if (k->kind != Kind::Literal) return;
  // Keep null comparisons intact so strict-mode semantics see the literal.
  if (e->kind == Kind::Binary && (is_null_literal(*e->kids[0]) || is_null_literal(*e->kids[1]))) return;

  try {
    json v = evaluate(*e, EvalInput{&null_json()}, limited);
    if (v.is_null()) return;
    auto lit = std::make_unique<Expr>();
    lit->kind = Kind::Literal;
    lit->folded = true;
    lit->span = e->span;
    lit->literal = std::move(v);
    e = std::move(lit);
  } catch (const std::exception&) {
  }
}

}  // namespace

void fold_constants(ast::ExprPtr& e, const Program& p) {
  if (!p.options.fold_constants) return;
  Program limited;
  limited.options = p.options;
  limited.options.strict = true;
  limited.options.max_memory = std::min<std::size_t>(limited.options.max_memory, 4096);
  limited.options.max_work = std::min<std::size_t>(limited.options.max_work, 4096);
  fold(e, limited);
}

}  // namespace mbs
