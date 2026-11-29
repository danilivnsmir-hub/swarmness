# Swarmness

*[Русский →](README.md)*

**A guitar rig as a plug-in: amps and cabinets, fuzz, overdrive, pitch and octaves, modulation, delay, reverb and a tuner in one chain.** Built for heavy music, at home with clean tones too.

VST3 · AU · Standalone - macOS (Apple Silicon and Intel), Windows, Linux. Free and open source.

### [⬇ Download](https://github.com/danilivnsmir-hub/swarmness/releases)

![Swarmness](docs/screenshot-rig.png)

<details>
<summary>More screenshots</summary>

![HONEY - compressor](docs/screenshot-honey.png)
![HIVE - harmonies and repeats](docs/screenshot-hive.png)
![SHIFT - pitch shifter](docs/screenshot-shift.png)
![HAUNT - delay](docs/screenshot-delay.png)
![CRYPT - reverb](docs/screenshot-crypt.png)
![Tuner](docs/screenshot-tuner.png)

</details>

## What's inside

Thirteen blocks in one chain. Drag the tiles to change their order.

| Block | What it does |
|---|---|
| **HONEY** | compressor / sustainer |
| **SMOKE** | fuzz |
| **SHIFT** | pitch shifter on footswitches: octaves down and up, dives |
| **HIVE** | harmonies and pitch-shifting repeats |
| **WASP** | overdrive / boost, four characters |
| **AMP** | three amps (CLEAN, CRUNCH, LEAD) and your NAM captures; two rigs, A / B |
| **CAB** | miked cabinets or your IRs |
| **SWARM** | chorus, flanger, phaser, vibe, rotary |
| **WINGS** | tremolo, rhythmic filter, stutter |
| **COMB** · **CARVE** | graphic and parametric EQs |
| **HAUNT** | delay: digital, tape, analog, reverse |
| **CRYPT** | reverb: room, plate, hall, spring, shimmer, your own IR |

Plus a looper, a tuner, four scenes per preset, four footswitches, MIDI learn and about a hundred presets.

## Install

**macOS.** Open `Swarmness-…-macOS-Universal.pkg`; it installs to `/Library/Audio/Plug-Ins`. The builds are not notarized by Apple, so macOS may refuse to open the installer. If it does, go to **System Settings → Privacy & Security** and click **Open Anyway**.

Or clear the quarantine flag in Terminal: the first line is for the installer (before opening it), the second for the installed plug-in if your DAW will not load it.

```bash
xattr -dr com.apple.quarantine ~/Downloads/Swarmness-*.pkg
sudo xattr -dr com.apple.quarantine /Library/Audio/Plug-Ins/VST3/Swarmness.vst3 /Library/Audio/Plug-Ins/Components/Swarmness.component /Applications/Swarmness.app
```

**Windows.** Run `Swarmness-…-Windows-x64-Setup.exe`. The VST3 goes to `C:\Program Files\Common Files\VST3`. The app supports ASIO: **Options → Audio/MIDI Settings**.

**Linux.** Unzip `Swarmness-Linux-x64.zip`: put `Swarmness.vst3` in `~/.vst3/` and the app wherever you like.

Then re-scan plug-ins in your DAW. Without a DAW, play through the **Swarmness** app (Standalone).

## Getting started

- **Presets.** The arrows in the header step through presets; click the name to open the browser. Start with the **Start here** category.
- **Scenes A-D** are different sounds of one preset (verse, chorus, solo...). Double-click a scene to rename it.
- **Footswitches.** **SHIFT A / B** shift the pitch; **VENOM** and **STING** switch whatever you wire to them (right-click a footswitch). **MOMENTARY / LATCH** sets whether they act while held or until pressed again.
- **The chain.** Click a tile to open the block's page, drag it to reorder, click the tile's LED to switch the block on or off.
- **?** in the header turns on help: tap any control to see what it does.
- **Undo.** The arrows in the header, or **Cmd/Ctrl+Z**.
- **TUNE** opens the tuner.
- **MIDI.** Right-click any control → **MIDI Learn**, then press a pedal or turn a controller.
- **NAM and IRs.** Drop a `.nam` on the AMP page or a `.wav` on the CAB page.

## Requirements

- macOS 10.15 or later;
- Windows 10 / 11, 64-bit;
- Linux x64.

You need any DAW that hosts VST3 or AU, or you can run it as a standalone app.

## Support

Swarmness is free. If it is useful to you, you can support it on [Boosty](https://boosty.to/insectaudio).

## Source code

Swarmness is free and open-source software under the [GNU GPL v3](LICENSE) (or any later version): you can study it, change it and share it on the same terms. The full manual and the project layout are in [docs/manual.en.md](docs/manual.en.md).

To build it you need CMake 3.22+ and a C++17 compiler (Visual Studio 2022, Xcode 15+ or GCC 11+). JUCE and the other dependencies are fetched automatically.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target Swarmness_VST3 Swarmness_Standalone
```

The results are in `build/Swarmness_artefacts/Release/`. On macOS add the `Swarmness_AU` target. For ASIO in the Windows app, point the build at the ASIO SDK: `-DSWARMNESS_ASIO_SDK=<folder>`.

## Licence

© 2026 Insect Software - the name under which the author publishes Swarmness. Released under the [GNU GPL v3](LICENSE) or any later version, without any warranty. Third-party components are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

ASIO is a trademark of Steinberg Media Technologies GmbH, registered in Europe and other countries.
