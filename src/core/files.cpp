/**
 * @file files.cpp
 * @brief Implementation for @see files.h
 */

#include "../../include/mantisbase/core/files.h"
#include "../../include/mantisbase/core/database.h"
#include "../../include/mantisbase/core/http.h"
#include "../../include/mantisbase/core/logger/logger.h"
#include "../../include/mantisbase/core/models/access_rules.h"
#include "../../include/mantisbase/core/models/entity_schema.h"
#include "../../include/mantisbase/core/models/entity_schema_field.h"
#include "../../include/mantisbase/core/private-impl/soci_custom_types.hpp"
#include "../../include/mantisbase/mantisbase.h"
#include "../../include/mantisbase/utils/utils.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <soci/soci.h>

namespace mb {
    namespace fs = std::filesystem;

    namespace {
        thread_local MbRequest *t_script_request = nullptr;
    }

    void MbFilesMgr::bindScriptRequest(MbRequest *req) {
        t_script_request = req;
    }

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
        try {
            const auto sql = mbApp().db().session();
            *sql << "UPDATE mb_files SET entity_name = :new_name WHERE entity_name = :old_name",
                    soci::use(new_entity_name), soci::use(old_entity_name);
        } catch (const std::exception &e) {
            logger().warn("File Catalog", fmt::format("Failed to rename catalog rows: {}", e.what()));
        }

        // Rename folder if it exists, else, create it
        if (const auto old_path = dirPath(old_entity_name); fs::exists(old_path))
            fs::rename(old_path, dirPath(new_entity_name));

