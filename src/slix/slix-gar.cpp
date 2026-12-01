// SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
// SPDX-License-Identifier: AGPL-3.0-only

#include "error_fmt.h"
#include "slix.h"

#include "fsx/Reader.h"

namespace {
void app();

auto cli = clice::Argument{ .args   = "gar",
                            .desc   = "list the entries of a gar file",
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
