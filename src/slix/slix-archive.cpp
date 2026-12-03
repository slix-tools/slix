// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "error_fmt.h"
#include "slix.h"

#include "fsx/Writer.h"
#include "fsx/Reader.h"

#include <set>

namespace {
void app();

auto cli = clice::Argument{ .args   = "archive",
                            .desc   = "creates a gar file",
                            .cb     = app,
};

auto cliInput = clice::Argument{ .parent = &cli,
                                 .id     = "INPUT",
                                 .desc   = "path of folder to store in a gar archive",
                                 .value  = std::filesystem::path{},
                                  .tags   = {"required"},
};

auto cliOutput = clice::Argument{ .parent = &cli,
                                  .id     = "OUTPUT",
                                  .desc   = "name of the file that is being created (should end with .gar)",
                                  .value  = std::filesystem::path{},
                                  .tags   = {"required"},
};

void addFolder(std::filesystem::path const& _path, std::filesystem::path const& _rootPath, fsx::Writer& writer) {
    auto files = std::map<std::string, std::string>{};
    auto folders = std::set<std::string>{};
    for (auto const& dir_entry : std::filesystem::directory_iterator{_path}) {
        auto name = dir_entry.path().filename().string();
        if (name == "." || name == "..") continue;
        files[(_path / name).string()] = (_path / name).lexically_proximate(_rootPath).string();
        if (dir_entry.is_directory() && !dir_entry.is_symlink()) {
            folders.insert((_path / name).string());
        }
    }

    for (auto const& [key, value] : files) {
        writer.addPathAs(key, value);
    }
    for (auto const& v : folders) {
        addFolder(v, _rootPath, writer);
    }
}


void app() {
    if (!cliInput) throw error_fmt{"parameter \"--input\" is missing"};
    if (!exists(*cliInput)) throw error_fmt{"input path {} doesn't exist", *cliInput};
    if (!exists(*cliInput / "meta/name.txt" )) throw error_fmt{"file with name {} doesn't exist", *cliInput / "meta/name.txt"};
    if (!exists(*cliInput / "meta/version.txt" )) throw error_fmt{"file with version {} doesn't exist", *cliInput / "meta/version.txt"};
    if (!exists(*cliInput / "meta/dependencies.txt" )) throw error_fmt{"dependency list {} doesn't exist", *cliInput / "meta/dependencies.txt"};

    if (!exists(*cliInput / "rootfs" )) throw error_fmt{"rootfs {} doesn't exist", *cliInput / "rootfs"};
    if (!cliOutput) {
        throw error_fmt{"parameter \"--output\" is missing"};
    }

    auto wfs = fsx::Writer{*cliOutput};
    addFolder(*cliInput, *cliInput, wfs);
    wfs.close();
}
}
