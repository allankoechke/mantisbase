/**
 * @file name_id.h
 * @brief Portable Sqids encoding for schema, field, and settings names.
 *
 * Ids are derived from the name's character codes so the same input produces
 * the same id on every platform. Decoding recovers the original name when the
 * payload is a canonical encoding of a valid identifier.
 */

#ifndef MANTISBASE_NAME_ID_H
#define MANTISBASE_NAME_ID_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "../export.h"

namespace mb {
    /** Minimum length of the Sqids payload, excluding any `mbt_` / `mbf_` / `mbs_` prefix. */
    inline constexpr std::uint8_t kNameSqidMinLength = 8;

    /** @return Sqids encoding of `name`, at least @ref kNameSqidMinLength characters. */
    MANTISBASE_API std::string encodeNameSqid(std::string_view name);

    /**
     * Decode a Sqids payload back to the original name.
     * @return The name when `encoded` is a canonical encoding of a valid identifier, otherwise empty.
     */
    MANTISBASE_API std::optional<std::string> decodeNameSqid(std::string_view encoded);

    /** Duktape/JS wrapper around @ref encodeNameSqid. */
    std::string encodeNameSqid_JSWrapper(const std::string &name);
}

#endif // MANTISBASE_NAME_ID_H
