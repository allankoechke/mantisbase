#include "../../include/mantisbase/core/expr_evaluator.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>
#include <mbs/script.hpp>
#include <spdlog/spdlog.h>

namespace mb {
    namespace {
        constexpr std::size_t kCacheLimit = 256;
        constexpr std::size_t kMaxSuggestedFields = 256;

        const mbs::Script &engine() {
            static const mbs::Script script = [] {
                mbs::Options options;
                options.strict = true;
                options.disabled.insert("string_repeat");
                return mbs::Script(std::move(options));
            }();
            return script;
        }

        struct Entry {
            mbs::CompiledExpr compiled;
            std::string compileError;
            std::atomic<bool> logged{false};
        };

        class Cache {
        public:
            std::shared_ptr<Entry> get(const std::string &expr) {
                {
                    std::lock_guard lock(m_mutex);
                    if (const auto it = m_index.find(expr); it != m_index.end()) {
                        m_order.splice(m_order.begin(), m_order, it->second);
                        return it->second->second;
                    }
                }

                auto entry = std::make_shared<Entry>();
                compiles.fetch_add(1, std::memory_order_relaxed);
                auto result = engine().try_compile(expr);
                if (auto *compiled = std::get_if<mbs::CompiledExpr>(&result))
                    entry->compiled = std::move(*compiled);
                else
                    entry->compileError = std::get<mbs::EvalErr>(result).error;

                std::lock_guard lock(m_mutex);
                if (const auto it = m_index.find(expr); it != m_index.end())
                    return it->second->second;
                m_order.emplace_front(expr, entry);
                m_index.emplace(expr, m_order.begin());
                if (m_order.size() > kCacheLimit) {
                    m_index.erase(m_order.back().first);
                    m_order.pop_back();
                }
                return entry;
            }

        private:
            using Item = std::pair<std::string, std::shared_ptr<Entry>>;
            std::mutex m_mutex;
            std::list<Item> m_order;
            std::unordered_map<std::string, std::list<Item>::iterator> m_index;
        public:
            std::atomic<std::uint64_t> compiles{0};
        };

        Cache &cache() {
            static Cache instance;
            return instance;
        }

        void logOnce(Entry &entry, const std::string &expr, const std::string &error) {
            if (entry.logged.exchange(true)) return;
            const auto logger = spdlog::get("mantis_logger");
            if (!logger) return;
            const auto shown = expr.size() > 200 ? expr.substr(0, 200) + "..." : expr;
            logger->warn("[Access] Rule expression failed: {} ({})", error, shown);
        }

        std::string fieldType(const std::string &type) {
            if (type == "string" || type == "date" || type == "file" || type == "password" || type == "secret")
                return "string";
            if (type == "int" || type == "double") return "number";
            if (type == "bool") return "boolean";
            if (type == "files") return "array";
            return "any";
        }

        json openObject(const json &fields) {
            json known = json::object();
            if (fields.is_array()) {
                for (const auto &field: fields) {
                    if (known.size() >= kMaxSuggestedFields) break;
                    std::string name, type;
                    if (field.is_string()) {
                        name = field.get<std::string>();
                    } else if (field.is_object() && field.contains("name") && field["name"].is_string()) {
                        name = field["name"].get<std::string>();
                        if (field.contains("type") && field["type"].is_string())
                            type = field["type"].get<std::string>();
                    }
                    if (name.empty() || name.size() > 128) continue;
                    known[name] = fieldType(type);
                }
            }
            return {{"type", "object"}, {"open", true}, {"fields", std::move(known)}};
        }

        json required(const char *type) {
            return {{"type", type}, {"nullable", false}};
        }

        const char *severityName(const mbs::Severity severity) {
            switch (severity) {
                case mbs::Severity::Error: return "error";
                case mbs::Severity::Warning: return "warning";
                case mbs::Severity::Hint: return "hint";
            }
            return "error";
        }

        // Maps UTF-8 byte offsets to UTF-16 offsets used by JavaScript strings.
        std::vector<std::size_t> utf16Offsets(const std::string &src) {
            std::vector<std::size_t> offsets(src.size() + 1, 0);
            std::size_t units = 0;
            for (std::size_t i = 0; i < src.size(); ++i) {
                offsets[i] = units;
                const auto c = static_cast<unsigned char>(src[i]);
                if ((c & 0xC0) != 0x80) units += c >= 0xF0 ? 2 : 1;
            }
            offsets[src.size()] = units;
            return offsets;
        }

