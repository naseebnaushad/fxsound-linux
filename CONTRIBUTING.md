## How to contribute
Contributions to fxsound-linux, the Linux port of FxSound, are welcome, and we thank you for them.

### Where to go
- **Linux problems and features** (installing, PipeWire, the tray, packages, desktop integration): [fxsound-linux issues](https://github.com/naseebnaushad/fxsound-linux/issues).
- **FxSound on Windows, and anything that is the same on every platform** (the DSP, presets, the GUI itself): the original project, [fxsound2/fxsound-app](https://github.com/fxsound2/fxsound-app/issues), and [the FxSound forum](https://forum.fxsound.com/). Its own contributing guideline applies there.

### Submitting a pull request
1. Open or pick an issue first, so the change is discussed before you write the code.
2. Fork the repository, create a branch from `main` (`bugfix/<short-title>` or `feature/<short-title>`), and open the pull request against `main`. Link the issue in the description (for example, `Fixes #123`) and say how you tested it.
3. Keep each pull request focused on one issue.
4. Keep the Windows build working. Linux-only code goes in [`linux/`](linux/); in the shared sources (`fxsound/Source`), keep Windows code behind `#if JUCE_WINDOWS` and add the Linux code beside it.
5. Before opening the pull request, run the Linux tests from [`linux/README.md`](linux/README.md#tests): `make test`, `tests/gui_smoke.sh`, and for DSP changes `tests/dsp_matrix.sh` with `tests/dsp_compare.py` against the previous build.
6. You are responsible for the code you submit, including code written with AI assistance. Make sure you understand, build and test every change.

## Commit Messages
We follow [conventional commits syntax](https://www.conventionalcommits.org/), with the issue id when there is one:
- **fix:** a commit that patches a bug.
- **feat:** a commit that introduces a new feature.
- Other types such as `build:`, `chore:`, `ci:`, `docs:`, `style:`, `refactor:`, `perf:` and `test:` are allowed.

Examples:
- `fix: [#12] tray icon missing on KDE`
- `feat: [#34] add a flatpak package`

## Coding Style
Please follow the coding style of the module you are contributing to (FxSound_App, audiopassthru, DfxDsp, linux). FxSound_App, which is developed in C++, follows the [Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html).

Changes to `audiopassthru`, `linux/audiopassthru` and `DfxDsp` (`dsp/`) affect system audio and real-time audio processing, so they get closer review. Explain the reason for such changes clearly in the issue and the pull request.
