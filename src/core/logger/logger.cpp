#include "../../../include/mantisbase/core/logger/logger.h"
#include "../../../include/mantisbase/core/logger/log_database.h"
#include <spdlog/async.h>
#include <spdlog/sinks/stdout_color_sinks-inl.h>

#include <atomic>
#include <utility>

#include "mantisbase/mantisbase.h"
#include "spdlog/sinks/ansicolor_sink.h"

namespace {
    std::atomic<bool> g_databaseDebugLogs{false};

    std::shared_ptr<spdlog::logger> consoleLogger() {
        if (const auto existing = spdlog::get("mantis_logger"))
            return existing;

        // overrun_oldest never blocks the caller when the console queue is full.
        auto logger = spdlog::create_async_nb<spdlog::sinks::stdout_color_sink_mt>("mantis_logger");
        logger->set_level(spdlog::level::info);
        if (!logger->sinks().empty()) {
            logger->sinks().front()->set_level(spdlog::level::info);
            logger->sinks().front()->set_pattern("[%Y-%m-%d %H:%M:%S] [%-8l] %v");
        }
        return logger;
    }
}

void mb::MbLogger::setLogLevel(const MbLogLevel &level) {
    const auto set_spdlog_level = [&](const spdlog::level::level_enum lvl) {
        const auto logger = spdlog::get("mantis_logger");
        logger->set_level(lvl);

        // Also set sink levels
        for (const auto &sink: logger->sinks()) {
            sink->set_level(lvl);
        }
    };

    switch (level) {
        case MbLogLevel::TRACE:
            set_spdlog_level(spdlog::level::trace);
            break;
        case MbLogLevel::DEBUG:
            set_spdlog_level(spdlog::level::debug);
            break;
        case MbLogLevel::INFO:
            set_spdlog_level(spdlog::level::info);
            break;
        case MbLogLevel::WARN:
            set_spdlog_level(spdlog::level::warn);
            break;
        case MbLogLevel::CRITICAL:
            set_spdlog_level(spdlog::level::critical);
            break;
    }
}

mb::MbLogger::MbLogger(const MantisBase &app)
    : m_logsDb(std::make_unique<MbLogDatabase>(app)), mApp(app) {
    spdlog::set_default_logger(consoleLogger());
}

void mb::MbLogger::setDatabaseDebugLogs(const bool enabled) {
    g_databaseDebugLogs.store(enabled);
}

bool mb::MbLogger::databaseDebugLogs() {
    return g_databaseDebugLogs.load();
}

bool mb::MbLogger::flush() const {
    if (const auto console = spdlog::get("mantis_logger"))
        console->flush();
    if (!isDbInitialized.load())
        return true;
    return m_logsDb->flush();
}

mb::MbLogDatabase &mb::MbLogger::logsDb() const {
    return *m_logsDb;
}

void mb::MbLogger::initDb(const std::string &data_dir) const {
    if (mApp.logs().logsDb().init(data_dir))
        isDbInitialized.store(true);
}

void mb::MbLogger::logToDatabase(const std::string &level, const std::string &origin, const std::string &message,
                               const std::string &details, const json &data) const {
    if (!isDbInitialized.load())
        return;

    // Info, warn, and critical are queued so a request never waits on the log database.
    // Debug and trace stay on the console unless database debug logs are enabled.
    if (level != "info" && level != "warn" && level != "critical" && !databaseDebugLogs())
        return;

    m_logsDb->insertLog(level, origin, message, details, data);
}

void mb::MbLogger::trace(const std::string &origin,
                       const std::string &message,
                       const std::string &details,
                       const json &data) const {
    // Format message for console output
    std::string formatted_msg;
    if (details.empty()) {
        formatted_msg = data.empty()
                            ? fmt::format("{}", message)
                            : fmt::format("{}\n\t— {}", message, data.dump());
    } else {
        formatted_msg = data.empty()
                            ? fmt::format("{} - {}", message, details)
                            : fmt::format("{} - {}\n\t— {}", message, details, data.dump());
    }

    // Call private template method for spdlog console logging
    trace_spdlog("{}", formatted_msg);

    // Log to database with structured format
    logToDatabase("trace", origin, message, details, data);
}

