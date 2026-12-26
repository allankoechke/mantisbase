#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/core/exceptions.h"
#include <private/soci-mktime.h>

#include <cctype>
#include <ctime>
#include <string>

#include "../../include/mantisbase/mantisbase.h"

namespace mb
{
    std::tm toUtcTime(const std::time_t t)
    {
        // gmtime() writes a process-wide buffer. The server thread and a
        // request thread both format timestamps, and on Windows that race
        // faults. The reentrant call fills a private tm.
        std::tm out{};
#if defined(_WIN32)
        if (gmtime_s(&out, &t) != 0)
            return {};
#else
        if (gmtime_r(&t, &out) == nullptr)
            return {};
#endif
        return out;
    }

    std::tm toLocalTime(const std::time_t t)
    {
        std::tm out{};
#if defined(_WIN32)
        if (localtime_s(&out, &t) != 0)
            return {};
#else
        if (localtime_r(&t, &out) == nullptr)
            return {};
#endif
        return out;
    }

    std::string tmToStr(const std::tm& t)
    {
        char buffer[80];
        const int length = soci::details::format_std_tm(t, buffer, sizeof(buffer));
        std::string iso_string(buffer, length);
        return iso_string;
    }

    std::tm strToTM(const std::string& value)
    {
        auto dt = value;
        std::tm t;

        auto pos = dt.find('T');
        if (pos != std::string::npos) dt[pos] = ' ';
        soci::details::parse_std_tm(dt.c_str(), t);

        return t;
    }

    namespace {
        int parseFixedDigits(const std::string &value, const size_t pos, const size_t count) {
            if (pos + count > value.size()) {
                throw MbException(400, "Invalid date/time value.");
            }
            int out = 0;
            for (size_t i = 0; i < count; ++i) {
                const unsigned char ch = static_cast<unsigned char>(value[pos + i]);
                if (!std::isdigit(ch)) {
                    throw MbException(400, "Invalid date/time value.");
                }
                out = out * 10 + (ch - '0');
            }
            return out;
        }

        std::time_t utcTimegm(std::tm &tm) {
#if defined(_WIN32)
            return _mkgmtime(&tm);
#else
            return timegm(&tm);
#endif
        }
    }

    std::tm parseEntityDateTime(const std::string &value) {
        const auto input = trim(value);
        if (input.size() < 10 || input[4] != '-' || input[7] != '-') {
            throw MbException(400, "Invalid date/time value.");
        }

        std::tm tm{};
        tm.tm_year = parseFixedDigits(input, 0, 4) - 1900;
        tm.tm_mon = parseFixedDigits(input, 5, 2) - 1;
        tm.tm_mday = parseFixedDigits(input, 8, 2);
        tm.tm_isdst = 0;

        size_t pos = 10;
        if (pos == input.size()) {
            tm.tm_hour = 0;
            tm.tm_min = 0;
            tm.tm_sec = 0;
        } else {
            if (input[pos] != 'T' && input[pos] != ' ') {
                throw MbException(400, "Invalid date/time value.");
            }
            ++pos;
            if (pos + 8 > input.size() || input[pos + 2] != ':' || input[pos + 5] != ':') {
                throw MbException(400, "Invalid date/time value.");
            }
            tm.tm_hour = parseFixedDigits(input, pos, 2);
            tm.tm_min = parseFixedDigits(input, pos + 3, 2);
            tm.tm_sec = parseFixedDigits(input, pos + 6, 2);
            pos += 8;

            if (pos < input.size() && input[pos] == '.') {
                ++pos;
                if (pos >= input.size() || !std::isdigit(static_cast<unsigned char>(input[pos]))) {
                    throw MbException(400, "Invalid date/time value.");
                }
                while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) {
                    ++pos;
                }
            }
        }

        int offset_seconds = 0;
        bool has_offset = false;
        if (pos < input.size()) {
            if (input[pos] == 'Z' || input[pos] == 'z') {
                has_offset = true;
                ++pos;
            } else if (input[pos] == '+' || input[pos] == '-') {
                const int sign = input[pos] == '-' ? -1 : 1;
                ++pos;
                if (pos + 2 > input.size()) {
                    throw MbException(400, "Invalid date/time value.");
                }
                const int hour = parseFixedDigits(input, pos, 2);
                pos += 2;
                int minute = 0;
                if (pos < input.size() && input[pos] == ':') {
                    ++pos;
                }
                if (pos + 2 <= input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) {
                    minute = parseFixedDigits(input, pos, 2);
                    pos += 2;
                }
                if (hour > 23 || minute > 59) {
                    throw MbException(400, "Invalid date/time value.");
                }
                offset_seconds = sign * ((hour * 3600) + (minute * 60));
                has_offset = true;
            }
        }

        if (pos != input.size()) {
            throw MbException(400, "Invalid date/time value.");
        }
        if (tm.tm_mon < 0 || tm.tm_mon > 11 || tm.tm_mday < 1 || tm.tm_mday > 31 ||
            tm.tm_hour < 0 || tm.tm_hour > 23 || tm.tm_min < 0 || tm.tm_min > 59 ||
            tm.tm_sec < 0 || tm.tm_sec > 60) {
            throw MbException(400, "Invalid date/time value.");
        }

        if (!has_offset) {
            return tm;
        }

        std::tm utc_tm = tm;
        const auto epoch = utcTimegm(utc_tm);
        if (epoch == static_cast<std::time_t>(-1)) {
            throw MbException(400, "Invalid date/time value.");
        }
        return toUtcTime(epoch - offset_seconds);
    }

    std::string dbDateToString(const std::string& db_type, const soci::row& row, const int index)
    {
        if (db_type == "sqlite3")
        {
            // Treat date as a string by default
            return row.get<std::string>(index);
        }

        // if (row.get_properties(index).get_db_type() == soci::db_date)
        const auto t = row.get<std::tm>(index);
        return tmToStr(t);
    }
}
