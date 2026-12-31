#include "builtins.hpp"

#include "text.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>

namespace mbs {

namespace {

const std::string& str(const json& j) { return j.get_ref<const std::string&>(); }
const json& arg(const Args& a, std::size_t i) { return a[i].get(); }

json make_string(EvalCtx& ctx, std::string s) {
  ctx.check_string(s.size());
  return json(std::move(s));
}

bool str_args(EvalCtx& ctx, const json& self, const Args& a) {
  if (!self.is_string()) return false;
  ctx.work(str(self).size() / 8 + 1);
  for (const auto& v : a)
    if (!v.get().is_string()) return false;
  return true;
}

std::int64_t clamp_index(std::int64_t i, std::int64_t len) { return std::clamp<std::int64_t>(i, 0, len); }
std::int64_t rel_index(std::int64_t i, std::int64_t len) {
  return i < 0 ? std::max<std::int64_t>(len + i, 0) : std::min(i, len);
}

json b_has(EvalCtx& ctx, const json& self, const Args& a) {
  const json& x = arg(a, 0);
  if (self.is_object()) {
    if (!x.is_string()) return ctx.invalid("has() expects a string key");
    return self.contains(str(x));
  }
  if (self.is_array()) {
    for (const auto& el : self)
      if (json_equal(ctx, el, x)) return true;
    return false;
  }
  return ctx.invalid("has() expects an array or object");
}

json b_size(EvalCtx& ctx, const json& self, const Args&) {
  if (self.is_string()) {
    ctx.work(str(self).size() / 8 + 1);
    return static_cast<std::int64_t>(text::length(str(self)));
  }
  if (self.is_array() || self.is_object()) return static_cast<std::int64_t>(self.size());
  return ctx.invalid("size() expects a string, array or object");
}

json b_is_empty(EvalCtx& ctx, const json& self, const Args&) {
  if (self.is_null()) return true;
  if (self.is_string()) return str(self).empty();
  if (self.is_array() || self.is_object()) return self.empty();
  return ctx.invalid("isEmpty() expects a string, array, object or null");
}

json b_type(EvalCtx&, const json& self, const Args&) { return std::string(type_name(self)); }

json b_contains(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("contains() expects strings");
  return text::find(str(self), str(arg(a, 0))) != std::string_view::npos;
}

json b_starts(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("startsWith() expects strings");
  const std::string_view s = str(self), p = str(arg(a, 0));
  return s.substr(0, p.size()) == p;
}

json b_ends(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("endsWith() expects strings");
  const std::string_view s = str(self), p = str(arg(a, 0));
  return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}

json b_lower(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("toLowerCase() expects a string");
  if (str(self).size() > ctx.options().max_string_size) ctx.fail_limit("string size limit exceeded");
  return make_string(ctx, text::to_lower(str(self)));
}

json b_upper(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("toUpperCase() expects a string");
  if (str(self).size() > ctx.options().max_string_size) ctx.fail_limit("string size limit exceeded");
  return make_string(ctx, text::to_upper(str(self)));
}

json b_trim(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("trim() expects a string");
  const auto t = text::trim(str(self), true, true);
  ctx.check_string(t.size());
  return std::string(t);
}

json b_index_of(EvalCtx& ctx, const json& self, const Args& a) {
  if (self.is_array()) {
    for (std::size_t i = 0; i < self.size(); ++i)
      if (json_equal(ctx, self[i], arg(a, 0))) return static_cast<std::int64_t>(i);
    return std::int64_t{-1};
  }
  if (!str_args(ctx, self, a)) return ctx.invalid("indexOf() expects strings or an array");
  const auto pos = text::find(str(self), str(arg(a, 0)));
  if (pos == std::string_view::npos) return std::int64_t{-1};
  return static_cast<std::int64_t>(text::index_of(str(self), pos));
}

json b_replace(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("replace() expects strings");
  const std::string_view s = str(self), from = str(arg(a, 0)), to = str(arg(a, 1));
  const auto pos = text::find(s, from);
  if (pos == std::string_view::npos) {
    ctx.check_string(s.size());
    return std::string(s);
  }
  const std::size_t size = s.size() - from.size() + to.size();
  ctx.check_string(size);
  std::string out;
  out.reserve(size);
  out.append(s.substr(0, pos));
  out.append(to);
  out.append(s.substr(pos + from.size()));
  return out;
}

enum class SliceMode { Substring, Substr, Slice };

json do_slice(EvalCtx& ctx, const json& self, const Args& a, SliceMode mode, const char* err) {
  const bool is_str = self.is_string();
  if (!is_str && !(mode == SliceMode::Slice && self.is_array())) return ctx.invalid(err);
  std::int64_t start = 0, second = 0;
  if (!is_integral(arg(a, 0), start)) return ctx.invalid(err);
  const bool has_second = a.size() == 2;
  if (has_second && !is_integral(arg(a, 1), second)) return ctx.invalid(err);
  if (is_str) ctx.work(str(self).size() / 8 + 1);
  const auto len = static_cast<std::int64_t>(is_str ? text::length(str(self)) : self.size());

  std::int64_t from = 0, to = len;
  switch (mode) {
    case SliceMode::Substring:
      from = clamp_index(start, len);
      if (has_second) to = clamp_index(second, len);
      if (from > to) std::swap(from, to);
      break;
    case SliceMode::Substr:
      from = rel_index(start, len);
      if (has_second) to = from + clamp_index(second, len - from);
      break;
    case SliceMode::Slice:
      from = rel_index(start, len);
      if (has_second) to = rel_index(second, len);
      if (to < from) to = from;
      break;
  }
  if (is_str) {
    const std::string_view s = str(self);
    const auto b = text::offset_of(s, static_cast<std::size_t>(from));
    const auto e = b + text::offset_of(s.substr(b), static_cast<std::size_t>(to - from));
    ctx.check_string(e - b);
    return std::string(s.substr(b, e - b));
  }
  json out = json::array();
  for (auto i = from; i < to; ++i) out.push_back(ctx.copy(self[static_cast<std::size_t>(i)]));
  return out;
}

json b_substring(EvalCtx& ctx, const json& self, const Args& a) {
  return do_slice(ctx, self, a, SliceMode::Substring, "substring() expects a string and integer indices");
}
json b_substr(EvalCtx& ctx, const json& self, const Args& a) {
  return do_slice(ctx, self, a, SliceMode::Substr, "substr() expects a string and integer indices");
}
json b_slice(EvalCtx& ctx, const json& self, const Args& a) {
  return do_slice(ctx, self, a, SliceMode::Slice, "slice() expects a string or array and integer indices");
}

json b_split(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("split() expects strings");
  const std::string_view s = str(self), d = str(arg(a, 0));
  json out = json::array();
  auto push = [&](std::string_view part) {
    ctx.check_string(part.size());
    ctx.work();
    out.push_back(std::string(part));
  };
  if (d.empty()) {
    for (std::size_t pos = 0; pos < s.size();) {
      const auto u = text::decode(s, pos);
      push(s.substr(pos, u.len));
      pos += u.len;
    }
    return out;
  }
  const text::Searcher searcher(d);
  std::size_t pos = 0;
  for (std::size_t f; (f = searcher.find(s, pos)) != std::string_view::npos; pos = f + d.size())
    push(s.substr(pos, f - pos));
  push(s.substr(pos));
  return out;
}

json b_keys(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_object()) return ctx.invalid("keys() expects an object");
  json out = json::array();
  for (auto it = self.begin(); it != self.end(); ++it) {
    ctx.check_string(it.key().size());
    out.push_back(it.key());
  }
  return out;
}

json b_values(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_object()) return ctx.invalid("values() expects an object");
  json out = json::array();
  for (const auto& v : self) out.push_back(ctx.copy(v));
  return out;
}

