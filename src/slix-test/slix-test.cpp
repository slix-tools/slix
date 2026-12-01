// SPDX-FileCopyrightText: 2025 Simon Gene Gottlieb
// SPDX-License-Identifier: AGPL-3.0-only

#include <fmt/ranges.h>
#include <fmt/std.h>

#include "slix/GarFuse.h"
#include "slix/atomic_write.h"
#include "slix/fsx/Reader.h"
#include "slix/fsx/Writer.h"
#include "slix/utils.h"
#include "slix/PackageIndex.h"
#include "slix/slix.h"
#include "slix/Stores.h" // needs utils.h and PackageIndex.h included first

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

#include <filesystem>
#include <set>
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

/// points the XDG directories at a temporary directory, and restores them when the test ends
struct TempXdgHome {
    TempDir dir;
    std::vector<std::pair<std::string, std::string>> saved;

    explicit TempXdgHome(std::string const& name)
        : dir{name}
    {
        for (auto var : {"XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME"}) {
            auto ptr = std::getenv(var);
            saved.emplace_back(var, ptr ? ptr : "");
            auto path = dir.path / var;
            std::filesystem::create_directories(path);
            setenv(var, path.c_str(), 1);
        }
    }
    ~TempXdgHome() {
        for (auto const& [var, value] : saved) {
            if (value.empty()) unsetenv(var.c_str());
            else setenv(var.c_str(), value.c_str(), 1);
        }
    }
};

/**
 * Sets up the store "s" with an index offering
 *   app@1#h1 (depends on lib@1#l1), app@2#h2 and lib@1#l1.
 * All of them are already on the shelf (listed in the store's state.yaml, with a .gar file),
 * so `Stores::install` only does its bookkeeping and never downloads anything.
 */
void setupStore() {
    std::filesystem::create_directories(getSlixConfigPath() / "stores");
    writeFile(getSlixConfigPath() / "stores" / "s.yaml",
              "version: 1\ntype: local\nsource:\n  type: https\n  url: example.invalid/\n");

    std::filesystem::create_directories(getSlixCachePath() / "stores" / "s");
    writeFile(getSlixCachePath() / "stores" / "s" / "index.db",
        "version: 2\n"
        "packages:\n"
        "  - name: app\n"
        "    versions:\n"
        "      - {version: '1', hash: h1, description: d, dependencies: [lib@1#l1]}\n"
        "      - {version: '2', hash: h2, description: d}\n"
        "  - name: lib\n"
        "    versions:\n"
        "      - {version: '1', hash: l1, description: d}\n");

    std::filesystem::create_directories(getSlixStatePath() / "s" / "packages");
    writeFile(getSlixStatePath() / "s" / "state.yaml",
        "version: 1\n"
        "packages:\n"
        "  app: [app@1#h1, app@2#h2]\n"
        "  lib: [lib@1#l1]\n");
    for (auto p : {"app@1#h1", "app@2#h2", "lib@1#l1"}) {
        writeFile(getSlixStatePath() / "s" / "packages" / (std::string{p} + ".gar"), "gar");
    }
}