        else
            createDir(new_entity_name);
    }

    void MbFilesMgr::deleteDir(const std::string &entity_name) const {
        logger().trace("Directory Deletion", fmt::format("Dropping dir files/{}/* started.", entity_name));
        fs::remove_all(dirPath(entity_name));
        removeCatalogEntity(entity_name);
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

    namespace {
        std::string catalogNow() {
            const std::time_t current_t = std::time(nullptr);
            std::tm utc{};
#ifdef _WIN32
            gmtime_s(&utc, &current_t);
#else
            gmtime_r(&current_t, &utc);
#endif
            char buf[20];
            if (std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &utc) == 0)
                return {};
            return buf;
        }

        void appendFileNames(std::vector<std::pair<std::string, std::string>> &entries,
                             const std::string &field_name, const json &value) {
            if (value.is_null()) return;
            if (value.is_array()) {
                for (const auto &item: value)
                    appendFileNames(entries, field_name, item);
                return;
            }
            if (!value.is_string()) return;
            const auto filename = value.get<std::string>();
            if (filename.empty()) return;
            if (filename.front() == '[') {
                try {
                    appendFileNames(entries, field_name, json::parse(filename));
                    return;
                } catch (...) {
                }
            }
            entries.emplace_back(field_name, filename);
        }

        std::vector<std::pair<std::string, std::string>> recordFileEntries(const MbEntity &entity, const json &record) {
            std::vector<std::pair<std::string, std::string>> entries;
            for (const auto &field: entity.fields()) {
                if (!MbEntitySchemaField::isFileField(field)) continue;
                const auto field_name = field.value("name", "");
                if (field_name.empty() || !record.contains(field_name)) continue;
                appendFileNames(entries, field_name, record[field_name]);
            }
            return entries;
        }

        json catalogRowToJson(const soci::row &row) {
            json out = json::object();
            for (std::size_t i = 0; i < row.size(); ++i) {
                const auto &prop = row.get_properties(i);
                if (row.get_indicator(i) == soci::i_null) {
                    out[prop.get_name()] = nullptr;
                    continue;
                }
                if (prop.get_data_type() == soci::dt_integer || prop.get_data_type() == soci::dt_long_long ||
                    prop.get_data_type() == soci::dt_unsigned_long_long) {
                    out[prop.get_name()] = row.get<long long>(i);
                } else {
                    out[prop.get_name()] = row.get<std::string>(i);
                }
            }
            return out;
        }

        void requireSafeOwnerId(const std::string &owner_id) {
            if (owner_id.empty() || owner_id.find("..") != std::string::npos ||
                owner_id.find('/') != std::string::npos || owner_id.find('\\') != std::string::npos) {
                throw MbException(400, "Invalid file owner.");
            }
        }

        void forEachUploadMeta(const json &files_metadata, const auto &fn) {
            if (!files_metadata.is_object()) return;
            for (const auto &[_, meta]: files_metadata.items()) {
                if (meta.is_array()) {
                    for (const auto &item: meta)
                        if (item.is_object()) fn(item);
                } else if (meta.is_object()) {
                    fn(meta);
                }
            }
        }
    }

    void MbFilesMgr::syncRecordFiles(const MbEntity &entity, const json &record,
                                     const std::string &owner_entity, const std::string &owner_id) const {
        if (!record.contains("id") || !record["id"].is_string()) return;
        const auto record_id = record["id"].get<std::string>();
        const auto entity_name = entity.name();
        const auto now = catalogNow();
        const auto get_rule = entity.getRule().toJSON().dump();
        const auto update_rule = entity.updateRule().toJSON().dump();
        const auto delete_rule = entity.deleteRule().toJSON().dump();
        const auto sql = mbApp().db().session();

        for (const auto &[field_name, filename]: recordFileEntries(entity, record)) {
            if (!fileExists(entity.name(), filename)) continue;

            long long count = 0;
            *sql << "SELECT COUNT(*) FROM mb_files WHERE entity_name = :entity AND filename = :filename",
                    soci::use(entity_name), soci::use(filename), soci::into(count);
            if (count > 0) {
                *sql << "UPDATE mb_files SET record_id = :record_id, field_name = :field, updated = :updated "
                        "WHERE entity_name = :entity AND filename = :filename",
                        soci::use(record_id), soci::use(field_name), soci::use(now),
                        soci::use(entity_name), soci::use(filename);
                continue;
            }

            std::int64_t size = 0;
            try {
                size = static_cast<std::int64_t>(fs::file_size(filePath(entity.name(), filename)));
            } catch (...) {
            }
            const auto ext = fs::path(filename).extension().string();
            const auto content_type = safeContentType(ext);
            const auto id = mbApp().snowflakeId();
            const int rules_overridden = 0;
            *sql << "INSERT INTO mb_files (id, filename, original_name, size, content_type, owner_entity, owner_id, "
                    "entity_name, record_id, field_name, get_rule, update_rule, delete_rule, rules_overridden, created, updated) "
                    "VALUES (:id, :filename, :original, :size, :ctype, :owner_entity, :owner_id, :entity, :record_id, "
                    ":field, :get_rule, :update_rule, :delete_rule, :rules_overridden, :created, :updated)",
                    soci::use(id), soci::use(filename), soci::use(filename), soci::use(size), soci::use(content_type),
                    soci::use(owner_entity), soci::use(owner_id), soci::use(entity_name), soci::use(record_id),
                    soci::use(field_name), soci::use(get_rule), soci::use(update_rule), soci::use(delete_rule),
                    soci::use(rules_overridden), soci::use(now), soci::use(now);
        }
    }

    void MbFilesMgr::removeCatalogFiles(const std::string &entity_name, const std::vector<std::string> &filenames) const {
        if (filenames.empty()) return;
        const auto sql = mbApp().db().session();
        for (const auto &filename: filenames) {
            *sql << "DELETE FROM mb_files WHERE entity_name = :entity AND filename = :filename",
                    soci::use(entity_name), soci::use(filename);
        }
    }

    void MbFilesMgr::removeCatalogEntity(const std::string &entity_name) const {
        const auto sql = mbApp().db().session();
        *sql << "DELETE FROM mb_files WHERE entity_name = :entity", soci::use(entity_name);
    }

    std::optional<json> MbFilesMgr::findCatalogFile(const std::string &entity_name, const std::string &filename) const {
        const auto sql = mbApp().db().session();
        soci::row row;
        *sql << "SELECT * FROM mb_files WHERE entity_name = :entity AND filename = :filename LIMIT 1",
                soci::use(entity_name), soci::use(filename), soci::into(row);
        if (!sql->got_data()) return std::nullopt;
        return catalogRowToJson(row);
    }

    void MbFilesMgr::backfillCatalog() const {
        std::vector<std::string> names;
        {
            const auto sql = mbApp().db().session();
            const soci::rowset<soci::row> rows = (sql->prepare << "SELECT schema FROM mb_tables");
            for (const auto &row: rows) {
                const auto schema = row.get<json>("schema");
                names.push_back(schema.value("name", ""));
            }
        }

        for (const auto &name: names) {
            if (name.empty() || !mbApp().hasEntity(name)) continue;
            try {
                const auto entity = mbApp().entity(name);
                if (entity.type() == "view") continue;
                std::string after;
                while (true) {
                    json opts = {
                        {"sort", "id"},
                        {"pagination", {{"limit", MAX_LIST_PAGE_SIZE}, {"after", after}}}
                    };
                    const auto page = entity.listPage(opts);
                    for (const auto &record: page.items)
                        syncRecordFiles(entity, record);
                    if (!page.has_more || page.items.empty()) break;
                    after = page.items.back().value("id", "");
                    if (after.empty()) break;
                }
            } catch (const std::exception &e) {
                logger().warn("File Catalog", fmt::format("Backfill skipped `{}`: {}", name, e.what()));
            }
        }
    }

    void MbFilesMgr::applyUploadMetadata(const std::string &entity_name, const json &files_metadata,
                                         const std::string &owner_entity, const std::string &owner_id) const {
        const auto sql = mbApp().db().session();
        const auto now = catalogNow();
        forEachUploadMeta(files_metadata, [&](const json &meta) {
            if (!meta.contains("filename") || !meta["filename"].is_string()) return;
            const auto filename = meta["filename"].get<std::string>();
            if (filename.empty()) return;
            const auto original = meta.value("original_name", filename);
            const auto content_type = meta.value("content_type", "");
            const long long size = meta.contains("size") && meta["size"].is_number()
                                       ? meta["size"].get<long long>()
                                       : 0;
            *sql << "UPDATE mb_files SET original_name = :original, size = :size, content_type = :ctype, "
                    "owner_entity = CASE WHEN owner_entity = '' THEN :owner_entity ELSE owner_entity END, "
                    "owner_id = CASE WHEN owner_id = '' THEN :owner_id ELSE owner_id END, "
                    "updated = :updated WHERE entity_name = :entity AND filename = :filename",
                    soci::use(original), soci::use(size), soci::use(content_type),
                    soci::use(owner_entity), soci::use(owner_id), soci::use(now),
                    soci::use(entity_name), soci::use(filename);
        });
    }

    void MbFilesMgr::updateCatalogRules(const std::string &entity_name, const std::string &filename,
                                        const json &get_rule, const json &update_rule, const json &delete_rule) const {
        const auto sql = mbApp().db().session();
        const auto now = catalogNow();
        const auto get_dump = get_rule.dump();
        const auto update_dump = update_rule.dump();
        const auto delete_dump = delete_rule.dump();
        const int overridden = 1;
        *sql << "UPDATE mb_files SET get_rule = :get_rule, update_rule = :update_rule, delete_rule = :delete_rule, "
                "rules_overridden = :overridden, updated = :updated "
                "WHERE entity_name = :entity AND filename = :filename",
                soci::use(get_dump), soci::use(update_dump), soci::use(delete_dump),
                soci::use(overridden), soci::use(now), soci::use(entity_name), soci::use(filename);
    }

    json MbFilesMgr::saveCustomFile(const std::string &owner_entity, const std::string &owner_id,
                                    const std::string &original_name, const std::string &content,
                                    const std::string &content_type) const {
        requireSafeOwnerId(owner_id);
        const auto stored = sanitizeFilename(original_name);
        if (!isSafeStoredFilename(stored))
            throw MbException(400, "Invalid File Name", "Sanitized file name is invalid.");

        const auto dir = filesBaseDir() / "@scripts" / owner_id;
        fs::create_directories(dir);
        const auto path = getCanonicalPath(dir / stored);
        {
            std::ofstream ofs(path, std::ios::binary);
            if (!ofs.is_open())
                throw MbException(500, "Failed to store custom file.");
            ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        }

        const auto sql = mbApp().db().session();
        const auto now = catalogNow();
        const auto id = mbApp().snowflakeId();
        const auto entity_name = std::string("@scripts");
        const auto filename = stored;
        const auto original = fs::path(original_name).filename().string();
        const long long size = static_cast<long long>(content.size());
        const auto empty = std::string();
        const auto admin_rule = MbAccessRule{}.toJSON().dump();
        const int rules_overridden = 0;
        *sql << "INSERT INTO mb_files (id, filename, original_name, size, content_type, owner_entity, owner_id, "
                "entity_name, record_id, field_name, get_rule, update_rule, delete_rule, rules_overridden, created, updated) "
                "VALUES (:id, :filename, :original, :size, :ctype, :owner_entity, :owner_id, :entity, :record_id, "
                ":field, :get_rule, :update_rule, :delete_rule, :rules_overridden, :created, :updated)",
                soci::use(id), soci::use(filename), soci::use(original), soci::use(size), soci::use(content_type),
                soci::use(owner_entity), soci::use(owner_id), soci::use(entity_name), soci::use(empty),
                soci::use(empty), soci::use(admin_rule), soci::use(admin_rule), soci::use(admin_rule),
                soci::use(rules_overridden), soci::use(now), soci::use(now);
        return findCatalogFile(entity_name, filename).value_or(json::object());
    }

    json MbFilesMgr::listCustomFiles(const std::string &owner_id) const {
        const auto sql = mbApp().db().session();
        const auto entity_name = std::string("@scripts");
        json items = json::array();
        if (owner_id.empty()) {
            const soci::rowset<soci::row> rows =
                (sql->prepare << "SELECT * FROM mb_files WHERE entity_name = :entity ORDER BY created",
                 soci::use(entity_name));
            for (const auto &row: rows)
                items.push_back(catalogRowToJson(row));
        } else {
            requireSafeOwnerId(owner_id);
            const soci::rowset<soci::row> rows =
                (sql->prepare << "SELECT * FROM mb_files WHERE entity_name = :entity AND owner_id = :owner ORDER BY created",
                 soci::use(entity_name), soci::use(owner_id));
            for (const auto &row: rows)
                items.push_back(catalogRowToJson(row));
        }
        return items;
    }

    std::optional<std::string> MbFilesMgr::customFilePath(const std::string &owner_id,
                                                          const std::string &filename) const {
        requireSafeOwnerId(owner_id);
        if (!isSafeStoredFilename(filename))
            throw MbException(400, "Invalid File Name",
                                  std::format("File name `{}` is empty or invalid!", filename));
        const auto path = getCanonicalPath(filesBaseDir() / "@scripts" / owner_id / filename);
        if (!fs::exists(path)) return std::nullopt;
        return path.string();
    }

