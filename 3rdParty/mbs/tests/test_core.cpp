#include "helpers.hpp"

#include <clocale>
#include <cstdint>
#include <limits>

using namespace th;

TEST_CASE("validation continues after index segments", "[core]") {
  REQUIRE(has(err("@a[0].nope()"), "unknown method"));
  REQUIRE(has(err("@a[0].size(1, 2)"), "size()"));
  REQUIRE(has(err("@a[0][@b.nope()]"), "unknown method"));
}

TEST_CASE("operator chains respect the depth limit", "[core]") {
  REQUIRE_FALSE(mbs::test("1" + repeat("+1", 1000)).ok);
  REQUIRE_FALSE(mbs::test(repeat("1^", 1000) + "1").ok);
  REQUIRE_FALSE(mbs::test(repeat("true ? 1 : ", 1000) + "1").ok);
  REQUIRE(mbs::test(repeat("(", 200) + "1" + repeat(")", 200)).ok);
  REQUIRE(val("1" + repeat("+1", 200)) == 201);
}

TEST_CASE("lexer handles escapes, keywords and number syntax", "[core]") {
  REQUIRE(val(R"('\u0041\u00e9\ud83d\ude00\/\b\f')") == "A\xc3\xa9\xf0\x9f\x98\x80/\b\f");
  REQUIRE(has(err(R"('\q')"), "unknown escape"));
  REQUIRE(has(err(R"('\ud800')"), "surrogate"));
  REQUIRE(val("1.type()") == "number");
  REQUIRE(val(".5") == 0.5);
  REQUIRE(val("1e-320").get<double>() > 0);
  REQUIRE(val("1e-400") == 0.0);
  REQUIRE(val("{in: 1, null: 2}.in") == 1);
  REQUIRE(val("@in", {{"in", 3}}) == 3);
  REQUIRE(val(std::string("1 // a\0b\n + 2", 13)) == 3);
  REQUIRE(val(std::string("'a\0b'", 5)).get<std::string>().size() == 3);
}

TEST_CASE("number parsing ignores the process locale", "[core]") {
  const char* prev = std::setlocale(LC_ALL, nullptr);
  const std::string saved = prev ? prev : "C";
  if (std::setlocale(LC_ALL, "de_DE.UTF-8") || std::setlocale(LC_ALL, "de_DE.utf8")) {
    const auto v = val("1.5");
    std::setlocale(LC_ALL, saved.c_str());
    REQUIRE(v == 1.5);
  }
}

TEST_CASE("resource limits", "[core]") {
  REQUIRE(has(err(std::string(70 * 1024, ' ') + "1"), "maximum length"));
  REQUIRE(has(err("('a' * 1048576).replace('a', 'b' * 1048576)"), "limit"));
  REQUIRE(has(err("('a' * 1048576).split('')"), "limit"));
  REQUIRE(has(err("'a' * 4294967296"), "limit"));

  mbs::Options o;
  o.max_memory = 1024;
  REQUIRE(has(err(mbs::Script(o), "'x' * 2000"), "memory"));
  o = mbs::Options{};
  o.max_work = 10;
  REQUIRE(has(err(mbs::Script(o), "@a + @a + @a + @a + @a + @a", {{"a", 1}}), "work"));
  o = mbs::Options{};
  o.max_depth = 8;
  REQUIRE(has(err(mbs::Script(o), "1" + repeat("+1", 20)), "deeply nested"));
}

TEST_CASE("substring search is linear", "[core]") {
  json ctx = {{"h", std::string(500000, 'a')}, {"n", std::string(200000, 'a') + "b"}};
  REQUIRE(val("@h.contains(@n)", ctx) == false);
}

