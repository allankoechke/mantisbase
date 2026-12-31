#include "helpers.hpp"

#include "../src/lexer.hpp"

#include <fstream>

using namespace th;

TEST_CASE("highlighting fixtures match the lexer", "[fixtures]") {
  std::ifstream in(MBS_SOURCE_DIR "/tooling/fixtures.json");
  REQUIRE(in.good());
  const json fixtures = json::parse(in);
  for (const auto& f : fixtures) {
    const std::string src = f["source"];
    INFO(src);
    REQUIRE(mbs::test(src).ok);
    const auto tokens = mbs::tokenize(src);
    std::vector<std::string> expected;
    for (const auto& t : f["tokens"]) {
      const std::string kind = t[0];
      if (kind == "comment" || (kind == "string" && src.find('`') != std::string::npos)) continue;
      expected.push_back(t[1]);
    }
    std::vector<std::string> actual;
    for (const auto& t : tokens.items) {
      if (t.kind == mbs::TokenKind::End || t.kind == mbs::TokenKind::TemplateStart ||
          t.kind == mbs::TokenKind::TemplateText || t.kind == mbs::TokenKind::TemplateEnd)
        continue;
      actual.emplace_back(tokens.text(t));
    }
    REQUIRE(actual == expected);
  }
}