#ifdef MB_SCRIPTING_ENABLED
    namespace {
        std::pair<std::string, std::string> resolveCustomOwner(const std::string &owner_id) {
            if (!owner_id.empty())
                return {"", owner_id};
            if (t_script_request == nullptr)
                throw MbException(401, "Custom files require an authenticated owner.");
            const auto auth = t_script_request->get<json>("auth", json::object());
            if (!auth.contains("id") || !auth["id"].is_string() || auth["id"].get<std::string>().empty())
                throw MbException(401, "Custom files require an authenticated owner.");
            std::string entity;
            if (auth.contains("entity") && auth["entity"].is_string())
                entity = auth["entity"].get<std::string>();
            return {entity, auth["id"].get<std::string>()};
        }
    }

    MbScriptJson MbFilesMgr::saveCustomJson(const std::string &original_name, const std::string &content,
                                            const std::string &owner_id) const {
        const auto [owner_entity, resolved] = resolveCustomOwner(owner_id);
        const fs::path upload_path{original_name};
        const std::string ext = upload_path.has_extension() ? upload_path.extension().string() : std::string{};
        if (!ext.empty() && !isAllowedFileExtension(ext))
            throw MbException(415, fmt::format("File extension `{}` is not allowed.", ext));
        // Magic-byte mismatch is 415, same as entity uploads.
        if (!fileContentMatchesExtension(ext, content))
            throw MbException(415, "File content does not match its extension.");
        std::string ext_lower = ext;
        toLowerCase(ext_lower);
        return MbScriptJson(saveCustomFile(owner_entity, resolved, original_name, content, safeContentType(ext_lower)));
    }

    MbScriptJson MbFilesMgr::listCustomJson(const std::string &owner_id) const {
        if (!owner_id.empty())
            return MbScriptJson(listCustomFiles(owner_id));
        if (t_script_request != nullptr && t_script_request->isAdminAuth())
            return MbScriptJson(listCustomFiles());
        const auto [_, resolved] = resolveCustomOwner("");
        return MbScriptJson(listCustomFiles(resolved));
    }

    std::string MbFilesMgr::getCustomPathJson(const std::string &filename) const {
        const auto catalog = findCatalogFile("@scripts", filename);
        if (!catalog.has_value()) return {};
        const auto owner = catalog->value("owner_id", "");
        if (const auto path = customFilePath(owner, filename); path.has_value())
            return *path;
        return {};
    }

    bool MbFilesMgr::removeCustomJson(const std::string &filename) const {
        const auto catalog = findCatalogFile("@scripts", filename);
        if (!catalog.has_value()) return false;
        return removeCustomFile(catalog->value("owner_id", ""), filename);
    }
#endif

    bool MbFilesMgr::removeCustomFile(const std::string &owner_id, const std::string &filename) const {
        const auto path = customFilePath(owner_id, filename);
        if (path.has_value())
            fs::remove(*path);
        const auto entity_name = std::string("@scripts");
        removeCatalogFiles(entity_name, {filename});
        return path.has_value();
    }
} // mantis