TEST_CASE("strings operate on code points", "[core]") {
  const json ctx = {{"s", "h\xc3\xa9llo"}};
  REQUIRE(val("@s.size()", ctx) == 5);
  REQUIRE(val("@s[1]", ctx) == "\xc3\xa9");
  REQUIRE(val("@s[-4]", ctx) == "\xc3\xa9");
  REQUIRE(val("@s.indexOf('l')", ctx) == 2);
  REQUIRE(val("@s.substring(1, 3)", ctx) == "\xc3\xa9l");
  REQUIRE(val("@s.split('')[1]", ctx) == "\xc3\xa9");
  REQUIRE(val("@s.toUpperCase()", ctx) == "H\xc3\x89LLO");
  REQUIRE(val("'\\u03a3\\u0416'.toLowerCase()") == "\xcf\x83\xd0\xb6");
  REQUIRE(val("'\\u00a0x\\u3000'.trim()") == "x");
  const json bad = {{"s", std::string("a\xff" "b")}};
  REQUIRE(val("@s.size()", bad) == 3);
}

TEST_CASE("integer arithmetic keeps 64-bit precision", "[core]") {
  const json ctx = {{"a", std::int64_t{9007199254740993}}, {"b", std::int64_t{9007199254740992}}};
  REQUIRE(val("@a <= @b", ctx) == false);
  REQUIRE(val("@a + 1", ctx) == std::int64_t{9007199254740994});
  REQUIRE(val("@a > 9007199254740992.0", ctx) == true);
  REQUIRE(val("@a == 9007199254740992.0", ctx) == false);
  REQUIRE(val("7 / 2") == 3.5);
  REQUIRE(val("8 / 2").is_number_integer());
  REQUIRE(val("9223372036854775807 + 1").is_number_float());
  REQUIRE(val("2 ^ 62") == (std::int64_t{1} << 62));
  REQUIRE(val("2 ^ 70").is_number_float());
  const json lo = {{"m", std::numeric_limits<std::int64_t>::min()}};
  REQUIRE(val("@m % -1", lo) == 0);
  REQUIRE(val("-@m", lo).is_number_float());
  REQUIRE(val("@m / -1", lo).is_number_float());
  const json big = {{"u", std::numeric_limits<std::uint64_t>::max()}};
  REQUIRE(val("@u > 1", big) == true);
}

TEST_CASE("built-in cleanup", "[core]") {
  REQUIRE(val("{a: 1}.len()") == 1);
  REQUIRE(val("null.isEmpty()") == true);
  REQUIRE(val("[].isEmpty()") == true);
  REQUIRE(val("'a'.isEmpty()") == false);
  REQUIRE(val("{empty: 5}.empty") == 5);
  REQUIRE(val("'hello'.substring(1, 3)") == "el");
  REQUIRE(val("'hello'.substring(3, 1)") == "el");
  REQUIRE(val("'hello'.substr(1, 3)") == "ell");
  REQUIRE(val("'hello'.substr(-2)") == "lo");
  REQUIRE(val("'hello'.slice(1, -1)") == "ell");
  REQUIRE(val("[1, 2, 3].slice(1)") == json::array({2, 3}));
  REQUIRE(has(err("1 < 2 < 3"), "chained comparisons"));
  REQUIRE(has(err("{a: 1, a: 2}"), "duplicate"));
}

TEST_CASE("borrowed chains and folded constants", "[core]") {
  const json ctx = {{"o", {{"list", json::array({{{"x", 1}}, {{"x", 2}}})}}}};
  REQUIRE(val("@o.list[1].x", ctx) == 2);
  REQUIRE(val("{o: @o}.o.list[0].x", ctx) == 1);
  REQUIRE(val("[{a: [1, 2]}][0].a[1]") == 2);
  REQUIRE(val("[1 + 2, 'a' + 'b']") == json::array({3, "ab"}));
}

TEST_CASE("custom methods do not leak into nested evaluations", "[core]") {
  mbs::Script s;
  s.register_function("inner", [](const json&, const std::vector<json>&) -> json { return 1; });
  s.register_function("outer", [](const json&, const std::vector<json>&) -> json {
    return std::holds_alternative<mbs::EvalErr>(mbs::eval_val("[[1]][0].inner()", json::object()));
  });
  REQUIRE(val(s, "1.outer()") == true);
}
