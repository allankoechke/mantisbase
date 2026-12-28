/**
 * @file api_key_permissions.h
 * @brief Capability strings stored on API keys and request enforcement.
 *
 * An empty permission list, or `["*"]`, keeps the owner's normal access.
 * Any other list only narrows that access. A key never grants more than
 * the owning user or admin already has.
 */

#ifndef MANTISBASE_API_KEY_PERMISSIONS_H
#define MANTISBASE_API_KEY_PERMISSIONS_H

#include <optional>
#include <string>
#include <nlohmann/json.hpp>

namespace mb {
    using json = nlohmann::json;

    /** Normalize and validate permissions for a new key. Throws MbException 400. */
    [[nodiscard]] json normalizeApiKeyPermissions(const json &permissions, bool admin_key);

    /** True when the stored list leaves the owner's access unchanged. */
    [[nodiscard]] bool apiKeyHasFullAccess(const json &permissions);

    /**
     * Required capability for a request, or nullopt when the route stays open
     * to a restricted key (login, health, and other unauthenticated routes).
     * An empty string means a restricted key cannot call this route.
     */
    [[nodiscard]] std::optional<std::string> apiKeyRouteCapability(const std::string &method, const std::string &path);

    /** True when @p permissions grant @p capability, including `*` wildcards. */
    [[nodiscard]] bool apiKeyGrants(const json &permissions, const std::string &capability);

    /**
     * Check a restricted API key against the request.
     * @return Error message when the key lacks the capability, otherwise nullopt.
     */
    [[nodiscard]] std::optional<std::string> apiKeyRequestDenied(const json &permissions,
                                                                const std::string &method,
                                                                const std::string &path);
}

#endif // MANTISBASE_API_KEY_PERMISSIONS_H
