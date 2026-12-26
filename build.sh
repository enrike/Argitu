#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
# This program is distributed under the GNU General Public License version 3.
# See LICENSE for license terms and warranty disclaimer.

set -eu
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
${CC:-cc} -std=c11 -O3 -Wall -fPIC -c argitu.c -o "$tmp/lv2.o"
${CXX:-c++} -std=c++17 -O3 -Wall -fPIC -shared dsp/argitu_dsp.cpp "$tmp/lv2.o" -o Argitu.lv2/argitu.so -lm
