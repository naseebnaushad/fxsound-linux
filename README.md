# FxSound for Windows and Linux

FxSound is a digital audio program. The background processing, built on a high-fidelity audio engine, acts as a sort of digital soundcard for your system. This means that your signals will have the clean passthrough when FxSound is active. There are active effects for shaping and boosting your sound's volume, timbre, and equalization included on top of this clean processing, allowing you to customize and enhance your sound.

**fxsound-linux** is the FxSound source code with a port to Linux added. The DSP engine and the GUI are the same as on Windows; on Linux, PipeWire takes the place of the Windows virtual audio driver. One source tree builds both:

| | Windows | Linux |
|---|---|---|
| Audio path | FxSound Audio Enhancer virtual driver | PipeWire virtual sink (no driver needed) |
| Build | Visual Studio solution (below) | `make` in [`linux/`](linux/README.md) |
| Packages | [Official FxSound installer](https://download.fxsound.com/fxsoundlatest) | [Releases](https://github.com/naseebnaushad/fxsound-linux/releases): Arch Linux and Omarchy, Debian, Ubuntu, Fedora |

FxSound itself is made by the FxSound team: this project is based on [fxsound2/fxsound-app](https://github.com/fxsound2/fxsound-app) (snapshot of upstream commit `576eb5d`). See [Credits](#credits).

## General Information
* Linux port source code: https://github.com/naseebnaushad/fxsound-linux
* Linux issues: https://github.com/naseebnaushad/fxsound-linux/issues
* Original FxSound source code: https://github.com/fxsound2/fxsound-app
* Original issue tracker (Windows): https://github.com/fxsound2/fxsound-app/issues
* Website: https://www.fxsound.com
* Windows installer: https://download.fxsound.com/fxsoundlatest
* Forum: https://forum.fxsound.com
* [Donate to FxSound](https://www.paypal.com/donate/?hosted_button_id=JVNQGYXCQ2GPG)

## Documentation

- [Linux: install, build, desktop integration](linux/README.md)
- [Command Line Options](docs/COMMAND_LINE_OPTIONS.md) (Windows and Linux)

## Linux

Install the package for your distribution from the [releases](https://github.com/naseebnaushad/fxsound-linux/releases):

    sudo pacman -U fxsound-*.pkg.tar.zst                # Arch Linux, Omarchy
    sudo apt install ./fxsound_*~debian13_amd64.deb     # Debian / Ubuntu (pick your release)
    sudo dnf install ./fxsound-*.fc45.x86_64.rpm        # Fedora

Then start FxSound from the app launcher or with `fxsound`. To build from source, see [linux/README.md](linux/README.md).

## Windows

The Windows build is unchanged from the original project: the Visual Studio projects are the same, and the code the Linux port touched in the shared GUI sources is kept behind `#if JUCE_WINDOWS`. Windows builds from this repository have not been tested yet, so to use FxSound on Windows, install the [official FxSound](https://download.fxsound.com/fxsoundlatest).

### Build Instructions
#### Prerequisites
* Download and install the [latest version of FxSound](https://download.fxsound.com/fxsoundlatest)
* Install [Visual Studio 2026 (toolset v145)](https://visualstudio.microsoft.com/vs)
* Install [Windows SDK](https://developer.microsoft.com/en-us/windows/downloads/windows-sdk)
* Install [Latest JUCE framework](https://api.juce.com/api/v1/download/juce/latest/windows)

FxSound application requires FxSound Audio Enhancer virtual audio driver. So, to run FxSound application built from source, we need to install FxSound which installs the audio driver.

#### Build FxSound from Visual Studio
* Open [fxsound/Project/FxSound.sln](fxsound/Project/FxSound.sln) in Visual Studio
* Build the required configuration and platform and run

#### Build after exporting the project from Projucer
FxSound application has three components. 
1. FxSound GUI application which uses JUCE framework
2. Audiopassthru module which is used by the application to interact with the audio devices
3. DfxDsp module which is the DSP for processing audio

The translations (`Resources/Strings`) come from the separate [fxsound2/Resources](https://github.com/fxsound2/Resources) repository, which the original project includes as a git submodule. This repository can't include it as a submodule (it uses SHA-256 object IDs), and the built translations are already in `fxsound/JuceLibraryCode/BinaryData.cpp`. To change them or to re-export from Projucer, clone it first: `git clone https://github.com/fxsound2/Resources.git Resources`.

Due to the some limitations with Projucer, after exporting the Visual Studio solution from Projucer, few changes have to be made in the solution to build FxSound.
1. Since the audiopassthru and DfxDsp dependency projects cannot be added to the solution when FxSound.sln is exported, open fxsound/Project/FxSound.sln in Visual Studio and add the existing projects audiopassthru/audiopassthru.vcxproj, dsp/DfxDsp.vcxproj.
2. From FxSound_App project, add reference to audiopassthru and DfxDsp.
3. If you run FxSound from Visual Studio, to let the application to use the presets, set the Working Directory to ```$(SolutionDir)..\..\bin\$(PlatformTarget)``` in FxSound_App Project->Properties->Debugging setting.

**Note:** To build x64/x86 FxSound v1.2.16.0 or older, and to build for Windows 7 from v1.2.18.0, use [JUCE 6.1.6](https://github.com/juce-framework/JUCE/releases/tag/6.1.6).

#### Build for Windows 7
From v1.2.18.0, the Windows 7 build is built from the same source code with JUCE 6.1.6, using a separate Projucer project.

1. Open ```fxsound/FxSoundWin7.jucer``` in **Projucer 6.1.6**, and set the global JUCE modules path (File->Global Paths) to the JUCE 6.1.6 ```modules``` folder.
2. Save the project (File->Save Project) to export ```fxsound/ProjectWin7/FxSound.sln```.
3. Open ```fxsound/ProjectWin7/FxSound.sln``` in Visual Studio and change the Platform Toolset of FxSound_App to v145.
4. Follow steps 1-3 in the previous section to add audiopassthru.vcxproj and DfxDsp.vcxproj to the solution, add the references from FxSound_App and set the Working Directory.

**Important:** Projucer always exports the shared ```fxsound/JuceLibraryCode``` folder, so exporting FxSoundWin7.jucer overwrites the JUCE 9 versions of ```AppConfig.h```, ```BinaryData.*``` and ```JuceHeader.h```. Before building ```fxsound/Project/FxSound.sln``` again, re-export ```fxsound/FxSound.jucer``` with the latest Projucer, and do not commit the JUCE 6 versions of the ```JuceLibraryCode``` files.

## How to contribute
Contributions to the Linux port are welcome here; see [the contributing guideline](./CONTRIBUTING.md). Changes that are not Linux-specific belong in the [original FxSound project](https://github.com/fxsound2/fxsound-app) as well.

## Credits
FxSound is developed by the FxSound team. All of FxSound, including the DSP engine, the application and its presets, comes from the original project, [fxsound2/fxsound-app](https://github.com/fxsound2/fxsound-app). This repository adds the Linux port (the [`linux/`](linux/) directory and Linux support in the shared GUI sources), maintained by [@naseebnaushad](https://github.com/naseebnaushad). It is not an official FxSound release; please report Linux problems [here](https://github.com/naseebnaushad/fxsound-linux/issues), not to the FxSound team.

### Acknowledgements from the original project
Our special thanks to Advanced Installer for supporting us with Advanced Installer Professional license to build our installer.

[![image](https://github.com/user-attachments/assets/c133fe06-619c-4c17-bce9-f1cf051c5265)](https://www.advancedinstaller.com)

This project uses the [JUCE](https://juce.com) framework, which is licensed under [AGPL v3.0](https://github.com/juce-framework/JUCE/blob/master/LICENSE.md).

Thanks to [Theremino](https://www.theremino.com) for the valuable contributions they do through major feature enhancements in FxSound.

## License
[AGPL v3.0](LICENSE), as the original FxSound. The Linux port is released under the same license.
