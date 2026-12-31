#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <zlib.h>

#include "mantisbase/core/update.h"
#include "mantisbase/mantisbase.h"
#include "mantisbase/utils/utils.h"

namespace fs = std::filesystem;

namespace {

void write16(std::ostream &out, std::uint16_t value) {
    const unsigned char bytes[2] = {
        static_cast<unsigned char>(value & 0xffu),
        static_cast<unsigned char>((value >> 8) & 0xffu),
    };
    out.write(reinterpret_cast<const char *>(bytes), 2);
}

void write32(std::ostream &out, std::uint32_t value) {
    const unsigned char bytes[4] = {
        static_cast<unsigned char>(value & 0xffu),
        static_cast<unsigned char>((value >> 8) & 0xffu),
        static_cast<unsigned char>((value >> 16) & 0xffu),
        static_cast<unsigned char>((value >> 24) & 0xffu),
    };
    out.write(reinterpret_cast<const char *>(bytes), 4);
}

std::string deflateRaw(const std::string &input) {
    z_stream strm{};
    if (deflateInit2(&strm, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        throw std::runtime_error("deflateInit2 failed");
    std::string output(deflateBound(&strm, static_cast<uLong>(input.size())), '\0');
    strm.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
    strm.avail_in = static_cast<uInt>(input.size());
    strm.next_out = reinterpret_cast<Bytef *>(output.data());
    strm.avail_out = static_cast<uInt>(output.size());
    const int rc = deflate(&strm, Z_FINISH);
    const auto written = strm.total_out;
    deflateEnd(&strm);
    if (rc != Z_STREAM_END)
        throw std::runtime_error("deflate failed");
    output.resize(written);
    return output;
}

void writeReleaseZip(const fs::path &path, const std::string &name, const std::string &payload, bool compress) {
    const auto stored = compress ? deflateRaw(payload) : payload;
    const auto crc = static_cast<std::uint32_t>(
        crc32(0, reinterpret_cast<const Bytef *>(payload.data()), static_cast<uInt>(payload.size())));
    const std::uint16_t method = compress ? 8 : 0;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const auto local_offset = static_cast<std::uint32_t>(out.tellp());
    write32(out, 0x04034b50u);
    write16(out, 20);
    write16(out, 0);
    write16(out, method);
    write16(out, 0);
    write16(out, 0);
    write32(out, crc);
    write32(out, static_cast<std::uint32_t>(stored.size()));
    write32(out, static_cast<std::uint32_t>(payload.size()));
    write16(out, static_cast<std::uint16_t>(name.size()));
    write16(out, 0);
    out.write(name.data(), static_cast<std::streamsize>(name.size()));
    out.write(stored.data(), static_cast<std::streamsize>(stored.size()));

    const auto cd_offset = static_cast<std::uint32_t>(out.tellp());
    write32(out, 0x02014b50u);
    write16(out, 20);
    write16(out, 20);
    write16(out, 0);
    write16(out, method);
    write16(out, 0);
    write16(out, 0);
    write32(out, crc);
    write32(out, static_cast<std::uint32_t>(stored.size()));
    write32(out, static_cast<std::uint32_t>(payload.size()));
    write16(out, static_cast<std::uint16_t>(name.size()));
    write16(out, 0);
    write16(out, 0);
    write16(out, 0);
    write16(out, 0);
    write32(out, 0);
    write32(out, local_offset);
    out.write(name.data(), static_cast<std::streamsize>(name.size()));

    const auto cd_size = static_cast<std::uint32_t>(out.tellp()) - cd_offset;
    write32(out, 0x06054b50u);
    write16(out, 0);
    write16(out, 0);
    write16(out, 1);
    write16(out, 1);
    write32(out, cd_size);
    write32(out, cd_offset);
    write16(out, 0);
}

nlohmann::json sampleRelease(const std::string &tag, const std::string &platform) {
    const auto asset = mb::releaseAssetName(tag, platform);
    return {
        {"tag_name", tag},
        {"html_url", "https://github.com/allankoechke/mantisbase/releases/tag/" + tag},
        {"body", "notes"},
        {"prerelease", tag.find('-') != std::string::npos},
        {"draft", false},
        {"assets", nlohmann::json::array({
            {{"name", asset},
             {"browser_download_url",
              "https://github.com/allankoechke/mantisbase/releases/download/" + tag + "/" + asset}},
        })},
    };
}

} // namespace

TEST(UpdateVersion, ComparesSemverAndPrerelease) {
    EXPECT_LT(mb::compareReleaseVersions("0.4.9", "0.4.10"), 0);
    EXPECT_EQ(mb::compareReleaseVersions("v0.4.10", "0.4.10"), 0);
    EXPECT_LT(mb::compareReleaseVersions("0.4.10-beta.5", "0.4.10"), 0);
    EXPECT_GT(mb::compareReleaseVersions("0.5.0-dev+gabc", "0.4.10"), 0);
    EXPECT_LT(mb::compareReleaseVersions("0.4.10-rc.1", "0.4.10-rc.2"), 0);
    EXPECT_LT(mb::compareReleaseVersions("0.4.10-alpha.1", "0.4.10-beta.1"), 0);
}

TEST(UpdateVersion, BuildsPlatformAssetName) {
    EXPECT_EQ(mb::releaseAssetName("v0.4.10", "linux-x86_64"), "mantisbase_v0.4.10_linux-x86_64.zip");
    EXPECT_EQ(mb::releaseAssetName("0.4.10", "windows-aarch64"), "mantisbase_v0.4.10_windows-aarch64.zip");
    EXPECT_FALSE(mb::currentReleasePlatform().empty());
}

TEST(UpdateVersion, ParsesGitHubReleaseJson) {
    const auto platform = mb::currentReleasePlatform();
    const auto check = mb::updateCheckFromReleaseJson(sampleRelease("v9.9.9", platform), "0.5.0", platform);
    EXPECT_EQ(check.latest_tag, "v9.9.9");
    EXPECT_EQ(check.latest_version, "9.9.9");
    EXPECT_TRUE(check.update_available);
    EXPECT_EQ(check.asset_name, mb::releaseAssetName("v9.9.9", platform));
    EXPECT_FALSE(check.download_url.empty());

    const auto current = mb::updateCheckFromReleaseJson(
        sampleRelease("v0.4.10", platform), "0.5.0-dev+gabc", platform);
    EXPECT_FALSE(current.update_available);
}

TEST(UpdateArchive, ExtractsStoredAndDeflatedBinaries) {
    const auto dir = fs::temp_directory_path() / ("mb-update-" + mb::generateShortId(8));
    fs::create_directories(dir);
    const auto stored_zip = dir / "stored.zip";
    const auto deflated_zip = dir / "deflated.zip";
    const auto stored_out = dir / "stored-bin";
    const auto deflated_out = dir / "deflated-bin";
    const std::string payload = "mantisbase-test-binary";

    writeReleaseZip(stored_zip, "mantisbase", payload, false);
    writeReleaseZip(deflated_zip, "nested/mantisbase", payload, true);

    mb::extractReleaseBinary(stored_zip, stored_out);
    mb::extractReleaseBinary(deflated_zip, deflated_out);

    {
        std::ifstream stored_in(stored_out, std::ios::binary);
        std::ifstream deflated_in(deflated_out, std::ios::binary);
        std::string stored_text((std::istreambuf_iterator<char>(stored_in)), std::istreambuf_iterator<char>());
        std::string deflated_text((std::istreambuf_iterator<char>(deflated_in)), std::istreambuf_iterator<char>());
        EXPECT_EQ(stored_text, payload);
        EXPECT_EQ(deflated_text, payload);
    }

    fs::remove_all(dir);
}

TEST(UpdateArchive, ReplacesTargetExecutable) {
    const auto dir = fs::temp_directory_path() / ("mb-update-replace-" + mb::generateShortId(8));
    fs::create_directories(dir);
    const auto target = dir / "mantisbase";
    const auto staged = dir / "staged";
    {
        std::ofstream out(target);
        out << "old";
    }
    {
        std::ofstream out(staged);
        out << "new-binary";
    }

    mb::replaceExecutable(target, staged);

    {
        std::ifstream in(target);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        EXPECT_EQ(text, "new-binary");
    }
    fs::remove_all(dir);
}
