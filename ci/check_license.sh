#!/usr/bin/env -S slix run ci/check_license.slix -c bash --norc --noprofile
# SPDX-FileCopyrightText: 2023 S. G. Gottlieb <info.simon@gottliebtfreitag.de>
# SPDX-License-Identifier: CC0-1.0

set -Eeuo pipefail

reuse lint
