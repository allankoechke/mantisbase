#include <iostream>
#include <mbs/script.hpp>
#include <mbs/sql.hpp>

#include <nlohmann/json.hpp>

using nlohmann::json;

int main() {
  const json ctx = {{"pi", 3.14}, {"auth", {{"id", "u1"}, {"roles", {"reader", "editor"}}}}};

  auto r = mbs::eval_val("1 + 1 + @pi", ctx);
  std::cout << "1 + 1 + @pi = " << std::get<mbs::EvalOk>(r).value << "\n";

  mbs::Options options;
  options.strict = true;
  mbs::Script script(options);
  auto rule = script.compile("@auth.id != null && @auth.roles.any(r => r == 'editor')");
  std::cout << rule.source() << " = " << std::boolalpha << script.eval_true(rule, ctx).value << "\n";

  for (const auto& d : script.check("auth.id == 'u1'")) {
    std::cout << d.code << ": " << d.message << "\n";
  }

  mbs::SqlOptions sql;
  sql.columns = {{"r.price", "price"}};
  auto q = std::get<mbs::SqlQuery>(mbs::to_sql("@r.price > 10", sql));
  std::cout << "WHERE " << q.where << "\n";
  return 0;
}
