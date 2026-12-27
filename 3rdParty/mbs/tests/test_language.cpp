#include "helpers.hpp"

#include <mbs/sql.hpp>

using namespace th;

TEST_CASE("let bindings", "[lang]") {
  REQUIRE(val("let x = 2; x * x") == 4);
  REQUIRE(val("let x = 1; let y = x + 1; x + y") == 3);
  REQUIRE(val("let o = {a: [1, 2]}; o.a[1]") == 2);
  REQUIRE(val("let o = @o; o.a", {{"o", {{"a", 5}}}}) == 5);
  REQUIRE(val("[let x = 1; x, let x = 2; x]") == json::array({1, 2}));
  REQUIRE(has(err("let x = 1; let x = 2; x"), "already defined"));
  REQUIRE(has(err("[let x = 1; x, x]"), "bare identifiers"));
}

TEST_CASE("collection methods", "[lang]") {
  const json ctx = {{"items", json::array({{{"p", 5}}, {{"p", 15}}, {{"p", 25}}})}};
  REQUIRE(val("@items.any(i => i.p > 20)", ctx) == true);
  REQUIRE(val("@items.all(i => i.p > 10)", ctx) == false);
  REQUIRE(val("@items.filter(i => i.p > 10).map(i => i.p)", ctx) == json::array({15, 25}));
  REQUIRE(val("@items.count()", ctx) == 3);
  REQUIRE(val("@items.count(i => i.p < 20)", ctx) == 2);
  REQUIRE(val("@items.find(i => i.p > 10).p", ctx) == 15);
  REQUIRE(val("@items.find(i => i.p > 100)", ctx).is_null());
  REQUIRE(val("[[1, 2], [3]].map(a => a.map(b => b * 2))") == json::parse("[[2,4],[6]]"));
  REQUIRE(val("[1, 2, 3].sum()") == 6);
  REQUIRE(val("[3, 1, 2].min()") == 1);
  REQUIRE(val("[3, 1, 2].max()") == 3);
  REQUIRE(val("['a', 1].join('-')") == "a-1");
  REQUIRE(val("[1].concat([2])") == json::array({1, 2}));
  REQUIRE(val("[1, 2].indexOf(2)") == 1);
  REQUIRE(val("[1, 2].first()") == 1);
  REQUIRE(val("[1, 2].last()") == 2);
  REQUIRE(has(err("[1].map(2)"), "expects a lambda"));
  REQUIRE(has(err("[1].has(x => x)"), "lambdas are only allowed"));
}

TEST_CASE("conversion, math and globals", "[lang]") {
  REQUIRE(val("12.toString()") == "12");
  REQUIRE(val("' 3.5 '.toNumber()") == 3.5);
  REQUIRE(val("'0x10'.toNumber()").is_null());
  REQUIRE(val("'42px'.parseInt()") == 42);
  REQUIRE(val("'ff'.parseInt(16)") == 255);
  REQUIRE(val("(-3).abs()") == 3);
  REQUIRE(val("floor(2.7) + ceil(2.1) + round(2.5)") == 8);
  REQUIRE(val("max(1, 5, 3)") == 5);
  REQUIRE(val("min([4, 2])") == 2);
}

TEST_CASE("more string methods and templates", "[lang]") {
  REQUIRE(val("'a.b.c'.replaceAll('.', '/')") == "a/b/c");
  REQUIRE(val("'7'.padStart(3, '0')") == "007");
  REQUIRE(val("'a'.padEnd(4, 'xy')") == "axyx");
  REQUIRE(val("' a '.trimStart()") == "a ");
  REQUIRE(val("' a '.trimEnd()") == " a");
  REQUIRE(val("`Hi ${@name}, ${1 + 1}!`", {{"name", "Ann"}}) == "Hi Ann, 2!");
  REQUIRE(val("`${ {a: `x${1}`}.a }`") == "x1");
  REQUIRE(has(err("`abc"), "unterminated"));
  REQUIRE(has(err("'a'.padStart(10000000)"), "limit"));
}

TEST_CASE("dates", "[lang]") {
  mbs::Options o;
  o.clock = [] { return std::int64_t{1000}; };
  const mbs::Script s(o);
  REQUIRE(val(s, "now() + seconds(2)") == 3000);
  REQUIRE(val("parseDate('1970-01-02')") == val("days(1)"));
  REQUIRE(val("parseDate('2024-02-29T12:30:15.250+02:00').formatDate()") == "2024-02-29T10:30:15.250Z");
  REQUIRE(val("parseDate('2023-02-29')").is_null());
  REQUIRE(val("formatDate(-1)") == "1969-12-31T23:59:59.999Z");
  REQUIRE(val("weeks(1) == hours(168) && minutes(1) == 60000") == true);
}

TEST_CASE("CIDR and glob matching", "[lang]") {
  REQUIRE(val("'10.1.2.3'.inCidr('10.0.0.0/8')") == true);
  REQUIRE(val("'11.1.2.3'.inCidr('10.0.0.0/8')") == false);
  REQUIRE(val("'::ffff:10.0.0.1'.inCidr('10.0.0.0/8')") == true);
  REQUIRE(val("'2001:db8::1'.inCidr('2001:db8::/32')") == true);
  REQUIRE(val("'2001:db9::1'.inCidr('2001:db8::/32')") == false);
  REQUIRE(val("'nope'.inCidr('10.0.0.0/8')").is_null());
  REQUIRE(val("'admin@example.com'.matches('*@example.com')") == true);
  REQUIRE(val("'abc'.matches('a?c')") == true);
  REQUIRE(val("'abc'.matches('a?')") == false);
  REQUIRE(val("''.matches('*')") == true);
}

TEST_CASE("syntax conveniences", "[lang]") {
  REQUIRE(val("3 not in [1, 2]") == true);
  REQUIRE(val("[1, 2,]") == json::array({1, 2}));
  REQUIRE(val("{a: 1,}") == json{{"a", 1}});
  REQUIRE(val("max(1, 2,)") == 2);
  REQUIRE(val("{[@k]: 1}", {{"k", "x"}}) == json{{"x", 1}});
  REQUIRE(has(err("1 /* open"), "unterminated comment"));
}

TEST_CASE("SQL translation", "[sql]") {
  mbs::SqlOptions o;
  o.columns = {{"r.price", "price"}, {"r.name", "name"}, {"r.owner", "owner_id"}};
  o.params = {{"auth", {{"id", "u1"}}}};
  auto q = std::get<mbs::SqlQuery>(mbs::to_sql("@r.price > 10 && @r.owner == @auth.id", o));
  REQUIRE(q.where == "((\"price\" > ?) AND (\"owner_id\" = ?))");
  REQUIRE(q.bindings == std::vector<json>{10, "u1"});

  o.dialect = mbs::SqlDialect::Postgres;
  q = std::get<mbs::SqlQuery>(mbs::to_sql("@r.name in ['a', 'b'] || @r.owner == null", o));
  REQUIRE(q.where == "((\"name\" IN ($1, $2)) OR (\"owner_id\" IS NULL))");

  q = std::get<mbs::SqlQuery>(mbs::to_sql("@r.name.endsWith('x')", o));
  REQUIRE(q.where == "(RIGHT(\"name\", 1) = $1)");
  REQUIRE(std::holds_alternative<mbs::EvalErr>(mbs::to_sql("@r.missing == 1", o)));
  REQUIRE(std::holds_alternative<mbs::EvalErr>(mbs::to_sql("@r.name.split(',')", o)));
}
