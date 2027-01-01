#include "../../../include/mantisbase/core/logger/log_database.h"
#include "../../../include/mantisbase/core/logger/logger.h"
#include "../../../include/mantisbase/utils/utils.h"

#include <soci/sqlite3/soci-sqlite3.h>
#include <soci/soci.h>
#include <algorithm>
#include <chrono>
#include <iomanip>
#include <sstream>

#include "mantisbase/mantisbase.h"

namespace mb {
    namespace {
        constexpr std::size_t kMaxQueuedLogs = 4096;
        constexpr std::size_t kLogWriteBatch = 64;

        bool isSevereLevel(const std::string &level) {
            return level == "warn" || level == "critical";
        }

        // HTTP rows written by this build carry `"admin":true` in `data`.
        // Older rows fall back to dashboard and admin-only paths in the message.
        constexpr const char *kAdminRequestMatch =
            "(origin = 'HTTP' AND ("
            "data LIKE '%\"admin\":true%'"
            " OR ((data IS NULL OR data = '' OR data = '{}' OR data NOT LIKE '%\"admin\":%') AND ("
            "message LIKE '% /mb %' OR message LIKE '% /mb/%' OR message LIKE '% /mb?%'"
            " OR message LIKE '% /api/v1/sys %' OR message LIKE '% /api/v1/sys/%' OR message LIKE '% /api/v1/sys?%'"
            " OR message LIKE '% /api/v1/schemas%' OR message LIKE '% /api/v1/rules/check%'"
            "))))";
    }

    MbLogDatabase::MbLogDatabase(const MantisBase &app) : m_running(false), mApp(app) {
    }

    MbLogDatabase::~MbLogDatabase() {
        if (m_running.load() || m_writerThread.joinable() || m_cleanupThread.joinable()) {
            MbLogger::isDbInitialized.store(false);
            shutdown();
        }
    }

    bool MbLogDatabase::init(const std::string &data_dir) {
        try {
            m_dataDir = trim(data_dir).empty() ? mApp.dataDir() : data_dir;

            // Create log database path
            auto log_db_path = joinPaths(m_dataDir, "mantis_logs.db").string();

            // Open SQLite connection
            m_session = std::make_unique<soci::session>(soci::sqlite3,
                                                        std::format("db={} timeout=30", log_db_path));

            // Enable WAL mode for better concurrency
            *m_session << "PRAGMA journal_mode=WAL";
            *m_session << "PRAGMA synchronous=normal";

            // Create table
            createTable();

            // Start writer and cleanup threads. Callers only enqueue.
            m_running.store(true);
            m_writerIdle = true;
            m_writerThread = std::thread(&MbLogDatabase::writerThread, this);
            m_cleanupThread = std::thread(&MbLogDatabase::cleanupThread, this);

            return true;
        } catch (const std::exception &e) {
            // Use spdlog directly to avoid recursion
            spdlog::error("Failed to initialize log database: {}", e.what());
            return false;
        }
    }

    void MbLogDatabase::shutdown() {
        {
            // Publish the stop flag while holding the queue mutex so a writer
            // parked in wait cannot miss the wakeup.
            std::lock_guard lock(m_queueMutex);
            m_running.store(false);
        }
        m_queueCv.notify_all();
        m_cv.notify_all();

        if (m_writerThread.joinable()) m_writerThread.join();
        if (m_cleanupThread.joinable()) m_cleanupThread.join();
        if (m_session) {
            m_session->close();
            m_session.reset();
        }
    }

    void MbLogDatabase::createTable() const {
        if (!m_session) {
            std::cerr << "MbLogDatabase::createTable: Session is NULL" << std::endl;
            return;
        }

        // Create new table schema
        *m_session << R"(
                CREATE TABLE IF NOT EXISTS mb_logs (
                    id text PRIMARY KEY,
                    timestamp TEXT NOT NULL,
                    level TEXT NOT NULL,
                    origin TEXT NOT NULL,
                    message TEXT NOT NULL,
                    details TEXT,
                    data TEXT,
                    created_at INTEGER NOT NULL
                )
            )";

