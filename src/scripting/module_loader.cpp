#include "../../include/mantisbase/scripting/bindings.h"

#ifdef MB_SCRIPTING_ENABLED

#include "../../include/mantisbase/scripting/script_lock.h"

#include <duktape.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace mb {
    namespace {
        constexpr const char *kScriptsDirKey = "\xffmbScriptsDir";
        constexpr const char *kModuleCacheKey = "\xffmbModuleCache";
        constexpr const char *kModuleDirsKey = "\xffmbModuleDirs";

        std::string stashString(duk_context *ctx, const char *key) {
            duk_push_global_stash(ctx);
            duk_get_prop_string(ctx, -1, key);
            std::string value;
            if (duk_is_string(ctx, -1))
                value = duk_get_string(ctx, -1);
            duk_pop_2(ctx);
            return value;
        }

        bool isInside(const fs::path &root, const fs::path &path) {
            std::error_code ec;
            const auto canon_root = fs::weakly_canonical(root, ec);
            if (ec)
                return false;
            const auto canon = fs::weakly_canonical(path, ec);
            if (ec)
                return false;
            const auto rel = canon.lexically_relative(canon_root);
            if (rel.empty())
                return false;
            const auto text = rel.generic_string();
            return text == "." || (text.rfind("..", 0) != 0 && text.find("../") == std::string::npos);
        }

        bool isRegularFile(const fs::path &path) {
            std::error_code ec;
            return fs::is_regular_file(path, ec);
        }

        bool isDirectory(const fs::path &path) {
            std::error_code ec;
            return fs::is_directory(path, ec);
        }

        std::string readTextFile(const fs::path &path) {
            std::ifstream input(path, std::ios::binary);
            if (!input)
                return {};
            std::ostringstream buffer;
            buffer << input.rdbuf();
            auto text = buffer.str();
            if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
                static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
                text.erase(0, 3);
            }
            return text;
        }

        fs::path tryPackageMain(const fs::path &dir) {
            const auto package_json = dir / "package.json";
            if (!isRegularFile(package_json))
                return {};
            try {
                const auto parsed = nlohmann::json::parse(readTextFile(package_json));
                if (!parsed.contains("main") || !parsed["main"].is_string())
                    return {};
                const auto main = parsed["main"].get<std::string>();
                if (main.empty())
                    return {};
                return dir / main;
            } catch (const std::exception &) {
                return {};
            }
        }

        fs::path resolveCandidate(const fs::path &root, const fs::path &base, const bool allow_package = true) {
            const fs::path candidates[] = {
                base,
                fs::path(base.string() + ".js"),
            };
            for (const auto &candidate : candidates) {
                if (isRegularFile(candidate) && isInside(root, candidate))
                    return fs::weakly_canonical(candidate);
            }

            if (!isDirectory(base) || !isInside(root, base))
                return {};

            if (allow_package) {
                if (const auto main = tryPackageMain(base); !main.empty()) {
                    if (auto resolved = resolveCandidate(root, main, false); !resolved.empty())
                        return resolved;
                }
            }

            const auto index = base / "index.js";
            if (isRegularFile(index) && isInside(root, index))
                return fs::weakly_canonical(index);
            return {};
        }

        bool isRelativeId(const std::string &id) {
            return id == "." || id == ".." || id.rfind("./", 0) == 0 || id.rfind("../", 0) == 0 ||
                   id.rfind(".\\", 0) == 0 || id.rfind("..\\", 0) == 0;
        }

        fs::path resolveModule(const fs::path &root, const fs::path &from_dir, const std::string &id) {
            std::vector<fs::path> bases;
            const fs::path requested(id);
            if (requested.is_absolute()) {
                bases.push_back(requested);
            } else if (isRelativeId(id)) {
                bases.push_back(from_dir / requested);
            } else {
                bases.push_back(root / requested);
                auto dir = from_dir;
                while (!dir.empty()) {
                    bases.push_back(dir / "node_modules" / requested);
                    if (dir == root || !isInside(root, dir))
                        break;
                    const auto parent = dir.parent_path();
                    if (parent == dir)
                        break;
                    dir = parent;
                }
                bases.push_back(root / "node_modules" / requested);
            }

            for (const auto &base : bases) {
                if (auto resolved = resolveCandidate(root, base); !resolved.empty())
                    return resolved;
            }
            return {};
        }

        std::string currentModuleDir(duk_context *ctx) {
            duk_push_global_stash(ctx);
            duk_get_prop_string(ctx, -1, kModuleDirsKey);
            std::string dir;
            if (duk_is_array(ctx, -1)) {
                const auto length = duk_get_length(ctx, -1);
                if (length > 0) {
                    duk_get_prop_index(ctx, -1, static_cast<duk_uarridx_t>(length - 1));
                    if (duk_is_string(ctx, -1))
                        dir = duk_get_string(ctx, -1);
                    duk_pop(ctx);
                }
            }
            duk_pop_2(ctx);
            if (dir.empty())
                dir = stashString(ctx, kScriptsDirKey);
            return dir;
        }

        void pushModuleDir(duk_context *ctx, const std::string &dir) {
            duk_push_global_stash(ctx);
            duk_get_prop_string(ctx, -1, kModuleDirsKey);
            const auto length = duk_get_length(ctx, -1);
            duk_push_string(ctx, dir.c_str());
            duk_put_prop_index(ctx, -2, static_cast<duk_uarridx_t>(length));
            duk_pop_2(ctx);
        }

        void popModuleDir(duk_context *ctx) {
            duk_push_global_stash(ctx);
            duk_get_prop_string(ctx, -1, kModuleDirsKey);
            const auto length = duk_get_length(ctx, -1);
            if (length > 0)
                duk_set_length(ctx, -1, length - 1);
            duk_pop_2(ctx);
        }

        void deleteCachedModule(duk_context *ctx, const std::string &filename) {
            duk_push_global_stash(ctx);
            duk_get_prop_string(ctx, -1, kModuleCacheKey);
            duk_del_prop_string(ctx, -1, filename.c_str());
            duk_pop_2(ctx);
        }

        duk_ret_t jsRequire(duk_context *ctx) {
            if (!duk_is_string(ctx, 0))
                return duk_error(ctx, DUK_ERR_TYPE_ERROR, "require() expects a module name");

            duk_errcode_t err_code = 0;
            bool rethrow = false;
            {
                const std::string id = duk_get_string(ctx, 0);
                if (id.empty() || id.find('\0') != std::string::npos) {
                    const auto msg = std::format("Cannot find module '{}'", id);
                    duk_push_lstring(ctx, msg.data(), static_cast<duk_size_t>(msg.size()));
                    err_code = DUK_ERR_ERROR;
                } else {
                    const fs::path root = stashString(ctx, kScriptsDirKey);
                    const fs::path from_dir = currentModuleDir(ctx);
                    const auto resolved = resolveModule(root, from_dir, id);
                    if (resolved.empty()) {
                        const auto msg = std::format("Cannot find module '{}'", id);
                        duk_push_lstring(ctx, msg.data(), static_cast<duk_size_t>(msg.size()));
                        err_code = DUK_ERR_ERROR;
                    } else {
                        const std::string filename = resolved.string();
                        const std::string dirname = resolved.parent_path().string();

                        duk_push_global_stash(ctx);
                        duk_get_prop_string(ctx, -1, kModuleCacheKey);
                        if (duk_get_prop_string(ctx, -1, filename.c_str())) {
                            duk_get_prop_string(ctx, -1, "exports");
                            duk_replace(ctx, 0);
                            duk_set_top(ctx, 1);
                            return 1;
                        }
                        duk_pop(ctx);

                        std::ifstream probe(resolved, std::ios::binary);
                        if (!probe) {
                            duk_pop_2(ctx);
                            const auto msg = std::format("Cannot read module '{}'", id);
                            duk_push_lstring(ctx, msg.data(), static_cast<duk_size_t>(msg.size()));
                            err_code = DUK_ERR_ERROR;
                        } else {
                            const auto source = readTextFile(resolved);

                            duk_push_object(ctx);
                            duk_push_string(ctx, filename.c_str());
                            duk_put_prop_string(ctx, -2, "id");
                            duk_push_string(ctx, filename.c_str());
                            duk_put_prop_string(ctx, -2, "filename");
                            duk_push_false(ctx);
                            duk_put_prop_string(ctx, -2, "loaded");
                            duk_push_object(ctx);
                            duk_put_prop_string(ctx, -2, "exports");
                            duk_dup(ctx, -1);
                            duk_put_prop_string(ctx, -3, filename.c_str());

                            // [id, stash, cache, module]
                            std::string wrapped = "function(exports,require,module,__filename,__dirname){\n";
                            wrapped += source;
                            wrapped += "\n}";

                            duk_push_lstring(ctx, wrapped.data(), wrapped.size());
                            duk_push_string(ctx, filename.c_str());
                            if (duk_pcompile(ctx, DUK_COMPILE_FUNCTION) != DUK_EXEC_SUCCESS) {
                                deleteCachedModule(ctx, filename);
                                rethrow = true;
                            } else {
                                // [id, stash, cache, module, fn]
                                duk_get_prop_string(ctx, -2, "exports");
                                duk_get_global_string(ctx, "require");
                                duk_dup(ctx, -4);
                                duk_push_string(ctx, filename.c_str());
                                duk_push_string(ctx, dirname.c_str());

                                pushModuleDir(ctx, dirname);
                                duk_int_t rc;
                                {
                                    // The directory stack is shared, and other calls would see partial exports.
                                    const MbScriptPin pin;
                                    rc = duk_pcall(ctx, 5);
                                }
                                popModuleDir(ctx);
                                if (rc != DUK_EXEC_SUCCESS) {
                                    deleteCachedModule(ctx, filename);
                                    rethrow = true;
                                } else {
                                    duk_pop(ctx);

                                    duk_push_true(ctx);
                                    duk_put_prop_string(ctx, -2, "loaded");
                                    duk_get_prop_string(ctx, -1, "exports");
                                    duk_replace(ctx, 0);
                                    duk_set_top(ctx, 1);
                                    return 1;
                                }
                            }
                        }
                    }
                }
            }
            if (rethrow)
                return duk_throw(ctx);
            if (err_code)
                return duk_error(ctx, err_code, "%s", duk_get_string(ctx, -1));
            return 1;
        }
    }

    void registerRequireBindings(duk_context *ctx, const std::string &scriptsDir) {
        std::error_code ec;
        auto root = fs::weakly_canonical(fs::absolute(scriptsDir, ec), ec);
        if (ec || root.empty())
            root = fs::absolute(scriptsDir);

        duk_push_global_stash(ctx);
        duk_push_string(ctx, root.string().c_str());
        duk_put_prop_string(ctx, -2, kScriptsDirKey);
        duk_push_object(ctx);
        duk_put_prop_string(ctx, -2, kModuleCacheKey);
        duk_push_array(ctx);
        duk_put_prop_string(ctx, -2, kModuleDirsKey);
        duk_pop(ctx);

        duk_push_c_function(ctx, jsRequire, 1);
        duk_put_global_string(ctx, "require");
    }
}

#endif // MB_SCRIPTING_ENABLED
