// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "slix-index.h"
#include "PackageIndex.h"
#include "GarFuse.h"
#include "sha256.h"
#include "utils.h"

#include <clice/clice.h>
#include <filesystem>
#include <fmt/format.h>
#include <fmt/std.h>
#

namespace {
void app();
auto cli = clice::Argument{ .parent = &cliIndex,
                            .args   = "add",
                            .desc   = "add a package to the index",
                            .value  = std::string{},
                            .cb     = app,
};
auto cliPackage = clice::Argument { .parent = &cli,
                                    .args   = "--package",
                                    .desc   = "path to the package to add",
                                    .value  = std::filesystem::path{},
};


auto prepareIndex(PackageIndex& index, std::filesystem::path indexPath, std::filesystem::path packagePath) -> std::string {
    index.loadFile(indexPath);

    // Read all available packages
    auto availablePackages = std::unordered_set<std::string>{};
    for (auto const& [name, infos] : index.packages) {
        for (auto const& info : infos) {
            availablePackages.emplace(name + "@" + info.version + "#" + info.hash);
        }
    }

    // Load Package
    auto package = GarFuse{packagePath, false};

    auto hash = fmt::format("{:02x}", fmt::join(sha256sum(packagePath), ""));
    auto fileName = fmt::format("{}@{}#{}.gar", package.name, package.version, hash);

    // Check if all required packages are available
    for (auto d : package.dependencies) {
        if (!availablePackages.contains(d)) {
            throw std::runtime_error{fmt::format("can not add {} because dependency {} is missing", packagePath, d)};
        }
    }
    auto& infos = index.packages[package.name];
    if (!infos.empty()) {
        if (infos.back().hash == hash and infos.back().version == package.version) {
            fmt::print("latest entry matches this entry, no action required: {}@{}#{}\n", package.name, package.version, hash);
            return {};
        }
    }
    auto& info = index.packages[package.name].emplace_back();
    info.version      = package.version;
    info.hash         = fmt::format("{}", hash);
    info.description  = package.description;
    info.dependencies = package.dependencies;

    fmt::print("adding {} as {}\n", package.name, fileName);
    return fileName;
}

void remote_add(std::string const& url) {
    auto iter = url.find(':');
    auto lpath = url.substr(iter+1);
    auto lurl = url.substr(0, iter);

    // Fetch index.db
    runCommandOrThrow({"scp", url + "/index.db", "index.db.new"});

    // Load Index
    auto index = PackageIndex{};
    auto fileName = prepareIndex(index, "index.db.new", *cliPackage);
    if (fileName.empty()) return;

    // Compress package and move to new location
    runCommandOrThrow({"zstd", "-f", "-q", cliPackage->string(), "-o", fileName + ".zst"});
    runCommandOrThrow({"scp", fileName + ".zst", url + "/" + fileName + ".zst"});

    // Store index back to filesystem
    index.storeFile("index.db.new");
    runCommandOrThrow({"scp", "index.db.new", url + "/index.db.new"});
    // the remote command is interpreted by the remote shell, so the paths are quoted for it
    runCommandOrThrow({"ssh", lurl, "-x", "mv " + shellQuote(lpath + "/index.db.new") + " " + shellQuote(lpath + "/index.db")});
    fmt::print("done\n");
}

void local_add(std::filesystem::path indexPath) {
    auto indexDB = indexPath / "index.db";
    if (!exists(indexDB)) {
        throw std::runtime_error{"path " + indexDB.string() + " does not exists."};
    }

    // Load Index
    auto index = PackageIndex{};
    auto fileName = prepareIndex(index, indexDB, *cliPackage);
    if (fileName.empty()) return;

    // Move package to correct location
    std::filesystem::copy_file(*cliPackage, indexPath / fileName, std::filesystem::copy_options::overwrite_existing);
    runCommandOrThrow({"zstd", "-f", "-q", "--rm", (indexPath / fileName).string(), "-o", (indexPath / fileName).string() + ".zst"});

    // Store index back to filesystem
    index.storeFile(indexDB); // This should be done by writting a temporary and than calling atomic rename(.) !TODO
}

void app() {
    if (!exists(*cliPackage)) {
        throw std::runtime_error{"path " + (*cliPackage).string() + " is not readable."};
    }

    auto url = *cli;
    auto iter = url.find(':');
    if (iter == std::string::npos) {
        fmt::print("local repository {}\n", url);
        local_add(url);
    } else {
        fmt::print("remote repository {}\n", url);
        remote_add(url);
    }
}
}
