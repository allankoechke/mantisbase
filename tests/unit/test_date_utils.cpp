#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "mantisbase/core/exceptions.h"
#include "mantisbase/utils/utils.h"

TEST(DateUtils, ParsesEntityDateTimesAsUtc) {
    const std::vector<std::pair<std::string, std::string>> cases = {
        {"2026-01-02", "2026-01-02 00:00:00"},
        {"2026-01-02 03:04:05", "2026-01-02 03:04:05"},
        {"2026-01-02T03:04:05", "2026-01-02 03:04:05"},
        {"2026-01-02T03:04", "2026-01-02 03:04:00"},
        {"2026-01-02 03:04", "2026-01-02 03:04:00"},
        {"2026-01-02T03:04+01:00", "2026-01-02 02:04:00"},
        {"2026-01-02T03:04:05.678Z", "2026-01-02 03:04:05"},
        {"2026-01-02T03:04:05+03:00", "2026-01-02 00:04:05"},
        {"2026-01-02T03:04:05+0300", "2026-01-02 00:04:05"},
        {"2026-01-02T03:04:05+03", "2026-01-02 00:04:05"},
        {"2026-12-31T23:00:00-05:30", "2027-01-01 04:30:00"},
        {"2024-03-01T01:00:00+02:00", "2024-02-29 23:00:00"},
        {"1969-12-31T23:59:59Z", "1969-12-31 23:59:59"},
        {"1950-06-15T12:00:00Z", "1950-06-15 12:00:00"},
        {"9999-12-31T23:59:59Z", "9999-12-31 23:59:59"},
    };
    for (const auto &[input, expected] : cases) {
        EXPECT_EQ(mb::tmToStr(mb::parseEntityDateTime(input)), expected) << input;
    }
}

TEST(DateUtils, RejectsInvalidEntityDateTimes) {
    const std::vector<std::string> cases = {
        "", "not a date", "2026-13-45", "2026-02-30", "2025-02-29", "0000-01-01",
        "2026-01-02T", "2026-01-02T03", "2026-01-02T03:04:", "2026-01-02T03:04.5",
        "2026-01-02T24:00:00", "2026-01-02T03:60:00", "2026-01-02T03:04:05.",
        "2026-01-02T03:04:05+03:", "2026-01-02T03:04:05+24:00", "2026-01-02T03:04:05 later",
        "9999-12-31T23:00:00-02:00", "0001-01-01T00:00:00+01:00",
    };
    for (const auto &input : cases) {
        try {
            (void)mb::parseEntityDateTime(input);
            ADD_FAILURE() << "accepted `" << input << "`";
        } catch (const mb::MbException &e) {
            EXPECT_EQ(e.code(), 400) << input;
        }
    }
}