json b_replace_all(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("replaceAll() expects strings");
  const std::string_view s = str(self), from = str(arg(a, 0)), to = str(arg(a, 1));
  if (from.empty()) return ctx.invalid("replaceAll() expects a non-empty search string");
  const text::Searcher searcher(from);
  std::string out;
  std::size_t pos = 0;
  auto append = [&](std::string_view part) {
    if (out.size() + part.size() > ctx.options().max_string_size) ctx.fail_limit("string size limit exceeded");
    out.append(part);
  };
  for (std::size_t f; (f = searcher.find(s, pos)) != std::string_view::npos; pos = f + from.size()) {
    ctx.work();
    append(s.substr(pos, f - pos));
    append(to);
  }
  append(s.substr(pos));
  return make_string(ctx, std::move(out));
}

json pad(EvalCtx& ctx, const json& self, const Args& a, bool start) {
  std::int64_t target = 0;
  if (!self.is_string() || !is_integral(arg(a, 0), target) || (a.size() == 2 && !arg(a, 1).is_string()))
    return ctx.invalid("padding expects a string and an integer length");
  const std::string_view s = str(self);
  const std::string_view fill = a.size() == 2 ? std::string_view(str(arg(a, 1))) : std::string_view(" ");
  ctx.work(s.size() / 8 + 1);
  const auto len = static_cast<std::int64_t>(text::length(s));
  if (target <= len || fill.empty()) {
    ctx.check_string(s.size());
    return std::string(s);
  }
  const auto need = static_cast<std::uint64_t>(target - len);
  if (need > ctx.options().max_string_size) ctx.fail_limit("string size limit exceeded");
  const std::size_t fill_len = text::length(fill);
  const std::size_t whole = static_cast<std::size_t>(need) / fill_len;
  const std::size_t rest = static_cast<std::size_t>(need) % fill_len;
  const std::size_t rest_bytes = text::offset_of(fill, rest);
  if (whole > ctx.options().max_string_size / fill.size()) ctx.fail_limit("string size limit exceeded");
  const std::size_t pad_bytes = whole * fill.size() + rest_bytes;
  ctx.check_string(s.size() + pad_bytes);
  std::string padding;
  padding.reserve(pad_bytes);
  for (std::size_t i = 0; i < whole; ++i) padding.append(fill);
  padding.append(fill.substr(0, rest_bytes));
  std::string out;
  out.reserve(s.size() + pad_bytes);
  if (start) out.append(padding).append(s);
  else out.append(s).append(padding);
  return out;
}
json b_pad_start(EvalCtx& ctx, const json& self, const Args& a) { return pad(ctx, self, a, true); }
json b_pad_end(EvalCtx& ctx, const json& self, const Args& a) { return pad(ctx, self, a, false); }

