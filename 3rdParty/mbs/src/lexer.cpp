#include "lexer.hpp"

#include "text.hpp"

namespace mbs {

SourceLocation locate(std::string_view source, std::size_t offset) {
  SourceLocation loc;
  if (offset > source.size()) offset = source.size();
  for (std::size_t i = 0; i < offset; ++i) {
    if (source[i] == '\n') {
      ++loc.line;
      loc.column = 1;
    } else {
      ++loc.column;
    }
  }
  return loc;
}

namespace {

class Lexer {
 public:
  explicit Lexer(std::string_view src) : src_(src) { out_.source = src; }

  Tokens run() {
    while (true) {
      skip_trivia();
      if (pos_ >= src_.size()) {
        emit(TokenKind::End, pos_);
        return std::move(out_);
      }
      next();
    }
  }

 private:
  std::string_view src_;
  std::size_t pos_{0};
  Tokens out_;
  std::vector<int> interp_;

  bool at_end(std::size_t ahead = 0) const { return pos_ + ahead >= src_.size(); }
  char peek(std::size_t ahead = 0) const { return at_end(ahead) ? '\0' : src_[pos_ + ahead]; }

  void emit(TokenKind k, std::size_t begin) {
    out_.items.push_back(Token{k, static_cast<std::uint32_t>(begin), static_cast<std::uint32_t>(pos_)});
    out_.string_index.push_back(0);
  }

  void op(TokenKind k, std::size_t len) {
    const auto b = pos_;
    pos_ += len;
    emit(k, b);
  }

  [[noreturn]] void fail(std::size_t b, const char* msg) const { throw ParseError(b, b + 1, msg); }

  void skip_trivia() {
    while (!at_end()) {
      const char c = peek();
      if (text::is_space(c)) {
        ++pos_;
      } else if (c == '/' && peek(1) == '/') {
        while (!at_end() && peek() != '\n') ++pos_;
      } else if (c == '/' && peek(1) == '*') {
        const auto close = src_.find("*/", pos_ + 2);
        if (close == std::string_view::npos) throw ParseError(pos_, src_.size(), "unterminated comment");
        pos_ = close + 2;
      } else {
        break;
      }
    }
  }

  void next() {
    const char c = peek();
    if (text::is_digit(c) || (c == '.' && text::is_digit(peek(1)))) return number();
    if (c == '"' || c == '\'') return string(c);
    if (c == '`') {
      op(TokenKind::TemplateStart, 1);
      return template_text();
    }
    if (c == '@') {
      const auto b = pos_++;
      if (!text::is_ident_start(peek())) fail(b, "expected identifier after @");
      while (text::is_ident(peek())) ++pos_;
      return emit(TokenKind::AtIdent, b);
    }
    if (text::is_ident_start(c)) {
      const auto b = pos_;
      while (text::is_ident(peek())) ++pos_;
      const auto id = src_.substr(b, pos_ - b);
      TokenKind k = TokenKind::Ident;
      if (id == "true") k = TokenKind::True;
      else if (id == "false") k = TokenKind::False;
      else if (id == "null") k = TokenKind::Null;
      else if (id == "in") k = TokenKind::In;
      return emit(k, b);
    }
    const char n = peek(1);
    switch (c) {
      case '+': return op(TokenKind::Plus, 1);
      case '-': return op(TokenKind::Minus, 1);
      case '*': return op(TokenKind::Star, 1);
      case '/': return op(TokenKind::Slash, 1);
      case '%': return op(TokenKind::Percent, 1);
      case '^': return op(TokenKind::Caret, 1);
      case '(': return op(TokenKind::LParen, 1);
      case ')': return op(TokenKind::RParen, 1);
      case '[': return op(TokenKind::LBracket, 1);
      case ']': return op(TokenKind::RBracket, 1);
      case '{':
        if (!interp_.empty()) ++interp_.back();
        return op(TokenKind::LBrace, 1);
      case '}':
        if (!interp_.empty()) {
          if (interp_.back() == 0) {
            interp_.pop_back();
            op(TokenKind::InterpEnd, 1);
            return template_text();
          }
          --interp_.back();
        }
        return op(TokenKind::RBrace, 1);
      case ';': return op(TokenKind::Semicolon, 1);
      case ',': return op(TokenKind::Comma, 1);
      case ':': return op(TokenKind::Colon, 1);
      case '.': return op(TokenKind::Dot, 1);
      case '?': return n == '?' ? op(TokenKind::QuestionQuestion, 2) : op(TokenKind::Question, 1);
      case '!': return n == '=' ? op(TokenKind::Ne, 2) : op(TokenKind::Bang, 1);
      case '<': return n == '=' ? op(TokenKind::Le, 2) : op(TokenKind::Lt, 1);
      case '>': return n == '=' ? op(TokenKind::Ge, 2) : op(TokenKind::Gt, 1);
      case '=':
        if (n == '=') return op(TokenKind::EqEq, 2);
        if (n == '>') return op(TokenKind::Arrow, 2);
        return op(TokenKind::Assign, 1);
      case '&':
        if (n == '&') return op(TokenKind::AndAnd, 2);
        fail(pos_, "unexpected '&'");
      case '|':
        if (n == '|') return op(TokenKind::OrOr, 2);
        fail(pos_, "unexpected '|'");
      default: fail(pos_, "unexpected character");
    }
  }

