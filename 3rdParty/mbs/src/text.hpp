#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mbs::text {

constexpr bool is_digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
constexpr bool is_ident_start(char c) { return is_alpha(c) || c == '_'; }
constexpr bool is_ident(char c) { return is_ident_start(c) || is_digit(c); }
constexpr bool is_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

/// One decoded unit. Invalid bytes have length 1 and valid == false.
struct Unit {
  std::uint32_t cp{0};
  std::size_t len{1};
  bool valid{true};
};

Unit decode(std::string_view s, std::size_t pos);
void encode(std::uint32_t cp, std::string& out);
std::size_t length(std::string_view s);
/// Byte offset of the code point at `index`, clamped to s.size().
std::size_t offset_of(std::string_view s, std::size_t index);
/// Code point index of the byte offset `offset`.
std::size_t index_of(std::string_view s, std::size_t offset);
std::string slice(std::string_view s, std::size_t from, std::size_t to);

std::string to_lower(std::string_view s);
std::string to_upper(std::string_view s);
bool is_unicode_space(std::uint32_t cp);
std::string_view trim(std::string_view s, bool start, bool end);

/// Linear-time substring search. Returns npos when absent.
std::size_t find(std::string_view haystack, std::string_view needle, std::size_t from = 0);

class Searcher {
 public:
  explicit Searcher(std::string_view needle);
  std::size_t find(std::string_view haystack, std::size_t from = 0) const;

 private:
  std::string_view needle_;
  std::vector<std::size_t> fail_;
};

/// Locale-independent decimal parsing.
bool parse_double(std::string_view s, double& out);
std::string format_double(double d);

}  // namespace mbs::text
