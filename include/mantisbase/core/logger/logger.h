/**
 * @file logger.h
 * @brief Structured logging wrapper around spdlog with optional SQLite persistence.
 *
 * Created by allan on 12/05/2025.
 */

#ifndef MB_LOGGER_H
#define MB_LOGGER_H

#include <iostream>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <memory>

#include "log_database.h"
#include "../../utils/utils.h"
#include "../../core/types.h"

namespace mb {
    using json = nlohmann::json;

    // Forward declaration
    class MbLogDatabase;

    /**
     * @brief Log severity levels mirrored in spdlog and the log database.
     */
    typedef enum class MbLogLevel : uint8_t {
        TRACE = 0,
        DEBUG,
        INFO,
        WARN,
        CRITICAL
    } MbLogLevel;

    /**
     * A wrapper class around the `spdlog's` logging functions.
     * For more info, check docs here: @see https://github.com/gabime/spdlog
     */
    class MANTISBASE_API MbLogger {
        std::unique_ptr<MbLogDatabase> m_logsDb;
        const MantisBase &mApp;

    public:
        explicit MbLogger(const MantisBase &app);

        static void setLogLevel(const MbLogLevel &level = MbLogLevel::INFO);

        /**
         * @brief Get the log database instance (for API access).
         * @return Pointer to MbLogDatabase instance, or nullptr if not initialized
         */
        [[nodiscard]] MbLogDatabase &logsDb() const;

        /**
         * @brief Initialize database connection.
         */
        void initDb(const std::string &data_dir = "") const;

        // Logging methods with structured format:
        // - origin: Component/system origin (System, MbAuth, MbDatabase, MbEntity, MbEntitySchema, etc.)
        // - message: Short message (e.g., "MbAuth Failed", "MbDatabase Connected")
        // - details: Long description of the message
        // - data: Optional JSON object/array with additional data
        void trace(const std::string &origin,
                   const std::string &message,
                   const std::string &details = "",
                   const json &data = json::object()) const;

        void info(const std::string &origin,
                  const std::string &message,
                  const std::string &details = "",
                  const json &data = json::object()) const;

        void debug(const std::string &origin,
                   const std::string &message,
                   const std::string &details = "",
                   const json &data = json::object()) const;

        void warn(const std::string &origin,
                  const std::string &message,
                  const std::string &details = "",
                  const json &data = json::object()) const;

        void critical(const std::string &origin,
                      const std::string &message,
                      const std::string &details = "",
                      const json &data = json::object()) const;

#ifdef MB_SCRIPTING_ENABLED
        void jsInfo(const std::string &message) const;
        void jsWarn(const std::string &message) const;
        void jsError(const std::string &message) const;
        void jsCritical(const std::string &message) const;
        void jsDebug(const std::string &message) const;
        void jsTrace(const std::string &message) const;
#endif

        inline static std::atomic<bool> isDbInitialized = false;

        /**
         * When false (the default), debug and trace stay on the console.
         * Info, warn, and critical are still queued for `mb_logs`.
         */
        static void setDatabaseDebugLogs(bool enabled);
        [[nodiscard]] static bool databaseDebugLogs();

        /**
         * Wait until queued log rows have been written.
         * @return true when the database queue is idle
         */
        bool flush() const;

    private:
        template<typename... Args>
        static void trace_spdlog(fmt::format_string<Args...> msg, Args &&... args) {
            spdlog::trace(msg, std::forward<Args>(args)...);
        }

        template<typename... Args>
        static void info_spdlog(fmt::format_string<Args...> msg, Args &&... args) {
            spdlog::info(msg, std::forward<Args>(args)...);
        }

        template<typename... Args>
        static void debug_spdlog(fmt::format_string<Args...> msg, Args &&... args) {
            spdlog::debug(msg, std::forward<Args>(args)...);
        }

        template<typename... Args>
        static void warn_spdlog(fmt::format_string<Args...> msg, Args &&... args) {
            spdlog::warn(msg, std::forward<Args>(args)...);
        }

        template<typename... Args>
        static void critical_spdlog(fmt::format_string<Args...> msg, Args &&... args) {
            spdlog::critical(msg, std::forward<Args>(args)...);
        }

        void logToDatabase(const std::string &level,
                           const std::string &origin,
                           const std::string &message,
                           const std::string &details,
                           const json &data = json::object()) const;
    };
}

// Macro to automatically insert logger with function name
inline std::string getFile(const std::string &path) {
    const std::filesystem::path p = path;
    return p.filename().string();
}

#define MB_FUNC() std::format("{} - {}()", getFile(__FILE__), __FUNCTION__)

#endif // MB_LOGGER_H
