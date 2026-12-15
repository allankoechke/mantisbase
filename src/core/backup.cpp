#include "mantisbase/core/backup.h"

#include "mantisbase/core/database.h"
#include "mantisbase/core/files.h"
#include "mantisbase/core/logger/logger.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

#include <fmt/format.h>
#include <soci/soci.h>
#include <soci/sqlite3/soci-sqlite3.h>

#include "../../3rdParty/soci/3rdparty/sqlite3/sqlite3.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <system_error>

namespace mb {
    namespace {
        constexpr std::uint32_t kLocalHeaderSig = 0x04034b50u;
        constexpr std::uint32_t kCentralHeaderSig = 0x02014b50u;
        constexpr std::uint32_t kEocdSig = 0x06054b50u;
        constexpr std::uint32_t kZip64EocdSig = 0x06064b50u;
        constexpr std::uint32_t kZip64LocatorSig = 0x07064b50u;
        constexpr std::uint16_t kZip64ExtraId = 0x0001u;
        constexpr std::uint32_t kZip32Max = 0xffffffffu;

        std::uint32_t crc32Update(std::uint32_t crc, const unsigned char *data, std::size_t len) {
            crc = ~crc;
            for (std::size_t i = 0; i < len; ++i) {
                crc ^= data[i];
                for (int bit = 0; bit < 8; ++bit) {
                    const std::uint32_t mask = -(crc & 1u);
                    crc = (crc >> 1) ^ (0xedb88320u & mask);
                }
            }
            return ~crc;
        }

        void write16(std::ostream &out, std::uint16_t value) {
            const unsigned char bytes[2] = {
                static_cast<unsigned char>(value & 0xffu),
                static_cast<unsigned char>((value >> 8) & 0xffu),
            };
            out.write(reinterpret_cast<const char *>(bytes), 2);
        }

        void write32(std::ostream &out, std::uint32_t value) {
            const unsigned char bytes[4] = {
                static_cast<unsigned char>(value & 0xffu),
                static_cast<unsigned char>((value >> 8) & 0xffu),
                static_cast<unsigned char>((value >> 16) & 0xffu),
                static_cast<unsigned char>((value >> 24) & 0xffu),
            };
            out.write(reinterpret_cast<const char *>(bytes), 4);
        }

        void write64(std::ostream &out, std::uint64_t value) {
            write32(out, static_cast<std::uint32_t>(value & 0xffffffffu));
            write32(out, static_cast<std::uint32_t>(value >> 32));
        }

        std::uint16_t read16(std::istream &in) {
            unsigned char bytes[2];
            in.read(reinterpret_cast<char *>(bytes), 2);
            if (in.gcount() != 2)
                throw MbException(400, "Backup archive is truncated");
            return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
        }

        std::uint32_t read32(std::istream &in) {
            unsigned char bytes[4];
            in.read(reinterpret_cast<char *>(bytes), 4);
            if (in.gcount() != 4)
                throw MbException(400, "Backup archive is truncated");
            return static_cast<std::uint32_t>(bytes[0]) |
                   (static_cast<std::uint32_t>(bytes[1]) << 8) |
                   (static_cast<std::uint32_t>(bytes[2]) << 16) |
                   (static_cast<std::uint32_t>(bytes[3]) << 24);
        }

        std::uint64_t read64(std::istream &in) {
            const auto lo = read32(in);
            const auto hi = read32(in);
            return static_cast<std::uint64_t>(lo) | (static_cast<std::uint64_t>(hi) << 32);
        }

        void dosTimestamp(std::uint16_t &dos_time, std::uint16_t &dos_date) {
            const std::tm utc = toUtcTime(std::time(nullptr));
            dos_time = static_cast<std::uint16_t>((utc.tm_hour << 11) | (utc.tm_min << 5) | (utc.tm_sec / 2));
            dos_date = static_cast<std::uint16_t>(((utc.tm_year - 80) << 9) | ((utc.tm_mon + 1) << 5) | utc.tm_mday);
        }

        bool safeArchiveName(const std::string &name) {
            if (name.empty() || name.size() > 65535)
                return false;
            if (name.front() == '/' || name.front() == '\\')
                return false;
            if (name.find(':') != std::string::npos)
                return false;
            const fs::path path{name};
            return std::ranges::none_of(path, [](const fs::path &part) { return part == ".."; });
        }

