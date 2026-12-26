#include "../../include/mantisbase/utils/utils.h"
#include "../../include/mantisbase/core/exceptions.h"

#include <algorithm>
#include <regex>
#include <unordered_map>
#include <unordered_set>

namespace mb {
    std::string sqlIdentifier(const std::string &ident) {
        const bool ok = !ident.empty() && ident.length() <= 64 &&
                        std::ranges::all_of(ident, [](const unsigned char c) {
                            return std::isalnum(c) || c == '_';
                        });
        if (!ok)
            throw MbException(400, std::format("Invalid SQL identifier `{}`", ident));
        return ident;
    }

    std::pair<json, std::string> tryParseJsonStr(const std::string &json_str) {
        try {
            if (trim(json_str).empty())
                return std::make_pair(json::object(), "");
            return std::make_pair(json::parse(json_str), "");
        } catch (const std::exception &e) {
            // Empty object , error string
            return std::make_pair(json::object(), e.what());
        }
    }

    bool strToBool(const std::string &value) {
        std::string s = value;
        std::ranges::transform(s, s.begin(), ::tolower);
        return (s == "1" || s == "true" || s == "yes" || s == "on" || s == "t");
    }

    void toLowerCase(std::string &str) {
        std::ranges::transform(str, str.begin(),
                               [](const unsigned char c) { return std::tolower(c); });
    }

    void toUpperCase(std::string &str) {
        std::ranges::transform(str, str.begin(),
                               [](const unsigned char c) { return std::toupper(c); });
    }

    std::string trim(const std::string &s) {
        auto start = std::ranges::find_if_not(s, ::isspace);
        auto end = std::find_if_not(s.rbegin(), s.rend(), ::isspace).base();
        return (start < end) ? std::string(start, end) : "";
    }

    std::string generateTimeBasedId() {
        // Get current time since epoch in milliseconds
        using namespace std::chrono;
        auto now = system_clock::now();
        auto millis = duration_cast<milliseconds>(now.time_since_epoch()).count();

        // Generate 4-digit random suffix
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<> dis(0, 9999);

        std::ostringstream oss;
        oss << millis << std::setw(4) << std::setfill('0') << dis(gen);
        return oss.str();
    }

