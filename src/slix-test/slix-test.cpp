// SPDX-FileCopyrightText: 2025 Simon Gene Gottlieb
// SPDX-License-Identifier: AGPL-3.0-only

#include <fmt/ranges.h>
#include <fmt/std.h>

#include "slix/GarFuse.h"
#include "slix/atomic_write.h"
#include "slix/fsx/Reader.h"
#include "slix/fsx/Writer.h"
#include "slix/utils.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

/// a fresh, empty directory for one test, removed again when the test ends
struct TempDir {
    std::filesystem::path path;

    explicit TempDir(std::string const& name)
        : path{std::filesystem::temp_directory_path() / ("slix-test-" + name + "-" + std::to_string(getpid()))}
    {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void writeFile(std::filesystem::path const& path, std::string const& content) {
    auto ofs = std::ofstream{path, std::ios::binary};
    ofs << content;
}

auto readFile(std::filesystem::path const& path) -> std::string {
    auto ifs = std::ifstream{path, std::ios::binary};
    auto ss  = std::stringstream{};
    ss << ifs.rdbuf();
    return ss.str();
}

/// writes a gar archive of all given paths below root, in the given order, the way `slix archive` does
void writeArchive(std::filesystem::path const& root, std::vector<std::string> const& entries, std::filesystem::path const& out) {
    auto writer = fsx::Writer{out};
    for (auto const& e : entries) {
        writer.addPathAs(root / e, e);
    }
    writer.close();
}

}

TEST_CASE("encodeURL escapes everything except unreserved characters and @") {
    CHECK(encodeURL("AZaz09-._~@") == "AZaz09-._~@");
    CHECK(encodeURL("gcc13@13.2.1-3#cd60.gar.zst") == "gcc13@13.2.1-3%23cd60.gar.zst");
    CHECK(encodeURL("a b/c:d") == "a%20b%2Fc%3Ad");
}

TEST_CASE("writeFileAtomic replaces the file and leaves no temporary file") {
    auto dir  = TempDir{"atomic"};
    auto file = dir.path / "state.yaml";

    writeFileAtomic(file, "first\n");
    CHECK(readFile(file) == "first\n");

    writeFileAtomic(file, "second\n");
    CHECK(readFile(file) == "second\n");
    CHECK(!std::filesystem::exists(dir.path / "state.yaml.tmp"));
}

TEST_CASE("environment files keep their lines through read and save") {
    auto dir  = TempDir{"envfile"};
    auto file = dir.path / "test.env.slix";
    writeFile(file, "  # a comment\npkg@1#h1  \n\nother\n");

    auto env = readSlixEnvFile(file);
    CHECK(env.packages == std::unordered_set<std::string>{"pkg@1#h1", "other"});

    env.replacePackage("pkg@1#h1", "pkg@2#h2");
    saveSlixEnvFile(env, file);
    // lines are trimmed, comments and empty lines are kept
    CHECK(readFile(file) == "# a comment\npkg@2#h2\n\nother\n");
}

TEST_CASE("fsx archives round trip names and contents") {
    auto dir = TempDir{"fsx"};
    std::filesystem::create_directories(dir.path / "in/sub");
    writeFile(dir.path / "in/sub/file", "hello");
    std::filesystem::create_symlink("sub/file", dir.path / "in/link");

    writeArchive(dir.path / "in", {"sub", "sub/file", "link"}, dir.path / "out.gar");

    auto reader = fsx::Reader{dir.path / "out.gar"};
    auto names  = std::vector<std::string>{};
    auto bodies = std::vector<std::string>{};
    for (auto entry = reader.readNext(); entry; entry = reader.readNext()) {
        auto body = std::string(entry->header.size, '\0');
        body.resize(reader.readContent(body.data(), body.size(), entry->file_offset));
        names.push_back(entry->name);
        bodies.push_back(body);
    }
    REQUIRE(names == std::vector<std::string>{"sub", "sub/file", "link"});
    CHECK(bodies[1] == "hello");
    CHECK(bodies[2] == "sub/file"); // a symlink stores its target
}

TEST_CASE("GarFuse reads meta data and never reads past an entry") {
    auto dir  = TempDir{"garfuse"};
    auto root = dir.path / "pkg";
    std::filesystem::create_directories(root / "meta");
    std::filesystem::create_directories(root / "rootfs");
    writeFile(root / "meta/name.txt", "hello\n");
    writeFile(root / "meta/version.txt", "1.0\n");
    writeFile(root / "meta/dependencies.txt", "dep@1#h\n\n");      // trailing empty line
    writeFile(root / "meta/defaultcmd.txt", "/bin/echo  hi\n");    // double space
    writeFile(root / "rootfs/a", "AAAA");
    writeFile(root / "rootfs/b", "BBBB");

    writeArchive(root, {"meta", "meta/name.txt", "meta/version.txt", "meta/dependencies.txt",
                        "meta/defaultcmd.txt", "rootfs", "rootfs/a", "rootfs/b"}, dir.path / "p.gar");

    auto gar = GarFuse{dir.path / "p.gar", false};
    CHECK(gar.name == "hello");
    CHECK(gar.version == "1.0");
    CHECK(gar.dependencies == std::vector<std::string>{"dep@1#h"});
    CHECK(gar.defaultCmd == std::vector<std::string>{"/bin/echo", "hi"});

    char buf[256]{};
    CHECK(gar.read_callback("/a", buf, sizeof(buf), 0, nullptr) == 4);
    CHECK(std::string(buf, 4) == "AAAA");
    CHECK(gar.read_callback("/a", buf, sizeof(buf), 2, nullptr) == 2);
    CHECK(gar.read_callback("/a", buf, sizeof(buf), 10, nullptr) == 0);
}

TEST_CASE("unpackZstFile replaces a leftover .gar from an interrupted install") {
    auto dir = TempDir{"unpack"};
    auto gar = dir.path / "pkg.gar";
    auto zst = dir.path / "pkg.gar.zst";
    writeFile(gar, "new content\n");
    runCommandOrThrow({"zstd", "-q", gar.string(), "-o", zst.string()});
    writeFile(gar, "partial"); // what an interrupted unpack leaves behind

    unpackZstFile(zst);
    CHECK(readFile(gar) == "new content\n");
    CHECK(!std::filesystem::exists(zst));
}
