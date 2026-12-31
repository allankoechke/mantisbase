#include "parser.hpp"

#include "text.hpp"

#include <algorithm>
#include <charconv>
#include <initializer_list>
#include <unordered_set>
#include <utility>

namespace mbs {

using ast::BinOp;
using ast::Expr;
using ast::ExprPtr;
using ast::Segment;
using ast::Span;
using ast::UnOp;

std::size_t effective_depth(const Options& options) {
  return std::clamp<std::size_t>(options.max_depth, 1, kHardMaxDepth);
}

namespace {

bool is_name(TokenKind k) {
  return k == TokenKind::Ident || k == TokenKind::True || k == TokenKind::False || k == TokenKind::Null ||
         k == TokenKind::In;
}

class Parser {
 public:
  Parser(const Tokens& t, std::size_t max_depth) : t_(t), max_depth_(max_depth) {}

  ExprPtr run() {
    auto e = expr();
    if (peek().kind != TokenKind::End) error("trailing tokens after expression");
    return e;
  }

 private:
  const Tokens& t_;
  std::size_t max_depth_;
  std::size_t i_{0};
  std::size_t depth_{0};
  std::vector<std::string> scope_;

  int find_local(std::string_view name) const {
    for (std::size_t i = 0; i < scope_.size(); ++i)
      if (scope_[i] == name) return static_cast<int>(i);
    return -1;
  }
  int bind(const Token& id) {
    const auto name = text(id);
    if (find_local(name) >= 0) throw ParseError(id.begin, id.end, "'" + std::string(name) + "' is already defined");
    scope_.emplace_back(name);
    return static_cast<int>(scope_.size() - 1);
  }
  bool word(std::string_view w, std::size_t ahead = 0) const {
    return peek(ahead).kind == TokenKind::Ident && text(peek(ahead)) == w;
  }

  template <typename F>
  void list(TokenKind close, const char* what, F item) {
    while (peek().kind != close) {
      item();
      if (!accept(TokenKind::Comma)) break;
    }
    expect(close, what);
  }

  const Token& peek(std::size_t ahead = 0) const {
    return t_.items[std::min(i_ + ahead, t_.items.size() - 1)];
  }
  Token take() {
    const Token tok = peek();
    if (i_ + 1 < t_.items.size()) ++i_;
    return tok;
  }
  bool accept(TokenKind k) {
    if (peek().kind != k) return false;
    take();
    return true;
  }
  [[noreturn]] void error(std::string msg) const { throw ParseError(peek().begin, peek().end, std::move(msg)); }
  Token expect(TokenKind k, const char* what) {
    if (peek().kind != k) error(std::string("expected ") + what);
    return take();
  }
  std::string_view text(const Token& tok) const { return t_.text(tok); }
  std::string take_string() {
    std::string s = t_.strings[t_.string_index[i_]];
    take();
    return s;
  }

  struct Nest {
    Parser& p;
    explicit Nest(Parser& parser) : p(parser) {
      if (++p.depth_ > p.max_depth_) {
        --p.depth_;
        p.too_deep(p.peek().begin, p.peek().end);
      }
    }
    ~Nest() { --p.depth_; }
  };

  [[noreturn]] void too_deep(std::size_t b, std::size_t e) const {
    throw ParseError(b, e, "expression too deeply nested (limit " + std::to_string(max_depth_) + ")");
  }

  ExprPtr node(Expr::Kind k, std::uint32_t begin) {
    auto n = std::make_unique<Expr>();
    n->kind = k;
    n->span = Span{begin, prev_end()};
    return n;
  }
  std::uint32_t prev_end() const { return i_ == 0 ? 0 : t_.items[i_ - 1].end; }

  void finish(Expr& n) {
    n.span.end = std::max(n.span.end, prev_end());
    std::size_t h = 0;
    for (const auto& k : n.kids) h = std::max<std::size_t>(h, k->height);
    for (const auto& k : n.key_exprs)
      if (k) h = std::max<std::size_t>(h, k->height);
    for (const auto& s : n.segments)
      for (const auto& a : s.args) h = std::max<std::size_t>(h, a->height);
    if (h + 1 > max_depth_) too_deep(n.span.begin, n.span.end);
    n.height = static_cast<std::uint16_t>(h + 1);
  }

  ExprPtr binary(BinOp op, ExprPtr l, ExprPtr r) {
    auto n = node(Expr::Kind::Binary, l->span.begin);
    n->op = static_cast<std::uint8_t>(op);
    n->span.end = r->span.end;
    n->kids.push_back(std::move(l));
    n->kids.push_back(std::move(r));
    finish(*n);
    return n;
  }

  ExprPtr nested() {
    Nest g(*this);
    return expr();
  }

