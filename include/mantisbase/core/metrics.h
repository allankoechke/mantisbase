/**
 * @file metrics.h
 * @brief In-process counters for hub sizing.
 *
 * Gauges that need the database are updated by the realtime worker. The
 * metrics handler only reads these atomics, so a scrape does not take a
 * SQLite write lock.
 */

#ifndef MB_METRICS_H
#define MB_METRICS_H

#include <chrono>
#include <cstdint>
#include <string>

#include "mantisbase/export.h"

namespace mb {
    class MantisBase;

    /** Record one pool lease. @p wait_ns is the time spent inside the pool checkout. */
    MANTISBASE_API void metricsAddPoolCheckout(std::uint64_t wait_ns);

    /** @p delta is +1 when a request starts and -1 when it finishes. */
    MANTISBASE_API void metricsAddInflight(int delta);

    /** Add time spent inside bcrypt hash or verify. */
    MANTISBASE_API void metricsAddBcrypt(std::uint64_t ns);

    /** Add time spent evaluating an access rule. */
    MANTISBASE_API void metricsAddAccessRule(std::uint64_t ns);

    /** Latest `mb_change_log` row count, sampled by the realtime worker. */
    MANTISBASE_API void metricsSetChangeLogRows(std::int64_t rows);

    /**
     * @brief Record one finished HTTP request.
     *
     * @p route is the registered pattern, not the raw path. @p status is the
     * status actually sent. @p duration_ns is the time spent in the router.
     */
    MANTISBASE_API void metricsObserveHttp(const std::string &method, const std::string &route, int status,
                                           std::uint64_t duration_ns);

    /**
     * @brief True when metrics are enabled for this process.
     *
     * Enabled by `mantisbase serve --metrics` or `MB_METRICS=1`. Off by default.
     */
    [[nodiscard]] MANTISBASE_API bool metricsEnabled(const MantisBase &app);

    /** @return True for IPv4 and IPv6 loopback peers, including IPv4-mapped addresses. */
    [[nodiscard]] MANTISBASE_API bool metricsPeerIsLoopback(const std::string &ip);

    /**
     * @brief Prometheus text exposition of the current gauges.
     *
     * Does not open a database session.
     */
    [[nodiscard]] MANTISBASE_API std::string renderMetrics(const MantisBase &app);

    /** Times a scope and adds the elapsed nanoseconds through @p add. */
    class MetricsNanos {
    public:
        explicit MetricsNanos(void (*add)(std::uint64_t)) : add_(add) {}

        ~MetricsNanos() {
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start_).count();
            if (ns > 0)
                add_(static_cast<std::uint64_t>(ns));
        }

        MetricsNanos(const MetricsNanos &) = delete;
        MetricsNanos &operator=(const MetricsNanos &) = delete;

    private:
        void (*add_)(std::uint64_t);
        std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
    };
} // namespace mb

#endif // MB_METRICS_H
