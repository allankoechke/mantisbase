#include "helpers.hpp"

using namespace th;

namespace {

const json schema = json::parse(R"({
  "auth": {"fields": {
    "id": "string",
    "type": {"type": "string", "nullable": false},
    "user": {"type": "object", "open": true, "fields": {"role": "string"}},
    "roles": {"items": "string"}
  }},
  "req": {"fields": {"body": {"type": "object", "open": true}}}
})");

std::optional<mbs::Diagnostic> find(const std::vector<mbs::Diagnostic>& ds, const std::string& code) {
  for (const auto& d : ds)
    if (d.code == code) return d;
  return std::nullopt;
}

}  // namespace

TEST_CASE("check reports errors with fixes", "[check]") {
  const mbs::Script s;
  auto d = find(s.check("auth.id == 'x'", schema), "bare-identifier");
  REQUIRE(d);
  REQUIRE(d->fix->replacement == "@auth");

  d = find(s.check("@auth.id === 'x'", schema), "strict-equality");
  REQUIRE(d);
  REQUIRE(d->fix->replacement == "==");

  d = find(s.check("@aut.id", schema), "unknown-variable");
  REQUIRE(d);
  REQUIRE(d->fix->replacement == "@auth");

  d = find(s.check("@auth.usr", schema), "unknown-field");
  REQUIRE(d);
  REQUIRE(d->fix->replacement == "user");

  d = find(s.check("'a'.toUppercase()", schema), "unknown-method");
  REQUIRE(d);
  REQUIRE(d->fix->replacement == "toUpperCase");

  REQUIRE(find(s.check("'a'.size(1)"), "arity"));
  REQUIRE(find(s.check("maxx(1)"), "unknown-function"));
  REQUIRE(find(s.check("1 +"), "syntax"));
  REQUIRE(find(s.check("[1].map(1)"), "lambda"));
}

TEST_CASE("check accepts valid rules and open objects", "[check]") {
  const mbs::Script s;
  REQUIRE(s.check("@auth.type == 'user' && @req.body.anything == 1", schema).empty());
  REQUIRE(s.check("@auth.user.custom == 1", schema).empty());
  REQUIRE(s.check("@auth.roles.any(r => r.startsWith('a'))", schema).empty());
}

TEST_CASE("check warnings", "[check]") {
  const mbs::Script s;
  REQUIRE(find(s.check("@auth.id == @req.body.owner", schema), "nullable-equality"));
  mbs::Options strict;
  strict.strict = true;
  REQUIRE_FALSE(find(mbs::Script(strict).check("@auth.id == @req.body.owner", schema), "nullable-equality"));
  REQUIRE(find(s.check("@auth.id != 'x'", schema), "nullable-inequality"));
  REQUIRE(find(s.check("!(@req.body.n > 3)", schema), "negated-nullable"));
  REQUIRE(find(s.check("false && @auth.id", schema), "unreachable"));
  REQUIRE(find(s.check("true ? 1 : 2"), "constant-condition"));
  REQUIRE(find(s.check("@auth.id > 3", schema), "type-mismatch"));
  REQUIRE(find(s.check("@auth.id.sum()", schema), "type-mismatch"));

  mbs::CheckOptions o;
  o.schema = schema;
  o.expect_boolean = true;
  REQUIRE(find(s.check("@auth.id", o), "non-boolean-result"));
}

TEST_CASE("catalog lists built-ins and custom functions", "[check]") {
  mbs::Options o;
  o.disabled = {"split"};
  mbs::Script s(o);
  mbs::FunctionSpec spec;
  spec.doc = "Custom";
  s.register_global("hello", [](const std::vector<json>&) -> json { return "hi"; }, spec);
  const auto cat = s.catalog();
  auto has_entry = [&](const std::string& n, bool m) {
    for (const auto& e : cat)
      if (e.name == n && e.method == m) return true;
    return false;
  };
  REQUIRE(has_entry("contains", true));
  REQUIRE(has_entry("now", false));
  REQUIRE(has_entry("hello", false));
  REQUIRE_FALSE(has_entry("split", true));
}
