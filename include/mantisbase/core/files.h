/**
 * @file files.h
 * @brief File management for record-level file assets.
 *
 * Provides secure file operations for entity file storage with path traversal protection.
 * Files are stored in entity-specific directories under the application's data directory.
 * Serving a file requires a catalog row; GET without that row is missing.
 */

#ifndef MB_FILES_H
#define MB_FILES_H

#include <optional>
#include <string>
#include <vector>
#include "../utils/utils.h"
#include "mantisbase/mantisbase.h"
#include "models/entity.h"
#ifdef MB_SCRIPTING_ENABLED
#include "../scripting/script_json.h"
#endif

namespace mb {
    class MbRequest;

    /**
     * @brief File management for entity file assets.
     *
     * Handles file storage and retrieval for entities with `file` field types.
     * Files are stored on disk in entity-specific directories, with filenames saved
     * to the database and a catalog table used by GET/PATCH.
     *
     * Security features:
     * - MbEntity name validation to prevent SQL injection
     * - Path canonicalization to prevent directory traversal attacks
     * - Automatic sanitization of filenames
     *
     * The class handles:
     * - Creating and deleting entity directories
     * - Creating and deleting file resources
     * - Updating folder names when entities are renamed
     * - Deleting folder contents when entities are dropped
     *
     * @code
     * // Create directory for an entity
     * Files::createDir("products");
     *
     * // Get file path (validates entity name and prevents path traversal)
     * std::string path = Files::filePath("products", "image.jpg");
     *
     * // Check if file exists
     * if (Files::fileExists("products", "image.jpg")) {
     *     // File exists
     * }
     * @endcode
     */
    class MANTISBASE_API MbFilesMgr : public MbAppMixin {
    public:
        explicit MbFilesMgr(const MantisBase &app);

        /**
         * @brief Create a directory for the given entity.
         *
         * Validates the entity name and creates the directory if it doesn't exist.
         * Throws MbException if entity name is invalid.
         *
         * @param entity_name MbEntity/table name (must be valid alphanumeric + underscore)
         * @throws MbException if entity name is invalid
         */
        void createDir(const std::string &entity_name) const;

        /**
         * @brief Rename an entity directory.
         *
         * Renames the directory if it exists, otherwise creates a new one.
         * Validates both old and new entity names.
         *
         * @param old_entity_name Current entity name
         * @param new_entity_name New entity name
         * @throws MbException if either entity name is invalid
         */
        void renameDir(const std::string &old_entity_name, const std::string &new_entity_name) const;

        /**
         * @brief Delete an entity directory and all its contents.
         *
         * @param entity_name MbEntity/table name
         */
        void deleteDir(const std::string &entity_name) const;

        /**
         * @brief Get the directory path for an entity.
         *
         * Returns the absolute path to the entity's file directory. Validates entity name
         * and checks for path traversal attacks before returning the path.
         *
         * @param entity_name MbEntity/table name (must be valid)
         * @param create_if_missing If true, creates the directory if it doesn't exist
         * @return Absolute path string to the entity's file directory
         * @throws MbException if entity name is invalid or path traversal is detected
         */
        [[nodiscard]] std::string dirPath(const std::string &entity_name, bool create_if_missing = false) const;

        /**
         * @brief Get the absolute file path for an entity and filename.
         *
         * Constructs and canonicalizes the file path, ensuring it's within the entity's
         * directory to prevent path traversal attacks. Validates entity name and filename.
         *
         * @param entity_name MbEntity/table name (must be valid)
         * @param filename File name (must not be empty)
         * @return Absolute canonical path string to the file
         * @throws MbException if entity name is invalid, filename is empty, or path traversal is detected
         */
        [[nodiscard]] std::string filePath(const std::string &entity_name, const std::string &filename) const;

        /**
         * @brief Get file path only if the file exists.
         *
         * Returns the file path if the file exists on disk, otherwise returns std::nullopt.
         * Validates entity name before checking file existence.
         *
         * @param entity_name MbEntity/table name
         * @param filename File name
         * @return Absolute file path if file exists, std::nullopt otherwise
         * @throws MbException if entity name is invalid
         */
        std::optional<std::string> getFilePath(const std::string &entity_name, const std::string &filename);

#ifdef MB_SCRIPTING_ENABLED
        [[nodiscard]] std::string getFilePathString(const std::string &entity_name,
                                                    const std::string &filename);
        /** @p files is an array of filenames. */
        void removeFilesJson(const std::string &entity_name, const MbScriptJson &files) const;
        [[nodiscard]] std::string canonicalPathString(const std::string &path) const;
        [[nodiscard]] bool isCanonicalPathString(const std::string &path) const;
        [[nodiscard]] std::string filesBaseDirString() const;
        [[nodiscard]] MbScriptJson saveCustomJson(const std::string &original_name, const std::string &content,
                                                  const std::string &owner_id = "") const;
        [[nodiscard]] MbScriptJson listCustomJson(const std::string &owner_id = "") const;
        [[nodiscard]] std::string getCustomPathJson(const std::string &filename) const;
        bool removeCustomJson(const std::string &filename) const;
#endif

