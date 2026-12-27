#pragma once

#include "evaluator.hpp"

#include <string_view>

namespace mbs {

using Args = std::vector<Value>;
using BuiltinFn = json (*)(EvalCtx& ctx, const json& self, const Args& args);

struct Builtin {
  const char* name;
  int min_args;
  int max_args;
  BuiltinFn fn;  // null for lambda-taking collection methods
  const char* receiver;
  const char* returns;
  const char* params;
  const char* doc;

  bool takes_lambda() const { return fn == nullptr; }
};

const std::vector<Builtin>& builtins();
int find_builtin(std::string_view name);

/// Free functions. When `method` >= 0 the first argument is the receiver.
struct Global {
  const char* name;
  int min_args;
  int max_args;
  int method;
  BuiltinFn fn;
  const char* returns;
  const char* params;
  const char* doc;
};

const std::vector<Global>& globals();
int find_global(std::string_view name);

std::string stringify(EvalCtx& ctx, const json& v);
std::int64_t now_ms(EvalCtx& ctx);

}  // namespace mbs