  ExprPtr expr() {
    if (word("let") && peek(1).kind == TokenKind::Ident) {
      const Token kw = take();
      const Token id = take();
      expect(TokenKind::Assign, "'=' after let binding");
      auto value = nested();
      expect(TokenKind::Semicolon, "';' after let binding");
      auto n = node(Expr::Kind::Let, kw.begin);
      n->name = std::string(text(id));
      n->slot = bind(id);
      auto body = nested();
      scope_.pop_back();
      n->kids.push_back(std::move(value));
      n->kids.push_back(std::move(body));
      finish(*n);
      return n;
    }
    auto cond = coalesce();
    if (!accept(TokenKind::Question)) return cond;
    auto yes = nested();
    expect(TokenKind::Colon, "':' in ternary expression");
    auto no = nested();
    auto n = node(Expr::Kind::Ternary, cond->span.begin);
    n->kids.push_back(std::move(cond));
    n->kids.push_back(std::move(yes));
    n->kids.push_back(std::move(no));
    finish(*n);
    return n;
  }

  template <typename F>
  ExprPtr left_assoc(F sub, std::initializer_list<std::pair<TokenKind, BinOp>> ops) {
    auto left = (this->*sub)();
    while (true) {
      auto it = std::find_if(ops.begin(), ops.end(), [&](const auto& o) { return o.first == peek().kind; });
      if (it == ops.end()) return left;
      take();
      auto right = (this->*sub)();
      left = binary(it->second, std::move(left), std::move(right));
    }
  }

  ExprPtr coalesce() { return left_assoc(&Parser::logical_or, {{TokenKind::QuestionQuestion, BinOp::NullCoalesce}}); }
  ExprPtr logical_or() { return left_assoc(&Parser::logical_and, {{TokenKind::OrOr, BinOp::Or}}); }
  ExprPtr logical_and() { return left_assoc(&Parser::equality, {{TokenKind::AndAnd, BinOp::And}}); }
  ExprPtr equality() {
    return left_assoc(&Parser::comparison, {{TokenKind::EqEq, BinOp::Eq}, {TokenKind::Ne, BinOp::Ne}});
  }

  static bool comparison_op(TokenKind k, BinOp& op) {
    switch (k) {
      case TokenKind::Lt: op = BinOp::Lt; return true;
      case TokenKind::Le: op = BinOp::Le; return true;
      case TokenKind::Gt: op = BinOp::Gt; return true;
      case TokenKind::Ge: op = BinOp::Ge; return true;
      case TokenKind::In: op = BinOp::In; return true;
      default: return false;
    }
  }

  bool at_comparison(BinOp& op) const {
    if (word("not") && peek(1).kind == TokenKind::In) {
      op = BinOp::NotIn;
      return true;
    }
    return comparison_op(peek().kind, op);
  }

  ExprPtr comparison() {
    auto left = additive();
    BinOp op{};
    if (!at_comparison(op)) return left;
    take();
    if (op == BinOp::NotIn) take();
    auto right = additive();
    BinOp again{};
    if (at_comparison(again)) error("chained comparisons are not allowed; combine them with &&");
    return binary(op, std::move(left), std::move(right));
  }

  ExprPtr additive() {
    return left_assoc(&Parser::multiplicative, {{TokenKind::Plus, BinOp::Add}, {TokenKind::Minus, BinOp::Sub}});
  }
  ExprPtr multiplicative() {
    return left_assoc(&Parser::power,
                      {{TokenKind::Star, BinOp::Mul}, {TokenKind::Slash, BinOp::Div}, {TokenKind::Percent, BinOp::Mod}});
  }

  ExprPtr power() {
    auto left = unary();
    if (!accept(TokenKind::Caret)) return left;
    Nest g(*this);
    auto right = power();
    return binary(BinOp::Pow, std::move(left), std::move(right));
  }

  ExprPtr unary() {
    const Token tok = peek();
    if (tok.kind == TokenKind::Bang || tok.kind == TokenKind::Minus) {
      take();
      Nest g(*this);
      auto child = unary();
      auto n = node(Expr::Kind::Unary, tok.begin);
      n->op = static_cast<std::uint8_t>(tok.kind == TokenKind::Bang ? UnOp::Not : UnOp::Neg);
      n->kids.push_back(std::move(child));
      finish(*n);
      return n;
    }
    return postfix();
  }

  ExprPtr lambda() {
    const Token id = take();
    take();
    auto n = node(Expr::Kind::Lambda, id.begin);
    n->name = std::string(text(id));
    n->slot = bind(id);
    n->kids.push_back(nested());
    scope_.pop_back();
    finish(*n);
    return n;
  }

  std::vector<ExprPtr> args(bool allow_lambda = false) {
    std::vector<ExprPtr> out;
    list(TokenKind::RParen, "')'", [&] {
      if (allow_lambda && peek().kind == TokenKind::Ident && peek(1).kind == TokenKind::Arrow)
        out.push_back(lambda());
      else
        out.push_back(nested());
    });
    return out;
  }