        /** Bind the script route request so custom file helpers can read auth. */
        static void bindScriptRequest(MbRequest *req);

        /**
         * @brief Remove a file from an entity's directory.
         *
         * @param entity_name MbEntity/table name
         * @param filename File name to remove
         * @return true if file was successfully removed, false otherwise
         */
        [[nodiscard]] bool removeFile(const std::string &entity_name, const std::string &filename) const;

        /**
         * @brief Remove multiple files from an entity's directory.
         *
         * @param entity_name MbEntity/table name
         * @param files Vector of file names to remove
         */
        void removeFiles(const std::string &entity_name, const std::vector<std::string> &files) const;

        /**
         * @brief Check if a file exists in an entity's directory.
         *
         * @param entity_name MbEntity/table name
         * @param filename File name to check
         * @return true if file exists, false otherwise
         */
        [[nodiscard]] bool fileExists(const std::string &entity_name, const std::string &filename) const;

        /**
         * @brief Get canonical path and verify it's within the files base directory.
         *
         * Canonicalizes the given path (resolves symlinks, removes "..", etc.) and verifies
         * that it's within the files base directory to prevent path traversal attacks.
         *
         * @param path Path to canonicalize and validate
         * @return Canonical path if valid
         * @throws MbException if path traversal is detected (400 status)
         */
        [[nodiscard]] fs::path getCanonicalPath(const fs::path &path) const;

        /**
         * @brief Check if a path is canonical and within the files base directory.
         *
         * Canonicalizes the path and checks if it's within the files base directory
         * without throwing an exception.
         *
         * @param path Path to check
         * @return true if path is canonical and within base directory, false otherwise
         */
        [[nodiscard]] bool isCanonicalPath(const fs::path &path) const;

        /**
         * @brief Get the base directory for all entity files.
         *
         * Returns the path to the files directory (typically `<dataDir>/files`).
         *
         * @return Filesystem path to the base files directory
         */
        [[nodiscard]] fs::path filesBaseDir() const;

        /** Insert or refresh catalog rows for files currently stored on @p record. */
        void syncRecordFiles(const MbEntity &entity, const json &record,
                             const std::string &owner_entity = "",
                             const std::string &owner_id = "") const;

        /** Remove catalog rows for the given entity filenames. */
        void removeCatalogFiles(const std::string &entity_name, const std::vector<std::string> &filenames) const;

        /** Remove every catalog row that belongs to @p entity_name. */
        void removeCatalogEntity(const std::string &entity_name) const;

        /** @return Catalog row for an entity filename, or nullopt when missing. */
        [[nodiscard]] std::optional<json> findCatalogFile(const std::string &entity_name,
                                                          const std::string &filename) const;

        /** Insert catalog rows for existing entity files that are still referenced by records. */
        void backfillCatalog() const;

        /** Copy original name, size, and owner from an upload onto existing catalog rows. */
        void applyUploadMetadata(const std::string &entity_name, const json &files_metadata,
                                 const std::string &owner_entity, const std::string &owner_id) const;

        /** Replace a file's access rules and mark them as overridden. */
        void updateCatalogRules(const std::string &entity_name, const std::string &filename,
                                const json &get_rule, const json &update_rule, const json &delete_rule) const;

        /** Persist a custom `@scripts` file for @p owner_id and insert its catalog row. */
        json saveCustomFile(const std::string &owner_entity, const std::string &owner_id,
                            const std::string &original_name, const std::string &content,
                            const std::string &content_type) const;

        /** List custom `@scripts` catalog rows. Empty @p owner_id lists every owner. */
        [[nodiscard]] json listCustomFiles(const std::string &owner_id = "") const;

        /** Absolute path for a stored custom file, or nullopt when missing. */
        [[nodiscard]] std::optional<std::string> customFilePath(const std::string &owner_id,
                                                                const std::string &filename) const;

        /** Remove a custom file from disk and the catalog. */
        bool removeCustomFile(const std::string &owner_id, const std::string &filename) const;
    };
} // mb

#endif // MB_FILES_H
