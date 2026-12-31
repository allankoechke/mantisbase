#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/core/exceptions.h"
#include <private/soci-mktime.h>

#include <cctype>
#include <chrono>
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

        [[noreturn]] void invalidDateTime() {
            throw MbException(400, "Invalid date/time value.");
        }
    }

    std::tm parseEntityDateTime(const std::string &value) {
        const auto input = trim(value);
        if (input.size() < 10 || input[4] != '-' || input[7] != '-') {
            invalidDateTime();
        }

        const int year = parseFixedDigits(input, 0, 4);
        const int month = parseFixedDigits(input, 5, 2);
        const int day = parseFixedDigits(input, 8, 2);
        int hour = 0, minute = 0, second = 0;

        size_t pos = 10;
        if (pos < input.size()) {
            if (input[pos] != 'T' && input[pos] != ' ') {
                invalidDateTime();
            }
            ++pos;
            if (pos + 5 > input.size() || input[pos + 2] != ':') {
                invalidDateTime();
            }
            hour = parseFixedDigits(input, pos, 2);
            minute = parseFixedDigits(input, pos + 3, 2);
            pos += 5;

            // Seconds are optional, as in HTML `datetime-local` values.
            if (pos < input.size() && input[pos] == ':') {
                second = parseFixedDigits(input, pos + 1, 2);
                pos += 3;

                if (pos < input.size() && input[pos] == '.') {
                    ++pos;
                    if (pos >= input.size() || !std::isdigit(static_cast<unsigned char>(input[pos]))) {
                        invalidDateTime();
                    }
                    while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) {
                        ++pos;
                    }
                }
            }
        }

        int offset_seconds = 0;
        if (pos < input.size()) {
            if (input[pos] == 'Z' || input[pos] == 'z') {
                ++pos;
            } else if (input[pos] == '+' || input[pos] == '-') {
                const int sign = input[pos] == '-' ? -1 : 1;
                ++pos;
                const int offset_hour = parseFixedDigits(input, pos, 2);
                pos += 2;
                int offset_minute = 0;
                if (pos < input.size() && input[pos] == ':') {
                    ++pos;
                    offset_minute = parseFixedDigits(input, pos, 2);
                    pos += 2;
                } else if (pos + 2 <= input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) {
                    offset_minute = parseFixedDigits(input, pos, 2);
                    pos += 2;
                }
                if (offset_hour > 23 || offset_minute > 59) {
                    invalidDateTime();
                }
                offset_seconds = sign * ((offset_hour * 3600) + (offset_minute * 60));
            }
        }

        if (pos != input.size()) {
            invalidDateTime();
        }

        using namespace std::chrono;
        const year_month_day date{std::chrono::year{year}, std::chrono::month{static_cast<unsigned>(month)},
                                  std::chrono::day{static_cast<unsigned>(day)}};
        if (year < 1 || !date.ok() || hour > 23 || minute > 59 || second > 60) {
            invalidDateTime();
        }

        // Calendar arithmetic avoids timegm(), which fails before 1970 on Windows
        // and returns -1 for the valid instant 1969-12-31 23:59:59.
        const sys_seconds utc = sys_days{date} + hours{hour} + minutes{minute} + seconds{second - offset_seconds};
        const auto utc_day = floor<days>(utc);
        const year_month_day utc_date{utc_day};
        const int utc_year = static_cast<int>(utc_date.year());
        if (utc_year < 1 || utc_year > 9999) {
            invalidDateTime();
        }
        const hh_mm_ss<seconds> clock{utc - utc_day};

        std::tm tm{};
        tm.tm_year = utc_year - 1900;
        tm.tm_mon = static_cast<int>(static_cast<unsigned>(utc_date.month())) - 1;
        tm.tm_mday = static_cast<int>(static_cast<unsigned>(utc_date.day()));
        tm.tm_hour = static_cast<int>(clock.hours().count());
        tm.tm_min = static_cast<int>(clock.minutes().count());
        tm.tm_sec = static_cast<int>(clock.seconds().count());
        tm.tm_wday = static_cast<int>(weekday{utc_day}.c_encoding());
        tm.tm_yday = static_cast<int>((utc_day - sys_days{utc_date.year() / January / 1}).count());
        tm.tm_isdst = 0;
        return tm;
    }

    std::string dbDateToString(const std::string& db_type, const soci::row& row, const int index)
    {
        // Date columns added to an existing SQLite table by older versions were
        // declared as datetime, which SOCI reads as std::tm.
        if (db_type == "sqlite3" && row.get_properties(index).get_data_type() != soci::dt_date)
        {
            // Treat date as a string by default
            return row.get<std::string>(index);
        }

        // if (row.get_properties(index).get_db_type() == soci::db_date)
        const auto t = row.get<std::tm>(index);
        return tmToStr(t);
    }
}
