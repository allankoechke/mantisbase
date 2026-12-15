/**
 * @file backup.h
 * @brief Consistent SQLite snapshots and backup archives.
 *
 * Copies the live database with the SQLite online backup API so a WAL is not
 * torn, then packs that snapshot with uploaded files into a zip archive.
 */

#ifndef MB_BACKUP_H
#define MB_BACKUP_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <nlohmann/json.hpp>

#include "exceptions.h"

namespace mb {
    class MantisBase;

    /**
     * @brief Options for one backup run.
     *
     * An empty @ref output_path writes `backups/<id>.zip` under the data directory.
     * The CLI sets @ref force_sync so a large tree still runs in that process.
     * The HTTP handler leaves it false: trees larger than the sync limit run on
     * a background thread instead of the request thread.
     */
    struct BackupOptions {
        std::string output_path;
        bool include_files = true;
        bool include_logs = false;
        bool background = false;
        bool force_sync = false;
        /** When true, a tree over the sync limit fails instead of going to the background. */
        bool reject_if_over_sync_limit = false;
    };

    /**
     * @brief Status of a backup job.
     *
     * `state` is `running`, `completed`, or `failed`.
     */
    struct BackupJob {
        std::string id;
        std::string path;
        std::string state;
        std::string error;
        std::uint64_t bytes = 0;
        bool include_files = true;
        bool include_logs = false;
        bool background = false;
        std::string created_at;

        [[nodiscard]] json toJson() const {
            return {
                {"id", id},
                {"path", path},
                {"state", state},
                {"error", error},
                {"bytes", bytes},
                {"include_files", include_files},
                {"include_logs", include_logs},
                {"background", background},
                {"created_at", created_at},
            };
        }
    };

    /**
     * @brief Create and query consistent data-directory snapshots.
     *
     * SQLite only. The archive holds `backup.json`, a standalone `mantis.db`,
     * uploaded files under `files/`, and `mantis_logs.db` when requested.
     * Restore is a stopped-process replace of the data directory (see the docs).
     */
    class MANTISBASE_API MbBackup {
    public:
        /** Synchronous backups larger than this run in the background unless forced. */
        static constexpr std::uint64_t kDefaultSyncLimitBytes = 64ull * 1024ull * 1024ull;

        explicit MbBackup(const MantisBase &app);
        ~MbBackup();

        MbBackup(const MbBackup &) = delete;
        MbBackup &operator=(const MbBackup &) = delete;

        /**
         * @brief Start a backup, or run it on this thread when it is small enough.
         * @throws MbException 400 when the database is not SQLite, 409 when a
         *         backup is already running, 413 when a synchronous request
         *         exceeds the size limit.
         */
        BackupJob create(const BackupOptions &options);

        [[nodiscard]] std::optional<BackupJob> find(const std::string &id) const;
        [[nodiscard]] std::vector<BackupJob> list() const;

        /**
         * @brief Extract a backup archive into @p destination.
         * @throws MbException if the archive is truncated, an entry escapes
         *         @p destination, or a stored checksum does not match.
         */
        static void extract(const fs::path &archive, const fs::path &destination);

    private:
        struct Worker {
            std::thread thread;
            std::shared_ptr<std::atomic<bool>> done;
        };

        [[nodiscard]] std::uint64_t syncLimitBytes() const;
        [[nodiscard]] std::uint64_t estimateBytes(const BackupOptions &options) const;
        [[nodiscard]] std::uint64_t writeArchive(const BackupOptions &options) const;
        void reapFinished();

        const MantisBase &m_app;
        mutable std::mutex m_mu;
        std::unordered_map<std::string, BackupJob> m_jobs;
        std::vector<Worker> m_workers;
        bool m_active = false;
    };
} // namespace mb

#endif // MB_BACKUP_H