json trim_side(EvalCtx& ctx, const json& self, const Args& a, bool start) {
  if (!str_args(ctx, self, a)) return ctx.invalid("trim expects a string");
  const auto t = text::trim(str(self), start, !start);
  ctx.check_string(t.size());
  return std::string(t);
}
json b_trim_start(EvalCtx& ctx, const json& self, const Args& a) { return trim_side(ctx, self, a, true); }
json b_trim_end(EvalCtx& ctx, const json& self, const Args& a) { return trim_side(ctx, self, a, false); }

json b_to_string(EvalCtx& ctx, const json& self, const Args&) { return stringify(ctx, self); }

bool numeric_syntax(std::string_view s) {
  std::size_t i = 0;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
  std::size_t digits = 0;
  while (i < s.size() && text::is_digit(s[i])) ++i, ++digits;
  if (i < s.size() && s[i] == '.') {
    ++i;
    while (i < s.size() && text::is_digit(s[i])) ++i, ++digits;
  }
  if (!digits) return false;
  if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
    ++i;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
    const auto b = i;
    while (i < s.size() && text::is_digit(s[i])) ++i;
    if (i == b) return false;
  }
  return i == s.size();
}

json b_to_number(EvalCtx& ctx, const json& self, const Args&) {
  if (self.is_number()) return self;
  if (self.is_boolean()) return std::int64_t{self.get<bool>() ? 1 : 0};
  if (!self.is_string()) return ctx.invalid("toNumber() expects a string, number or boolean");
  ctx.work(str(self).size() / 8 + 1);
  std::string_view s = text::trim(str(self), true, true);
  if (!numeric_syntax(s)) return ctx.invalid("toNumber() could not parse the string");
  if (s[0] == '+') s.remove_prefix(1);
  std::int64_t i = 0;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), i);
  if (r.ec == std::errc() && r.ptr == s.data() + s.size()) return i;
  double d = 0;
  if (!text::parse_double(s, d)) return ctx.invalid("toNumber() value is out of range");
  return d;
}

json b_parse_int(EvalCtx& ctx, const json& self, const Args& a) {
  std::int64_t radix = 10;
  if (!a.empty() && (!is_integral(arg(a, 0), radix) || radix < 2 || radix > 36))
    return ctx.invalid("parseInt() radix must be between 2 and 36");
  if (self.is_number()) {
    std::int64_t i;
    if (as_int64(self, i)) return i;
    const double d = std::trunc(self.get<double>());
    if (!is_integral(json(d), i)) return ctx.invalid("parseInt() value is out of range");
    return i;
  }
  if (!self.is_string()) return ctx.invalid("parseInt() expects a string or number");
  ctx.work(str(self).size() / 8 + 1);
  std::string_view s = text::trim(str(self), true, false);
  std::size_t i = 0;
  bool neg = false;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
  if (radix == 16 && s.size() >= i + 2 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) i += 2;
  const auto begin = i;
  std::uint64_t v = 0;
  const std::uint64_t limit = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) + (neg ? 1 : 0);
  for (; i < s.size(); ++i) {
    const char c = s[i];
    int d;
    if (text::is_digit(c)) d = c - '0';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
    else break;
    if (d >= radix) break;
    if (v > (limit - static_cast<std::uint64_t>(d)) / static_cast<std::uint64_t>(radix))
      return ctx.invalid("parseInt() value is out of range");
    v = v * static_cast<std::uint64_t>(radix) + static_cast<std::uint64_t>(d);
  }
  if (i == begin) return ctx.invalid("parseInt() could not parse the string");
  if (neg) return v == limit ? std::numeric_limits<std::int64_t>::min() : -static_cast<std::int64_t>(v);
  return static_cast<std::int64_t>(v);
}