        const json &catalog() {
            static const json entries = [] {
                json out = json::array();
                for (const auto &e: engine().catalog()) {
                    out.push_back({
                        {"name", e.name},
                        {"method", e.method},
                        {"signature", e.signature},
                        {"receiver", e.receiver},
                        {"returns", e.returns},
                        {"doc", e.doc}
                    });
                }
                return out;
            }();
            return entries;
        }
    }

    std::uint64_t Expr::compileCount() {
        return cache().compiles.load(std::memory_order_relaxed);
    }

    bool Expr::reads(const std::string &expr, const std::string &name) {
        if (trim(expr).empty() || expr.size() > engine().options().max_source_length) return false;
        const auto entry = cache().get(expr);
        if (!entry->compiled) return false;
        return std::ranges::any_of(entry->compiled.paths(), [&](const std::string &path) {
            return path == name || path.starts_with(name + ".") || path.starts_with(name + "[");
        });
    }

    bool Expr::eval(const std::string &expr, const nlohmann::json &vars) {
        if (trim(expr).empty()) return false;
        if (expr.size() > engine().options().max_source_length) return false;
        const auto entry = cache().get(expr);
        if (!entry->compiled) {
            logOnce(*entry, expr, entry->compileError);
            return false;
        }
        const auto res = engine().eval_true(entry->compiled, vars);
        if (!res.ok) {
            logOnce(*entry, expr, res.error);
            return false;
        }
        return res.value;
    }

    json Expr::schema(const bool record, const json &fields, const json &userFields) {
        json out = {
            {"auth", {
                {"type", "object"},
                {"nullable", false},
                {"fields", {
                    {"type", required("string")},
                    {"mode", required("string")},
                    {"id", "string"},
                    {"entity", "string"},
                    {"token", "string"},
                    {"auth_method", "string"},
                    {"user", openObject(userFields)}
                }}
            }},
            {"req", {
                {"type", "object"},
                {"nullable", false},
                {"fields", {
                    {"remoteAddr", required("string")},
                    {"remotePort", required("number")},
                    {"localAddr", required("string")},
                    {"localPort", required("number")},
                    {"body", openObject(fields)}
                }}
            }}
        };
        if (record) out["record"] = openObject(fields);
        return out;
    }

    std::optional<std::string> Expr::validate(const std::string &expr, const bool record) {
        if (trim(expr).empty()) return std::nullopt;
        for (const auto &d: engine().check(expr, schema(record))) {
            if (d.severity != mbs::Severity::Error) continue;
            return fmt::format("{} (line {}, column {})", d.message, d.loc.line, d.loc.column);
        }
        // Make sure the engine can also compile what the checker accepted.
        auto result = engine().try_compile(expr);
        if (const auto *err = std::get_if<mbs::EvalErr>(&result)) return err->error;
        return std::nullopt;
    }

    json Expr::check(const std::string &expr, const bool record, const json &fields, const json &userFields) {
        json context = schema(record, fields, userFields);
        json diagnostics = json::array();
        bool valid = true;
        if (!trim(expr).empty()) {
            const auto found = engine().check(expr, context);
            const bool tooLong = expr.size() > engine().options().max_source_length;
            const auto offsets = tooLong ? std::vector<std::size_t>{} : utf16Offsets(expr);
            const auto span = [&](const mbs::SourceSpan &s) -> json {
                if (tooLong) return {{"start", 0}, {"end", 0}};
                return {
                    {"start", offsets[std::min(s.begin, expr.size())]},
                    {"end", offsets[std::min(s.end, expr.size())]}
                };
            };
            for (const auto &d: found) {
                if (d.severity == mbs::Severity::Error) valid = false;
                json item = span(d.span);
                item["severity"] = severityName(d.severity);
                item["code"] = d.code;
                item["message"] = d.message;
                item["line"] = d.loc.line;
                item["column"] = d.loc.column;
                if (d.fix) {
                    json fix = span(d.fix->span);
                    fix["title"] = d.fix->title;
                    fix["replacement"] = d.fix->replacement;
                    item["fix"] = std::move(fix);
                } else {
                    item["fix"] = nullptr;
                }
                diagnostics.push_back(std::move(item));
            }
        }
        return {
            {"valid", valid},
            {"diagnostics", std::move(diagnostics)},
            {"catalog", catalog()},
            {"schema", std::move(context)}
        };
    }
} // mantis
