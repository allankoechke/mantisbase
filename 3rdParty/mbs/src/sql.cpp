#include "../include/mbs/sql.hpp"

#include "evaluator.hpp"
#include "parser.hpp"
#include "text.hpp"

namespace mbs {

namespace {

using ast::BinOp;
using ast::Expr;
using ast::Segment;
using Kind = Expr::Kind;

class Translator {
 public:
  explicit Translator(const SqlOptions& o) : o_(o) {}

  SqlQuery run(const Expr& e) {
    q_.where = expr(e);
    return std::move(q_);
  }

 private:
  const SqlOptions& o_;
  SqlQuery q_;

  [[noreturn]] void unsupported(const Expr& e, const std::string& what) const {
    throw ParseError(e.span.begin, e.span.end, "cannot translate to SQL: " + what);
  }

  std::string bind(const json& v, const Expr& e) {
    if (v.is_structured()) unsupported(e, "array or object value");
    if (v.is_null()) return "NULL";
    q_.bindings.push_back(v);
    return o_.dialect == SqlDialect::Postgres ? "$" + std::to_string(q_.bindings.size()) : "?";
  }

  static std::string quote(const std::string& id) {
    std::string out = "\"";
    for (char c : id) {
      if (c == '"') out += '"';
      out += c;
    }
    return out + "\"";
  }

  // Resolve a context path. Returns the number of segments consumed.
  std::string path(const Expr& base, const std::vector<Segment>* segs, std::size_t& used) {
    std::string p = base.name;
    std::vector<std::string> parts{base.name};
    used = 0;
    if (segs) {
      for (const auto& s : *segs) {
        if (s.kind == Segment::Kind::Member) parts.push_back(s.name);
        else if (s.kind == Segment::Kind::Index && s.args[0]->kind == Kind::Literal && s.args[0]->literal.is_string())
          parts.push_back(s.args[0]->literal.get<std::string>());
        else break;
        p += "." + parts.back();
        ++used;
      }
    }
    const auto col = o_.columns.find(p);
    if (col != o_.columns.end()) return quote(col->second);
    const json* v = &o_.params;
    for (const auto& part : parts) {
      if (!v->is_object()) unsupported(base, "unknown path @" + p);
      const auto it = v->find(part);
      if (it == v->end()) unsupported(base, "unknown path @" + p);
      v = &*it;
    }
    return bind(*v, base);
  }

  std::string method(const Expr& e, const std::string& self, const Segment& s) {
    auto a = [&](std::size_t i) { return expr(*s.args[i]); };
    const bool pg = o_.dialect == SqlDialect::Postgres;
    if (s.name == "toLowerCase") return "LOWER(" + self + ")";
    if (s.name == "toUpperCase") return "UPPER(" + self + ")";
    if (s.name == "trim") return "TRIM(" + self + ")";
    if (s.name == "size" || s.name == "len") return "LENGTH(" + self + ")";
    if (s.name == "abs") return "ABS(" + self + ")";
    if (s.name == "contains" || s.name == "startsWith") {
      const std::string needle = a(0);
      return std::string(pg ? "STRPOS(" : "INSTR(") + self + ", " + needle + (s.name == "contains" ? ") > 0" : ") = 1");
    }
    if (s.name == "endsWith") {
      const Expr& n = *s.args[0];
      if (n.kind != Kind::Literal || !n.literal.is_string()) unsupported(e, "endsWith() needs a string literal");
      const auto len = text::length(n.literal.get_ref<const std::string&>());
      if (len == 0) return self + " IS NOT NULL";
      const std::string needle = bind(n.literal, n);
      const std::string k = std::to_string(len);
      return (pg ? "RIGHT(" + self + ", " + k + ")" : "SUBSTR(" + self + ", -" + k + ")") + " = " + needle;
    }
    unsupported(e, "method " + s.name);
  }

  std::string chain(const Expr& e) {
    const Expr& base = *e.kids[0];
    std::size_t i = 0;
    std::string cur;
    if (base.kind == Kind::ContextVar) cur = path(base, &e.segments, i);
    else cur = expr(base);
    for (; i < e.segments.size(); ++i) {
      const auto& s = e.segments[i];
      if (s.kind != Segment::Kind::Method) unsupported(e, "member access");
      cur = "(" + method(e, cur, s) + ")";
    }
    return cur;
  }