json round_to(EvalCtx& ctx, double d) {
  std::int64_t i;
  if (is_integral(json(d), i)) return i;
  return finite_or_invalid(ctx, d);
}

json b_abs(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_number()) return ctx.invalid("abs() expects a number");
  std::int64_t i;
  if (as_int64(self, i) && i != std::numeric_limits<std::int64_t>::min()) return i < 0 ? -i : i;
  return finite_or_invalid(ctx, std::fabs(self.get<double>()));
}

template <double (*F)(double)>
json rounding(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_number()) return ctx.invalid("rounding expects a number");
  std::int64_t i;
  if (as_int64(self, i)) return i;
  return round_to(ctx, F(self.get<double>()));
}
double js_round(double d) { return std::floor(d + 0.5); }
double c_floor(double d) { return std::floor(d); }
double c_ceil(double d) { return std::ceil(d); }

json extreme(EvalCtx& ctx, const json& arr, bool want_max) {
  if (!arr.is_array()) return ctx.invalid("min()/max() expect an array");
  if (arr.empty()) return nullptr;
  const json* best = &arr[0];
  for (const auto& v : arr) {
    ctx.work();
    if (v.is_number() && best->is_number()) {
      const int c = compare_numbers(v, *best);
      if (want_max ? c > 0 : c < 0) best = &v;
    } else if (v.is_string() && best->is_string()) {
      ctx.work(str(v).size() / 16);
      const int c = str(v).compare(str(*best));
      if (want_max ? c > 0 : c < 0) best = &v;
    } else {
      return ctx.invalid("min()/max() expect numbers or strings");
    }
  }
  return ctx.copy(*best);
}
json b_min(EvalCtx& ctx, const json& self, const Args&) { return extreme(ctx, self, false); }
json b_max(EvalCtx& ctx, const json& self, const Args&) { return extreme(ctx, self, true); }

json b_sum(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_array()) return ctx.invalid("sum() expects an array");
  json total = std::int64_t{0};
  for (const auto& v : self) {
    ctx.work();
    if (!v.is_number()) return ctx.invalid("sum() expects numbers");
    total = add_numbers(ctx, total, v);
    if (total.is_null()) return total;
  }
  return total;
}

json b_join(EvalCtx& ctx, const json& self, const Args& a) {
  if (!self.is_array() || (!a.empty() && !arg(a, 0).is_string()))
    return ctx.invalid("join() expects an array and a string separator");
  const std::string_view sep = a.empty() ? std::string_view(",") : std::string_view(str(arg(a, 0)));
  std::string out;
  for (std::size_t i = 0; i < self.size(); ++i) {
    const std::string part = stringify(ctx, self[i]);
    const std::size_t add = part.size() + (i ? sep.size() : 0);
    if (out.size() + add > ctx.options().max_string_size) ctx.fail_limit("string size limit exceeded");
    if (i) out.append(sep);
    out.append(part);
  }
  return make_string(ctx, std::move(out));
}

json b_concat(EvalCtx& ctx, const json& self, const Args& a) {
  const json& other = arg(a, 0);
  if (self.is_string() && other.is_string()) {
    ctx.check_string(str(self).size() + str(other).size());
    return str(self) + str(other);
  }
  if (!self.is_array() || !other.is_array()) return ctx.invalid("concat() expects two arrays or two strings");
  json out = ctx.copy(self);
  for (const auto& v : other) out.push_back(ctx.copy(v));
  return out;
}

json b_first(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_array()) return ctx.invalid("first() expects an array");
  return self.empty() ? json(nullptr) : ctx.copy(self.front());
}
json b_last(EvalCtx& ctx, const json& self, const Args&) {
  if (!self.is_array()) return ctx.invalid("last() expects an array");
  return self.empty() ? json(nullptr) : ctx.copy(self.back());
}

// --- dates ---

std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) {
  y -= m <= 2;
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const auto yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

void civil_from_days(std::int64_t z, std::int64_t& y, unsigned& m, unsigned& d) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const auto doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  y = static_cast<std::int64_t>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = doy - (153 * mp + 2) / 5 + 1;
  m = mp < 10 ? mp + 3 : mp - 9;
  y += m <= 2;
}