        std::uint64_t fileBytes(const fs::path &path) {
            std::error_code ec;
            if (!fs::is_regular_file(path, ec))
                return 0;
            const auto size = fs::file_size(path, ec);
            return ec ? 0 : size;
        }

        std::uint64_t treeBytes(const fs::path &root) {
            std::error_code ec;
            if (!fs::exists(root, ec))
                return 0;
            std::uint64_t total = 0;
            for (const auto &entry: fs::recursive_directory_iterator(root, ec)) {
                if (ec)
                    break;
                if (entry.is_regular_file())
                    total += entry.file_size();
            }
            return total;
        }

        struct ZipEntry {
            std::string name;
            std::uint32_t crc = 0;
            std::uint64_t size = 0;
            std::uint64_t offset = 0;
            std::uint16_t dos_time = 0;
            std::uint16_t dos_date = 0;
        };

        class ZipWriter {
        public:
            explicit ZipWriter(const fs::path &path)
                : m_out(path, std::ios::binary | std::ios::trunc) {
                if (!m_out)
                    throw MbException(500, std::format("Could not open backup archive `{}`", path.string()));
            }

            void addBytes(const std::string &name, const std::string &bytes) {
                std::size_t offset = 0;
                writeEntry(name, bytes.size(), [&](char *buf, std::size_t n) {
                    if (offset >= bytes.size())
                        return std::size_t{0};
                    const auto take = std::min(n, bytes.size() - offset);
                    std::memcpy(buf, bytes.data() + offset, take);
                    offset += take;
                    return take;
                });
            }

            void addFile(const std::string &name, const fs::path &path) {
                const auto size = fs::file_size(path);
                std::ifstream in(path, std::ios::binary);
                if (!in)
                    throw MbException(500, std::format("Could not read `{}` for backup", path.string()));
                writeEntry(name, size, [&](char *buf, std::size_t n) {
                    in.read(buf, static_cast<std::streamsize>(n));
                    if (in.bad())
                        throw MbException(500, std::format("Could not read `{}` for backup", path.string()));
                    return static_cast<std::size_t>(in.gcount());
                });
            }

