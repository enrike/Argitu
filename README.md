# Argitu

**Adaptive spectral equalization for mixing and mastering.**

Argitu is an adaptive spectral equalizer that continuously analyses the incoming audio and reshapes its frequency balance in real time. Rather than relying on fixed EQ curves, it responds to the spectral character of the signal, reducing excessive resonances, bringing out masked detail and improving clarity while preserving the original tonal character. Its controls let you shape the correction from subtle, broad tonal adjustments to precise, dynamic spectral processing.

![Argitu — interface preview](assets/Argitu-preview.png)

*Interface preview with illustrative spectrum and correction curves.*

## Features

- Multi-resolution spectral analysis on an ERB auditory frequency scale and minimum-phase filtering.
- Lift and Dampen controls with adjustable Balance, Tilt, Detail, Speed and Bass Contour.
- Five frequency regions with independent sensitivity, and adjustable lower and upper processing limits.
- Stereo linking, Mid/Side operation, Delta monitoring, latency-compensated bypass and Mix.
- Real-time spectrum, correction curves, input/output meters and loudness difference with a Match button.
- Display telemetry runs on demand when the editor is visible (2.0.4+); closing it avoids graphical spectrum and peak calculations without changing audio or loudness matching.
- A/B comparison, direct-access horizontal sliders, mouse-wheel and fine adjustment, right-click or double-click reset, and explicit zoom controls.

## Downloads

