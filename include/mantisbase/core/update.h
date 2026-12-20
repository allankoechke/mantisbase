/**
 * @file update.h
 * @brief Check GitHub Releases for a newer MantisBase build and apply it.
 *
 * The CLI (`mantisbase update`) and the admin update API share this module.
 * A check reads the GitHub Releases API. Apply downloads the platform zip,
 * extracts the `mantisbase` binary, and replaces the target executable.
 */

#ifndef MANTISBASE_UPDATE_H
#define MANTISBASE_UPDATE_H

#include <filesystem>
#include <string>

#include <nlohmann/json.hpp>

#include "../export.h"

namespace mb {
    namespace fs = std::filesystem;
    using json = nlohmann::json;

    /**
     * @brief Result of comparing the running version with a GitHub release.
     */
    struct UpdateCheck {
        std::string current_version;
        std::string latest_version;
        std::string latest_tag;
        std::string asset_name;
        std::string download_url;
        std::string release_url;
        std::string release_notes;
        std::string platform;
        bool update_available = false;
        bool prerelease = false;

        [[nodiscard]] json toJson() const {
            return {
                {"current_version", current_version},
                {"latest_version", latest_version},
                {"latest_tag", latest_tag},
                {"asset_name", asset_name},
                {"download_url", download_url},
                {"release_url", release_url},
                {"release_notes", release_notes},
                {"platform", platform},
                {"update_available", update_available},
                {"prerelease", prerelease},
            };
        }
    };

    /**
     * @brief Options for a check or apply.
     *
     * An empty @ref executable uses the current process binary.
     */
    struct UpdateOptions {
        bool check_only = false;
        bool include_prerelease = false;
        bool force = false;
        bool assume_yes = false;
        bool json_output = false;
        fs::path executable;
    };

    /** @brief Query GitHub Releases and compare with the running version. */
    MANTISBASE_API UpdateCheck checkForUpdate(const UpdateOptions &options = {});

    /**
     * @brief Download the release zip and replace the target executable.
     * @return Path of the replaced binary.
     */
    MANTISBASE_API fs::path applyUpdate(const UpdateCheck &check, const UpdateOptions &options = {});

    /**
     * @brief CLI entry: check, optionally download, and replace the binary.
     * @return Process exit code (`0` on success).
     */
    MANTISBASE_API int runUpdateCommand(const UpdateOptions &options);

    /** @return Platform id used in release zip names, e.g. `linux-x86_64`. */
    MANTISBASE_API std::string currentReleasePlatform();

    /** @return `mantisbase_<tag>_<platform>.zip`. */
    MANTISBASE_API std::string releaseAssetName(const std::string &tag, const std::string &platform);

    /**
     * @brief Compare two version strings (`v` prefix, pre-release, and build metadata allowed).
     * @return Negative when @p left is older, zero when equal, positive when newer.
     */
    MANTISBASE_API int compareReleaseVersions(const std::string &left, const std::string &right);

    /** @brief Build an @ref UpdateCheck from one GitHub release object. */
    MANTISBASE_API UpdateCheck updateCheckFromReleaseJson(const json &release,
                                                          const std::string &current_version,
                                                          const std::string &platform);

    /** @brief Extract `mantisbase` / `mantisbase.exe` from a release zip. */
    MANTISBASE_API void extractReleaseBinary(const fs::path &archive, const fs::path &destination);

    /** @brief Replace @p target with @p staged_binary. */
    MANTISBASE_API void replaceExecutable(const fs::path &target, const fs::path &staged_binary);

    /** @return Absolute path of the running executable. */
    MANTISBASE_API fs::path currentExecutablePath();

    /** @return true when this process looks like it is running inside Docker. */
    MANTISBASE_API bool runningInDocker();
} // namespace mb

#endif // MANTISBASE_UPDATE_H
