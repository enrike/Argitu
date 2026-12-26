# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
# This program is distributed under the GNU General Public License version 3.
# See LICENSE for license terms and warranty disclaimer.

gcc -std=c11 -O3 -Wall -fPIC -shared argitu.c -o Argitu.lv2/argitu.so -lm
