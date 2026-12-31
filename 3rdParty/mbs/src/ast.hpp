#pragma once

#include <cstdint>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace mbs::ast {

enum class BinOp : std::uint8_t {
  Add, Sub, Mul, Div, Mod, Pow,
  Eq, Ne, Lt, Le, Gt, Ge,
  And, Or, NullCoalesce, In, NotIn,
};

enum class UnOp : std::uint8_t { Not, Neg };

struct Span {
  std::uint32_t begin{0};
  std::uint32_t end{0};
};

struct Expr;
using ExprPtr = std::unique_ptr<Expr>;

struct Segment {
  enum class Kind : std::uint8_t { Member, Method, Index };
  Kind kind{Kind::Member};
  std::int32_t builtin{-1};  // resolved built-in id, or -1 for custom
  Span span;
  std::string name;
  std::vector<ExprPtr> args;  // Method args, or the single Index key
};

struct Expr {
  enum class Kind : std::uint8_t { Literal, Unary, Binary, Ternary, Chain, Array, Object, ContextVar, Call, Local, Let, Lambda, Template };

  Kind kind{Kind::Literal};
  std::uint8_t op{0};
  bool folded{false};
  std::uint16_t height{1};
  std::int32_t slot{-1};  // Local/Let/Lambda slot, or Call built-in id
  Span span;

  nlohmann::json literal;
  std::string name;  // ContextVar
  // Unary: [child]; Binary: [l, r]; Ternary: [c, t, e]; Chain: [base]; Array/Object: elements
  std::vector<ExprPtr> kids;
  std::vector<Segment> segments;  // Chain
  std::vector<std::string> keys;  // Object
  std::vector<ExprPtr> key_exprs;  // Object computed keys (null for static keys)

  BinOp bin() const { return static_cast<BinOp>(op); }
  UnOp un() const { return static_cast<UnOp>(op); }
};

}  // namespace mbs::ast
