/**
 * @file field_crypto.h
 * @brief Hash, encrypt, and mask helpers for `password` and `secret` entity fields.
 */

#ifndef MANTISBASE_FIELD_CRYPTO_H
#define MANTISBASE_FIELD_CRYPTO_H

#include <string>
#include <nlohmann/json.hpp>
#include "../export.h"

namespace mb {
    using json = nlohmann::json;

    /** SMTP-style keep mask. Updates that send this value leave the stored hash or ciphertext unchanged. */
    inline constexpr const char *kSensitiveKeepMask = "********";

    /** Maximum plaintext length accepted for a `secret` field. */
    inline constexpr std::size_t kSecretPlaintextMax = 4096;

    /** Prefix stored with AES-256-GCM `secret` ciphertext so plaintext leftovers can be detected. */
    inline constexpr const char *kSecretCipherPrefix = "mbenc:";

    /** @return true when `value` is the keep-mask `********`. */
    MANTISBASE_API bool isSensitiveKeepMask(const std::string &value);

    /** @return true when `value` looks like a bcrypt hash (`$2a$`, `$2b$`, or `$2y$`). */
    MANTISBASE_API bool looksLikePasswordHash(const std::string &value);

    /** @return true when `value` is stored `secret` ciphertext (`mbenc:` prefix). */
    MANTISBASE_API bool looksLikeEncryptedSecret(const std::string &value);

    /** @return true when the field type is `password`, or the field is the legacy auth `password` string. */
    MANTISBASE_API bool isPasswordField(const json &field);

    /** @return true when the field type is `secret`. */
    MANTISBASE_API bool isSecretField(const json &field);

    /**
     * Resolve the AES-256 key for `secret` fields.
     *
     * Uses `MB_FIELD_ENCRYPTION_KEY` (at least 32 characters). Does not fall back
     * to `MB_JWT_SECRET`. When the env var is unset, `--dev` may use a documented
     * insecure default; production rejects the write.
     *
     * @param allow_dev_fallback When true, an unset key uses the local-dev default.
     */
    MANTISBASE_API std::string fieldEncryptionKey(bool allow_dev_fallback);

    /**
     * Hash a password for storage. Already-hashed bcrypt values are returned unchanged.
     * Empty input is returned unchanged so the caller can store NULL.
     */
    MANTISBASE_API std::string hashPasswordField(const std::string &plaintext);

    /**
     * Encrypt a secret for storage. Already-prefixed ciphertext is returned unchanged
     * when it decrypts with the current key. Empty input is returned unchanged.
     */
    MANTISBASE_API std::string encryptSecretField(const std::string &plaintext, bool allow_dev_fallback);

    /**
     * Decrypt a stored secret. Values without the `mbenc:` prefix are treated as
     * legacy plaintext (string-to-secret migration before the next write).
     */
    MANTISBASE_API std::string decryptSecretField(const std::string &stored, bool allow_dev_fallback);
} // mb

#endif // MANTISBASE_FIELD_CRYPTO_H
