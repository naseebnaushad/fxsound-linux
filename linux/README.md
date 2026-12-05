# FxSound for Linux

A port of FxSound (DSP engine, audio passthrough and JUCE GUI) to Linux with
PipeWire, based on the original [fxsound2/fxsound-app](https://github.com/fxsound2/fxsound-app).
The Windows build is unchanged; everything Linux-specific lives in this
directory, and the shared GUI sources use `#if JUCE_WINDOWS` where they called
Win32. Report Linux problems at
[fxsound-linux issues](https://github.com/naseebnaushad/fxsound-linux/issues).

## How it works

On Windows, FxSound is the system's default playback device through its own
virtual audio driver. On Linux, PipeWire takes the driver's place:

- FxSound creates a virtual sink, **FxSound Audio Enhancer** (`fxsound_sink`).
  While FxSound is on, it is the default output, so applications play into it.
- The DSP processes that audio in place (32-bit float, 48 kHz stereo) and plays
  it through the real device you selected (stream `fxsound_output`). That stream
  is pinned to its device and never follows the default sink, so it cannot loop
  back into FxSound.
- Turning FxSound off, quitting, logging out, or `kill` hands the default back
  to the real device. If you pick another output in your desktop's sound
  settings while FxSound is on, FxSound plays to that device and stays the default.
  The Windows version behaves the same way.

## Install a release

The [releases](https://github.com/naseebnaushad/fxsound-linux/releases) have
packages for Arch Linux and Omarchy, Debian 12 and 13, Ubuntu 24.04, 26.04 and
26.10, and Fedora 44 and 45 (x86_64):

    sudo pacman -U fxsound-*.pkg.tar.zst          # Arch, Omarchy
    sudo apt install ./fxsound_*~debian13_amd64.deb   # Debian / Ubuntu: pick your release
    sudo dnf install ./fxsound-*.fc45.x86_64.rpm  # Fedora

Each package is built in a container of its own release by
`.github/workflows/linux-packages.yml`. Pushing a tag `v*` builds all of them,
test-installs each one into a clean container, and publishes the release. To
build one package yourself on the target distribution (with the dependencies
below installed):

    linux/packaging/build-package.sh arch|deb|rpm OUTDIR   # from the repository root

## Build

Dependencies (Arch package names; use your distribution's `-dev` packages):

    pipewire  freetype2  fontconfig  libx11 libxext libxinerama libxrandr libxcursor libxrender libxi libxfixes
    mesa (libGL, libEGL)  curl  gcc  make  pkgconf

JUCE 9.0.6 is the version `fxsound/JuceLibraryCode` was generated with:

    git clone --depth 1 --branch 9.0.6 https://github.com/juce-framework/JUCE.git ../../JUCE
    cd linux
    make -j$(nproc)          # libdfxdsp.a, libfxpassthru.a, fxsound-cli, FxSound
    make stage               # runnable tree in build/stage
    build/stage/FxSound

Use `make JUCE_DIR=/path/to/JUCE` if JUCE is elsewhere.

Install (default prefix `/usr/local`):

    sudo make install        # /usr/local/lib/fxsound, bin/fxsound, desktop entry, icon
    sudo make uninstall

The app expects its factory presets (`Factsoft/`) and fonts in the directory of
its executable, as on Windows. `make stage` and `make install` set that up.

## Files

| What | Where |
|---|---|
| Settings | `~/.config/FxSound/FxSound.settings` |
| User presets, log, status | `~/.config/FxSound/` |
| DSP state (the Windows `HKCU\Software\DFX` registry key) | `$XDG_CONFIG_HOME/fxsound/registry.conf` |
| Launch on startup | `~/.config/autostart/fxsound.desktop` |

## Desktop integration

- **System tray.** FxSound uses a freedesktop XEmbed tray when one is running
  (most X11 desktops and panels). Wayland compositors that offer only
  StatusNotifierItem (waybar, GNOME without an extension) show no icon. The app
  then runs as a normal window, and starting `fxsound` again brings back a closed
  window.
- **Global hotkeys.** Linux has no portable global-hotkey API, so the hotkey
  settings are hidden. Bind the command-line actions to keys in your
  compositor instead. Each one goes to the running instance:

      fxsound --toggle_power      fxsound --next_preset      fxsound --next_output
      fxsound --toggle_window     fxsound --previous_preset

  For example, in Hyprland: `bind = CTRL ALT, F, exec, fxsound --toggle_power`.
- All other options in `docs/COMMAND_LINE_OPTIONS.md` work the same way
  (`--power=0`, `--preset=...`, `--status` prints the JSON status). Values
  attach with `=`.

## Headless engine

`fxsound-cli` runs the passthrough and DSP without the GUI:

    fxsound-cli --list
    fxsound-cli --preset ../Installer/Resources/Factsoft/1.fac --bass 6
    fxsound-cli --output alsa_output.usb-...analog-stereo --keep-default

Ctrl+C restores the default sink.

## Tests

    make test                 # DSP unit smoke test (no audio device needed)
    tests/live_e2e.sh         # inaudible: null sink, tone through FxSound, spectrum check
    tests/gui_smoke.sh        # GUI: presets, power, single instance, clean SIGTERM exit

### Verifying the DSP against other builds (bit for bit)

`tools/dfx_process.cpp` runs a deterministic test programme (sweep, noise,
multitone, impulses, dynamics) through `DfxDsp` the way the app does (preset
load as in `FxController::setPreset`, per-block `setSignalFormat` + in-place
float `processAudio` as in the Windows `AudioPassthru`). It uses only standard
C++ and `DfxDsp.h`, so it builds with GCC, MinGW and MSVC.

    make build/dfx_process
    tests/dsp_matrix.sh OUT_A ../Installer/Resources/Factsoft build/dfx_process
    tests/dsp_matrix.sh OUT_B ../Installer/Resources/Factsoft <other build>
    tests/dsp_compare.py OUT_A OUT_B          # per case: identical? max diff, ULPs, err/signal, params
    tests/dsp_response_diff.py A.f32 B.f32 48000   # is a difference audible-scale? (response, level, phase)

Other checks: `tests/dsp_variants.sh` (GCC -O0/-O3/FMA/UBSan against -O2),
`tests/dsp_libm_sensitivity.sh` (every libm result moved by 1 ULP, i.e. a
different C runtime), `tests/kernoise_check.c`, `tools/audit-llp64.sh`.

**Against the real Windows build:** build `tools/dfx_process.cpp` with MSVC
against `DfxDsp.lib` (Release x64, the project's defaults: /O2, /fp:precise),
generate inputs on Linux with `build/dfx_process in-48000.f32 48000 - --gen-only`
(also 44100 and 96000), run `tests/dsp_matrix.sh` from Git Bash with
`INPUT_DIR` pointing at them, and compare the two output folders with
`dsp_compare.py`.

An AddressSanitizer build of everything:

    make BUILD=build-asan CC="gcc -fsanitize=address -g" CXX="g++ -fsanitize=address -g" build-asan/FxSound

## Porting notes

- **Data model.** The DSP was written for Windows' LLP64 model and stores floats
  through `long*` at hundreds of sites. It is therefore compiled with
  `-DFXSOUND_LLP64`, which makes `long` 32-bit inside the DSP only (see
  `compat/windows.h`). `DfxDsp.h` exposes no `long`-sized data except
  `getTotalAudioProcessedTime()`, which returns `unsigned long` (32 bits in the
  DSP). Its only caller keeps the low 32 bits. The GUI and the passthrough use
  the normal LP64 model.
- `compat/` maps the Win32 and MSVC CRT calls the DSP uses to POSIX, including
  MSVC's wide-format `%s`, `\` paths and the registry.
- `tools/gen-caseinc.sh` creates symlinks for `#include`s whose case doesn't
  match the file on disk.