bool parse_iso(std::string_view s, std::int64_t& out) {
  std::size_t i = 0;
  auto num = [&](int n, int& v) {
    v = 0;
    for (int k = 0; k < n; ++k, ++i) {
      if (i >= s.size() || !text::is_digit(s[i])) return false;
      v = v * 10 + (s[i] - '0');
    }
    return true;
  };
  auto lit = [&](char c) {
    if (i < s.size() && s[i] == c) {
      ++i;
      return true;
    }
    return false;
  };
  int y, mo, d, h = 0, mi = 0, sec = 0, ms = 0, offset = 0;
  if (!num(4, y) || !lit('-') || !num(2, mo) || !lit('-') || !num(2, d)) return false;
  if (mo < 1 || mo > 12) return false;
  static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  if (d < 1 || d > mdays[mo - 1] + (mo == 2 && leap)) return false;
  if (i < s.size()) {
    if (!lit('T') && !lit('t') && !lit(' ')) return false;
    if (!num(2, h) || !lit(':') || !num(2, mi)) return false;
    if (lit(':')) {
      if (!num(2, sec)) return false;
      if (lit('.') || lit(',')) {
        int k = 0;
        while (i < s.size() && text::is_digit(s[i])) {
          if (k < 3) ms = ms * 10 + (s[i] - '0');
          ++k;
          ++i;
        }
        if (k == 0) return false;
        for (; k < 3; ++k) ms *= 10;
      }
    }
    if (h > 23 || mi > 59 || sec > 59) return false;
    if (lit('Z') || lit('z')) {
    } else if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
      const int sign = s[i++] == '-' ? -1 : 1;
      int oh, om = 0;
      if (!num(2, oh)) return false;
      lit(':');
      if (i < s.size() && !num(2, om)) return false;
      if (oh > 23 || om > 59) return false;
      offset = sign * (oh * 60 + om);
    }
    if (i != s.size()) return false;
  }
  const std::int64_t days = days_from_civil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d));
  out = ((days * 24 + h) * 60 + mi - offset) * 60000 + sec * 1000 + ms;
  return true;
}

json b_parse_date(EvalCtx& ctx, const json& self, const Args&) {
  if (self.is_number()) return self;
  std::int64_t ms;
  if (!self.is_string() || !parse_iso(str(self), ms)) return ctx.invalid("parseDate() expects an ISO 8601 date");
  return ms;
}

json b_format_date(EvalCtx& ctx, const json& self, const Args&) {
  std::int64_t ms;
  if (!is_integral(self, ms) || ms < -62167219200000LL || ms > 253402300799999LL)
    return ctx.invalid("formatDate() expects epoch milliseconds");
  std::int64_t days = ms / 86400000;
  std::int64_t rem = ms % 86400000;
  if (rem < 0) {
    rem += 86400000;
    --days;
  }
  std::int64_t y;
  unsigned m, d;
  civil_from_days(days, y, m, d);
  char buf[40];
  std::snprintf(buf, sizeof buf, "%04d-%02u-%02uT%02d:%02d:%02d.%03dZ", static_cast<int>(y), m, d,
                static_cast<int>(rem / 3600000), static_cast<int>(rem / 60000 % 60),
                static_cast<int>(rem / 1000 % 60), static_cast<int>(rem % 1000));
  return make_string(ctx, buf);
}

// --- network ---

bool parse_ipv4(std::string_view s, std::uint8_t* out) {
  std::size_t i = 0;
  for (int part = 0; part < 4; ++part) {
    if (part && (i >= s.size() || s[i++] != '.')) return false;
    const auto b = i;
    int v = 0;
    while (i < s.size() && text::is_digit(s[i]) && i - b < 3) v = v * 10 + (s[i++] - '0');
    if (i == b || v > 255 || (s[b] == '0' && i - b > 1)) return false;
    out[part] = static_cast<std::uint8_t>(v);
  }
  return i == s.size();
}