            void finish() {
                const auto central_offset = static_cast<std::uint64_t>(m_out.tellp());
                bool need_zip64 = m_entries.size() > 0xffffu || central_offset >= kZip32Max;
                for (const auto &entry: m_entries) {
                    if (entry.size >= kZip32Max || entry.offset >= kZip32Max)
                        need_zip64 = true;

                    const bool size64 = entry.size >= kZip32Max;
                    const bool offset64 = entry.offset >= kZip32Max;
                    std::string extra;
                    if (size64 || offset64) {
                        const std::uint16_t extra_size = static_cast<std::uint16_t>((size64 ? 16 : 0) + (offset64 ? 8 : 0));
                        extra.resize(4u + extra_size);
                        extra[0] = 0x01;
                        extra[1] = 0x00;
                        extra[2] = static_cast<char>(extra_size & 0xffu);
                        extra[3] = static_cast<char>((extra_size >> 8) & 0xffu);
                        std::size_t at = 4;
                        auto put64 = [&](std::uint64_t value) {
                            for (int i = 0; i < 8; ++i)
                                extra[at++] = static_cast<char>((value >> (8 * i)) & 0xffu);
                        };
                        if (size64) {
                            put64(entry.size);
                            put64(entry.size);
                        }
                        if (offset64)
                            put64(entry.offset);
                    }

                    write32(m_out, kCentralHeaderSig);
                    write16(m_out, need_zip64 ? 45 : 20);
                    write16(m_out, size64 || offset64 ? 45 : 20);
                    write16(m_out, 0);
                    write16(m_out, 0);
                    write16(m_out, entry.dos_time);
                    write16(m_out, entry.dos_date);
                    write32(m_out, entry.crc);
                    write32(m_out, size64 ? kZip32Max : static_cast<std::uint32_t>(entry.size));
                    write32(m_out, size64 ? kZip32Max : static_cast<std::uint32_t>(entry.size));
                    write16(m_out, static_cast<std::uint16_t>(entry.name.size()));
                    write16(m_out, static_cast<std::uint16_t>(extra.size()));
                    write16(m_out, 0);
                    write16(m_out, 0);
                    write16(m_out, 0);
                    write32(m_out, 0);
                    write32(m_out, offset64 ? kZip32Max : static_cast<std::uint32_t>(entry.offset));
                    m_out.write(entry.name.data(), static_cast<std::streamsize>(entry.name.size()));
                    if (!extra.empty())
                        m_out.write(extra.data(), static_cast<std::streamsize>(extra.size()));
                }

                const auto central_end = static_cast<std::uint64_t>(m_out.tellp());
                const auto central_size = central_end - central_offset;
                if (central_size >= kZip32Max)
                    need_zip64 = true;

                if (need_zip64) {
                    const auto zip64_offset = central_end;
                    write32(m_out, kZip64EocdSig);
                    write64(m_out, 44);
                    write16(m_out, 45);
                    write16(m_out, 45);
                    write32(m_out, 0);
                    write32(m_out, 0);
                    write64(m_out, m_entries.size());
                    write64(m_out, m_entries.size());
                    write64(m_out, central_size);
                    write64(m_out, central_offset);

                    write32(m_out, kZip64LocatorSig);
                    write32(m_out, 0);
                    write64(m_out, zip64_offset);
                    write32(m_out, 1);
                }

                write32(m_out, kEocdSig);
                write16(m_out, 0);
                write16(m_out, 0);
                write16(m_out, need_zip64 || m_entries.size() > 0xffffu ? 0xffffu : static_cast<std::uint16_t>(m_entries.size()));
                write16(m_out, need_zip64 || m_entries.size() > 0xffffu ? 0xffffu : static_cast<std::uint16_t>(m_entries.size()));
                write32(m_out, need_zip64 || central_size >= kZip32Max ? kZip32Max : static_cast<std::uint32_t>(central_size));
                write32(m_out, need_zip64 || central_offset >= kZip32Max ? kZip32Max : static_cast<std::uint32_t>(central_offset));
                write16(m_out, 0);
                if (!m_out)
                    throw MbException(500, "Could not finish the backup archive");
            }

        private:
            template <typename ReadFn>
            void writeEntry(const std::string &name, std::uint64_t size, ReadFn read) {
                if (!safeArchiveName(name))
                    throw MbException(500, std::format("Refusing to store backup entry `{}`", name));

                std::uint16_t dos_time = 0;
                std::uint16_t dos_date = 0;
                dosTimestamp(dos_time, dos_date);

                const bool size64 = size >= kZip32Max;
                const auto header_pos = static_cast<std::uint64_t>(m_out.tellp());
                std::string extra;
                if (size64) {
                    extra.resize(20);
                    extra[0] = 0x01;
                    extra[1] = 0x00;
                    extra[2] = 16;
                    extra[3] = 0;
                    for (int i = 0; i < 8; ++i) {
                        extra[4 + i] = static_cast<char>((size >> (8 * i)) & 0xffu);
                        extra[12 + i] = static_cast<char>((size >> (8 * i)) & 0xffu);
                    }
                }

                write32(m_out, kLocalHeaderSig);
                write16(m_out, size64 ? 45 : 20);
                write16(m_out, 0);
                write16(m_out, 0);
                write16(m_out, dos_time);
                write16(m_out, dos_date);
                const auto crc_pos = m_out.tellp();
                write32(m_out, 0);
                write32(m_out, size64 ? kZip32Max : static_cast<std::uint32_t>(size));
                write32(m_out, size64 ? kZip32Max : static_cast<std::uint32_t>(size));
                write16(m_out, static_cast<std::uint16_t>(name.size()));
                write16(m_out, static_cast<std::uint16_t>(extra.size()));
                m_out.write(name.data(), static_cast<std::streamsize>(name.size()));
                if (!extra.empty())
                    m_out.write(extra.data(), static_cast<std::streamsize>(extra.size()));

                std::uint32_t crc = 0;
                std::uint64_t written = 0;
                std::vector<char> buf(64 * 1024);
                while (written < size) {
                    const auto want = static_cast<std::size_t>(std::min<std::uint64_t>(buf.size(), size - written));
                    const auto got = read(buf.data(), want);
                    if (got == 0)
                        throw MbException(500, std::format("Short read while archiving `{}`", name));
                    crc = crc32Update(crc, reinterpret_cast<const unsigned char *>(buf.data()), got);
                    m_out.write(buf.data(), static_cast<std::streamsize>(got));
                    written += got;
                }

                const auto end_pos = m_out.tellp();
                m_out.seekp(crc_pos);
                write32(m_out, crc);
                m_out.seekp(end_pos);
                if (!m_out)
                    throw MbException(500, std::format("Could not write backup entry `{}`", name));

                ZipEntry entry;
                entry.name = name;
                entry.crc = crc;
                entry.size = size;
                entry.offset = header_pos;
                entry.dos_time = dos_time;
                entry.dos_date = dos_date;
                m_entries.push_back(std::move(entry));
            }