void mb::MbLogger::info(const std::string &origin,
                      const std::string &message,
                      const std::string &details,
                      const json &data) const {
    // Format message for console output
    std::string formatted_msg;
    if (details.empty()) {
        formatted_msg = data.empty()
                            ? fmt::format("{}", message)
                            : fmt::format("{}\n\t— {}", message, data.dump());
    } else {
        formatted_msg = data.empty()
                            ? fmt::format("{} - {}",  message, details)
                            : fmt::format("{} - {}\n\t— {}", message, details, data.dump());
    }

    // Call private template method for spdlog console logging
    info_spdlog("{}", formatted_msg);

    // Log to database with structured format
    logToDatabase("info", origin, message, details, data);
}

void mb::MbLogger::debug(const std::string &origin,
                       const std::string &message,
                       const std::string &details,
                       const json &data) const {
    // Format message for console output
    std::string formatted_msg;
    if (details.empty()) {
        formatted_msg = data.empty()
                            ? fmt::format("{}", message)
                            : fmt::format("{}\n\t— {}", message, data.dump());
    } else {
        formatted_msg = data.empty()
                            ? fmt::format("{} - {}", message, details)
                            : fmt::format("{} - {}\n\t— {}", message, details, data.dump());
    }

    // Call private template method for spdlog console logging
    debug_spdlog("{}", formatted_msg);

    // Log to database with structured format
    logToDatabase("debug", origin, message, details, data);
}

void mb::MbLogger::warn(const std::string &origin,
                      const std::string &message,
                      const std::string &details,
                      const json &data) const {
    // Format message for console output
    std::string formatted_msg;
    if (details.empty()) {
        formatted_msg = data.empty()
                            ? fmt::format("{} | {}", origin, message)
                            : fmt::format("{} | {}\n\t— {}", origin, message, data.dump());
    } else {
        formatted_msg = data.empty()
                            ? fmt::format("{} | {} - {}", origin, message, details)
                            : fmt::format("{} | {} - {}\n\t— {}", origin, message, details, data.dump());
    }

    // Call private template method for spdlog console logging
    warn_spdlog("{}", formatted_msg);

    // Log to database with structured format
    logToDatabase("warn", origin, message, details, data);
}

void mb::MbLogger::critical(const std::string &origin,
                          const std::string &message,
                          const std::string &details,
                          const json &data) const {
    // Format message for console output
    std::string formatted_msg;
    if (details.empty()) {
        formatted_msg = data.empty()
                            ? fmt::format("{} | {}", origin, message)
                            : fmt::format("[{}] {}\n\t— {}", origin, message, data.dump());
    } else {
        formatted_msg = data.empty()
                            ? fmt::format("{} | {} - {}", origin, message, details)
                            : fmt::format("{} | {} - {}\n\t— {}", origin, message, details, data.dump());
    }

    // Call private template method for spdlog console logging
    critical_spdlog("{}", formatted_msg);

    // Log to database with structured format
    logToDatabase("critical", origin, message, details, data);
}

#ifdef MB_SCRIPTING_ENABLED
void mb::MbLogger::jsInfo(const std::string &message) const {
    info("Scripting", message);
}

void mb::MbLogger::jsWarn(const std::string &message) const {
    warn("Scripting", message);
}

void mb::MbLogger::jsError(const std::string &message) const {
    critical("Scripting", message);
}

void mb::MbLogger::jsCritical(const std::string &message) const {
    critical("Scripting", message);
}

void mb::MbLogger::jsDebug(const std::string &message) const {
    debug("Scripting", message);
}

void mb::MbLogger::jsTrace(const std::string &message) const {
    trace("Scripting", message);
}
#endif