bool parse_ipv6(std::string_view s, std::uint8_t* out) {
  std::vector<std::uint16_t> head, tail;
  bool compressed = false;
  std::size_t i = 0;
  if (s.substr(0, 2) == "::") {
    compressed = true;
    i = 2;
  } else if (!s.empty() && s[0] == ':') {
    return false;
  }
  while (i < s.size()) {
    auto& dst = compressed ? tail : head;
    const auto colon = s.find(':', i);
    const auto part = s.substr(i, colon == std::string_view::npos ? std::string_view::npos : colon - i);
    if (part.find('.') != std::string_view::npos) {
      std::uint8_t v4[4];
      if (colon != std::string_view::npos || !parse_ipv4(part, v4)) return false;
      dst.push_back(static_cast<std::uint16_t>(v4[0] << 8 | v4[1]));
      dst.push_back(static_cast<std::uint16_t>(v4[2] << 8 | v4[3]));
      break;
    }
    if (part.empty() || part.size() > 4) return false;
    unsigned v = 0;
    for (char c : part) {
      unsigned d;
      if (text::is_digit(c)) d = c - '0';
      else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
      else return false;
      v = v * 16 + d;
    }
    dst.push_back(static_cast<std::uint16_t>(v));
    if (head.size() + tail.size() > 8) return false;
    if (colon == std::string_view::npos) break;
    i = colon + 1;
    if (i < s.size() && s[i] == ':') {
      if (compressed) return false;
      compressed = true;
      ++i;
    } else if (i == s.size()) {
      return false;
    }
  }
  const auto n = head.size() + tail.size();
  if (compressed ? n > 7 : n != 8) return false;
  std::fill(out, out + 16, 0);
  auto put = [&](std::size_t k, std::uint16_t v) {
    out[2 * k] = static_cast<std::uint8_t>(v >> 8);
    out[2 * k + 1] = static_cast<std::uint8_t>(v);
  };
  for (std::size_t k = 0; k < head.size(); ++k) put(k, head[k]);
  for (std::size_t k = 0; k < tail.size(); ++k) put(8 - tail.size() + k, tail[k]);
  return true;
}

int parse_ip(std::string_view s, std::uint8_t* out) {
  if (s.size() > 45) return 0;
  if (s.find(':') != std::string_view::npos) return parse_ipv6(s, out) ? 128 : 0;
  return parse_ipv4(s, out) ? 32 : 0;
}

json b_in_cidr(EvalCtx& ctx, const json& self, const Args& a) {
  if (!self.is_string() || !arg(a, 0).is_string()) return ctx.invalid("inCidr() expects strings");
  const std::string_view cidr = str(arg(a, 0));
  const auto slash = cidr.find('/');
  std::uint8_t net[16] = {}, ip[16] = {};
  const int bits = parse_ip(cidr.substr(0, slash), net);
  if (!bits) return ctx.invalid("inCidr() expects a valid CIDR range");
  int prefix = bits;
  if (slash != std::string_view::npos) {
    const auto p = cidr.substr(slash + 1);
    const auto r = std::from_chars(p.data(), p.data() + p.size(), prefix);
    if (p.empty() || r.ec != std::errc() || r.ptr != p.data() + p.size() || prefix < 0 || prefix > bits)
      return ctx.invalid("inCidr() has an invalid prefix length");
  }
  int ip_bits = parse_ip(str(self), ip);
  if (!ip_bits) return ctx.invalid("inCidr() expects a valid IP address");
  // Treat IPv4-mapped IPv6 addresses as IPv4 when matching an IPv4 range.
  if (ip_bits == 128 && bits == 32) {
    static const std::uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (std::equal(mapped, mapped + 12, ip)) {
      std::copy(ip + 12, ip + 16, ip);
      ip_bits = 32;
    }
  }
  if (ip_bits != bits) return false;
  for (int b = 0; b < prefix; ++b) {
    const int mask = 0x80 >> (b % 8);
    if ((ip[b / 8] & mask) != (net[b / 8] & mask)) return false;
  }
  return true;
}

// --- glob ---

std::vector<std::uint32_t> units(std::string_view s) {
  std::vector<std::uint32_t> out;
  for (std::size_t pos = 0; pos < s.size();) {
    const auto u = text::decode(s, pos);
    out.push_back(u.valid ? u.cp : 0x110000u + u.cp);
    pos += u.len;
  }
  return out;
}

json b_matches(EvalCtx& ctx, const json& self, const Args& a) {
  if (!str_args(ctx, self, a)) return ctx.invalid("matches() expects strings");
  const std::string& pattern = str(arg(a, 0));
  if (pattern.size() > 1024) ctx.fail_limit("pattern size limit exceeded");
  ctx.alloc((str(self).size() + pattern.size()) * sizeof(std::uint32_t));
  const auto s = units(str(self));
  const auto p = units(pattern);
  // Dynamic programming over the pattern keeps matching bounded.
  std::vector<char> prev(p.size() + 1, 0), cur(p.size() + 1, 0);
  prev[0] = 1;
  for (std::size_t j = 1; j <= p.size(); ++j) prev[j] = prev[j - 1] && p[j - 1] == '*';
  for (std::size_t i = 1; i <= s.size(); ++i) {
    ctx.work(p.size() / 4 + 1);
    cur[0] = 0;
    bool any = false;
    for (std::size_t j = 1; j <= p.size(); ++j) {
      const auto pc = p[j - 1];
      if (pc == '*') cur[j] = prev[j] || cur[j - 1];
      else cur[j] = prev[j - 1] && (pc == '?' || pc == s[i - 1]);
      any = any || cur[j];
    }
    if (!any) return false;
    prev.swap(cur);
  }
  return static_cast<bool>(prev[p.size()]);
}

