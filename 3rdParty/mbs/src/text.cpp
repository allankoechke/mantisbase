#include "text.hpp"

#include "unicode_case.hpp"

#include <algorithm>
#include <clocale>
#include <cmath>
#include <cstdlib>
#if defined(__APPLE__)
#include <xlocale.h>
#elif defined(__unix__)
#include <locale.h>
#endif
#include <iterator>
#include <locale>
#include <sstream>
#include <vector>

namespace mbs::text {

Unit decode(std::string_view s, std::size_t pos) {
  const auto b0 = static_cast<unsigned char>(s[pos]);
  if (b0 < 0x80) return {b0, 1, true};
  std::size_t len = 0;
  std::uint32_t cp = 0;
  std::uint32_t min = 0;
  if ((b0 & 0xE0) == 0xC0) {
    len = 2; cp = b0 & 0x1F; min = 0x80;
  } else if ((b0 & 0xF0) == 0xE0) {
    len = 3; cp = b0 & 0x0F; min = 0x800;
  } else if ((b0 & 0xF8) == 0xF0) {
    len = 4; cp = b0 & 0x07; min = 0x10000;
  } else {
    return {b0, 1, false};
  }
  if (pos + len > s.size()) return {b0, 1, false};
  for (std::size_t i = 1; i < len; ++i) {
    const auto b = static_cast<unsigned char>(s[pos + i]);
    if ((b & 0xC0) != 0x80) return {b0, 1, false};
    cp = (cp << 6) | (b & 0x3F);
  }
  if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return {b0, 1, false};
  return {cp, len, true};
}

void encode(std::uint32_t cp, std::string& out) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::size_t length(std::string_view s) { return index_of(s, s.size()); }

std::size_t offset_of(std::string_view s, std::size_t index) {
  std::size_t pos = 0;
  while (index > 0 && pos < s.size()) {
    pos += decode(s, pos).len;
    --index;
  }
  return pos;
}

std::size_t index_of(std::string_view s, std::size_t offset) {
  std::size_t pos = 0;
  std::size_t n = 0;
  while (pos < offset && pos < s.size()) {
    pos += decode(s, pos).len;
    ++n;
  }
  return n;
}

std::string slice(std::string_view s, std::size_t from, std::size_t to) {
  if (to <= from) return {};
  const std::size_t a = offset_of(s, from);
  const std::size_t b = a + offset_of(s.substr(a), to - from);
  return std::string(s.substr(a, b - a));
}

namespace {

template <std::size_t N>
std::uint32_t map_case(const unicode::CaseRun (&runs)[N], std::uint32_t cp) {
  const auto* it = std::upper_bound(std::begin(runs), std::end(runs), cp,
                                    [](std::uint32_t v, const unicode::CaseRun& r) { return v < r.first; });
  if (it == std::begin(runs)) return cp;
  --it;
  if (cp > it->last || (cp - it->first) % it->step != 0) return cp;
  return static_cast<std::uint32_t>(static_cast<std::int64_t>(cp) + it->delta);
}

std::string convert(std::string_view s, bool upper) {
  std::string out;
  out.reserve(s.size());
  for (std::size_t pos = 0; pos < s.size();) {
    const Unit u = decode(s, pos);
    if (!u.valid) {
      out.push_back(s[pos]);
    } else if (u.cp < 0x80) {
      char c = static_cast<char>(u.cp);
      if (upper && c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
      if (!upper && c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
      out.push_back(c);
    } else {
      encode(upper ? map_case(unicode::kUpper, u.cp) : map_case(unicode::kLower, u.cp), out);
    }
    pos += u.len;
  }
  return out;
}

}  // namespace

std::string to_lower(std::string_view s) { return convert(s, false); }
std::string to_upper(std::string_view s) { return convert(s, true); }

bool is_unicode_space(std::uint32_t cp) {
  if (cp < 0x80) return is_space(static_cast<char>(cp));
  return cp == 0x85 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 ||
         cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000 || cp == 0xFEFF;
}

std::string_view trim(std::string_view s, bool start, bool end) {
  std::size_t a = 0;
  if (start) {
    while (a < s.size()) {
      const Unit u = decode(s, a);
      if (!u.valid || !is_unicode_space(u.cp)) break;
      a += u.len;
    }
  }
  std::size_t b = s.size();
  if (end) {
    std::size_t last = a;
    for (std::size_t pos = a; pos < s.size();) {
      const Unit u = decode(s, pos);
      pos += u.len;
      if (!u.valid || !is_unicode_space(u.cp)) last = pos;
    }
    b = last;
  }
  return s.substr(a, b - a);
}

// Knuth-Morris-Pratt keeps the search linear for adversarial inputs.
Searcher::Searcher(std::string_view needle) : needle_(needle) {
  if (needle.size() < 2) return;
  fail_.assign(needle.size(), 0);
  for (std::size_t i = 1, k = 0; i < needle.size(); ++i) {
    while (k > 0 && needle[i] != needle[k]) k = fail_[k - 1];
    if (needle[i] == needle[k]) ++k;
    fail_[i] = k;
  }
}

std::size_t Searcher::find(std::string_view h, std::size_t from) const {
  const std::string_view n = needle_;
  if (from > h.size()) return std::string_view::npos;
  if (n.empty()) return from;
  if (n.size() > h.size() - from) return std::string_view::npos;
  if (n.size() == 1) return h.find(n[0], from);
  for (std::size_t i = from, k = 0; i < h.size(); ++i) {
    while (k > 0 && h[i] != n[k]) k = fail_[k - 1];
    if (h[i] == n[k]) ++k;
    if (k == n.size()) return i + 1 - k;
  }
  return std::string_view::npos;
}

std::size_t find(std::string_view h, std::string_view n, std::size_t from) {
  return Searcher(n).find(h, from);
}

bool parse_double(std::string_view s, double& out) {
  if (s.empty()) return false;
#if defined(_WIN32)
  static const _locale_t c_locale = _create_locale(LC_NUMERIC, "C");
  const std::string buf(s);
  char* end = nullptr;
  out = _strtod_l(buf.c_str(), &end, c_locale);
  return end == buf.c_str() + buf.size() && std::isfinite(out);
#elif defined(__unix__) || defined(__APPLE__)
  static const locale_t c_locale = newlocale(LC_NUMERIC_MASK, "C", static_cast<locale_t>(nullptr));
  const std::string buf(s);
  char* end = nullptr;
  out = strtod_l(buf.c_str(), &end, c_locale);
  return end == buf.c_str() + buf.size() && std::isfinite(out);
#else
  std::istringstream in{std::string(s)};
  in.imbue(std::locale::classic());
  in >> out;
  return !in.fail() && in.peek() == std::char_traits<char>::eof() && std::isfinite(out);
#endif
}

std::string format_double(double d) {
  std::ostringstream os;
  os.imbue(std::locale::classic());
  os.precision(15);
  os << d;
  std::string s = os.str();
  double back = 0;
  if (!parse_double(s, back) || back != d) {
    std::ostringstream os2;
    os2.imbue(std::locale::classic());
    os2.precision(17);
    os2 << d;
    s = os2.str();
  }
  return s;
}

}  // namespace mbs::text