            std::ofstream m_out;
            std::vector<ZipEntry> m_entries;
        };

        void removeSidecars(const fs::path &db_path) {
            std::error_code ec;
            fs::remove(fs::path(db_path.string() + "-wal"), ec);
            fs::remove(fs::path(db_path.string() + "-shm"), ec);
        }

        void snapshotConnection(sqlite3 *source, const fs::path &dest) {
            std::error_code ec;
            fs::remove(dest, ec);
            removeSidecars(dest);

            sqlite3 *destination = nullptr;
            if (sqlite3_open(dest.string().c_str(), &destination) != SQLITE_OK) {
                const std::string message = destination ? sqlite3_errmsg(destination) : "open failed";
                if (destination)
                    sqlite3_close(destination);
                throw MbException(500, std::format("Could not open backup destination: {}", message));
            }
            sqlite3_busy_timeout(destination, 30000);

            sqlite3_backup *backup = sqlite3_backup_init(destination, "main", source, "main");
            if (!backup) {
                const std::string message = sqlite3_errmsg(destination);
                sqlite3_close(destination);
                fs::remove(dest, ec);
                throw MbException(500, std::format("SQLite backup init failed: {}", message));
            }

            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
            int rc = SQLITE_OK;
            while (true) {
                rc = sqlite3_backup_step(backup, 64);
                if (rc == SQLITE_DONE)
                    break;
                if (rc == SQLITE_OK)
                    continue;
                if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) {
                    if (std::chrono::steady_clock::now() > deadline)
                        break;
                    sqlite3_sleep(25);
                    continue;
                }
                break;
            }

            const int finish_rc = sqlite3_backup_finish(backup);
            if (rc != SQLITE_DONE || (finish_rc != SQLITE_OK && finish_rc != SQLITE_DONE)) {
                const std::string message = sqlite3_errmsg(destination);
                sqlite3_close(destination);
                fs::remove(dest, ec);
                removeSidecars(dest);
                throw MbException(500, std::format("SQLite backup failed: {}", message));
            }

            // Fold the snapshot into one file so restore does not depend on a WAL.
            char *exec_error = nullptr;
            const int journal_rc = sqlite3_exec(destination, "PRAGMA journal_mode=DELETE", nullptr, nullptr, &exec_error);
            if (exec_error)
                sqlite3_free(exec_error);
            sqlite3_close(destination);
            removeSidecars(dest);
            if (journal_rc != SQLITE_OK)
                throw MbException(500, "Could not finalize the SQLite snapshot");

            soci::session check(soci::sqlite3, std::format("db={} timeout=30", dest.string()));
            std::string integrity;
            check << "PRAGMA integrity_check", soci::into(integrity);
            if (integrity != "ok")
                throw MbException(500, std::format("Snapshot failed integrity_check: {}", integrity));
        }

        void snapshotSession(soci::session &sql, const fs::path &dest) {
            auto *backend = static_cast<soci::sqlite3_session_backend *>(sql.get_backend());
            if (backend == nullptr || backend->conn_ == nullptr)
                throw MbException(500, "SQLite connection is not available for backup");
            snapshotConnection(reinterpret_cast<sqlite3 *>(backend->conn_), dest);
        }

