# How Swarmness is put together

C++17, JUCE 8. The NAM core (C++20) is a separate library behind `Source/Amp/NamModel.h`.

## Folders

| Folder | What is there |
|---|---|
| `Source/PluginProcessor.*` | the plug-in: parameters, MIDI, the chain, files, the session |
| `Source/DSP/` | one header per block or tool; none of them knows the plug-in or the parameters |
| `Source/Amp/` | playing captures (`NamModel`), browsing and downloading them (`Tone3000`) |
| `Source/Preset/` | presets, scenes, block presets, the factory library; `FileRefs`: how presets refer to files |
| `Source/GUI/` | `Pages.h` / `Controls.h` declare the pages and controls, one `.cpp` per page or family |
| `Source/UndoHistory.*` | undo and redo of edits |
| `Tests/` | the test program; `golden/` pins the sound of ten presets |

## One block of audio

`processBlock` splits oversized host blocks into chunks of `maxBlockSize` (each at its own song position), cleans the input,
reads the footswitches into a `BlockContext` and runs the chain. `Chain::planFor` turns the slots and lanes into stages: a
block, or a split with two paths and a MIX. After the chain: LOOP, VOLUME, the output hold, the limiter, the tuner's mute.

The latency is constant: blocks that are off delay by the same amount, and the dry signal has its own delay.

## Rules of the audio thread

- No allocation and no waiting. `prepare()` allocates; `reset()` only clears (hosts call it on the audio thread).
  The test `NoAllocations` checks both with every factory preset (on macOS).
- A new block goes into `prepareToPlay` **and** `reset()` of the processor.
- Settings are glided or cross-faded: automation and scenes change them while notes ring.
- Captures and IRs are loaded on the message thread and handed over (`NamRunner`, `CabBlock`): the audio thread takes them
  between a fade out and a fade in; the old one is freed on the message thread.

## State

- New parameters go at the **end** of the list: hosts remember automation by position. The plug-in's IDs never change.
- Old presets and sessions pass `PresetManager::migrateLegacyValues`.
- The files a sound uses are listed once, in `SwarmnessAudioProcessor::fileKeys()`. Sessions, presets, undo and COPY A > B all
  go through `fileReference()` / `restoreFileReference()`; a missing file keeps its reference and is shown as missing.
- Undo records parameter gestures made on the message thread. An action that changes several things is one
  `UndoHistory::Transaction`, or gestures that overlap. Playing (footswitches, scenes, host automation) is not recorded.

## Building and testing

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --target SwarmnessTests
SwarmnessTests                      # everything
SwarmnessTests --only looper        # a test or a group
SwarmnessTests --part 1 4           # a quarter of the tests: run four side by side
SwarmnessTests --render <dir>       # every factory preset to a WAV: compare before and after a change
SwarmnessTests --screenshot a.png "Init" 1 0
```

A new test needs a line in `allTests()`. A fix starts with a test that fails.