  std::string in_list(const Expr& e) {
    const Expr& rhs = *e.kids[1];
    if (rhs.kind != Kind::Array) unsupported(e, "'in' needs an array literal");
    const bool neg = e.bin() == BinOp::NotIn;
    if (rhs.kids.empty()) return neg ? "TRUE" : "FALSE";
    std::string out = expr(*e.kids[0]) + (neg ? " NOT IN (" : " IN (");
    for (std::size_t i = 0; i < rhs.kids.size(); ++i) {
      if (i) out += ", ";
      out += expr(*rhs.kids[i]);
    }
    return "(" + out + "))";
  }

  std::string binary(const Expr& e) {
    const BinOp op = e.bin();
    if (op == BinOp::In || op == BinOp::NotIn) return in_list(e);
    if (op == BinOp::Add)
      for (const auto& k : e.kids)
        if (k->kind == Kind::Literal && k->literal.is_string()) unsupported(e, "string concatenation");
    const std::string l = expr(*e.kids[0]);
    const std::string r = expr(*e.kids[1]);
    const char* sym = nullptr;
    switch (op) {
      case BinOp::And: sym = "AND"; break;
      case BinOp::Or: sym = "OR"; break;
      case BinOp::Eq:
        if (r == "NULL") return "(" + l + " IS NULL)";
        if (l == "NULL") return "(" + r + " IS NULL)";
        sym = "=";
        break;
      case BinOp::Ne:
        if (r == "NULL") return "(" + l + " IS NOT NULL)";
        if (l == "NULL") return "(" + r + " IS NOT NULL)";
        sym = "<>";
        break;
      case BinOp::Lt: sym = "<"; break;
      case BinOp::Le: sym = "<="; break;
      case BinOp::Gt: sym = ">"; break;
      case BinOp::Ge: sym = ">="; break;
      case BinOp::Add: sym = "+"; break;
      case BinOp::Sub: sym = "-"; break;
      case BinOp::Mul: sym = "*"; break;
      case BinOp::Div:
        return "(CAST(" + l + (o_.dialect == SqlDialect::Postgres ? " AS DOUBLE PRECISION) / " : " AS REAL) / ") + r +
               ")";
      case BinOp::Mod: sym = "%"; break;
      case BinOp::NullCoalesce: return "COALESCE(" + l + ", " + r + ")";
      default: unsupported(e, "operator");
    }
    return "(" + l + " " + sym + " " + r + ")";
  }

  std::string expr(const Expr& e) {
    switch (e.kind) {
      case Kind::Literal: return bind(e.literal, e);
      case Kind::ContextVar: {
        std::size_t used;
        return path(e, nullptr, used);
      }
      case Kind::Chain: return chain(e);
      case Kind::Binary: return binary(e);
      case Kind::Unary:
        return e.un() == ast::UnOp::Not ? "(NOT " + expr(*e.kids[0]) + ")" : "(-" + expr(*e.kids[0]) + ")";
      case Kind::Ternary: {
        const std::string c = expr(*e.kids[0]);
        const std::string t = expr(*e.kids[1]);
        const std::string f = expr(*e.kids[2]);
        return "(CASE WHEN " + c + " THEN " + t + " ELSE " + f + " END)";
      }
      default: unsupported(e, "expression");
    }
  }
};

}  // namespace

SqlResult to_sql(std::string_view source, const SqlOptions& options) {
  try {
    Program p;
    if (source.size() > p.options.max_source_length) throw std::runtime_error("source exceeds maximum length");
    auto root = parse(source, p.options);
    resolve(*root, p);
    return Translator(options).run(*root);
  } catch (const ParseError& ex) {
    return EvalErr{ex.what(), locate(source, ex.begin), SourceSpan{ex.begin, ex.end}};
  } catch (const std::exception& ex) {
    return EvalErr{ex.what(), std::nullopt, std::nullopt};
  }
}

}  // namespace mbs