        fs::path resolvedOutput(const fs::path &path) {
            std::error_code ec;
            if (fs::is_directory(path, ec))
                throw MbException(400, std::format("Backup output `{}` is a directory", path.string()));
            if (path.has_parent_path())
                fs::create_directories(path.parent_path());
            return fs::absolute(path);
        }
    } // namespace

    MbBackup::MbBackup(const MantisBase &app) : m_app(app) {
    }

    MbBackup::~MbBackup() {
        std::vector<std::thread> threads;
        {
            std::lock_guard lock(m_mu);
            for (auto &worker: m_workers) {
                if (worker.thread.joinable())
                    threads.push_back(std::move(worker.thread));
            }
            m_workers.clear();
        }
        for (auto &thread: threads) {
            if (thread.joinable())
                thread.join();
        }
    }

    std::uint64_t MbBackup::syncLimitBytes() const {
        const auto raw = getEnvOrDefault("MB_BACKUP_SYNC_LIMIT_BYTES", "");
        if (raw.empty())
            return kDefaultSyncLimitBytes;
        try {
            return std::stoull(raw);
        } catch (const std::exception &) {
            throw MbException(500, "MB_BACKUP_SYNC_LIMIT_BYTES is not a valid byte count");
        }
    }

    std::uint64_t MbBackup::estimateBytes(const BackupOptions &options) const {
        const auto data_dir = fs::path(m_app.dataDir());
        std::uint64_t total = fileBytes(data_dir / "mantis.db") + fileBytes(data_dir / "mantis.db-wal");
        if (options.include_logs)
            total += fileBytes(data_dir / "mantis_logs.db") + fileBytes(data_dir / "mantis_logs.db-wal");
        if (options.include_files)
            total += treeBytes(m_app.files().filesBaseDir());
        return total;
    }

    std::uint64_t MbBackup::writeArchive(const BackupOptions &options) const {
        if (m_app.dbType() != "sqlite3") {
            throw MbException(400,
                              "Online backup is available for SQLite. Stop the server and use your database "
                              "engine's dump tool, then archive the data directory files/ folder.");
        }

        const auto output = resolvedOutput(options.output_path);
        const auto live_db = fs::path(m_app.dataDir()) / "mantis.db";
        if (output == fs::absolute(live_db) || output == fs::absolute(fs::path(m_app.dataDir()) / "mantis_logs.db"))
            throw MbException(400, "Backup output cannot replace a live database file");

        const auto tmp = fs::path(m_app.dataDir()) / "backups" / (".tmp-" + generateShortId(8));
        fs::create_directories(tmp);
        struct TmpGuard {
            fs::path path;
            ~TmpGuard() {
                std::error_code ec;
                fs::remove_all(path, ec);
            }
        } guard{tmp};

        const auto db_snapshot = tmp / "mantis.db";
        {
            const auto sql = m_app.db().session();
            snapshotSession(*sql, db_snapshot);
        }

        std::optional<fs::path> log_snapshot;
        if (options.include_logs) {
            const auto log_path = fs::path(m_app.dataDir()) / "mantis_logs.db";
            if (!fs::exists(log_path))
                throw MbException(404, "Log database was not found");
            log_snapshot = tmp / "mantis_logs.db";
            soci::session log_sql(soci::sqlite3, std::format("db={} timeout=30", log_path.string()));
            snapshotSession(log_sql, *log_snapshot);
        }

        try {
            ZipWriter zip(output);
            const json manifest = {
                {"format", 1},
                {"created_at", getCurrentTimestampUTC()},
                {"database", "sqlite3"},
                {"include_files", options.include_files},
                {"include_logs", options.include_logs},
                {"app_version", MantisBase::appVersion()},
            };
            zip.addBytes("backup.json", manifest.dump(2));
            zip.addFile("mantis.db", db_snapshot);
            if (log_snapshot.has_value())
                zip.addFile("mantis_logs.db", *log_snapshot);

            if (options.include_files) {
                const auto root = m_app.files().filesBaseDir();
                std::error_code ec;
                if (fs::exists(root, ec)) {
                    for (const auto &entry: fs::recursive_directory_iterator(root)) {
                        if (!entry.is_regular_file())
                            continue;
                        const auto relative = fs::relative(entry.path(), root).generic_string();
                        const auto name = "files/" + relative;
                        if (!safeArchiveName(name))
                            throw MbException(500, std::format("Unsafe file path in the data directory: {}", name));
                        zip.addFile(name, entry.path());
                    }
                }
            }
            zip.finish();
        } catch (...) {
            std::error_code ec;
            fs::remove(output, ec);
            throw;
        }

        return fs::file_size(output);
    }

    void MbBackup::reapFinished() {
        std::vector<std::thread> finished;
        {
            std::lock_guard lock(m_mu);
            std::vector<Worker> still;
            still.reserve(m_workers.size());
            for (auto &worker: m_workers) {
                if (worker.done && worker.done->load() && worker.thread.joinable())
                    finished.push_back(std::move(worker.thread));
                else
                    still.push_back(std::move(worker));
            }
            m_workers = std::move(still);
        }
        for (auto &thread: finished)
            thread.join();
    }

    BackupJob MbBackup::create(const BackupOptions &options) {
        if (m_app.dbType() != "sqlite3") {
            throw MbException(400,
                              "Online backup is available for SQLite. Stop the server and use your database "
                              "engine's dump tool, then archive the data directory files/ folder.");
        }

        reapFinished();

        BackupOptions resolved = options;
        const auto id = generateShortId(16);
        if (resolved.output_path.empty()) {
            const auto dir = fs::path(m_app.dataDir()) / "backups";
            fs::create_directories(dir);
            resolved.output_path = (dir / (id + ".zip")).string();
        }

        const auto estimate = estimateBytes(resolved);
        const auto limit = syncLimitBytes();
        const bool over_limit = estimate > limit;
        if (!resolved.force_sync && over_limit && resolved.reject_if_over_sync_limit && !resolved.background) {
            throw MbException(413,
                              "Backup is larger than the synchronous limit. "
                              "Retry with \"background\": true.");
        }
        const bool background = !resolved.force_sync && (resolved.background || over_limit);

        BackupJob job;
        job.id = id;
        job.path = fs::absolute(resolved.output_path).string();
        job.state = "running";
        job.include_files = resolved.include_files;
        job.include_logs = resolved.include_logs;
        job.background = background;
        job.created_at = getCurrentTimestampUTC();
        resolved.output_path = job.path;

        {
            std::lock_guard lock(m_mu);
            if (m_active)
                throw MbException(409, "A backup is already running");
            m_active = true;
            m_jobs.emplace(id, job);
        }

        auto work = [this, id, resolved]() {
            std::uint64_t bytes = 0;
            std::string error;
            try {
                bytes = writeArchive(resolved);
            } catch (const std::exception &ex) {
                error = ex.what();
            } catch (...) {
                error = "Unknown backup error";
            }

            {
                std::lock_guard lock(m_mu);
                auto &stored = m_jobs.at(id);
                if (error.empty()) {
                    stored.state = "completed";
                    stored.bytes = bytes;
                    stored.path = resolved.output_path;
                } else {
                    stored.state = "failed";
                    stored.error = error;
                }
                m_active = false;
            }

            if (error.empty()) {
                m_app.logger().info("Backup", "Snapshot written",
                                    fmt::format("Wrote {} bytes to `{}`", bytes, resolved.output_path));
            } else {
                m_app.logger().critical("Backup", "Snapshot failed", error);
            }
        };

        if (background) {
            auto done = std::make_shared<std::atomic<bool>>(false);
            try {
                std::thread thread([work, done]() {
                    work();
                    done->store(true);
                });
                std::lock_guard lock(m_mu);
                m_workers.push_back(Worker{std::move(thread), done});
            } catch (...) {
                std::lock_guard lock(m_mu);
                m_active = false;
                m_jobs.at(id).state = "failed";
                m_jobs.at(id).error = "Could not start the backup thread";
                throw MbException(500, "Could not start the backup thread");
            }
        } else {
            work();
        }

        std::lock_guard lock(m_mu);
        return m_jobs.at(id);
    }

    std::optional<BackupJob> MbBackup::find(const std::string &id) const {
        std::lock_guard lock(m_mu);
        const auto it = m_jobs.find(id);
        if (it == m_jobs.end())
            return std::nullopt;
        return it->second;
    }

    std::vector<BackupJob> MbBackup::list() const {
        std::lock_guard lock(m_mu);
        std::vector<BackupJob> jobs;
        jobs.reserve(m_jobs.size());
        for (const auto &item: m_jobs)
            jobs.push_back(item.second);
        std::ranges::sort(jobs, [](const BackupJob &a, const BackupJob &b) { return a.created_at < b.created_at; });
        return jobs;
    }

    void MbBackup::extract(const fs::path &archive, const fs::path &destination) {
        std::ifstream in(archive, std::ios::binary);
        if (!in)
            throw MbException(400, std::format("Could not open backup archive `{}`", archive.string()));

        fs::create_directories(destination);
        const auto root = fs::weakly_canonical(destination);

        auto readZip64Size = [](std::istream &stream, std::uint16_t extra_len, std::uint32_t size32) {
            std::uint64_t size = size32;
            std::uint16_t left = extra_len;
            while (left >= 4) {
                const auto id = read16(stream);
                const auto field = read16(stream);
                left = static_cast<std::uint16_t>(left - 4);
                if (field > left)
                    throw MbException(400, "Backup archive extra field is truncated");
                if (id == kZip64ExtraId && size32 == kZip32Max) {
                    if (field < 8)
                        throw MbException(400, "Backup archive ZIP64 extra field is truncated");
                    size = read64(stream);
                    const auto skip = static_cast<std::uint16_t>(field - 8);
                    stream.seekg(skip, std::ios::cur);
                } else {
                    stream.seekg(field, std::ios::cur);
                }
                left = static_cast<std::uint16_t>(left - field);
            }
            if (left != 0)
                stream.seekg(left, std::ios::cur);
            return size;
        };

        while (in && in.peek() != EOF) {
            const auto signature = read32(in);
            if (signature == kCentralHeaderSig || signature == kEocdSig || signature == kZip64EocdSig)
                return;
            if (signature != kLocalHeaderSig)
                throw MbException(400, "Backup archive is not a zip file");

            read16(in); // version
            const auto flags = read16(in);
            const auto method = read16(in);
            read16(in); // time
            read16(in); // date
            const auto crc = read32(in);
            const auto comp32 = read32(in);
            const auto uncomp32 = read32(in);
            const auto name_len = read16(in);
            const auto extra_len = read16(in);
            if ((flags & 0x1u) != 0)
                throw MbException(400, "Encrypted backup archives are not supported");
            if (method != 0)
                throw MbException(400, "Compressed backup entries are not supported");
            if ((flags & 0x8u) != 0)
                throw MbException(400, "Backup archive data descriptors are not supported");

            std::string name(name_len, '\0');
            in.read(name.data(), name_len);
            if (in.gcount() != name_len)
                throw MbException(400, "Backup archive is truncated");

            const auto size = extra_len == 0 ? static_cast<std::uint64_t>(comp32) : readZip64Size(in, extra_len, comp32);
            if (uncomp32 != kZip32Max && uncomp32 != comp32 && extra_len == 0)
                throw MbException(400, "Backup archive entry sizes do not match");
            if (!safeArchiveName(name))
                throw MbException(400, std::format("Backup entry `{}` escapes the destination", name));

            const fs::path relative{name};
            const auto parent = destination / relative.parent_path();
            fs::create_directories(parent);
            const auto output = fs::weakly_canonical(destination / relative);
            const auto root_text = root.generic_string();
            const auto output_text = output.generic_string();
            if (output_text != root_text && !output_text.starts_with(root_text + "/"))
                throw MbException(400, std::format("Backup entry `{}` escapes the destination", name));

            std::ofstream out(output, std::ios::binary | std::ios::trunc);
            if (!out)
                throw MbException(500, std::format("Could not write `{}`", output.string()));

            std::uint32_t actual_crc = 0;
            std::uint64_t left = size;
            std::vector<char> buf(64 * 1024);
            while (left > 0) {
                const auto want = static_cast<std::size_t>(std::min<std::uint64_t>(buf.size(), left));
                in.read(buf.data(), static_cast<std::streamsize>(want));
                const auto got = static_cast<std::size_t>(in.gcount());
                if (got != want)
                    throw MbException(400, "Backup archive is truncated");
                actual_crc = crc32Update(actual_crc, reinterpret_cast<const unsigned char *>(buf.data()), got);
                out.write(buf.data(), static_cast<std::streamsize>(got));
                left -= got;
            }
            if (actual_crc != crc)
                throw MbException(400, std::format("Checksum mismatch for backup entry `{}`", name));
        }
    }
} // namespace mb