auto loadStores() {
    return Stores{getSlixConfigPath() / "stores"};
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

TEST_CASE("GarFuse lists the direct children of a directory, also one-character names") {
    auto dir  = TempDir{"garfuse-readdir"};
    auto root = dir.path / "pkg";
    std::filesystem::create_directories(root / "meta");
    std::filesystem::create_directories(root / "rootfs/d");
    std::filesystem::create_directories(root / "rootfs/usr/bin");
    writeFile(root / "meta/name.txt", "p\n");
    writeFile(root / "meta/version.txt", "1\n");
    writeFile(root / "rootfs/x", "x");
    writeFile(root / "rootfs/ab", "ab");
    writeFile(root / "rootfs/d/e", "e");
    writeFile(root / "rootfs/usr/y", "y");
    writeFile(root / "rootfs/usr/bin/z", "z");

    writeArchive(root, {"meta", "meta/name.txt", "meta/version.txt",
                        "rootfs", "rootfs/x", "rootfs/ab", "rootfs/d", "rootfs/d/e",
                        "rootfs/usr", "rootfs/usr/y", "rootfs/usr/bin", "rootfs/usr/bin/z"}, dir.path / "p.gar");
    auto gar = GarFuse{dir.path / "p.gar", false};

    auto list = [&](char const* path) {
        static std::set<std::string> names;
        names.clear();
        auto satisfied = std::unordered_set<std::string>{};
        auto filler = [](void*, char const* name, struct stat const*, off_t, fuse_fill_dir_flags) -> int {
            names.insert(name);
            return 0;
        };
        CHECK(gar.readdir_callback(path, nullptr, filler, satisfied) == 0);
        return names;
    };
    CHECK(list("/")        == std::set<std::string>{"ab", "d", "usr", "x"});
    CHECK(list("/d")       == std::set<std::string>{"e"});
    CHECK(list("/usr")     == std::set<std::string>{"bin", "y"});
    CHECK(list("/usr/bin") == std::set<std::string>{"z"});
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

TEST_CASE("Stores counts dependencies and marks of explicit and environment installs") {
    auto home = TempXdgHome{"stores-marks"};
    setupStore();
    auto stores = loadStores();
    auto env = std::string{"/some/env.txt"};

    CHECK(stores.install("app@1#h1", ""));
    stores.install("app@1#h1", env);

    auto const& app = stores.packagesMarked.at("app@1#h1");
    auto const& lib = stores.packagesMarked.at("lib@1#l1");
    CHECK(app.dependencyCount == 2);
    CHECK(app.explicitMarked);
    CHECK(app.environmentFiles == std::unordered_set<std::string>{"", env});
    CHECK(lib.dependencyCount == 2);
    CHECK(!lib.explicitMarked);
    CHECK(stores.getExplicitInstalledPackages() == std::unordered_set<std::string>{"app@1#h1"});
    CHECK(stores.listPackagesFromEnvironment(env) == std::unordered_set<std::string>{"app@1#h1"});

    // installing the same package explicitly again changes nothing
    CHECK(!stores.install("app@1#h1", ""));
}

TEST_CASE("Stores resolves a bare name to the newest version") {
    auto home = TempXdgHome{"stores-bare"};
    setupStore();
    auto stores = loadStores();

    CHECK(stores.findExactName("app") == std::vector<std::string>{"app@2#h2"});
    stores.install("app", "");
    CHECK(stores.getExplicitInstalledPackages() == std::unordered_set<std::string>{"app@2#h2"});
}

TEST_CASE("Stores removes a package and its dependencies once nothing requires them") {
    auto home = TempXdgHome{"stores-remove"};
    setupStore();
    auto env = std::string{"/some/env.txt"};
    {
        auto stores = loadStores();
        stores.install("app@1#h1", "");
        stores.install("app@1#h1", env);
        stores.save(getSlixStatePath() / "stores.yaml");
    }

    // the markings survive a save and load
    auto stores = loadStores();
    CHECK(stores.packagesMarked.at("app@1#h1").dependencyCount == 2);
    CHECK(stores.packagesMarked.at("app@1#h1").explicitMarked);
    CHECK(stores.listPackagesFromEnvironment(env) == std::unordered_set<std::string>{"app@1#h1"});

    // still required by the environment file
    CHECK(stores.remove("app@1#h1", ""));
    CHECK(stores.isInstalled("app@1#h1"));
    CHECK(stores.isInstalled("lib@1#l1"));
    CHECK(!stores.packagesMarked.at("app@1#h1").explicitMarked);
    CHECK(stores.packagesMarked.at("app@1#h1").dependencyCount == 1);
    CHECK(std::filesystem::exists(getSlixStatePath() / "s" / "packages" / "app@1#h1.gar"));

    // last user is gone
    stores.remove("app@1#h1", env);
    CHECK(!stores.isInstalled("app@1#h1"));
    CHECK(!stores.isInstalled("lib@1#l1"));
    CHECK(!stores.packagesMarked.contains("app@1#h1"));
    CHECK(!stores.packagesMarked.contains("lib@1#l1"));
    CHECK(!std::filesystem::exists(getSlixStatePath() / "s" / "packages" / "app@1#h1.gar"));
    CHECK(!std::filesystem::exists(getSlixStatePath() / "s" / "packages" / "lib@1#l1.gar"));
    // the untouched version stays
    CHECK(std::filesystem::exists(getSlixStatePath() / "s" / "packages" / "app@2#h2.gar"));

    // the store's state.yaml no longer lists the removed packages
    auto reloaded = loadStores();
    CHECK(!reloaded.stores.at(0).isInstalled("app@1#h1"));
    CHECK(!reloaded.stores.at(0).isInstalled("lib@1#l1"));
    CHECK(reloaded.stores.at(0).isInstalled("app@2#h2"));
}
