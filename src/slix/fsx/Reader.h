// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "FileHeader.h"
#include "EntryHeader.h"

#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace fsx {

struct Reader {
    /// longest entry name accepted from an archive
    static constexpr uint64_t maxNameSize = 4096;

    std::ifstream ifs;
    uint64_t      fileSize{0}; // size of the archive, used to validate entries against it

    Reader(std::filesystem::path path_)
        : ifs{path_, std::ios::binary}
    {
        if (!ifs.good()) {
            throw std::runtime_error{"could not open file: " + path_.string()};
        }
        fileSize = std::filesystem::file_size(path_);
        auto defaultFileHeader = fsx::FileHeader{};
        auto header = readPOD<fsx::FileHeader>();
        if (!ifs || header != defaultFileHeader) {
            throw std::runtime_error{"unexpected header in " + path_.string()};
        }
    }
    Reader(Reader const&) = delete;
    Reader(Reader&&) noexcept = default;

    struct Entry {
        EntryHeader header;
        std::string name;
        size_t      file_offset;

    };

    /** Reads the next entry header and name, and skips over its content.
     *
     * Returns std::nullopt at the regular end of the archive.
     * Throws if the archive is truncated or an entry does not fit into the file.
     */
    auto readNext() -> std::optional<Entry> {
        auto entry = Entry{};
        ifs.read(reinterpret_cast<char*>(&entry.header), sizeof(entry.header));
        if (ifs.gcount() == 0) return std::nullopt;
        if (ifs.gcount() != sizeof(entry.header)) {
            throw std::runtime_error{"invalid gar file: truncated entry header"};
        }

        if (entry.header.name_size > maxNameSize) {
            throw std::runtime_error{"invalid gar file: entry name too long"};
        }
        entry.name.resize(entry.header.name_size);
        ifs.read(entry.name.data(), entry.header.name_size);
        if (ifs.gcount() != static_cast<std::streamsize>(entry.header.name_size)) {
            throw std::runtime_error{"invalid gar file: truncated entry name"};
        }

        auto pos = ifs.tellg();
        if (pos < 0) {
            throw std::runtime_error{"invalid gar file: could not determine position"};
        }
        entry.file_offset = static_cast<size_t>(pos);
        if (entry.header.size > fileSize - entry.file_offset) {
            throw std::runtime_error{"invalid gar file: entry '" + entry.name + "' extends beyond end of file"};
        }
        ifs.seekg(static_cast<std::streamoff>(entry.file_offset + entry.header.size));
        return entry;
    }

    auto readContent(char* buf, size_t count, size_t offset) -> size_t {
        ifs.clear();
        ifs.seekg(offset);
        ifs.read(buf, count);
        size_t ct = ifs.gcount();
        return ct;
    }

    template <typename T>
    auto readPOD() -> T {
        T t{};
        ifs.read(reinterpret_cast<char*>(&t), sizeof(t));
        return t;
    }
};
}
