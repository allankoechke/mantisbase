#include "mantisbase/core/metrics.h"

#include "mantisbase/core/router.h"
#include "mantisbase/core/sse.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#include <atomic>
#include <format>

namespace mb {
    namespace {
        std::atomic<std::uint64_t> g_pool_wait_ns{0};
        std::atomic<std::uint64_t> g_pool_checkouts{0};
        std::atomic<std::int64_t> g_inflight{0};
        std::atomic<std::uint64_t> g_bcrypt_ns{0};
        std::atomic<std::uint64_t> g_access_rule_ns{0};
        std::atomic<std::int64_t> g_change_log_rows{0};

        std::string seconds(std::uint64_t ns) {
            return std::format("{:.6f}", static_cast<double>(ns) / 1'000'000'000.0);
        }

        void writeGauge(std::string &out, const std::string &name, const std::string &help, std::int64_t value) {
            out += "# HELP ";
            out += name;
            out += ' ';
            out += help;
            out += "\n# TYPE ";
            out += name;
            out += " gauge\n";
            out += name;
            out += ' ';
            out += std::to_string(value);
            out += '\n';
        }

        void writeCounter(std::string &out, const std::string &name, const std::string &help, std::uint64_t ns) {
            out += "# HELP ";
            out += name;
            out += ' ';
            out += help;
            out += "\n# TYPE ";
            out += name;
            out += " counter\n";
            out += name;
            out += ' ';
            out += seconds(ns);
            out += '\n';
        }

        void writeIntCounter(std::string &out, const std::string &name, const std::string &help, std::uint64_t value) {
            out += "# HELP ";
            out += name;
            out += ' ';
            out += help;
            out += "\n# TYPE ";
            out += name;
            out += " counter\n";
            out += name;
            out += ' ';
            out += std::to_string(value);
            out += '\n';
        }

        std::string escapeLabel(const std::string &value) {
            std::string out;
            out.reserve(value.size());
            for (const char c: value) {
                if (c == '\\' || c == '"')
                    out += '\\';
                if (c == '\n') {
                    out += "\\n";
                    continue;
                }
                out += c;
            }
            return out;
        }
    } // namespace

    void metricsAddPoolCheckout(const std::uint64_t wait_ns) {
        g_pool_wait_ns.fetch_add(wait_ns, std::memory_order_relaxed);
        g_pool_checkouts.fetch_add(1, std::memory_order_relaxed);
    }

    void metricsAddInflight(const int delta) {
        g_inflight.fetch_add(delta, std::memory_order_relaxed);
    }

    void metricsAddBcrypt(const std::uint64_t ns) {
        g_bcrypt_ns.fetch_add(ns, std::memory_order_relaxed);
    }

    void metricsAddAccessRule(const std::uint64_t ns) {
        g_access_rule_ns.fetch_add(ns, std::memory_order_relaxed);
    }

    void metricsSetChangeLogRows(const std::int64_t rows) {
        g_change_log_rows.store(rows, std::memory_order_relaxed);
    }

    bool metricsEnabled(const MantisBase &app) {
        return app.metricsEnabled() || strToBool(getEnvOrDefault("MB_METRICS", "0"));
    }

    bool metricsPeerIsLoopback(const std::string &ip) {
        if (ip == "::1" || ip == "0:0:0:0:0:0:0:1" || ip == "::ffff:127.0.0.1")
            return true;
        return ip.starts_with("127.");
    }

    std::string renderMetrics(const MantisBase &app) {
        std::string out;
        out.reserve(1024);

        writeGauge(out, "mantisbase_sse_connections",
                   "Active Server-Sent Events connections.",
                   static_cast<std::int64_t>(app.router().sseMgr().getSessionCount()));
        writeGauge(out, "mantisbase_inflight_requests",
                   "HTTP requests currently inside the router.",
                   g_inflight.load(std::memory_order_relaxed));
        writeGauge(out, "mantisbase_change_log_rows",
                   "Rows in mb_change_log, sampled by the realtime worker.",
                   g_change_log_rows.load(std::memory_order_relaxed));
        writeGauge(out, "mantisbase_pool_size",
                   "Configured database connection pool size.",
                   app.poolSize());
        writeIntCounter(out, "mantisbase_pool_checkouts",
                        "Database pool leases taken through Database::session().",
                        g_pool_checkouts.load(std::memory_order_relaxed));

        writeCounter(out, "mantisbase_pool_checkout_wait_seconds",
                     "Time spent waiting to lease a pooled database connection.",
                     g_pool_wait_ns.load(std::memory_order_relaxed));
        writeCounter(out, "mantisbase_bcrypt_seconds",
                     "Time spent hashing or verifying passwords with bcrypt.",
                     g_bcrypt_ns.load(std::memory_order_relaxed));
        writeCounter(out, "mantisbase_access_rule_seconds",
                     "Time spent evaluating access rules.",
                     g_access_rule_ns.load(std::memory_order_relaxed));

        const auto db_type = app.dbType().empty() ? "unknown" : escapeLabel(app.dbType());
        out += "# HELP mantisbase_database_info Active database backend.\n";
        out += "# TYPE mantisbase_database_info gauge\n";
        out += "mantisbase_database_info{type=\"";
        out += db_type;
        out += "\"} 1\n";
        return out;
    }
} // namespace mb
