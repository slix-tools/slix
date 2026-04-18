#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
# SPDX-License-Identifier: CC0-1.0

set -Eeuo pipefail

mkdir -p build && cd $_
cmake -DCMAKE_BUILD_TYPE=${BUILD_TYPE:-} ..
make
ln -fs slix slix-env

if [ "${1:-}" == "install" ] || [ "${1:-}" == "--install" ]; then
    cp -a {slix,slix-env} ${HOME}/.local/bin
    echo "installed into ${HOME}/.local/bin"
fi
