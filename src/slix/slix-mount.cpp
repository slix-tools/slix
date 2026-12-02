// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "GarFuse.h"
#include "MyFuse.h"
#include "PackageIndex.h"
#include "slix.h"
#include "utils.h"
#include "Stores.h"

#include <atomic>
#include <clice/clice.h>
#include <csignal>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <sstream>
#include <thread>

namespace {
void app();

// Set by the signal handlers. A signal handler may only do async-signal-safe work,
// so it sets this flag and a watcher thread performs the unmount.
std::atomic<bool> stopRequested{false};
static_assert(std::atomic<bool>::is_always_lock_free);
void requestStop(int) {
    stopRequested = true;
}

auto cli = clice::Argument{ .args   = "mount",
                            .desc   = "mounts a shell environment",
                            .cb     = app,
};

auto cliPackages = clice::Argument{ .parent = &cli,
                                    .args  = {"-p", "--packages"},
                                    .desc  = "packages to initiate inside the environment",
                                    .value = std::vector<std::string>{},
};
auto cliMountPoint = clice::Argument{ .parent = &cli,
                                      .args = "--mount",
                                      .desc = "path to the mount point",
                                      .value = std::string{},
                                      .tags = {"required"},
};

auto cliMountOptions  = clice::Argument{ .parent = &cli,
                                         .args  = {"-o", "--options"},
                                         .desc  = "mount options",
                                         .value = std::vector<std::string>{},
};

auto cliFork = clice::Argument{ .parent = &cli,
                                .args = "--fork",
                                .desc = "fork program to run in the background (also ignores SIGHUP)",
};

auto cliUnpack = clice::Argument{ .parent = &cli,
                                  .args = "--unpack",
                                  .desc = "instead of mounting, this will unpack/copy the files to the mount point"
};

void app() {
    // only a mount point created by slix is removed again after unmounting
    bool ownsMountPoint = isTempDir(*cliMountPoint);
    if (!std::filesystem::exists(*cliMountPoint)) {
        std::filesystem::create_directories(*cliMountPoint);
        ownsMountPoint = true;
    }

    storeInit();
    auto storePath = getSlixConfigPath() / "stores";

    // Go through store by store and list gather all requested packages and their dependencies
    // Paths to the required packages
    // ordered, so the layers (and therefore which package wins a conflicting file) are deterministic
    auto requiredPackages = std::map<std::string, std::filesystem::path>{};

    auto stores = Stores{storePath};
    for (auto requested_name : *cliPackages) {
        auto name = std::string{};
        if (requested_name.ends_with(".gar")) {
            name = requested_name; // a .gar given by path is not in any store
        } else {
            name = std::get<1>(stores.findNewestPackageByName(requested_name, /*installed = */ true));
        }
        if (name.empty()) {
            throw error_fmt{"package {} not found", requested_name};
        }
        auto [knownList, installedStore] = stores.findExactPattern(name);
        if (!installedStore) {
            // load Gar from file
            if (exists(std::filesystem::path(name)) && name.ends_with(".gar")) {
                auto package_name = std::filesystem::path{name}.stem().string();
                if (auto iter = requiredPackages.find(package_name); iter != requiredPackages.end()) {
                    continue;
                }
                requiredPackages[package_name] = name;
                auto gar = GarFuse{std::filesystem::path{name}, cliVerbose};
                for (auto d : gar.dependencies) {
                    if (requiredPackages.find(d) != requiredPackages.end()) {
                        continue;
                    }
                    auto [knownList, installedStore] = stores.findExactPattern(d);
                    if (!installedStore) {
                        throw error_fmt{"package {} not installed, required for {}", d, name};
                    }
                    requiredPackages[d] = installedStore->getPackagePath(d);
                }
            } else {
                throw error_fmt{"package {}({}) not installed", requested_name, name};
            }
        } else {
            // Loading Gar from store
            if (requiredPackages.find(name) != requiredPackages.end()) {
                continue;
            }
            requiredPackages[name] = installedStore->getPackagePath(name);
            for (auto d : installedStore->loadPackageIndex().findDependencies(name)) {
                requiredPackages[d] = installedStore->getPackagePath(d);
            }
        }
    }

    auto layers = std::vector<GarFuse>{};
    for (auto const& [name, path] : requiredPackages) {
        layers.emplace_back(path, cliVerbose);
    }

    if (cliUnpack) {
        auto tempMount = *cliMountPoint + "/slix-temporary-mount-fs";
        std::filesystem::create_directories(tempMount);
        auto fuseFS = MyFuse{std::move(layers), cliVerbose, tempMount, *cliMountOptions};
        fuseFS.tearDownMountPoint = true;
        auto thread = std::jthread{[&]() {
            fuseFS.loop();
        }};
        try {
            for (auto const& dir_entry : std::filesystem::directory_iterator{tempMount}) {
                if (dir_entry.path() == tempMount + "/slix-lock") continue;
                runCommandOrThrow({"cp", "-ar", "--", dir_entry.path().string(), *cliMountPoint});
            }
        } catch (...) {
            // stop the loop first, otherwise the thread destructor waits for it forever
            fuseFS.close();
            throw;
        }
        fuseFS.close();
        std::filesystem::remove(tempMount);
    } else {
        auto fuseFS = MyFuse{std::move(layers), cliVerbose, *cliMountPoint, *cliMountOptions};
        fuseFS.tearDownMountPoint = ownsMountPoint;

        if (cliFork) {
            if (fork() != 0) {
                fuseFS.mountPoint = "";
                return;
            }
            std::signal(SIGHUP, [](int) {}); // ignore hangup signal
            std::signal(SIGINT, [](int) {});
        } else {
            std::signal(SIGINT, requestStop);
        }
        std::signal(SIGUSR1, requestStop); // raised by MyFuse when the last client disconnects

        // Unmounts once a stop was requested, which makes fuseFS.loop() return.
        // The watcher is created after fork(), so it runs in the process that serves the mount.
        auto watcher = std::jthread{[&fuseFS](std::stop_token token) {
            while (!token.stop_requested()) {
                if (stopRequested) {
                    fuseFS.close();
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds{100});
            }
        }};

        fuseFS.loop();
    }
}
}
