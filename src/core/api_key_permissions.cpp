#include "mantisbase/core/api_key_permissions.h"
#include "mantisbase/core/exceptions.h"
#include "mantisbase/core/models/entity_schema.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace mb {
    namespace {
        constexpr std::array<std::string_view, 5> kEntityActions{"list", "get", "add", "update", "delete"};

        const std::unordered_set<std::string> &sharedCapabilities() {
            static const std::unordered_set<std::string> values{
                "*",
                "files:read",
                "files:write",
                "realtime:subscribe",
                "auth:self",
                "auth:keys",
            };
            return values;
        }

        const std::unordered_set<std::string> &adminCapabilities() {
            static const std::unordered_set<std::string> values{
                "schemas:read",
                "schemas:write",
                "sys:logs",
                "sys:settings",
                "sys:admins",
                "sys:oauth",
                "sys:backups",
                "sys:update",
                "sys:keys",
                "metrics:read",
                "realtime:channels",
            };
            return values;
        }

        std::vector<std::string> split(const std::string &value) {
            std::vector<std::string> parts;
            std::string current;
            for (const char c: value) {
                if (c == ':') {
                    parts.push_back(current);
                    current.clear();
                } else {
                    current.push_back(c);
                }
            }
            parts.push_back(current);
            return parts;
        }

        bool isEntityAction(const std::string &action) {
            return action == "*" || std::ranges::find(kEntityActions, action) != kEntityActions.end();
        }

        bool validEntityPermission(const std::string &value) {
            const auto parts = split(value);
            if (parts.size() != 3 || parts[0] != "entities") return false;
            if (parts[1] != "*" && !MbEntitySchema::isValidEntityName(parts[1])) return false;
            return isEntityAction(parts[2]);
        }

        bool knownCapability(const std::string &value, const bool admin_key) {
            if (sharedCapabilities().contains(value) || validEntityPermission(value)) return true;
            return admin_key && adminCapabilities().contains(value);
        }

        std::string trimPath(std::string path) {
            const auto query = path.find('?');
            if (query != std::string::npos) path.resize(query);
            while (path.size() > 1 && path.back() == '/') path.pop_back();
            return path;
        }

        std::vector<std::string> segments(const std::string &path) {
            std::vector<std::string> parts;
            std::string current;
            for (const char c: path) {
                if (c == '/') {
                    if (!current.empty()) parts.push_back(current);
                    current.clear();
                } else {
                    current.push_back(c);
                }
            }
            if (!current.empty()) parts.push_back(current);
            return parts;
        }

        bool startsWith(const std::string &path, const std::string &prefix) {
            return path == prefix || path.starts_with(prefix + "/");
        }

        std::string upper(std::string method) {
            for (char &c: method) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return method;
        }
    }

    json normalizeApiKeyPermissions(const json &permissions, const bool admin_key) {
        if (permissions.is_null()) return json::array();
        if (!permissions.is_array()) {
            throw MbException(400, "permissions must be an array");
        }

        json normalized = json::array();
        std::unordered_set<std::string> seen;
        for (const auto &item: permissions) {
            if (!item.is_string()) {
                throw MbException(400, "Each permission must be a string");
            }
            const auto value = item.get<std::string>();
            if (value.empty() || !knownCapability(value, admin_key)) {
                throw MbException(400, "Unknown API key permission `" + value + "`");
            }
            if (seen.insert(value).second) normalized.push_back(value);
        }
        return normalized;
    }

    bool apiKeyHasFullAccess(const json &permissions) {
        if (!permissions.is_array()) return false;
        if (permissions.empty()) return true;
        for (const auto &item: permissions) {
            if (item.is_string() && item.get<std::string>() == "*") return true;
        }
        return false;
    }

    std::optional<std::string> apiKeyRouteCapability(const std::string &method, const std::string &path) {
        const auto verb = upper(method);
        const auto clean = trimPath(path);
        if (!clean.starts_with("/api/v1/") && clean != "/api/v1") return std::nullopt;

        const auto parts = segments(clean);
        // parts[0]=api, parts[1]=v1
        if (parts.size() < 3) return std::nullopt;

        if (parts[2] == "health") return std::nullopt;

        if (parts[2] == "metrics" && verb == "GET") return "metrics:read";

        if (parts[2] == "entities" && parts.size() >= 4) {
            const auto &entity = parts[3];
            if (verb == "GET" && parts.size() == 4) return "entities:" + entity + ":list";
            if (verb == "GET" && parts.size() == 5) return "entities:" + entity + ":get";
            if (verb == "POST" && parts.size() == 4) return "entities:" + entity + ":add";
            if (verb == "PATCH" && parts.size() == 5) return "entities:" + entity + ":update";
            if (verb == "DELETE" && parts.size() == 5) return "entities:" + entity + ":delete";
            return std::string{};
        }

        if (parts[2] == "batch" && parts.size() == 5 && parts[3] == "entities") {
            const auto &entity = parts[4];
            if (verb == "POST") return "entities:" + entity + ":add";
            if (verb == "PATCH") return "entities:" + entity + ":update";
            if (verb == "DELETE") return "entities:" + entity + ":delete";
            return std::string{};
        }

        if (parts[2] == "files") {
            if (parts.size() == 3 && (verb == "GET" || verb == "POST")) {
                return verb == "GET" ? "files:read" : "files:write";
            }
            if (parts.size() >= 4 && parts[3] == "@scripts") {
                return verb == "GET" ? "files:read" : "files:write";
            }
            if (parts.size() == 5) {
                return verb == "GET" ? "files:read" : "files:write";
            }
            return std::string{};
        }

        if (parts[2] == "realtime") {
            if (parts.size() >= 4 && parts[3] == "channels") return "realtime:channels";
            return "realtime:subscribe";
        }

        if (parts[2] == "schemas" || (parts[2] == "rules" && parts.size() >= 4 && parts[3] == "check")) {
            return verb == "GET" ? "schemas:read" : "schemas:write";
        }

        if (parts[2] == "auth") {
            if (parts.size() == 3 && parts[2] == "auth") return std::string{};
            if (parts.size() == 4 && parts[3] == "verify") return "auth:self";
            if (parts.size() >= 5) {
                const auto &action = parts[4];
                if (action == "methods" || action == "login" || action == "otp" ||
                    action == "password-reset" ||
                    (action == "verify-email" && verb != "POST") ||
                    (action == "oauth" && parts.size() >= 6 &&
                     (parts[5] == "authorize" || parts[5] == "callback" || parts[5] == "providers"))) {
                    return std::nullopt;
                }
                if (action == "api-keys") return "auth:keys";
                if (action == "refresh" || action == "logout" || action == "verify-email" ||
                    action == "oauth") {
                    return "auth:self";
                }
            }
            return std::string{};
        }

        if (parts[2] == "sys" && parts.size() >= 4) {
            const auto &area = parts[3];
            if (area == "admins" && parts.size() >= 5 &&
                (parts[4] == "login" || parts[4] == "setup")) {
                return std::nullopt;
            }
            if (area == "admins" && parts.size() >= 5 &&
                (parts[4] == "refresh" || parts[4] == "logout")) {
                return "auth:self";
            }
            if (area == "admins") return "sys:admins";
            if (area == "api-keys") return "sys:keys";
            if (area == "logs") return "sys:logs";
            if (area == "settings") return "sys:settings";
            if (area == "oauth") return "sys:oauth";
            if (area == "backups") return "sys:backups";
            if (area == "update") return "sys:update";
            return std::string{};
        }

        // Custom script routes and any other API path stay closed to a restricted key.
        return std::string{};
    }

    bool apiKeyGrants(const json &permissions, const std::string &capability) {
        if (apiKeyHasFullAccess(permissions)) return true;
        if (capability.empty() || !permissions.is_array()) return false;

        const auto needed = split(capability);
        for (const auto &item: permissions) {
            if (!item.is_string()) continue;
            const auto granted = item.get<std::string>();
            if (granted == capability || granted == "*") return true;
            if (needed.size() == 3 && needed[0] == "entities") {
                const auto have = split(granted);
                if (have.size() != 3 || have[0] != "entities") continue;
                const bool entity_ok = have[1] == "*" || have[1] == needed[1];
                const bool action_ok = have[2] == "*" || have[2] == needed[2];
                if (entity_ok && action_ok) return true;
            }
        }
        return false;
    }

    std::optional<std::string> apiKeyRequestDenied(const json &permissions,
                                                   const std::string &method,
                                                   const std::string &path) {
        if (apiKeyHasFullAccess(permissions)) return std::nullopt;
        const auto needed = apiKeyRouteCapability(method, path);
        if (!needed.has_value()) return std::nullopt;
        if (apiKeyGrants(permissions, *needed)) return std::nullopt;
        if (needed->empty()) return "API key does not allow this route.";
        return "API key is missing permission `" + *needed + "`.";
    }
}
