// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "slix-index.h"
#include "PackageIndex.h"
#include "GarFuse.h"
#include "utils.h"

#include <clice/clice.h>
#include <filesystem>
#include <fmt/format.h>
#include <fmt/std.h>
#

namespace {
void app();
auto cli = clice::Argument{ .parent = &cliIndex,
                            .args   = "push",
                            .desc   = "push an index to a remote path",
                            .value  = std::filesystem::path{},
                            .cb     = app,
};

auto cliRemote  = clice::Argument { .parent = &cli,
                                    .args   = {"--remote", "-r"},
                                    .desc   = "path to the remote server",
                                    .value  = std::string{},
};


void app() {
    auto const index_path = *cli;
    auto const url        = *cliRemote;
    if (!exists(index_path / "index.db")) {
        throw std::runtime_error{"path " + index_path.string() + " does not exists."};
    }
    auto lpath = std::string{};
    auto lurl = url;
    auto iter = url.find(':');
    // remote directory as a word for the remote shell: without a path it is the remote $HOME
    auto remoteDir = std::string{"\"$HOME\""};
    if (iter != std::string::npos) {
        lpath = url.substr(iter+1);
        lurl = url.substr(0, iter);
        remoteDir = shellQuote(lpath);
    }

    runCommandOrThrow({"scp", index_path.string() + "/index.db", url + "/index.db.new"});
    runCommandOrThrow({"rsync", "-r", index_path.string() + "/", url, "--exclude=index.db"});
    runCommandOrThrow({"ssh", lurl, "-x", "mv " + remoteDir + "/index.db.new " + remoteDir + "/index.db"});
    fmt::print("done pushing\n");
}
}
