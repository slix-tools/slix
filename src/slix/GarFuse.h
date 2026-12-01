// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#define FUSE_USE_VERSION 31

#include "fsx/Reader.h"

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <fmt/format.h>
#include <fmt/std.h>
#include <fuse3/fuse.h>
#include <ranges>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

/**
 * Represents a single .gar file
 *
 * A gar file is a uncompressed file archive with a specific data structure.
 * This allows it to be easily mounted via fuse.
 */
struct GarFuse {
    std::unordered_map<std::string, fsx::Reader::Entry> entries;

    fsx::Reader reader;

    std::string              name;
    std::string              version;
    std::string              description;
    std::vector<std::string> dependencies;
    std::vector<std::string> defaultCmd;

    bool verbose;

    /// largest meta file accepted from an archive
    static constexpr uint64_t maxMetaSize = 1 << 20;

    /// removes a trailing line break, if there is one
    static void stripLineBreak(std::string& s) {
        if (!s.empty() && s.back() == '\n') s.pop_back();
    }

    GarFuse(std::filesystem::path pathToPackage, bool _verbose)
        : reader{pathToPackage}
        , verbose{_verbose}
    {
        if (verbose) {
            fmt::print("opening: {}\n", pathToPackage);
        }

        auto rootfs = std::string{"rootfs"};
        for (auto entry = reader.readNext(); entry; entry = reader.readNext()) {
            auto readEntry = [&]() {
                auto const& [h, name, offset] = *entry;
                if (h.size > maxMetaSize) {
                    throw std::runtime_error{"invalid gar file: meta entry '" + entry->name + "' is too large"};
                }
                auto buffer = std::string{};
                buffer.resize(h.size);
                auto ct = reader.readContent(buffer.data(), buffer.size(), offset);
                buffer.resize(ct);
                return buffer;
            };
            if (entry->name == "meta/dependencies.txt") {
                // special list with dependencies
                auto buffer = readEntry();
                for (auto part : std::views::split(buffer, '\n')) {
                    // built from the iterator pair: an empty part has no element to dereference
                    auto s = std::string(part.begin(), part.end());
                    if (s.empty()) continue;
                    dependencies.push_back(s);
                }
                continue;
            } else if (entry->name == "meta/defaultcmd.txt") {
                // extracting the default command
                auto buffer = readEntry();
                for (auto part : std::views::split(buffer, ' ')) {
                    // built from the iterator pair: an empty part has no element to dereference
                    auto v = std::string(part.begin(), part.end());
                    auto s = std::string{};
                    s.reserve(v.size());
                    for (auto c : v) {
                        if (c != '\n' && c != '\r') s += c;
                    }
                    if (s.empty()) continue;
                    defaultCmd.push_back(s);
                }
                continue;
            } else if (entry->name == "meta/name.txt") {
                // extract name
                name = readEntry();
                stripLineBreak(name);
                continue;
            } else if (entry->name == "meta/version.txt") {
                // extract version
                version = readEntry();
                stripLineBreak(version);
                continue;
            } else if (entry->name == "meta/description.txt") {
                // extract description
                description = readEntry();
                stripLineBreak(description);
                continue;
            } else if (entry->name == "meta") {
                continue;
            } else if (entry->name.starts_with("meta/")) {
                fmt::print("unknown meta information file {}\n", entry->name);
                continue;
            }

            // only entries below rootfs/ can be mounted, everything else is ignored
            if (entry->name != rootfs && !entry->name.starts_with(rootfs + "/")) {
                if (verbose) {
                    fmt::print("ignoring entry outside of rootfs: {}\n", entry->name);
                }
                continue;
            }
            auto name = entry->name.substr(rootfs.size());
            if (name.empty()) name = "/";
            entries.try_emplace(std::move(name), std::move(*entry));
        }
    }
    GarFuse(GarFuse const&) = delete;
    GarFuse(GarFuse&& oth) noexcept = default;

    auto findEntry(std::string const& v) const -> fsx::Reader::Entry const* {
        auto iter = entries.find(v);
        if (iter == entries.end()) return nullptr;
        return &iter->second;
    }

