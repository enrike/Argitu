# Third-party notices

## LV2 headers

The files under `src/lv2/` retain their original copyright notices and SPDX ISC identifiers. Upstream: https://gitlab.com/lv2/lv2

ISC License:

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

## Build dependencies

- VST3 SDK 3.8.0: https://github.com/steinbergmedia/vst3sdk (SDK license, supplied in Windows packages).
- Cairo: https://www.cairographics.org/ (LGPL-2.1 / MPL-1.1); Windows packages dynamically link Cairo; macOS packages use static Cairo and dependencies built with vcpkg. Both include dependency copyright notices. The complete Argitu source and exact macOS dependency build recipe are supplied in this repository; the vcpkg ports and upstream source archives can be retrieved using the pinned vcpkg commit in the workflow. The LGPL option permits relinking the plugin from source with modified Cairo.
- X11: system library used by the Linux editor.

Cairo and its Windows dependencies are obtained via the vcpkg manifest and can be rebuilt using the instructions in README.
