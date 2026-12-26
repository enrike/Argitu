# Argitu — Adaptive Spectral EQ

[![Build and test Argitu](https://github.com/enrike/Argitu/actions/workflows/build.yml/badge.svg)](https://github.com/enrike/Argitu/actions/workflows/build.yml)

Argitu is an experimental adaptive spectral equalizer for stereo audio, intended primarily for mixing and mastering. It continuously analyzes the incoming spectrum and adjusts the relative balance between locally dominant and weaker spectral regions.

The name *Argitu* means “to clarify” or “to illuminate” in Basque.

Argitu uses a shared portable C++ DSP core with a C LV2 wrapper and a VST3 adapter. Both use the host's generic plugin interface. The LV2 format is tested on Linux; the Windows x64 VST3 build and SDK validation are automated in GitHub Actions.

## Features

- Independent control of spectral enhancement and attenuation.
- Stereo-linked processing to preserve the stereo image.
- Adjustable frequency range, tonal bias and dry/wet mix.
- Delta monitoring to audition the difference between processed and dry audio.
- Built-in latency reporting for host compensation.
- Compact DSP implementation with no external DSP library dependencies.

## Downloads

Prebuilt plugins are available on the [Releases page](https://github.com/enrike/Argitu/releases/latest), without a GitHub account.

- [Linux LV2 (x64)](https://github.com/enrike/Argitu/releases/latest/download/Argitu-LV2-Linux-x64.zip)
- [Windows VST3 (x64)](https://github.com/enrike/Argitu/releases/latest/download/Argitu-VST3-Windows-x64.zip)

## Installation (Linux LV2)

Download and extract the Linux ZIP. From the extracted folder, copy the complete bundle:

```sh
mkdir -p ~/.lv2
cp -r Argitu.lv2 ~/.lv2/
```

Alternatively, clone this repository and compile the LV2 plugin. On Debian/Ubuntu, install the C/C++ toolchain if necessary:

```sh
sudo apt install build-essential
git clone https://github.com/enrike/Argitu.git
cd Argitu
sh build.sh
mkdir -p ~/.lv2
cp -r Argitu.lv2 ~/.lv2/
```

Open your LV2-compatible host (such as Ardour or REAPER with LV2 support), refresh its plugin list and look for **Argitu — Adaptive Spectral EQ**.

## Windows VST3 (x64)

Download the Windows ZIP from [Releases](https://github.com/enrike/Argitu/releases/latest), unzip it, and copy the entire `Argitu.vst3` bundle to a VST3 folder scanned by your DAW, for example:

```text
C:\Program Files\Common Files\VST3\Argitu.vst3
```

This system-wide directory may require administrator privileges. Hosts that support per-user VST3 installation can use their user VST3 folder instead. Refresh the plug-in scan and look for **Argitu**. Use the DAW's generic parameter interface; the first VST3 version has no custom GUI.

To build it locally, install Visual Studio 2022 with the Desktop development with C++ workload, CMake 3.25+, and Git. From the repository directory in PowerShell:

```powershell
git clone --depth 1 --branch v3.8.0_build_66 --recurse-submodules --shallow-submodules https://github.com/steinbergmedia/vst3sdk.git sdk
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVST3_SDK_ROOT="$PWD/sdk"
cmake --build build --config Release --target Argitu --parallel
```

The VST3 adapter supports stereo 32-bit floating-point audio, the same ten DSP controls and an additional host bypass parameter. It reports 2048 samples of latency, supports automation and saves parameter state in DAW sessions. The FFT uses the same DSP as LV2; automation is evaluated at spectral frame boundaries. The SDK is separately MIT-licensed.

## Controls

| Control | Function |
| --- | --- |
| Lift | Emphasizes relatively weak spectral components, with a soft gate to reduce enhancement in nearly empty regions. |
| Dampen | Attenuates locally dominant spectral components. |
| Balance | Shifts the balance between Lift and Dampen. |
| Spectral Tilt | Tilts the adaptive correction toward higher or lower frequencies. |
| Bass Contour | Independent tonal contour; positive values emphasize bass and slightly reduce midrange. |
| Lower / Upper limit | Restrict processing to a frequency range with gradual transitions. |
| Mix | Blends the processed signal with the latency-aligned dry signal. |
| Output | Output gain in dB. |
| Delta | Monitors the processed-minus-dry difference, scaled by Mix and Output. |

Start with Lift at 20% and Dampen at 25%. Listen with Delta enabled briefly, then turn it off and adjust Output to compare at similar loudness.

## DSP

Argitu uses a 2048-point FFT with a 512-sample hop and sinusoidal analysis/synthesis windows. The adaptive gain is derived from the ratio of two local spectral averages of different widths, calculated using combined stereo energy. Frequency-dependent correction is smoothed over time and applied identically to both channels before overlap-add reconstruction.

The declared latency is 2048 samples (approximately 42.7 ms at 48 kHz). The plugin is intended for mixing rather than low-latency tracking. It has no automatic loudness compensation, limiter, sidechain or visual spectrum analyzer.

The algorithm is experimental: aggressive settings can soften transients or emphasize background noise. Argitu is an independent implementation of adaptive spectral balancing, not a reproduction of any commercial plugin.

## Tests

On Debian/Ubuntu:

```sh
sudo apt install liblilv-0-0 python3-numpy
sh build.sh
python3 test.py
```

The included tests check LV2 loading, port count, latency, finite output, stereo linking, dry reconstruction, delta consistency and spectral correction at 44.1, 48 and 96 kHz.

## Status

Version 0.1. The included LV2 tests pass. Tagged releases include Linux LV2 and Windows VST3 builds only when the LV2 tests and VST3 SDK validator succeed; compatibility with individual DAWs still requires listening and host tests.

The project was previously named Aire. The LV2 URI and several port symbols have changed; existing sessions using Aire will need to load Argitu and reconfigure the effect.

## Release builds

Regular pushes run the builds and tests. To publish a new release, push a version tag (for example `v0.2.0`); the workflow packages both successful builds, including license files, and publishes them to GitHub Releases. Source code is available at the same tag. The VST3 dependency is the [Steinberg SDK 3.8.0](https://github.com/steinbergmedia/vst3sdk/tree/v3.8.0_build_66).

## License

Copyright (C) 2026 Enrique Hurtado. Argitu is free software released under the GNU General Public License, version 3 (GPL-3.0-only). See [LICENSE](LICENSE) for the full license text.
