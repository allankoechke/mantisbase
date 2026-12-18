#include "mantisbase/core/metrics.h"

#include "mantisbase/core/router.h"
#include "mantisbase/core/sse.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#include <array>
#include <atomic>
#include <format>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

namespace mb {
    namespace {
        std::atomic<std::uint64_t> g_pool_wait_ns{0};
        std::atomic<std::uint64_t> g_pool_checkouts{0};
        std::atomic<std::int64_t> g_inflight{0};
        std::atomic<std::uint64_t> g_bcrypt_ns{0};
        std::atomic<std::uint64_t> g_access_rule_ns{0};
        std::atomic<std::int64_t> g_change_log_rows{0};

        constexpr std::array<double, 12> kDurationBuckets{0.001, 0.005, 0.01, 0.025, 0.05, 0.1,
                                                          0.25, 0.5, 1, 2.5, 5, 10};
        constexpr std::array<const char *, 12> kDurationBucketLabels{"0.001", "0.005", "0.01", "0.025", "0.05", "0.1",
                                                                     "0.25", "0.5", "1", "2.5", "5", "10"};

        struct HttpCounter {
            std::string method;
            std::string route;
            int status = 0;
            std::atomic<std::uint64_t> count{0};
        };

        struct HttpHistogram {
            std::string method;
            std::string route;
            std::array<std::atomic<std::uint64_t>, kDurationBuckets.size()> buckets{};
            std::atomic<std::uint64_t> count{0};
            std::atomic<std::uint64_t> sum_ns{0};
        };

        std::shared_mutex g_http_mu;
        std::unordered_map<std::string, std::shared_ptr<HttpCounter>> g_http_counters;
        std::unordered_map<std::string, std::shared_ptr<HttpHistogram>> g_http_histograms;

        std::string httpCounterKey(const std::string &method, const std::string &route, const int status) {
            return method + "\n" + route + "\n" + std::to_string(status);
        }

        std::string httpHistogramKey(const std::string &method, const std::string &route) {
            return method + "\n" + route;
        }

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

    void metricsObserveHttp(const std::string &method, const std::string &route, const int status,
                            const std::uint64_t duration_ns) {
        const auto counter_key = httpCounterKey(method, route, status);
        std::shared_ptr<HttpCounter> counter;
        {
            std::shared_lock lock(g_http_mu);
            if (const auto it = g_http_counters.find(counter_key); it != g_http_counters.end())
                counter = it->second;
        }
        if (!counter) {
            std::unique_lock lock(g_http_mu);
            auto &slot = g_http_counters[counter_key];
            if (!slot) {
                slot = std::make_shared<HttpCounter>();
                slot->method = method;
                slot->route = route;
                slot->status = status;
            }
            counter = slot;
        }
        counter->count.fetch_add(1, std::memory_order_relaxed);

        const auto histogram_key = httpHistogramKey(method, route);
        std::shared_ptr<HttpHistogram> histogram;
        {
            std::shared_lock lock(g_http_mu);
            if (const auto it = g_http_histograms.find(histogram_key); it != g_http_histograms.end())
                histogram = it->second;
        }
        if (!histogram) {
            std::unique_lock lock(g_http_mu);
            auto &slot = g_http_histograms[histogram_key];
            if (!slot) {
                slot = std::make_shared<HttpHistogram>();
                slot->method = method;
                slot->route = route;
            }
            histogram = slot;
        }

        const double elapsed = static_cast<double>(duration_ns) / 1'000'000'000.0;
        for (size_t i = 0; i < kDurationBuckets.size(); ++i) {
            if (elapsed <= kDurationBuckets[i])
                histogram->buckets[i].fetch_add(1, std::memory_order_relaxed);
        }
        histogram->count.fetch_add(1, std::memory_order_relaxed);
        histogram->sum_ns.fetch_add(duration_ns, std::memory_order_relaxed);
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

        out += "# HELP mantisbase_http_requests_total Completed HTTP requests.\n";
        out += "# TYPE mantisbase_http_requests_total counter\n";
        out += "# HELP mantisbase_http_request_duration_seconds HTTP request duration in seconds.\n";
        out += "# TYPE mantisbase_http_request_duration_seconds histogram\n";
        {
            std::shared_lock lock(g_http_mu);
            for (const auto &[_, counter]: g_http_counters) {
                out += "mantisbase_http_requests_total{method=\"";
                out += escapeLabel(counter->method);
                out += "\",status=\"";
                out += std::to_string(counter->status);
                out += "\",route=\"";
                out += escapeLabel(counter->route);
                out += "\"} ";
                out += std::to_string(counter->count.load(std::memory_order_relaxed));
                out += '\n';
            }
            for (const auto &[_, histogram]: g_http_histograms) {
                const auto method = escapeLabel(histogram->method);
                const auto route = escapeLabel(histogram->route);
                const auto count = histogram->count.load(std::memory_order_relaxed);
                for (size_t i = 0; i < kDurationBuckets.size(); ++i) {
                    out += "mantisbase_http_request_duration_seconds_bucket{method=\"";
                    out += method;
                    out += "\",route=\"";
                    out += route;
                    out += "\",le=\"";
                    out += kDurationBucketLabels[i];
                    out += "\"} ";
                    out += std::to_string(histogram->buckets[i].load(std::memory_order_relaxed));
                    out += '\n';
                }
                out += "mantisbase_http_request_duration_seconds_bucket{method=\"";
                out += method;
                out += "\",route=\"";
                out += route;
                out += "\",le=\"+Inf\"} ";
                out += std::to_string(count);
                out += '\n';
                out += "mantisbase_http_request_duration_seconds_sum{method=\"";
                out += method;
                out += "\",route=\"";
                out += route;
                out += "\"} ";
                out += seconds(histogram->sum_ns.load(std::memory_order_relaxed));
                out += '\n';
                out += "mantisbase_http_request_duration_seconds_count{method=\"";
                out += method;
                out += "\",route=\"";
                out += route;
                out += "\"} ";
                out += std::to_string(count);
                out += '\n';
            }
        }

        const auto db_type = app.dbType().empty() ? "unknown" : escapeLabel(app.dbType());
        out += "# HELP mantisbase_database_info Active database backend.\n";
        out += "# TYPE mantisbase_database_info gauge\n";
        out += "mantisbase_database_info{type=\"";
        out += db_type;
        out += "\"} 1\n";
        return out;
    }
} // namespace mb
