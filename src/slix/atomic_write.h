// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <fcntl.h>
#include <unistd.h>

/// Flushes a file or directory to disk. fsync works on a read-only descriptor. Returns false on failure.
inline bool fsyncPath(std::filesystem::path const& p) {
    int fd = ::open(p.c_str(), O_RDONLY);
    if (fd < 0) return false;
    bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
}

/**
 * Writes content to path atomically: the data goes to a temporary file next to path,
 * which is then renamed over path. An interrupted write leaves the old file or the new one, never a partial one.
 */
inline void writeFileAtomic(std::filesystem::path const& path, std::string const& content) {
    auto tmp = path;
    tmp += ".tmp";
    {
        auto ofs = std::ofstream{tmp, std::ios::binary};
        ofs << content;
        ofs.close();
        if (!ofs) throw std::runtime_error{"could not write " + tmp.string()};
    }
    // the data must be on disk before the rename, or a power loss can leave an empty file behind
    if (!fsyncPath(tmp)) throw std::runtime_error{"could not flush " + tmp.string()};
    std::filesystem::rename(tmp, path);
    // persist the rename itself; best effort, some filesystems do not support fsync on a directory
    auto dir = path.parent_path();
    fsyncPath(dir.empty() ? std::filesystem::path{"."} : dir);
}
