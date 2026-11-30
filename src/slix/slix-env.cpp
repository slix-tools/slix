// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "slix.h"
#include "utils.h"

#include <clice/clice.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <thread>


namespace {
void app();
auto cli = clice::Argument{ .args        = "env",
                            .symlink     = true,
                            .desc        = "starts a special environment",
                            .value       = std::string{},
                            .cb          = app,
};

auto cliStack = clice::Argument{ .parent = &cli,
                                 .args   = "--stack",
                                 .desc   = "Will add paths to PATH instead of overwritting, allows stacking behavior",
};

auto cliMountPoint = clice::Argument{ .parent = &cli,
                                      .args = "--mount",
                                      .desc = "path to the mount point",
                                      .value = std::string{},
};
auto cliMountOptions  = clice::Argument{ .parent = &cli,
                                         .args  = {"-o", "--options"},
                                         .desc  = "mount options",
                                         .value = std::vector<std::string>{},
};


void app() {
    auto script   = *cli;

    // reloading environment
    if (script.empty()) {
        if (getEnvironmentFile().empty()) {
            fmt::print(stderr, "No script given and currently not in an environment to reload - failed\n");
            return;
        }
        script = getEnvironmentFile();
    }
    auto envFile = readSlixEnvFile(script);
    auto packages = std::vector<std::string>(envFile.packages.begin(), envFile.packages.end());

    auto mountPoint = [&]() -> std::string {
        if (cliMountPoint) {
            if (!std::filesystem::exists(*cliMountPoint)) {
                std::filesystem::create_directory(*cliMountPoint);
            }
            return *cliMountPoint;
        } else {
            return create_temp_dir().string();
        }
    }();
    auto call = mountAndWaitCall(clice::argv0, mountPoint, packages, false, *cliMountOptions);
    // empty if the mount is already running, then there is no mount command to print
    if (!call.empty()) {
        // resolve the symlink chain (relative or absolute targets) to the real binary;
        // canonical() always terminates, unlike stepping through the links by hand
        call[0] = std::filesystem::canonical(call[0]).string();

        // the output is meant to be evaluated by a shell, so every word is quoted
        for (auto a : call) {
            fmt::print("{} ", shellQuote(a));
        }
        fmt::print("\n");
    }
    fmt::print("while [ ! -e {} ]; do sleep 0.1; done\n", shellQuote(mountPoint));
    fmt::print("exec 3<> {}\n", shellQuote(mountPoint + "/slix-lock"));


    auto PATH = getPATH();
    if (PATH.empty() || !cliStack) {
        PATH = mountPoint + "/usr/bin";
    } else {
        PATH = mountPoint + "/usr/bin:" + PATH;
    }

    fmt::print("export PATH={}\n", shellQuote(PATH));
    fmt::print("export SLIX_ENVIRONMENT={}\n", shellQuote(std::filesystem::weakly_canonical(script).string()));
}
}