See [GitHub Releases](https://github.com/enrike/Argitu/releases) for published builds. The targets are Linux x86-64 (LV2 and VST3), Windows x64 (VST3) and macOS (Universal VST3 for Intel and Apple Silicon). The native editors share the same Cairo renderer and controls. Testing in VST3-compatible DAWs is still pending. On Linux, the VST3 editor uses X11 (including XWayland when supported by the host). The ten factory presets are included in LV2; VST3 factory presets are not yet provided.

The old 0.1 prototype is retired. Argitu 2 introduced new plugin identifiers; sessions using that earlier prototype will not automatically migrate. The 2.0.1 interface update, 2.0.2 Linux VST3 port and 2.0.3 macOS build update retain the 2.0.0 plugin identifiers and DSP parameters. LV2 and VST3 are separate plugin formats; a saved LV2 instance will not automatically switch to VST3.

### Linux

For **LV2**, extract its ZIP and copy the entire `Argitu.lv2` directory to `~/.lv2/`:

```sh
mkdir -p ~/.lv2
cp -r Argitu.lv2 ~/.lv2/
```

For **VST3**, extract its ZIP and copy the complete bundle to `~/.vst3/`:

```sh
mkdir -p ~/.vst3
cp -r Argitu.vst3 ~/.vst3/
```

Restart or rescan your DAW. Both formats use X11 and Cairo for the editor and are stereo only; the VST3 editor needs a host supporting the X11 VST3 run loop. A native Wayland editor is not provided. The x86-64 Linux binaries are built on Ubuntu 24.04.

### macOS

Extract the Universal ZIP and copy the entire `Argitu.vst3` bundle to `~/Library/Audio/Plug-Ins/VST3/` (or `/Library/Audio/Plug-Ins/VST3/` for all users). Restart or rescan your VST3-compatible DAW. The initial target is macOS 12 or later; the build is ad-hoc signed, not Apple-notarized, so macOS may require user approval before loading it. Logic Pro requires an AU version, which is not currently provided.

### Windows

Extract the ZIP and copy the complete `Argitu.vst3` folder, including its Contents and DLLs, into `C:\Program Files\Common Files\VST3\`. Then rescan VST3 plugins in your DAW. Do not copy just the module file.

## Controls

| Control | Function |
| --- | --- |
| Dampen | Reduces peaks and resonances relative to their spectral surroundings. |
| Lift | Lifts spectral regions below their surroundings. |
| Detail | Broad tonal correction to narrow correction. |
| Speed | Slow adaptive correction to more reactive correction. |
| Balance | Favours Dampen (negative) or Lift (positive). |
| Tilt | Biases the correction towards lows or highs. |
| Contour | Fixed bass-oriented tonal adjustment. |
| Stereo link / M/S | Shared or independent stereo and mid/side correction. |
| Mix | Scales the correction rather than mixing dry and processed signals. |
| Output / Match | Output level; Match offsets the measured loudness difference. |
| Sub, Mud, Box, Harsh, Sizzle | Region-specific Dampen sensitivity (60 Hz, 250 Hz, 900 Hz, 3.2 kHz, 8.5 kHz). |
| Yellow graph handles | Set the frequency range affected by the adaptive processing. |
| Delta | Monitor the difference between processed and dry signals. |
| A/B | Compare two settings during an editing session. |
| − / % / + | Decrease zoom, reset to 100%, or increase zoom (75–200%). |

Click a slider track or drag horizontally to adjust it. Hold Shift for finer adjustment, or right-click or double-click a control to reset it to its default. Drag the zone sensitivity strips horizontally.

Start with moderate Dampen and Lift, use Delta to check what the correction is doing, and compare with Bypass at matched loudness. Argitu is not a limiter.

## Build from source

Linux (Debian / Ubuntu):

```sh
sudo apt install build-essential pkg-config libx11-dev libcairo2-dev python3-numpy python3-scipy
sh build.sh
python3 tests/test_basico.py
```

Linux VST3 (Ubuntu / Debian; CMake 3.25+, C++17, and the same X11/Cairo development packages):

```sh
sudo apt install build-essential cmake ninja-build pkg-config libx11-dev libcairo2-dev git xvfb xauth
git clone --branch v3.8.0_build_66 --recurse-submodules https://github.com/steinbergmedia/vst3sdk.git sdk
cmake -S . -B build-vst3 -G Ninja -DCMAKE_BUILD_TYPE=Release -DVST3_SDK_ROOT="$PWD/sdk"
cmake --build build-vst3 --target Argitu validator argitu_linux_ui_smoke --parallel
xvfb-run -a ./build-vst3/argitu_linux_ui_smoke
```

Windows: Visual Studio 2022 with C++ tools, CMake, vcpkg, and the [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) v3.8.0_build_66, cloned recursively. Run in PowerShell:

```powershell
git clone --branch v3.8.0_build_66 --recurse-submodules https://github.com/steinbergmedia/vst3sdk.git sdk
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVST3_SDK_ROOT="$PWD/sdk" -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_INSTALLATION_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release --target Argitu --parallel
```

macOS: install Xcode command-line tools, CMake, pkg-config and vcpkg. Use the same recursive SDK checkout and configure with the vcpkg toolchain, `-G Xcode`, `-DCMAKE_OSX_ARCHITECTURES=arm64` (or `x86_64`), `-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0` and `-DVCPKG_TARGET_TRIPLET=arm64-osx` (or `x64-osx`). The workflow builds both architectures on a single Intel runner (as in Laino), using matching static Cairo libraries. It merges them with `lipo`, checks both Mach-O architectures and their dynamic dependencies, signs ad hoc, and runs the validator and Cocoa editor test on Intel. The Apple Silicon slice is cross-compiled, not executed on Apple Silicon hardware.

The [shared ixi-audio plugin build conventions](docs/IXI-PLUGIN-BUILDS.md) apply to Argitu and Laino.

GitHub Actions runs the Linux DSP tests, builds and tests the full Linux editor, builds Linux, Windows and macOS VST3 and runs the Steinberg validator before release packaging. The original automated DSP tests cover neutrality, Delta, bypass, sample-rate dependent latency, stereo linking, irregular buffers, extreme settings, and abrupt automation at 44.1, 48, 96 and 192 kHz.

The plugin reports 2048 samples of latency at 44.1/48 kHz, 4096 at 96 kHz and 8192 at 192 kHz. A DAW with plugin delay compensation is recommended.

## License

Argitu source code is licensed under the [GNU General Public License v3.0 only](LICENSE). See [third-party notices](THIRD_PARTY.md) for bundled headers and build dependencies.

[ixi audio](https://www.ixi-audio.net/)