// --- globals ---

json g_now(EvalCtx& ctx, const json&, const Args&) { return now_ms(ctx); }

json g_extreme(EvalCtx& ctx, const Args& a, bool want_max) {
  if (a.size() == 1 && arg(a, 0).is_array()) return extreme(ctx, arg(a, 0), want_max);
  json arr = json::array();
  for (const auto& v : a) arr.push_back(ctx.copy(v.get()));
  return extreme(ctx, arr, want_max);
}
json g_min(EvalCtx& ctx, const json&, const Args& a) { return g_extreme(ctx, a, false); }
json g_max(EvalCtx& ctx, const json&, const Args& a) { return g_extreme(ctx, a, true); }

template <std::int64_t Unit>
json g_duration(EvalCtx& ctx, const json&, const Args& a) {
  const json& n = arg(a, 0);
  if (!n.is_number()) return ctx.invalid("duration expects a number");
  std::int64_t i;
  if (as_int64(n, i) && i <= std::numeric_limits<std::int64_t>::max() / Unit &&
      i >= std::numeric_limits<std::int64_t>::min() / Unit)
    return i * Unit;
  return finite_or_invalid(ctx, n.get<double>() * static_cast<double>(Unit));
}

}  // namespace

std::string stringify(EvalCtx& ctx, const json& v) {
  std::string out;
  if (v.is_string()) {
    ctx.check_string(str(v).size());
    return str(v);
  }
  else if (v.is_null()) out = "null";
  else if (v.is_boolean()) out = v.get<bool>() ? "true" : "false";
  else if (v.is_number_float()) out = text::format_double(v.get<double>());
  else if (v.is_number()) out = v.dump();
  else {
    ctx.charge_copy(v);
    out = v.dump(-1, ' ', false, json::error_handler_t::replace);
  }
  ctx.check_string(out.size());
  return out;
}

