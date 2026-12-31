#include <mbs/script.hpp>
#include <mbs/sql.hpp>

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
  static const nlohmann::json ctx = nlohmann::json::parse(R"({
    "a": 1, "b": "text", "c": [1, 2, {"d": true}], "e": {"f": null}, "g": -2.5
  })");
  static const mbs::Script script = [] {
    mbs::Options o;
    o.max_source_length = 4096;
    o.max_memory = 1 << 20;
    o.max_work = 100000;
    o.clock = [] { return std::int64_t{0}; };
    return mbs::Script(o);
  }();
  static const mbs::Script strict = [] {
    mbs::Options o = script.options();
    o.strict = true;
    return mbs::Script(o);
  }();
  static const mbs::SqlOptions sql = [] {
    mbs::SqlOptions o;
    o.columns = {{"a", "a"}, {"b", "b"}};
    return o;
  }();

  const std::string_view src(reinterpret_cast<const char*>(data), size);
  script.eval_val(src, ctx);
  strict.eval_true(src, ctx);
  script.check(src, nlohmann::json{{"a", "number"}, {"b", "string"}});
  mbs::to_sql(src, sql);
  return 0;
}
