#pragma once

#include "../include/mbs/script.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace mbs {

struct ParseError : std::runtime_error {
  std::size_t begin;
  std::size_t end;
  ParseError(std::size_t b, std::size_t e, std::string msg)
      : std::runtime_error(std::move(msg)), begin(b), end(e) {}
};

SourceLocation locate(std::string_view source, std::size_t offset);

enum class TokenKind : std::uint8_t {
  End, Ident, AtIdent, Number, String,
  True, False, Null, In,
  Plus, Minus, Star, Slash, Percent, Caret,
  Bang, EqEq, Ne, Lt, Le, Gt, Ge, AndAnd, OrOr,
  LParen, RParen, LBracket, RBracket, LBrace, RBrace,
  Comma, Dot, Colon, QuestionQuestion, Question,
  Assign, Semicolon, Arrow, TemplateStart, TemplateText, InterpStart, InterpEnd, TemplateEnd,
};

struct Token {
  TokenKind kind{TokenKind::End};
  std::uint32_t begin{0};
  std::uint32_t end{0};
};

struct Tokens {
  std::string_view source;
  std::vector<Token> items;
  // Decoded string literals, indexed in order of appearance.
  std::vector<std::string> strings;
  std::vector<std::uint32_t> string_index;  // parallel to items

  std::string_view text(const Token& t) const { return source.substr(t.begin, t.end - t.begin); }
};

Tokens tokenize(std::string_view source);

}  // namespace mbs
