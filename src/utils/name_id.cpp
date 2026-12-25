#include "../../include/mantisbase/utils/name_id.h"

#include <cctype>
#include <cstdint>
#include <vector>

#include <sqids/sqids.hpp>

namespace mb {
    namespace {
        const sqidscxx::Sqids<std::uint64_t> &nameSqids() {
            static const sqidscxx::Sqids<std::uint64_t> sqids{[] {
                sqidscxx::SqidsOptions options;
                options.minLength = kNameSqidMinLength;
                return options;
            }()};
            return sqids;
        }

        bool isNameChar(const unsigned char c) {
            return std::isalnum(c) || c == '_';
        }
    }

    std::string encodeNameSqid(const std::string_view name) {
        if (name.empty())
            return {};

        std::vector<std::uint64_t> numbers;
        numbers.reserve(name.size());
        for (const unsigned char c: name)
            numbers.push_back(c);

        return nameSqids().encode(numbers);
    }

    std::optional<std::string> decodeNameSqid(const std::string_view encoded) {
        if (encoded.empty())
            return std::nullopt;

        const auto numbers = nameSqids().decode(encoded);
        if (numbers.empty() || numbers.size() > 64)
            return std::nullopt;

        std::string name;
        name.reserve(numbers.size());
        for (const auto value: numbers) {
            if (value > 127)
                return std::nullopt;
            const auto c = static_cast<unsigned char>(value);
            if (!isNameChar(c))
                return std::nullopt;
            name.push_back(static_cast<char>(c));
        }

        if (encodeNameSqid(name) != encoded)
            return std::nullopt;

        return name;
    }

    std::string encodeNameSqid_JSWrapper(const std::string &name) {
        return encodeNameSqid(name);
    }
}
