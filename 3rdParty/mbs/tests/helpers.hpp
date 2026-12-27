#pragma once

#include <catch2/catch_test_macros.hpp>
#include <mbs/script.hpp>

#include <string>

namespace th {

using nlohmann::json;

inline json val(std::string_view src, const json& ctx = json::object()) {
  auto r = mbs::eval_val(src, ctx);
  if (auto* e = std::get_if<mbs::EvalErr>(&r)) FAIL(src << ": " << e->error);
  return std::get<mbs::EvalOk>(r).value;
}

inline std::string err(std::string_view src, const json& ctx = json::object()) {
  auto r = mbs::eval_val(src, ctx);
  auto* e = std::get_if<mbs::EvalErr>(&r);
  if (!e) FAIL(src << ": expected an error");
  return e->error;
}

inline json val(const mbs::Script& s, std::string_view src, const json& ctx = json::object()) {
  auto r = s.eval_val(src, ctx);
  if (auto* e = std::get_if<mbs::EvalErr>(&r)) FAIL(src << ": " << e->error);
  return std::get<mbs::EvalOk>(r).value;
}

inline std::string err(const mbs::Script& s, std::string_view src, const json& ctx = json::object()) {
  auto r = s.eval_val(src, ctx);
  auto* e = std::get_if<mbs::EvalErr>(&r);
  if (!e) FAIL(src << ": expected an error");
  return e->error;
}

inline bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

inline std::string repeat(const std::string& s, int n) {
  std::string out;
  for (int i = 0; i < n; ++i) out += s;
  return out;
}

}  // namespace th
