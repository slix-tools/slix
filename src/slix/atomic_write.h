// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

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
    std::filesystem::rename(tmp, path);
}