        // Create indexes for better query performance
        *m_session << "CREATE INDEX IF NOT EXISTS idx_mb_logs_timestamp ON mb_logs(timestamp)";
        *m_session << "CREATE INDEX IF NOT EXISTS idx_mb_logs_level ON mb_logs(level)";
        *m_session << "CREATE INDEX IF NOT EXISTS idx_mb_logs_origin ON mb_logs(origin)";
        *m_session << "CREATE INDEX IF NOT EXISTS idx_mb_logs_created_at ON mb_logs(created_at)";
        // Message search is a LIKE scan. A btree on the message text made every
        // insert a wide write, so drop it on databases created by older builds.
        *m_session << "DROP INDEX IF EXISTS idx_mb_logs_message";
    }

    bool MbLogDatabase::insertLog(const std::string &level, const std::string &origin, const std::string &message,
                                const std::string &details, const json &data) {
        if (!m_running.load())
            return false;

        try {
            const auto now = std::chrono::system_clock::now();
            const auto time_t = std::chrono::system_clock::to_time_t(now);
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                now.time_since_epoch()) % 1000;

            const std::tm utc = toUtcTime(time_t);
            std::stringstream ss;
            ss << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S");
            ss << "." << std::setfill('0') << std::setw(3) << ms.count() << "Z";

            QueuedLog rec;
            rec.id = generate_uuidv7();
            rec.timestamp = ss.str();
            rec.level = level;
            rec.origin = origin;
            rec.message = message;
            rec.details = details;
            rec.data = data.empty() ? "" : data.dump();
            rec.created_at = std::chrono::duration_cast<std::chrono::seconds>(
                now.time_since_epoch()).count();

            std::lock_guard lock(m_queueMutex);
            if (!m_running.load())
                return false;

            if (m_queue.size() >= kMaxQueuedLogs) {
                if (!isSevereLevel(level))
                    return false;

                const auto verbose = std::find_if(m_queue.begin(), m_queue.end(), [](const QueuedLog &row) {
                    return !isSevereLevel(row.level);
                });
                if (verbose != m_queue.end())
                    m_queue.erase(verbose);
                else
                    m_queue.pop_front();
            }

            m_queue.push_back(std::move(rec));
            m_queueCv.notify_one();
            return true;
        } catch (const std::exception &e) {
            spdlog::error("Failed to queue log: {}", e.what());
            return false;
        }
    }

    bool MbLogDatabase::flush(const std::chrono::milliseconds timeout) {
        std::unique_lock lock(m_queueMutex);
        return m_queueCv.wait_for(lock, timeout, [this] {
            return m_queue.empty() && m_writerIdle;
        });
    }

    void MbLogDatabase::writerThread() {
        while (true) {
            std::vector<QueuedLog> batch;
            bool stop = false;
            {
                std::unique_lock lock(m_queueMutex);
                m_queueCv.wait(lock, [this] {
                    return !m_queue.empty() || !m_running.load();
                });

                if (m_queue.empty()) {
                    m_writerIdle = true;
                    stop = !m_running.load();
                } else {
                    m_writerIdle = false;
                    while (!m_queue.empty() && batch.size() < kLogWriteBatch) {
                        batch.push_back(std::move(m_queue.front()));
                        m_queue.pop_front();
                    }
                }
            }
            m_queueCv.notify_all();

            if (!batch.empty())
                writeBatch(batch);

            {
                std::lock_guard lock(m_queueMutex);
                if (m_queue.empty())
                    m_writerIdle = true;
            }
            m_queueCv.notify_all();

            if (stop)
                break;
        }
    }

    void MbLogDatabase::writeBatch(std::vector<QueuedLog> &batch) {
        if (!m_session || batch.empty())
            return;

        try {
            std::lock_guard lock(m_dbMutexLock);
            soci::transaction tr{*m_session};
            for (auto &rec : batch) {
                *m_session << "INSERT INTO mb_logs (id, timestamp, level, origin, message, details, data, created_at) "
                        "VALUES (:id, :timestamp, :level, :origin, :message, :details, :data, :created_at)",
                        soci::use(rec.id), soci::use(rec.timestamp), soci::use(rec.level), soci::use(rec.origin),
                        soci::use(rec.message), soci::use(rec.details), soci::use(rec.data), soci::use(rec.created_at);
            }
            tr.commit();
        } catch (const std::exception &e) {
            spdlog::error("Failed to insert log: {}", e.what());
        }
    }

    json MbLogDatabase::getLogs(const std::string &after, int limit,
                              const std::string &level_filter,
                              const std::string &search_filter,
                              const std::string &start_date,
                              const std::string &end_date,
                              const std::string &admin_filter) {
        // Admin reads wait for the writer so rows issued just before this
        // call are visible. Request logging itself never waits.
        flush(std::chrono::seconds(5));

        if (!m_session) {
            std::cerr << "MbLogDatabase::getLogs: Fetch error, session is NULL" << std::endl;
            return json::object();
        }

        if (limit < 1) limit = 1;
        if (limit > 1000) limit = 1000;

        const int fetch_limit = limit + 1;
        json result = json::object();
        json logs_array = json::array();

        try {
            std::string query = "SELECT id, timestamp, level, origin, message, details, data, created_at FROM mb_logs";

            std::vector<std::string> conditions;

            std::string search_like;

            soci::statement st(*m_session);
            soci::row r;
            st.exchange(soci::into(r));

            if (!after.empty()) {
                conditions.emplace_back("id < :after");
                st.exchange(soci::use(after, "after"));
            }

            if (!level_filter.empty()) {
                if (level_filter.starts_with('>')) {
                    conditions.push_back(buildMinLogWhereCondition(level_filter.substr(1)));
                } else {
                    conditions.push_back("level = :level_filter");
                    st.exchange(soci::use(level_filter, "level_filter"));
                }
            }

            if (!search_filter.empty()) {
                search_like = "%" + search_filter + "%";
                conditions.push_back("(message LIKE :search_filter OR details LIKE :search_filter)");
                st.exchange(soci::use(search_like, "search_filter"));
            }

            if (!start_date.empty()) {
                conditions.push_back("timestamp >= :start_date");
                st.exchange(soci::use(start_date, "start_date"));
            }
            if (!end_date.empty()) {
                conditions.push_back("timestamp <= :end_date");
                st.exchange(soci::use(end_date, "end_date"));
            }

            if (admin_filter == "hide") {
                conditions.emplace_back(std::string("NOT ") + kAdminRequestMatch);
            } else if (admin_filter == "only") {
                conditions.emplace_back(kAdminRequestMatch);
            }

            if (!conditions.empty()) {
                query += " WHERE ";
                for (size_t i = 0; i < conditions.size(); ++i) {
                    if (i > 0) query += " AND ";
                    query += conditions[i];
                }
            }

            query += " ORDER BY id DESC LIMIT :limit";

            std::lock_guard lock(m_dbMutexLock);

            st.exchange(soci::use(fetch_limit, "limit"));
            st.alloc();
            st.prepare(query);
            st.define_and_bind();
            st.execute();

            while (st.fetch()) {
                json log_entry = json::object();
                log_entry["id"] = r.get<std::string>(0);
                log_entry["timestamp"] = r.get<std::string>(1);
                log_entry["level"] = r.get<std::string>(2);
                log_entry["origin"] = r.get<std::string>(3);
                log_entry["message"] = r.get<std::string>(4);
                log_entry["details"] = r.get<std::string>(5);
                log_entry["data"] = json::object();

                if (auto data_str = r.get<std::string>(6); !trim(data_str).empty()) {
                    try {
                        log_entry["data"] = json::parse(data_str);
                    } catch (...) {
                        log_entry["data"] = trim(data_str);
                    }
                }

                log_entry["created_at"] = r.get<long long>(7);
                logs_array.push_back(log_entry);
            }

            bool has_more = false;
            if (static_cast<int>(logs_array.size()) > limit) {
                has_more = true;
                logs_array.erase(logs_array.begin() + limit, logs_array.end());
            }

            std::string cursor;
            if (!logs_array.empty()) {
                const auto &last = logs_array.back();
                if (last.contains("id"))
                    cursor = last["id"].get<std::string>();
            }

            result["data"] = json::object();
            result["data"]["limit"] = limit;
            result["data"]["has_more"] = has_more;
            result["data"]["cursor"] = cursor;
            result["data"]["items"] = logs_array;
            result["data"]["items_count"] = logs_array.size();
        } catch (const std::exception &e) {
            throw MbException(500, std::string("Failed to fetch logs: ") + e.what());
        }

        return result;
    }

    void MbLogDatabase::cleanupThread() {
        // Run cleanup every hour. Wait on the queue mutex so shutdown cannot
        // miss the wakeup, and do not hold the database lock while sleeping.
        const auto cleanup_interval = std::chrono::hours(1);

        while (true) {
            {
                std::unique_lock lock(m_queueMutex);
                m_cv.wait_for(lock, cleanup_interval, [this] {
                    return !m_running.load();
                });
                if (!m_running.load())
                    break;
            }

            deleteOldLogs(configuredLogRetentionDays());
        }
    }

    int MbLogDatabase::configuredLogRetentionDays() const {
        constexpr int kDefaultLogRetentionDays = 5;

        try {
            const auto &cfg = mApp.settings().configs();
            if (cfg.contains("logRetentionDays") && cfg["logRetentionDays"].is_number_integer()) {
                const int days = cfg["logRetentionDays"].get<int>();
                if (days > 0) {
                    return days;
                }
            }
        } catch (...) {
        }

        return kDefaultLogRetentionDays;
    }

    void MbLogDatabase::deleteOldLogs(const int days) {
        try {
            if (!m_session) {
                std::cerr << "MbLogDatabase::deleteOldLogs: Delete error, session is NULL" << std::endl;
                return;
            }

            std::lock_guard lock(m_dbMutexLock);

            // Calculate cutoff timestamp
            const auto cutoff = std::chrono::system_clock::now() - std::chrono::hours(24 * days);
            auto cutoff_seconds = std::chrono::duration_cast<std::chrono::seconds>(
                cutoff.time_since_epoch()).count();

            // Delete old logs
            *m_session << "DELETE FROM mb_logs WHERE created_at < :cutoff",
                    soci::use(cutoff_seconds);

            // Vacuum database periodically to reclaim space
            static int vacuum_counter = 0;
            if (++vacuum_counter % 24 == 0) {
                // Every 24 hours (once per day)
                *m_session << "VACUUM";
            }
        } catch (const std::exception &e) {
            // Use spdlog directly to avoid recursion
            spdlog::error("Failed to delete old logs: {}", e.what());
        }
    }

    std::string MbLogDatabase::buildMinLogWhereCondition(const std::string &level) {
        std::stringstream ss;
        bool first = true;

        ss << "(";

        for (const auto &l: m_logLevels) {
            if (first) {
                ss << std::format("level = '{}'", l);
                first = false;
                if (l == level) break;
                continue;
            }

            ss << std::format(" OR level = '{}'", l);
            if (l == level) break;
        }

        ss << ")";

        return ss.str();
    }
}
