#include "mantisbase/utils/field_crypto.h"
#include "mantisbase/utils/crypto_utils.h"
#include "mantisbase/utils/utils.h"
#include "mantisbase/core/exceptions.h"

namespace mb {
    namespace {
        constexpr const char *kDevFieldEncryptionKey = "mb-insecure-dev-field-key-do-not-use!";

        std::string normalizeKey(std::string key) {
            if (key.size() < 32)
                key.resize(32, '0');
            return key.substr(0, 32);
        }
    }

    bool isSensitiveKeepMask(const std::string &value) {
        return value == kSensitiveKeepMask;
    }

    bool looksLikePasswordHash(const std::string &value) {
        return value.size() == 60 &&
               (value.starts_with("$2a$") || value.starts_with("$2b$") || value.starts_with("$2y$"));
    }

    bool looksLikeEncryptedSecret(const std::string &value) {
        return value.starts_with(kSecretCipherPrefix);
    }

    bool isPasswordField(const json &field) {
        if (!field.is_object())
            return false;
        const auto type = field.value("type", "");
        if (type == "password")
            return true;
        return field.value("name", "") == "password";
    }

    bool isSecretField(const json &field) {
        return field.is_object() && field.value("type", "") == "secret";
    }

    std::string fieldEncryptionKey(const bool allow_dev_fallback) {
        auto key = getEnvOrDefault("MB_FIELD_ENCRYPTION_KEY", "");
        if (!key.empty()) {
            if (key.size() < 32) {
                throw MbException(400,
                                  "MB_FIELD_ENCRYPTION_KEY must be at least 32 characters.");
            }
            return normalizeKey(std::move(key));
        }

        if (allow_dev_fallback)
            return normalizeKey(kDevFieldEncryptionKey);

        throw MbException(400,
                          "MB_FIELD_ENCRYPTION_KEY is not set. Secret fields require a dedicated "
                          "encryption key separate from MB_JWT_SECRET. Set MB_FIELD_ENCRYPTION_KEY "
                          "to a strong, random value of at least 32 characters, or pass --dev for "
                          "the documented local-dev fallback.");
    }

    std::string hashPasswordField(const std::string &plaintext) {
        if (plaintext.empty() || looksLikePasswordHash(plaintext))
            return plaintext;
        return hashPassword(plaintext);
    }

    std::string encryptSecretField(const std::string &plaintext, const bool allow_dev_fallback) {
        if (plaintext.empty())
            return plaintext;

        const auto key = fieldEncryptionKey(allow_dev_fallback);

        if (looksLikeEncryptedSecret(plaintext)) {
            try {
                (void) aes256GcmDecrypt(plaintext.substr(std::char_traits<char>::length(kSecretCipherPrefix)), key);
                return plaintext;
            } catch (const std::exception &) {
                throw MbException(400, "Secret field ciphertext could not be decrypted with the current key.");
            }
        }

        if (plaintext.size() > kSecretPlaintextMax) {
            throw MbException(400, std::format("Secret field plaintext exceeds {} characters.",
                                               kSecretPlaintextMax));
        }

        return std::string(kSecretCipherPrefix) + aes256GcmEncrypt(plaintext, key);
    }

    std::string decryptSecretField(const std::string &stored, const bool allow_dev_fallback) {
        if (stored.empty())
            return stored;
        if (!looksLikeEncryptedSecret(stored))
            return stored;

        const auto key = fieldEncryptionKey(allow_dev_fallback);
        try {
            return aes256GcmDecrypt(stored.substr(std::char_traits<char>::length(kSecretCipherPrefix)), key);
        } catch (const std::exception &e) {
            throw MbException(500, "Failed to decrypt secret field.", e.what());
        }
    }
} // mb
