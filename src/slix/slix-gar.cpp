// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "error_fmt.h"
#include "slix.h"

#include "fsx/Writer.h"
#include "fsx/Reader.h"

#include <set>

namespace {
void app();

auto cli = clice::Argument{ .args   = "gar",
                            .desc   = "analyze gar files",
                            .cb     = app,
};

auto cliInput = clice::Argument {
    .parent = &cli,
    .args   = "--input",
    .desc   = "path to a gar file",
    .value  = std::filesystem::path{},
    .tags   = {"required"}
};


void app() {
    if (!exists(*cliInput)) throw error_fmt{"input path {} doesn't exists", *cliInput};

    auto reader = fsx::Reader{*cliInput};
    for (auto entry = reader.readNext(); entry; entry = reader.readNext()) {
        fmt::print("{}\n", entry->name);
    }
}
}