  ExprPtr postfix() {
    ExprPtr base = primary();
    ExprPtr chain;
    while (peek().kind == TokenKind::Dot || peek().kind == TokenKind::LBracket) {
      if (!chain) {
        if (base->kind == Expr::Kind::Chain) {
          chain = std::move(base);
        } else {
          chain = node(Expr::Kind::Chain, base->span.begin);
          chain->kids.push_back(std::move(base));
        }
      }
      Segment seg;
      if (accept(TokenKind::Dot)) {
        if (!is_name(peek().kind)) error("expected identifier after '.'");
        const Token id = take();
        seg.name = std::string(text(id));
        seg.span = Span{id.begin, id.end};
        if (accept(TokenKind::LParen)) {
          seg.kind = Segment::Kind::Method;
          seg.args = args(true);
        }
      } else {
        const Token open = take();
        seg.kind = Segment::Kind::Index;
        seg.args.push_back(nested());
        const Token close = expect(TokenKind::RBracket, "']'");
        seg.span = Span{open.begin, close.end};
      }
      chain->segments.push_back(std::move(seg));
    }
    if (!chain) return base;
    finish(*chain);
    return chain;
  }

  ExprPtr literal(nlohmann::json v, std::uint32_t begin) {
    auto n = node(Expr::Kind::Literal, begin);
    n->literal = std::move(v);
    return n;
  }

  ExprPtr number() {
    const Token tok = take();
    const auto s = text(tok);
    if (s.find_first_of(".eE") == std::string_view::npos) {
      std::int64_t v = 0;
      const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
      if (r.ec == std::errc()) return literal(v, tok.begin);
    }
    double d = 0;
    if (!text::parse_double(s, d)) throw ParseError(tok.begin, tok.end, "number literal out of range");
    return literal(d, tok.begin);
  }

  ExprPtr primary() {
    const Token tok = peek();
    switch (tok.kind) {
      case TokenKind::Null: take(); return literal(nullptr, tok.begin);
      case TokenKind::True: take(); return literal(true, tok.begin);
      case TokenKind::False: take(); return literal(false, tok.begin);
      case TokenKind::Number: return number();
      case TokenKind::String: return literal(take_string(), tok.begin);
      case TokenKind::AtIdent: {
        take();
        auto n = node(Expr::Kind::ContextVar, tok.begin);
        n->name = std::string(text(tok).substr(1));
        return n;
      }
      case TokenKind::Ident:
        if (const int slot = find_local(text(tok)); slot >= 0) {
          take();
          auto n = node(Expr::Kind::Local, tok.begin);
          n->name = std::string(text(tok));
          n->slot = slot;
          return n;
        }
        if (peek(1).kind == TokenKind::LParen) {
          take();
          take();
          auto n = node(Expr::Kind::Call, tok.begin);
          n->name = std::string(text(tok));
          n->kids = args();
          finish(*n);
          return n;
        }
        error("bare identifiers are not allowed; use @name for context variables");
      case TokenKind::LParen: {
        take();
        auto e = nested();
        const Token close = expect(TokenKind::RParen, "')'");
        e->span = Span{tok.begin, close.end};
        return e;
      }
      case TokenKind::LBracket: {
        take();
        auto n = node(Expr::Kind::Array, tok.begin);
        list(TokenKind::RBracket, "']'", [&] { n->kids.push_back(nested()); });
        finish(*n);
        return n;
      }
      case TokenKind::LBrace: {
        take();
        auto n = node(Expr::Kind::Object, tok.begin);
        std::unordered_set<std::string> seen;
        list(TokenKind::RBrace, "'}'", [&] {
          const Token kt = peek();
          std::string key;
          ExprPtr computed;
          if (accept(TokenKind::LBracket)) {
            computed = nested();
            expect(TokenKind::RBracket, "']'");
          } else {
            if (kt.kind == TokenKind::String) key = take_string();
            else if (is_name(kt.kind)) key = std::string(text(take()));
            else error("expected string or identifier as object key");
            if (!seen.insert(key).second) throw ParseError(kt.begin, kt.end, "duplicate object key '" + key + "'");
          }
          expect(TokenKind::Colon, "':'");
          n->keys.push_back(std::move(key));
          n->key_exprs.push_back(std::move(computed));
          n->kids.push_back(nested());
        });
        finish(*n);
        return n;
      }
      case TokenKind::TemplateStart: {
        take();
        auto n = node(Expr::Kind::Template, tok.begin);
        while (true) {
          const Token part = peek();
          std::string s = take_string();
          if (!s.empty()) n->kids.push_back(literal(std::move(s), part.begin));
          if (accept(TokenKind::TemplateEnd)) break;
          expect(TokenKind::InterpStart, "'${'");
          n->kids.push_back(nested());
          expect(TokenKind::InterpEnd, "'}'");
        }
        finish(*n);
        return n;
      }
      default: error("unexpected token in expression");
    }
  }
};

}  // namespace

ExprPtr parse(std::string_view source, const Options& options) {
  const Tokens tokens = tokenize(source);
  return Parser(tokens, effective_depth(options)).run();
}

}  // namespace mbs