    int getattr_callback(char const* path, struct stat* stbuf) {
        auto entry = findEntry(path);
        //std::cout << "gar - getattr: " << path << " " << (bool)entry << "\n";
        if (!entry) return -ENOENT;
        auto const& [h, name, offset] = *entry;

        // unknown entry type: report an error, do not build a mode from it
        if (h.type > 2) return -EIO;
        auto type = [&]() -> mode_t {
            switch (h.type) {
            case 0: return S_IFREG;
            case 1: return S_IFDIR;
            default: return S_IFLNK;
            }
        }();
        stbuf->st_nlink = 0;
        stbuf->st_mode  = type | h.perms;
        stbuf->st_uid  = h.uid;
        stbuf->st_gid  = h.gid;
        stbuf->st_size = h.size;
        return 0;
    }

    int readlink_callback(char const* path, char* targetBuf, size_t size) {
        auto entry = findEntry(path);
 //       std::cout << "readlink: " << path << " " << (bool)entry << "\n";
        if (!entry) return -ENOENT;
        auto const& [h, name, offset] = *entry;
        if (h.type != 2) return -ENOENT;

        if (size == 0) return -EINVAL;
        auto len = std::min<uint64_t>(entry->header.size, size - 1);
        auto ct = reader.readContent(targetBuf, len, offset);
        targetBuf[ct] = '\0';
        //std::cout << "read link: " << targetBuf << " " << entry->file_offset << " " << entry->header.size << " " << ct << "\n";
        return 0;
    }
    int open_callback(char const* path, fuse_file_info* fi) {
        auto entry = findEntry(path);
//        std::cout << "open: " << path << " " << (bool)entry << "\n";
        if (!entry) return -ENOENT;
        auto const& [h, name, offset] = *entry;
        if (h.type != 0) return -ENOENT;
        return 0;
    }

    int read_callback(char const* path, char* buf, size_t size, off_t offset_, fuse_file_info* fi) {
        auto entry = findEntry(path);
//        std::cout << "read: " << path << " " << (bool)entry << "\n";
        if (!entry) return -ENOENT;
        auto const& [h, name, offset] = *entry;
        if (h.type != 0) return -ENOENT;

//        std::cout << "reading: " << size << "bytes from " << offset_ << " " << offset << "\n";

        // never read past the end of this entry, the archive continues with the next one
        if (offset_ < 0 || static_cast<uint64_t>(offset_) >= h.size) return 0;
        auto len = std::min<uint64_t>(size, h.size - offset_);
        auto ct = reader.readContent(buf, len, offset + offset_);
        return ct;
    }
    int readdir_callback(char const* path, void* buf, fuse_fill_dir_t filler, std::unordered_set<std::string>& satisfiedFiles) {
        auto entry = findEntry(path);
        //std::cout << "readdir: " << path << " " << (bool)entry << "\n";
        if (!entry) return -ENOENT;
        auto const& [h, name, offset] = *entry;
        if (h.type != 1) return -ENOENT;

        auto fpath = std::string_view{path};

        std::string_view fpath2 = fpath;
        // index where a child's name starts: after "<fpath>/", or right after the root's "/"
        auto const childStart = (fpath.size() > 1) ? fpath.size() + 1 : fpath.size();
        for (auto const& s : entries) {
            if (s.first.starts_with(fpath) && s.first.size() > childStart) {
                if (s.first[fpath.size()] != '/' and fpath.size() > 1) continue;
                auto pos = s.first.find('/', childStart);
//                std::cout << " - skip: " << s.first << " found at " << s.first.substr(s.first.find('/', fpath.size()+1)) << "\n";
                if (pos != std::string_view::npos) continue;
                auto child_name = std::filesystem::path{s.first}.lexically_proximate(fpath).string();
                if (!satisfiedFiles.contains(child_name)) {
                    satisfiedFiles.emplace(child_name);
                    //std::cout << " - child: " << child_name << "\n";
                    filler(buf, child_name.c_str(), nullptr, 0, {});
                }
            }
        }
        return 0;
    }
};




