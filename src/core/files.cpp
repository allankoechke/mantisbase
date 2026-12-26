/**
 * @file files.cpp
 * @brief Implementation for @see files.h
 */

#include "../../include/mantisbase/core/files.h"
#include "../../include/mantisbase/core/logger/logger.h"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/utils/utils.h"

#include <filesystem>

namespace mb {
    namespace fs = std::filesystem;

    MbFilesMgr::MbFilesMgr(const MantisBase &app)
        : MbAppMixin(app) {
    }

    void MbFilesMgr::createDir(const std::string &entity_name) const {
        if (!MbEntitySchema::isValidEntityName(entity_name)) {
            throw MbException(500, "Invalid Entity Name",
                                  std::format("Provided Entity Name: `{}`", entity_name));
        }

        if (entity_name.empty()) {
            logger().warn("Empty MbEntity Name", "Attempting to create directory but entity name is empty!");
            return;
        }

        if (const auto dir_path = dirPath(entity_name); !fs::exists(dir_path)) {
            logger().trace("Directory Creation", fmt::format("Creating Dir: {}", dir_path));
            fs::create_directories(dir_path);
        }
    }

    void MbFilesMgr::renameDir(const std::string &old_entity_name, const std::string &new_entity_name) const {
        if (old_entity_name == new_entity_name) return;

        if (!MbEntitySchema::isValidEntityName(old_entity_name)) {
            throw MbException(500, "Invalid Entity Name",
                                  std::format("Old entity name `{}` is not a valid SQL table name format!",
                                              old_entity_name));
        }

        if (!MbEntitySchema::isValidEntityName(new_entity_name)) {
            throw MbException(500, "Invalid Entity Name",
                                  std::format("New entity name `{}` is not a valid SQL table name format!",
                                              new_entity_name));
        }

        logger().trace("Directory Rename", fmt::format("Renaming folder name from `files/{}` to `files/{}`",
                                                       old_entity_name, new_entity_name));

        // Rename folder if it exists, else, create it
        if (const auto old_path = dirPath(old_entity_name); fs::exists(old_path))
            fs::rename(old_path, dirPath(new_entity_name));

        else
            createDir(new_entity_name);
    }

    void MbFilesMgr::deleteDir(const std::string &entity_name) const {
        logger().trace("Directory Deletion", fmt::format("Dropping dir files/{}/* started.", entity_name));
        fs::remove_all(dirPath(entity_name));
        logger().trace("Directory Deletion", fmt::format("Dropping dir files/{}/* completed.", entity_name));
    }

    std::optional<std::string> MbFilesMgr::getFilePath(const std::string &entity_name, const std::string &filename) {
        if (!MbEntitySchema::isValidEntityName(entity_name)) {
            throw MbException(500, "Invalid Entity Name",
                                  std::format("Entity name `{}` is not a valid SQL table name format!", entity_name));
        }

        // Check if file exists, if so, return the path, else, return std::nullopt
        if (auto path = filePath(entity_name, filename); fs::exists(path)) {
            return path;
        }

        return std::nullopt;
    }

#ifdef MB_SCRIPTING_ENABLED
    std::string MbFilesMgr::getFilePathString(const std::string &entity_name, const std::string &filename) {
        if (const auto path = getFilePath(entity_name, filename)) {
            return *path;
        }
        return {};
    }

    void MbFilesMgr::removeFilesJson(const std::string &entity_name, const MbScriptJson &files_in) const {
        const json &files = files_in.value;
        if (!files.is_array())
            throw MbException(400, "files must be an array of filenames");
        std::vector<std::string> names;
        names.reserve(files.size());
        for (const auto &item : files) {
            if (!item.is_string())
                throw MbException(400, "files must be an array of filenames");
            names.push_back(item.get<std::string>());
        }
        removeFiles(entity_name, names);
    }

    std::string MbFilesMgr::canonicalPathString(const std::string &path) const {
        return getCanonicalPath(path).string();
    }

    bool MbFilesMgr::isCanonicalPathString(const std::string &path) const {
        return isCanonicalPath(path);
    }

    std::string MbFilesMgr::filesBaseDirString() const {
        return filesBaseDir().string();
    }
#endif

    std::string MbFilesMgr::dirPath(const std::string &entity_name, const bool create_if_missing) const {
        // Create entity file directory
        const auto path = filesBaseDir() / entity_name;

        if (!MbEntitySchema::isValidEntityName(entity_name)) {
            throw MbException(400, "Invalid entity name `{}`.", entity_name);
        }

        // Ensure base directory exists before canonicalization
        const auto base_dir = filesBaseDir();
        if (!fs::exists(base_dir)) {
            fs::create_directories(base_dir);
        }

        if (!isCanonicalPath(path)) {
            throw MbException(500, "Path transversal detected.",
                                  std::format("Entity name `{}` results in path transversal.", entity_name));
        }

        if (!fs::exists(path) && create_if_missing) {
            fs::create_directories(path);
        }

        return path.string();
    }

