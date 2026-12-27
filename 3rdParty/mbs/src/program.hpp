#pragma once

#include "../include/mbs/script.hpp"

namespace mbs {

struct CustomMethod {
  FunctionDef fn;
  FunctionSpec spec;
};

struct CustomGlobal {
  GlobalFunctionDef fn;
  FunctionSpec spec;
};

struct ScriptState {
  Options options;
  std::unordered_map<std::string, CustomMethod> methods;
  std::unordered_map<std::string, CustomGlobal> globals;
  std::uint64_t id{0};

  bool enabled(const std::string& name) const { return options.disabled.empty() || !options.disabled.count(name); }
};

}  // namespace mbs
