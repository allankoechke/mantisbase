#include "helpers.hpp"

using namespace th;

namespace {
mbs::Script strict_script() {
  mbs::Options o;
  o.strict = true;
  return mbs::Script(o);
}
}  // namespace

TEST_CASE("strict mode", "[api]") {
  const auto s = strict_script();
  REQUIRE(has(err(s, "'a' + 1"), "arithmetic"));
  REQUIRE(has(err(s, "!(@x > 3)", {{"x", "abc"}}), "comparison"));
  REQUIRE(has(err(s, "1 / 0"), "division by zero"));
  REQUIRE(val(s, "@a.id == @b.id") == false);
  REQUIRE(val(s, "@a.id == null") == true);
  REQUIRE(val(s, "null == @a.id") == true);
  REQUIRE(val(s, "@a ?? 1") == 1);
  REQUIRE_FALSE(s.eval_true("'yes'", json::object()).ok);
  REQUIRE(s.eval_true("1 < 2", json::object()).value);
}

TEST_CASE("disabled built-ins", "[api]") {
  mbs::Options o;
  o.disabled = {"split", "string_repeat"};
  const mbs::Script s(o);
  REQUIRE(has(err(s, "'a'.split(',')"), "disabled"));
  REQUIRE(val(s, "'a' * 3").is_null());
}

TEST_CASE("compile results and error spans", "[api]") {
  const mbs::Script s;
  auto bad = s.try_compile("@a.nope()");
  const auto& e = std::get<mbs::EvalErr>(bad);
  REQUIRE(e.span->begin == 3);
  REQUIRE(e.span->end == 7);
  try {
    s.compile("1 +");
    FAIL("expected throw");
  } catch (const mbs::Error& ex) {
    REQUIRE(ex.info().loc->column == 4);
  }
  REQUIRE(s.test("1 + 1").ok);
  REQUIRE_FALSE(s.test("1 +").ok);

  auto c = s.compile("@auth.id == @req.body['owner'] && @list[@i]");
  REQUIRE(c.source() == "@auth.id == @req.body['owner'] && @list[@i]");
  REQUIRE(c.paths() == std::vector<std::string>{"auth.id", "i", "list", "req.body.owner"});

  const mbs::Script other;
  REQUIRE(std::holds_alternative<mbs::EvalErr>(other.eval_val(c, json::object())));
}

TEST_CASE("custom function specs", "[api]") {
  mbs::Script s;
  auto id = [](const json& t, const std::vector<json>&) { return t; };
  REQUIRE_THROWS_AS(s.register_function("size", id), std::invalid_argument);
  REQUIRE_THROWS_AS(s.register_function("bad name", id), std::invalid_argument);
  REQUIRE_THROWS_AS(s.register_function("none", nullptr), std::invalid_argument);

  mbs::FunctionSpec spec;
  spec.min_args = spec.max_args = 1;
  spec.receiver_type = "number";
  spec.arg_types = {"number"};
  s.register_function("plus", [](const json& t, const std::vector<json>& a) { return t.get<int>() + a[0].get<int>(); },
                      spec);
  REQUIRE(val(s, "1.plus(2)") == 3);
  REQUIRE(val(s, "'a'.plus(2)").is_null());
  REQUIRE(has(err(s, "1.plus()"), "expects 1 argument"));

  s.register_global("answer", [](const std::vector<json>&) -> json { return 42; });
  REQUIRE(val(s, "answer()") == 42);
  REQUIRE(has(err(s, "nope()"), "unknown function"));

  s.register_function("boom", [](const json&, const std::vector<json>&) -> json { throw 1; });
  REQUIRE(has(err(s, "1.boom()"), "unknown error"));
}

TEST_CASE("lazy context and tracing", "[api]") {
  mbs::Options o;
  o.fold_constants = false;
  const mbs::Script s(o);
  auto c = s.compile("@a + @a + (@missing ?? 0)");
  int calls = 0;
  mbs::ContextResolver r = [&](std::string_view name) -> std::optional<json> {
    ++calls;
    if (name == "a") return json(2);
    return std::nullopt;
  };
  REQUIRE(std::get<mbs::EvalOk>(s.eval_val(c, r)).value == 4);
  REQUIRE(calls == 2);
  REQUIRE(s.eval_true(c, r).value);

  mbs::Trace trace;
  s.eval_traced(s.compile("1 + 2"), json::object(), trace);
  REQUIRE(trace.size() == 3);
  REQUIRE(trace.back().value == 3);
}