  void number() {
    const auto b = pos_;
    while (text::is_digit(peek())) ++pos_;
    if (peek() == '.' && text::is_digit(peek(1))) {
      ++pos_;
      while (text::is_digit(peek())) ++pos_;
    }
    if (peek() == 'e' || peek() == 'E') {
      std::size_t k = 1;
      if (peek(k) == '+' || peek(k) == '-') ++k;
      if (text::is_digit(peek(k))) {
        pos_ += k;
        while (text::is_digit(peek())) ++pos_;
      }
    }
    emit(TokenKind::Number, b);
  }

  std::uint32_t hex4() {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = peek();
      std::uint32_t d;
      if (text::is_digit(c)) d = c - '0';
      else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
      else fail(pos_, "invalid \\u escape");
      v = v * 16 + d;
      ++pos_;
    }
    return v;
  }

  void escape(std::string& out) {
    const auto b = pos_++;
    if (at_end()) fail(b, "unterminated string");
    const char e = src_[pos_++];
    switch (e) {
      case 'n': out += '\n'; break;
      case 't': out += '\t'; break;
      case 'r': out += '\r'; break;
      case 'b': out += '\b'; break;
      case 'f': out += '\f'; break;
      case '\\': case '\'': case '"': case '/': case '`': case '$': out += e; break;
      case 'u': {
        std::uint32_t cp = hex4();
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          if (peek() != '\\' || peek(1) != 'u') fail(b, "unpaired surrogate in \\u escape");
          pos_ += 2;
          const std::uint32_t lo = hex4();
          if (lo < 0xDC00 || lo > 0xDFFF) fail(b, "unpaired surrogate in \\u escape");
          cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          fail(b, "unpaired surrogate in \\u escape");
        }
        text::encode(cp, out);
        break;
      }
      default: throw ParseError(b, pos_, std::string("unknown escape sequence '\\") + e + "'");
    }
  }

  void template_text() {
    const auto b = pos_;
    std::string out;
    while (true) {
      if (at_end()) throw ParseError(b, pos_, "unterminated template string");
      const char c = peek();
      if (c == '`' || (c == '$' && peek(1) == '{')) {
        emit(TokenKind::TemplateText, b);
        out_.string_index.back() = static_cast<std::uint32_t>(out_.strings.size());
        out_.strings.push_back(std::move(out));
        if (c == '`') return op(TokenKind::TemplateEnd, 1);
        interp_.push_back(0);
        return op(TokenKind::InterpStart, 2);
      }
      if (c == '\\') {
        escape(out);
      } else {
        out += c;
        ++pos_;
      }
    }
  }

  void string(char quote) {
    const auto b = pos_++;
    std::string out;
    while (true) {
      if (at_end()) throw ParseError(b, pos_, "unterminated string");
      const char c = peek();
      if (c == quote) break;
      if (c == '\\') {
        escape(out);
      } else {
        out += c;
        ++pos_;
      }
    }
    ++pos_;
    emit(TokenKind::String, b);
    out_.string_index.back() = static_cast<std::uint32_t>(out_.strings.size());
    out_.strings.push_back(std::move(out));
  }
};

}  // namespace

Tokens tokenize(std::string_view source) { return Lexer(source).run(); }

}  // namespace mbs