std::int64_t now_ms(EvalCtx& ctx) {
  if (ctx.options().clock) return ctx.options().clock();
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

const std::vector<Builtin>& builtins() {
  static const std::vector<Builtin> table = {
      {"has", 1, 1, b_has, "array|object", "boolean", "value", "Whether an array contains the value or an object has the key."},
      {"size", 0, 0, b_size, "string|array|object", "number", "", "Length of a string, array or object."},
      {"len", 0, 0, b_size, "string|array|object", "number", "", "Alias of size()."},
      {"isEmpty", 0, 0, b_is_empty, "string|array|object|null", "boolean", "", "Whether the value is empty or null."},
      {"type", 0, 0, b_type, "any", "string", "", "Type name of the value."},
      {"contains", 1, 1, b_contains, "string", "boolean", "text", "Whether the string contains the text."},
      {"startsWith", 1, 1, b_starts, "string", "boolean", "prefix", "Whether the string starts with the prefix."},
      {"endsWith", 1, 1, b_ends, "string", "boolean", "suffix", "Whether the string ends with the suffix."},
      {"toLowerCase", 0, 0, b_lower, "string", "string", "", "Lowercase copy."},
      {"toUpperCase", 0, 0, b_upper, "string", "string", "", "Uppercase copy."},
      {"trim", 0, 0, b_trim, "string", "string", "", "Remove surrounding whitespace."},
      {"trimStart", 0, 0, b_trim_start, "string", "string", "", "Remove leading whitespace."},
      {"trimEnd", 0, 0, b_trim_end, "string", "string", "", "Remove trailing whitespace."},
      {"indexOf", 1, 1, b_index_of, "string|array", "number", "value", "Index of the first match, or -1."},
      {"replace", 2, 2, b_replace, "string", "string", "from, to", "Replace the first occurrence."},
      {"replaceAll", 2, 2, b_replace_all, "string", "string", "from, to", "Replace every occurrence."},
      {"substring", 1, 2, b_substring, "string", "string", "start, end?", "Characters from start up to end."},
      {"substr", 1, 2, b_substr, "string", "string", "start, length?", "length characters from start."},
      {"slice", 1, 2, b_slice, "string|array", "any", "start, end?", "Portion from start up to end; negative indices count from the end."},
      {"split", 1, 1, b_split, "string", "array", "separator", "Split into an array of strings."},
      {"padStart", 1, 2, b_pad_start, "string", "string", "length, fill?", "Pad the start to the given length."},
      {"padEnd", 1, 2, b_pad_end, "string", "string", "length, fill?", "Pad the end to the given length."},
      {"matches", 1, 1, b_matches, "string", "boolean", "pattern", "Match a glob pattern using * and ?."},
      {"inCidr", 1, 1, b_in_cidr, "string", "boolean", "cidr", "Whether the IP address is inside the CIDR range."},
      {"keys", 0, 0, b_keys, "object", "array", "", "Object keys."},
      {"values", 0, 0, b_values, "object", "array", "", "Object values."},
      {"any", 1, 1, nullptr, "array", "boolean", "item => ...", "Whether any item satisfies the condition."},
      {"all", 1, 1, nullptr, "array", "boolean", "item => ...", "Whether every item satisfies the condition."},
      {"filter", 1, 1, nullptr, "array", "array", "item => ...", "Items that satisfy the condition."},
      {"map", 1, 1, nullptr, "array", "array", "item => ...", "Transform each item."},
      {"count", 0, 1, nullptr, "array", "number", "item => ...?", "Number of items, optionally matching a condition."},
      {"find", 1, 1, nullptr, "array", "any", "item => ...", "First item that satisfies the condition, or null."},
      {"sum", 0, 0, b_sum, "array", "number", "", "Sum of the numbers."},
      {"min", 0, 0, b_min, "array", "any", "", "Smallest item."},
      {"max", 0, 0, b_max, "array", "any", "", "Largest item."},
      {"join", 0, 1, b_join, "array", "string", "separator?", "Join items into a string."},
      {"concat", 1, 1, b_concat, "array|string", "any", "other", "Concatenate two arrays or strings."},
      {"first", 0, 0, b_first, "array", "any", "", "First item, or null."},
      {"last", 0, 0, b_last, "array", "any", "", "Last item, or null."},
      {"toString", 0, 0, b_to_string, "any", "string", "", "Convert to a string."},
      {"toNumber", 0, 0, b_to_number, "string|number|boolean", "number", "", "Convert to a number."},
      {"parseInt", 0, 1, b_parse_int, "string|number", "number", "radix?", "Parse an integer."},
      {"abs", 0, 0, b_abs, "number", "number", "", "Absolute value."},
      {"floor", 0, 0, rounding<c_floor>, "number", "number", "", "Round down."},
      {"ceil", 0, 0, rounding<c_ceil>, "number", "number", "", "Round up."},
      {"round", 0, 0, rounding<js_round>, "number", "number", "", "Round to the nearest integer."},
      {"parseDate", 0, 0, b_parse_date, "string|number", "number", "", "Parse an ISO 8601 date into epoch milliseconds."},
      {"formatDate", 0, 0, b_format_date, "number", "string", "", "Format epoch milliseconds as an ISO 8601 string."},
  };
  return table;
}

int find_builtin(std::string_view name) {
  static const auto index = [] {
    std::unordered_map<std::string_view, int> m;
    const auto& t = builtins();
    for (std::size_t i = 0; i < t.size(); ++i) m.emplace(t[i].name, static_cast<int>(i));
    return m;
  }();
  const auto it = index.find(name);
  return it == index.end() ? -1 : it->second;
}

const std::vector<Global>& globals() {
  static const std::vector<Global> table = [] {
    std::vector<Global> g = {
        {"now", 0, 0, -1, g_now, "number", "", "Current time in epoch milliseconds."},
        {"min", 1, 64, -1, g_min, "any", "a, b, ...", "Smallest argument."},
        {"max", 1, 64, -1, g_max, "any", "a, b, ...", "Largest argument."},
        {"seconds", 1, 1, -1, g_duration<1000>, "number", "n", "n seconds in milliseconds."},
        {"minutes", 1, 1, -1, g_duration<60000>, "number", "n", "n minutes in milliseconds."},
        {"hours", 1, 1, -1, g_duration<3600000>, "number", "n", "n hours in milliseconds."},
        {"days", 1, 1, -1, g_duration<86400000>, "number", "n", "n days in milliseconds."},
        {"weeks", 1, 1, -1, g_duration<604800000>, "number", "n", "n weeks in milliseconds."},
    };
    for (const char* name : {"abs", "floor", "ceil", "round", "toString", "toNumber", "parseInt", "parseDate",
                             "formatDate", "inCidr", "size", "type"}) {
      const int id = find_builtin(name);
      const Builtin& b = builtins()[static_cast<std::size_t>(id)];
      g.push_back(Global{b.name, b.min_args + 1, b.max_args + 1, id, b.fn, b.returns, b.params, b.doc});
    }
    return g;
  }();
  return table;
}

int find_global(std::string_view name) {
  static const auto index = [] {
    std::unordered_map<std::string_view, int> m;
    const auto& t = globals();
    for (std::size_t i = 0; i < t.size(); ++i) m.emplace(t[i].name, static_cast<int>(i));
    return m;
  }();
  const auto it = index.find(name);
  return it == index.end() ? -1 : it->second;
}

}  // namespace mbs