    std::string generateReadableTimeId() {
        using namespace std::chrono;
        const auto now = system_clock::now();
        const auto tt = system_clock::to_time_t(now);
        const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;

        const std::tm tm = toUtcTime(tt);
        std::ostringstream oss;
        oss << std::put_time(&tm, "%Y%m%dT%H%M%S");
        oss << std::setw(3) << std::setfill('0') << ms.count();

        // Append 3-character random suffix
        static constexpr char charset[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        std::mt19937 gen(std::random_device{}());
        std::uniform_int_distribution<> dis(0, 35);
        for (int i = 0; i < 3; ++i)
            oss << charset[dis(gen)];

        return oss.str();
    }

    std::string generateShortId(const size_t length) {
        static const std::string chars =
                "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        thread_local std::mt19937_64 rng{std::random_device{}()};
        std::uniform_int_distribution<std::size_t> dist(0, chars.size() - 1);

        std::string id;
        id.reserve(length);
        for (std::size_t i = 0; i < length; ++i) {
            id.push_back(chars[dist(rng)]);
        }
        return id;
    }

    std::vector<std::string> splitString(const std::string &input, const std::string &delimiter) {
        std::vector<std::string> tokens;
        size_t start = 0;
        size_t end = 0;

        while ((end = input.find(delimiter, start)) != std::string::npos) {
            tokens.push_back(input.substr(start, end - start));
            start = end + delimiter.length();
        }

        tokens.push_back(input.substr(start)); // last token
        return tokens;
    }

    std::string getEnvOrDefault(const std::string &key, const std::string &defaultValue) {
        const char *value = std::getenv(key.c_str());
        return value ? std::string(value) : defaultValue;
    }

    bool invalidChar(const unsigned char c) {
        return c < 0x20 || c == 0x7F ||
               c == '<' || c == '>' || c == ':' || c == '"' ||
               c == '/' || c == '\\' || c == '|' || c == '?' || c == '*' ||
               c == '+' || c == '\t' || c == ' ' || c == '\n' || c == '\r' ||
               c == '%' || c == '=';
    }

    void sanitizeInPlace(std::string &s) {
        for (auto &ch: s) {
            if (const auto c = static_cast<unsigned char>(ch); invalidChar(c)) ch = '_';
        }

        // collapse consecutive underscores
        s.erase(
            std::ranges::unique(s, [](const char a, const char b) {
                                    return a == '_' && b == '_';
                                }
            ).begin(),
            s.end());

        s.erase(
            std::ranges::unique(s, [](const char a, const char b) {
                                    return a == '_' && b == '-';
                                }
            ).begin(),
            s.end());

        s.erase(
            std::ranges::unique(s, [](const char a, const char b) {
                                    return a == '-' && b == '_';
                                }
            ).begin(),
            s.end());

        // trim leading/trailing spaces and dots
        auto isTrim = [](const unsigned char c) { return c == ' ' || c == '.'; };
        while (!s.empty() && isTrim(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && isTrim(static_cast<unsigned char>(s.back()))) s.pop_back();
        if (s.empty()) s = "unnamed";
    }

    static const std::unordered_set<std::string> ALLOWED_EXTENSIONS = {
        ".jpg", ".jpeg", ".png", ".gif", ".bmp", ".webp", ".ico", ".tiff", ".tif",
        ".svg", ".pdf", ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx",
        ".odt", ".ods", ".odp", ".txt", ".csv", ".tsv", ".rtf",
        ".zip", ".gz", ".tar", ".7z", ".rar",
        ".json", ".xml", ".yaml", ".yml",
        ".mp3", ".wav", ".ogg", ".flac",
        ".mp4", ".avi", ".mov", ".webm", ".mkv",
    };

    static const std::unordered_map<std::string, std::string> SAFE_MIME_TYPES = {
        {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"},
        {".png", "image/png"}, {".gif", "image/gif"},
        {".bmp", "image/bmp"}, {".webp", "image/webp"},
        {".ico", "image/x-icon"}, {".tiff", "image/tiff"}, {".tif", "image/tiff"},
        {".svg", "image/svg+xml"},
        {".pdf", "application/pdf"},
        {".csv", "text/csv"}, {".tsv", "text/tab-separated-values"},
        {".txt", "text/plain"}, {".rtf", "application/rtf"},
        {".json", "application/json"}, {".xml", "application/xml"},
        {".yaml", "text/yaml"}, {".yml", "text/yaml"},
        {".mp3", "audio/mpeg"}, {".wav", "audio/wav"},
        {".ogg", "audio/ogg"}, {".flac", "audio/flac"},
        {".mp4", "video/mp4"}, {".avi", "video/x-msvideo"},
        {".mov", "video/quicktime"}, {".webm", "video/webm"}, {".mkv", "video/x-matroska"},
    };

    bool isSafeStoredFilename(const std::string &filename) {
        if (filename.empty() || filename == "." || filename == "..") {
            return false;
        }
        if (filename.find("..") != std::string::npos) {
            return false;
        }
        for (const unsigned char c: filename) {
            if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == ':') {
                return false;
            }
        }
        const auto base = fs::path(filename).filename().string();
        return !base.empty() && base == filename;
    }

    bool isAllowedFileExtension(const std::string &extension) {
        if (extension.empty()) return false;
        std::string ext_lower = extension;
        toLowerCase(ext_lower);
        return ALLOWED_EXTENSIONS.contains(ext_lower);
    }

    std::string safeContentType(const std::string &extension) {
        std::string ext_lower = extension;
        toLowerCase(ext_lower);
        if (auto it = SAFE_MIME_TYPES.find(ext_lower); it != SAFE_MIME_TYPES.end()) {
            return it->second;
        }
        return "application/octet-stream";
    }

    namespace {
        bool startsWithBytes(const std::string_view content, const std::string_view magic) {
            return content.size() >= magic.size() && content.substr(0, magic.size()) == magic;
        }

        bool containsAt(const std::string_view content, const std::size_t offset, const std::string_view magic) {
            return content.size() >= offset + magic.size() && content.substr(offset, magic.size()) == magic;
        }

        bool looksLikeKnownBinary(const std::string_view content) {
            static constexpr std::string_view kPdf = "%PDF";
            static constexpr std::string_view kPng = "\x89PNG\r\n\x1a\n";
            static constexpr std::string_view kGif87 = "GIF87a";
            static constexpr std::string_view kGif89 = "GIF89a";
            static constexpr std::string_view kMz = "MZ";
            static constexpr std::string_view kElf = "\x7F""ELF";
            if (content.size() >= 3 &&
                static_cast<unsigned char>(content[0]) == 0xFF &&
                static_cast<unsigned char>(content[1]) == 0xD8 &&
                static_cast<unsigned char>(content[2]) == 0xFF) {
                return true;
            }
            if (startsWithBytes(content, kPng) || startsWithBytes(content, kGif87) ||
                startsWithBytes(content, kGif89) || startsWithBytes(content, kPdf) ||
                startsWithBytes(content, kMz) || startsWithBytes(content, kElf) ||
                startsWithBytes(content, "PK\x03\x04") || startsWithBytes(content, "PK\x05\x06") ||
                startsWithBytes(content, "\x1F\x8B") || startsWithBytes(content, "Rar!\x1A\x07") ||
                startsWithBytes(content, "7z\xBC\xAF\x27\x1C") || startsWithBytes(content, "\xD0\xCF\x11\xE0") ||
                startsWithBytes(content, "fLaC") || startsWithBytes(content, "OggS") ||
                startsWithBytes(content, "ID3") || startsWithBytes(content, "\x1A\x45\xDF\xA3")) {
                return true;
            }
            if (startsWithBytes(content, "RIFF") && content.size() >= 12) {
                const auto kind = content.substr(8, 4);
                return kind == "WEBP" || kind == "WAVE" || kind == "AVI ";
            }
            return containsAt(content, 4, "ftyp");
        }

        bool matchesZip(const std::string_view content) {
            return startsWithBytes(content, "PK\x03\x04") || startsWithBytes(content, "PK\x05\x06") ||
                   startsWithBytes(content, "PK\x07\x08");
        }

        bool isTextLikeExtension(const std::string &ext) {
            return ext == ".txt" || ext == ".csv" || ext == ".tsv" || ext == ".json" ||
                   ext == ".xml" || ext == ".yaml" || ext == ".yml" || ext == ".svg" ||
                   ext == ".rtf";
        }
    }

    bool fileContentMatchesExtension(const std::string &extension, const std::string_view content) {
        std::string ext = extension;
        toLowerCase(ext);
        if (ext.empty()) {
            return !looksLikeKnownBinary(content);
        }

        if (ext == ".jpg" || ext == ".jpeg") {
            return content.size() >= 3 &&
                   static_cast<unsigned char>(content[0]) == 0xFF &&
                   static_cast<unsigned char>(content[1]) == 0xD8 &&
                   static_cast<unsigned char>(content[2]) == 0xFF;
        }
        if (ext == ".png") {
            return startsWithBytes(content, "\x89PNG\r\n\x1a\n");
        }
        if (ext == ".gif") {
            return startsWithBytes(content, "GIF87a") || startsWithBytes(content, "GIF89a");
        }
        if (ext == ".bmp") {
            return startsWithBytes(content, "BM");
        }
        if (ext == ".webp") {
            return startsWithBytes(content, "RIFF") && containsAt(content, 8, "WEBP");
        }
        if (ext == ".ico") {
            return content.size() >= 4 &&
                   static_cast<unsigned char>(content[0]) == 0x00 &&
                   static_cast<unsigned char>(content[1]) == 0x00 &&
                   static_cast<unsigned char>(content[2]) == 0x01 &&
                   static_cast<unsigned char>(content[3]) == 0x00;
        }
        if (ext == ".tif" || ext == ".tiff") {
            return startsWithBytes(content, "II*\0") || startsWithBytes(content, "MM\0*");
        }
        if (ext == ".pdf") {
            return startsWithBytes(content, "%PDF");
        }
        if (ext == ".zip" || ext == ".docx" || ext == ".xlsx" || ext == ".pptx" ||
            ext == ".odt" || ext == ".ods" || ext == ".odp") {
            return matchesZip(content);
        }
        if (ext == ".doc" || ext == ".xls" || ext == ".ppt") {
            return startsWithBytes(content, "\xD0\xCF\x11\xE0");
        }
        if (ext == ".gz") {
            return startsWithBytes(content, "\x1F\x8B");
        }
        if (ext == ".tar") {
            return containsAt(content, 257, "ustar");
        }
        if (ext == ".7z") {
            return startsWithBytes(content, "7z\xBC\xAF\x27\x1C");
        }
        if (ext == ".rar") {
            return startsWithBytes(content, "Rar!\x1A\x07");
        }
        if (ext == ".mp3") {
            if (startsWithBytes(content, "ID3")) return true;
            return content.size() >= 2 &&
                   static_cast<unsigned char>(content[0]) == 0xFF &&
                   (static_cast<unsigned char>(content[1]) & 0xE0) == 0xE0;
        }
        if (ext == ".wav") {
            return startsWithBytes(content, "RIFF") && containsAt(content, 8, "WAVE");
        }
        if (ext == ".ogg") {
            return startsWithBytes(content, "OggS");
        }
        if (ext == ".flac") {
            return startsWithBytes(content, "fLaC");
        }
        if (ext == ".mp4" || ext == ".mov") {
            return containsAt(content, 4, "ftyp");
        }
        if (ext == ".avi") {
            return startsWithBytes(content, "RIFF") && containsAt(content, 8, "AVI ");
        }
        if (ext == ".webm" || ext == ".mkv") {
            return startsWithBytes(content, "\x1A\x45\xDF\xA3");
        }
        if (isTextLikeExtension(ext)) {
            if (ext == ".rtf") {
                return startsWithBytes(content, "{\\rtf") && !looksLikeKnownBinary(content);
            }
            return !looksLikeKnownBinary(content);
        }
        return !looksLikeKnownBinary(content);
    }

    std::string sanitizeFilename(const std::string_view original,
                                 const std::size_t maxLen, const std::size_t idLen,
                                 const std::string_view idSep) {
        const fs::path p{std::string{original}};
        std::string stem = p.stem().string();
        std::string ext = p.has_extension() ? p.extension().string() : std::string{};

        if (!ext.empty() && !isAllowedFileExtension(ext)) {
            throw MbException(415, std::format("File extension `{}` is not allowed.", ext));
        }

        sanitizeInPlace(stem);
        const auto max_size = stem.size() + ext.size() + idLen + idSep.size();

        const std::string id = generateShortId(idLen);

        if (max_size <= maxLen) {
            const auto &name = stem;
            return ext.empty()
                       ? std::format("{}{}{}", id, idSep, name)
                       : std::format("{}{}{}{}", id, idSep, name, ext);
        }

        auto shorten = [&](const std::string &s, const std::size_t n) -> std::string {
            if (n >= s.size()) return "";

            const std::size_t keep = (s.size() - n - 3) / 2;
            const std::size_t front = keep;
            const std::size_t back = s.size() - n - 3 - front;

            return std::format("{}...{}", s.substr(0, front), s.substr(s.size() - back));
        };

        const auto name = shorten(stem, max_size - maxLen);
        return ext.empty() ? std::format("{}{}{}", id, idSep, name) : std::format("{}{}{}{}", id, idSep, name, ext);
    }

    std::string sanitizeFilename_JSWrapper(const std::string &original) {
        return sanitizeFilename(original);
    }

    int safe_stoi(const std::string &s, const int default_val) {
        try {
            return std::stoi(s);
        } catch (...) {
            return default_val;
        }
    }

    bool isValidIPv4(const std::string &ip) {
        if (ip.empty() || ip.length() > 15) {
            return false;
        }

        // Regex pattern for IPv4: 0-255.0-255.0-255.0-255
        std::regex ipv4_pattern(
            R"(^((25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\.){3}(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)$)"
        );

        return std::regex_match(ip, ipv4_pattern);
    }

    bool isValidIPv6(const std::string &ip) {
        if (ip.empty() || ip.length() > 45) {
            return false;
        }

        // Simplified IPv6 validation - supports compressed notation
        // Full validation is complex, this covers common cases
        std::regex ipv6_pattern(
            R"(^(([0-9a-fA-F]{1,4}:){7}[0-9a-fA-F]{1,4}|([0-9a-fA-F]{1,4}:){1,7}:|([0-9a-fA-F]{1,4}:){1,6}:[0-9a-fA-F]{1,4}|([0-9a-fA-F]{1,4}:){1,5}(:[0-9a-fA-F]{1,4}){1,2}|([0-9a-fA-F]{1,4}:){1,4}(:[0-9a-fA-F]{1,4}){1,3}|([0-9a-fA-F]{1,4}:){1,3}(:[0-9a-fA-F]{1,4}){1,4}|([0-9a-fA-F]{1,4}:){1,2}(:[0-9a-fA-F]{1,4}){1,5}|[0-9a-fA-F]{1,4}:((:[0-9a-fA-F]{1,4}){1,6})|:((:[0-9a-fA-F]{1,4}){1,7}|:)|fe80:(:[0-9a-fA-F]{0,4}){0,4}%[0-9a-zA-Z]+|::(ffff(:0{1,4}){0,1}:){0,1}((25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])\.){3}(25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])|([0-9a-fA-F]{1,4}:){1,4}:((25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])\.){3}(25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9]))$)"
        );

        return std::regex_match(ip, ipv6_pattern);
    }

    bool isValidIP(const std::string &ip) {
        return isValidIPv4(ip) || isValidIPv6(ip);
    }
}
