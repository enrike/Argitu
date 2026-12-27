# ixi audio plug-in build conventions

Argitu and Laino are separate repositories, but form one ixi audio plug-in family. This document is the shared reference for their build, testing and distribution process.

- [Argitu build workflow](https://github.com/enrike/Argitu/blob/main/.github/workflows/build.yml)
- [Laino build workflow](https://github.com/enrike/Laino/blob/main/.github/workflows/build.yml)

## Supported release files

| Platform | Format | Common naming |
| --- | --- | --- |
| Linux x86-64 | LV2 | `<Name>-LV2-Linux-x64.zip` |
| Linux x86-64 | VST3 | `<Name>-VST3-Linux-x64.zip` |
| Windows x64 | VST3 | `<Name>-VST3-Windows-x64.zip` |
| macOS 12+ Intel / Apple Silicon | Universal VST3 | `<Name>-VST3-macOS-Universal.zip` |

## Common build and verification

1. Use the same recursive Steinberg VST3 SDK tag (`v3.8.0_build_66`), CMake 3.25+, C++17 and release configurations. Compare both workflows before changing SDK/toolchain pins; update the other project when the change applies to it.
2. Use Ubuntu 24.04 for Linux and Windows Server 2022 / Visual Studio 2022 for Windows. Maintain the LV2 build and its DSP tests independently of VST3.
3. Build macOS Universal on a single `macos-15-intel` runner using Xcode, deployment target 12.0. Compile Intel and Apple Silicon in the same job; do not make a release depend on the availability of a separate ARM runner. Check both architectures with `lipo`, check each architecture with `otool -arch ... -L`, ad-hoc sign and verify the completed bundle. Run the SDK validator and editor smoke test on Intel. Unless tested on Apple Silicon hardware, describe the ARM slice as cross-compiled, not runtime-validated. The bundle is not notarized.
4. Run the SDK validator against the packaged VST3 on each OS, exercise native editor creation/resize/teardown, and keep plug-in-specific DSP/state tests. Linux editor tests run under Xvfb. Keep precise floating-point arithmetic: no fast-math assumptions for audio or host parameter validation.
5. Produce complete VST3 bundles, not loose module binaries. Do not rely on Homebrew/runner-local dylibs, or missing Windows DLLs. Include licenses, readme and a link to the corresponding source.
6. Publish only validated assets to public GitHub Releases. A release must refer to the correct source commit; do not silently replace binaries using source from a different commit. If an OS is pending, say so, and add its validated artifact when ready. A working release of the other OSs need not be withheld.
7. Keep existing LV2 URIs, VST3 FUIDs and parameter IDs unless an intentional incompatibility is requested. Keep the ixi-audio logo and common visual language while preserving each plug-in's own controls and DSP.

## Intentional implementation differences

Laino uses native Cocoa/GDI+ drawing on macOS/Windows. Argitu shares its Cairo renderer across OSs; its macOS dependency libraries must therefore be built with matching architecture triplets and linked statically before combining the plug-in slices. Keep this distinction until a deliberate, tested renderer migration is worthwhile. Avoid forcing identical internals merely for consistency.

## Cross-project coordination

Before editing build logic, platform adapters or packaging, read the current default branch and recent Actions results in **both repositories**. Reuse a proven correction from the sibling plug-in rather than rediscovering it. If the solution differs, document why. Link any relevant commit or run in the change description. Review the current release assets and report runtime-validation limitations accurately.

## Editor lifecycle and real-time cost

The audio engine must run identically with or without a visible custom editor. Gate display-only spectrum/meter accumulation and frame transmission on editor activity; never gate the FFT, adaptive filters, latency, learned noise-print state or loudness matching. Send a close notification when an editor is removed, with an approximately 500 ms heartbeat and two-second audio-time expiry for hosts that cache or suspend editors. No allocations or new locks on the real-time thread. Use a standard optional Atom input in Argitu LV2 and VST3 connection-point messages with an atomic request; Laino's shared instance uses lock-free atomics. Test closed/open/closed/reopened and expired-lease behaviour with sample-identical DSP outputs, including state/capture where applicable. Keep user-facing parameter IDs and existing ports unchanged; Argitu's optional activity port is appended after all existing ports.