    std::string MbFilesMgr::filePath(const std::string &entity_name, const std::string &filename) const {
        if (!MbEntitySchema::isValidEntityName(entity_name)) {
            throw MbException(500, "Invalid Entity Name",
                                  std::format("Entity name `{}` is not a valid SQL table name format!", entity_name));
        }

        if (!isSafeStoredFilename(filename)) {
            throw MbException(400, "Invalid File Name",
                                  std::format("File name `{}` is empty or invalid!", filename));
        }

        const auto c_path = getCanonicalPath(filesBaseDir() / entity_name / filename);
        return c_path.string();
    }

    bool MbFilesMgr::removeFile(const std::string &entity_name, const std::string &filename) const {
        try {
            // Remove the file, only if it exists
            if (const auto path = filePath(entity_name, filename); fs::exists(path)) {
                logger().trace("File Removal",
                               fmt::format("Removing file at `<data dir>/{}/{}`", entity_name, filename));
                fs::remove(path);
                return true;
            }

            logger().warn("File Missing", fmt::format("Missing file: `files/{}/{}`.", entity_name, filename));
        } catch (const std::exception &e) {
            logger().critical("File Removal Error", fmt::format("Error removing file\n\t{}", e.what()));
        }

        return false;
    }

    void MbFilesMgr::removeFiles(const std::string &entity_name, const std::vector<std::string> &files) const {
        for (const auto &file: files) {
            // Removing may throw an error, let the caller handle
            auto _ = removeFile(entity_name, file);
        }
    }

    bool MbFilesMgr::fileExists(const std::string &entity_name, const std::string &filename) const {
        try {
            const auto path = filePath(entity_name, filename);
            return fs::exists(path);
        } catch (const std::exception &e) {
            logger().critical("File Error", fmt::format("Error removing file\n\t- {}", e.what()));
            return false;
        }
    }

    fs::path MbFilesMgr::getCanonicalPath(const fs::path &path) const {
        // Ensure base directory exists
        const auto base_dir = filesBaseDir();
        if (!fs::exists(base_dir)) {
            fs::create_directories(base_dir);
        }

        // Use weakly_canonical for paths that might not exist yet
        // It resolves symlinks and normalizes the path without requiring existence
        std::error_code ec;
        const auto canonical_path = fs::weakly_canonical(path, ec);
        if (ec) {
            throw MbException(400, "Failed to resolve path: {}", ec.message());
        }

        const auto canonical_base = fs::canonical(base_dir); // Base should exist now

        // Get the relative path from base to target
        const auto relative = fs::relative(canonical_path, canonical_base, ec);

        // If relative path calculation failed or path is outside base, it's traversal
        if (ec || relative.empty() || relative.string().find("..") != std::string::npos) {
            throw MbException(400, "Path traversal detected");
        }

        // Additional check: ensure the path string starts with base path
        const std::string path_str = canonical_path.string();
        const std::string base_str = canonical_base.string();

        if (path_str.length() < base_str.length() ||
            path_str.substr(0, base_str.length()) != base_str) {
            throw MbException(400, "Path traversal detected");
        }

        // Ensure the next character (if any) is a path separator or path ends there
        if (path_str.length() > base_str.length()) {
            const char next_char = path_str[base_str.length()];
            if (next_char != fs::path::preferred_separator && next_char != '/') {
                throw MbException(400, "Path traversal detected");
            }
        }

        return canonical_path;
    }

    bool MbFilesMgr::isCanonicalPath(const fs::path &path) const {
        // Ensure base directory exists
        const auto base_dir = filesBaseDir();
        if (!fs::exists(base_dir)) {
            fs::create_directories(base_dir);
        }

        // Use weakly_canonical for paths that might not exist yet
        std::error_code ec;
        const auto canonical_path = fs::weakly_canonical(path, ec);
        if (ec) {
            return false; // Can't resolve path, consider it invalid
        }

        const auto canonical_base = fs::canonical(base_dir); // Base should exist now

        // Get the relative path from base to target
        const auto relative = fs::relative(canonical_path, canonical_base, ec);

        // If relative path calculation failed or contains "..", it's not within base
        if (ec || relative.empty() || relative.string().find("..") != std::string::npos) {
            return false;
        }

        // Additional string-based check for safety
        const std::string path_str = canonical_path.string();
        const std::string base_str = canonical_base.string();

        if (path_str.length() < base_str.length() ||
            path_str.substr(0, base_str.length()) != base_str) {
            return false;
        }

        // Ensure the next character (if any) is a path separator or path ends there
        if (path_str.length() > base_str.length()) {
            const char next_char = path_str[base_str.length()];
            return (next_char == fs::path::preferred_separator || next_char == '/');
        }

        // Paths are equal or path is exactly the base path
        return true;
    }

    fs::path MbFilesMgr::filesBaseDir() const {
        return fs::path(mbApp().dataDir()) / "files";
    }
} // mantis
