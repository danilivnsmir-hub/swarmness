# Swarmness

*[Русская версия →](manual.md)*

**A swarm of angry bees in a plug-in: octaves, dissonance, harmonies with venomous feedback, fuzz, overdrive, circuit-modelled amps (and NAM captures), cabinets and IRs, chorus, a pattern gate, a tuner, two EQs and a reverb - in a chain you rearrange. Made for deathcore, metalcore and hardcore.**
VST3 / AU / Standalone · Windows, macOS (Universal: Apple Silicon + Intel), Linux.

**[Download →](https://github.com/danilivnsmir-hub/swarmness/releases)**

![Swarmness: the chain on top, the RIG open - AMP and CAB](screenshot-rig.png)

The look is a night comic: a coal wall with an orange halftone glow, everything inked, headings in our own Swarmness Sting lettering. The amp's channels are honeycomb in four states: wax (CLEAN), melting (CRUNCH), steel (LEAD) and circuit (NAM). The mascot bee sits on the chain: it snarls while the output limiter works and falls asleep after a long silence. The graphs show what a block does to the sound: HAUNT draws every repeat as your note again - softer on tape, swelling in REVERSE; HONEY what comes in (the outline) and what leaves (the honey); WINGS the line its steps make.

---

## The chain is the navigation

```
in → INPUT → GATE → [ HONEY ][ SMOKE ][ SHIFT ][ HIVE ][ WASP ][ AMP ][ CAB ][ SWARM ][ WINGS ][ COMB ][ CARVE ][ HAUNT ][ CRYPT ] → VOLUME → out
```

The strip of tiles under the header is the signal chain, left to right, and the page under it shows **one block** at a time.

- **Click** a tile to open its page. Every page is built the same way: a title row (the power LED, the name, one word for what it is; the block's modes and switches on the right), the block's **picture** across the page, and **one strip of knobs** - the main ones large on the left, the fine-tuning ones small on the right. **AMP** and **CAB** carry the **rig bar** in their title row (see DUAL).
- **Click the LED** on a tile (or the hex LED in front of a block's title) to switch the block on / off. Lit = on; a faint glow = off, but a stomp or footswitch has it engaged right now.
- **Drag** a tile to move the block (fuzz before or after the pitch, reverb into the fuzz, an EQ before the fuzz as a boost...). Drag it **up / down** to put it on a parallel path **A / B** (an empty path is the dry signal); the knob at each merge balances A and B. Paths are time-aligned, so nothing phases.
- **Right-click** a tile: MIDI learn for its on / off, **Copy / Paste settings**, settings **from a factory preset**, your saved **block presets**.
- Under the tiles: **PRE** (in front of the amp), **RIG** (AMP + CAB), **POST** (after the cabinet) - they follow the real order. A tile's second line is what the block is set to (amp model, cabinet, WASP character, SHIFT intervals, reverb type, HAUNT mode and time, SMOKE voice). A purple / green dot = **VENOM** / **STING** switches that block. Every block is a card with its own icon: an engaged one glows warm with a honey line (the dot in its top-right corner is the power LED and switch); the open block's card is outlined and points down at its page.

Latency: 205 samples at 48 kHz (≈ 4.3 ms), whatever the order, reported to the host. With everything off the plug-in is bit-transparent.

## Footswitches

| Switch | What it does |
|---|---|
| **SHIFT A** | Transposes by the SHIFT A interval (default +1 octave) - the caption shows the interval |
| **SHIFT B** | Transposes by the SHIFT B interval (default +2 octaves); wins over A, or adds to it with **STACK** |
| **VENOM** | A stomp you wire yourself. Out of the box: HIVE on while held, its trails pushed into self-oscillation |
| **STING** | A second stomp you wire yourself |
| **ON** | Plug-in on / bypass |

The footswitches work like real momentary pedals - even with the plug-in or the block switched off. **MOMENTARY / LATCH** on the stomp plate (top right): held vs. click-on / click-off.

**Wiring VENOM and STING:** right-click the footswitch → for every block (and HAUNT HOLD, CRYPT FREEZE, the output FREEZE / STOP, SHIFT A / B) choose **On** while held, **Off** while held (drop the fuzz for a verse) or **-** (the block follows its own switch). The wiring is stored per **scene**.

## Undo and redo

The arrows ↶ ↷ in the header (Cmd/Ctrl+Z and Shift+Cmd/Ctrl+Z) undo and redo any edit of the sound, one step at a time: a knob turned (the step is when you let go), a switch clicked, a new chain order, **COPY A > B**, a preset, a NAM capture or an IR loaded, a scene edited or renamed. The arrow's tooltip says what it will undo. Playing is not editing: footswitches, stomps, scene switches, MIDI and automation are not recorded. The history keeps the last 100 steps while the plug-in is open (it is not saved with the project).

## Scenes, PLAY, the compact window, help, tuner, MIDI

- **Scenes A-D** (on the stomp plate, over the footswitches): four versions of the sound inside one preset, switched without clicks. The chain order is shared; everything else (blocks on / off, knobs, steps, EQ, reverb) is per scene. Double-click a scene to **name** it (VERSE, BREAKDOWN, LEAD... up to 14 characters, saved with the preset and the session); right-click: MIDI learn, copy the current scene there, rename.
- **PLAY**: a small window for playing live - preset, chain, scenes, footswitches, levels. **FULL** (or a click on a tile) brings the pages back.
- **AUTO** (next to the scenes): a pattern that presses the footswitches for you. A click opens its panel: a row per switch, a column per step; click or drag over the cells, neighbouring cells are one long press. **STEPS** = length (up to 16), **STEP** = note value of a step, **FILL** = ready-made patterns, random, clear. **SYNC** = the host's tempo (along the bar while it plays); without it, and in the app, **TEMPO**. **ALWAYS** runs all the time, **PICK** plays the pattern once per pick, **HOLD** runs while you hold any footswitch, in place of that switch. VENOM and STING do what they are wired to (except LOOP's button: only a foot presses it). Stored in the preset and in each scene; silent while the plug-in is bypassed. Right-click: on / off, MIDI learn.
- **Compact window** (the **...** menu → *Compact window*): 844 x 390, for a phone or a small screen. On top: **PLAY | EDIT**, the preset, TUNE and ?. **PLAY** = the scenes and the stomps large, VOLUME, the meters, MOMENTARY / LATCH, LOOP, FREEZE and STOP; **EDIT** = the chain and a block's page, the same as in the full window, smaller. Saved with the session.
- **?** = help mode: while it is on, a click (or a tap) on any knob, switch, picture or page title changes nothing and shows what it does. **?** again or Esc leaves it.
- **TUNE**: a tuner from ~25 Hz up (7- and 8-strings, drop tunings), ±50 cents, **MUTE**, reference **A4** 430-450 Hz.
- **MIDI learn**: right-click any control → MIDI Learn, then press a pedal or move a CC. Switches toggle per press, footswitches follow MOMENTARY / LATCH, selectors step, knobs follow the CC. **Program Change** selects presets (factory first, then yours). In the Standalone, enable your controller in Options → Audio/MIDI Settings.

## The blocks

Main knobs are large, secondary ones small. Values show on hover (or always: **... → Always show knob values**). Every **MIX** works the same: 50 % = dry and effect both at full level, 100 % = only the effect.

**SHIFT** - a pitch shifter like a pitch pedal with an expression treadle. On = SHIFT A all the time; the footswitches engage it while held. **SHIFT A / B** (-24..+24 semitones), **RISE / FALL** (glide in / back; **SYNC** = note values of the host tempo), **MIX**, **STACK**, **ANGER** (a detuned second voice), **FRENZY** (random pitch jumps; **SNAP** = on 4ths / 5ths / octaves), **BUZZ** (all-pass + AM), **DETUNE** (stereo: the left side up, the right side down - a wide detuned double), **RAW** (cheap-pedal DSP character), **GRIT** (a broken cheap shifter: rough unaligned splices - flutter, phasing on chords, every note a little off - and a nervous, jittering pitch, up to +-1 semitone, each side on its own: wide), **CRUSH** (the shifted note through a crude converter: down to 6 kHz with aliasing, 6 bits).

**HIVE** - harmonies and pitch-shifting repeats, built from whatever reaches it in the chain.
- *VOICES*: **PITCH** (the DRONE interval, -12..+12), **DRONE**, **QUEEN** (an octave from it), **TRACKING** (tight harmonies at the top, lag and grainy clusters at the bottom).
- *TRAILS*: repeats of the DRONE. **TRAILS** (how long), **TIME** (or **SYNC** to the host), **TONE**, **GATE** (chops every step), **DRY** (repeats of your note - HIVE becomes a delay). **STEPS**: a grid like a pattern tremolo, one bar per repeat - its level and its move (hold, up / down by PITCH, random, backwards, stutter), and optionally a **NOTE** (right-click a step): where that repeat lands, -24..+24 semitones from your note - the repeats play a melody - and a **SLIDE** (the repeat glides into its pitch from the one before); **FILL** has ready-made patterns. VENOM pushes the loop into self-oscillation.
- *MANGLE*: one knob of chaos for the voices and trails, **GRIT** and **CRUSH** (as on SHIFT - they grow with every pass of the loop), **DETUNE**, **MIX**, **RAW**.
- In the title row: **SCALE** (counted from the note you play: 4/5 = as before, chromatic, major, minor, pentatonic, whole-tone, octaves; with a scale PITCH becomes an interval in key - UP / DOWN climb the scale, and the random steps, MANGLE's jumps and QUEEN land in it), **QUEEN** (her interval from the DRONE: octave, two octaves, 5th, 4th, 3rd, a 5th or an octave below - in key with a scale), **SPIRAL** (UP / DOWN steps shift every frequency by PITCH x 10 Hz instead of transposing - metallic, and further on every pass: an endless barber's-pole climb).

**HONEY** - a sustainer / compressor: **SUSTAIN** (threshold and ratio in one knob), **ATTACK**, **BLEND**, **LEVEL**, **LIMIT** (a fast peak limiter after it); on the right, the gain reduction of the last few seconds.

**SMOKE** - five fuzzes. The circuit: **JUMBO** (three diode stages, a wall with endless sustain), **RUST** (two leaky transistors, warm, cleans up under a light touch), **TORN** (starved: chokes on hard picks and rips open again), **OCTAVE** (a rectifier: notes jump an octave up, chords ring), **LOGIC** (a square wave with an octave below). **HOWL** = self-oscillation: the fuzz sings by itself, under a dying note at first, higher up all the time between the notes; playing pushes it aside, FUZZ raises its pitch, GATE lowers it, SAG bends it. It sounds while you do not play: switch SMOKE off, or put it on VENOM / STING. Then **VOICE** (DOWN / MID / UP), **FUZZ**, **TONE**, **SCOOP**, **GLARE** (a gated octave-up on hard picking), **GATE** (dying-battery sputter), **SAG** (the supply breathes), **CLEAN** (dry under the fuzz), **CRUSH** (bits and sample rate). It responds to your picking and the guitar's volume like the circuit does; a built-in input gate follows your noise floor.

**WASP** - overdrive / boost in four characters: **TIGHT** (the modern metal drive), **BOOST** (clean, flat), **SMOOTH** (classic mid-hump overdrive), **RASP** (hard-clipping distortion). **DRIVE**, **VOLUME**, **BRIGHT**, **ATTACK** (how tight the low end is before the clipping), **GATE**. Or **NAM**: a pedal capture with its own INPUT / OUTPUT.

**AMP** - three circuit-level amps, or a NAM capture. Under the rig bar, the **channel cards** VELVET · BRIT · STEEL · NAM: a click picks the amp; each card draws its tone stack at the rig's BASS / MID / TREBLE (the character and what the knobs do, at a glance); the picked one is framed in the rig's colour and glows with the playing. The picked NAM card widens into the capture's card (name, LOAD .NAM, TONE3000, CLEAR, < >, LITE - one capture per rig). The plate runs as the signal does: **IN** (GATE) → **PREAMP** (GAIN) → **TONE** (BASS / MID / TREBLE) → **POWER AMP** (PRESENCE / DEPTH / MASTER) → **OUT** (LEVEL). Each channel keeps its own GAIN / tone stack / PRESENCE / DEPTH / MASTER: switch channels and the knobs go where you left them on that one (GATE and LEVEL are shared). Presets and sessions from earlier versions give their knobs to every channel. MIDI bindings and automation of the AMP knobs from older projects drive CLEAN's knobs - learn them again for CRUNCH and LEAD (each channel has its own parameters now: "Amp Crunch Gain", "Amp Lead Master"...):

| Channel | Amp |
|---|---|
| CLEAN | **VELVET** - a tube clean: warm second harmonic as soon as you dig in, sag and a working power amp that keep quiet legato notes up; clean at GAIN 3, on the edge at 5, breaking up from 7 |
| CRUNCH | **BRIT** - a hot-rodded British master-volume amp: a cold-biased second stage (it clips one half of the wave: rasp and aggression in the upper mids), an added fourth stage, a cathode follower, EL34s with feedback and PRESENCE. Every value is a real part: fitted to a direct capture of such a modified amp with each value held to what real amps and their mods use, no corrective EQ. The capture sits at GAIN ~3 (BASS 2.5, MID 7, TREBLE 5, PRESENCE 7, MASTER 9); above it, thicker still. Cleans up with the guitar's volume |
| LEAD | **STEEL** - tight high gain: tight chugs, cuts through; WASP in front tightens it more |

Every stage is a 12AX7 on its load line with grid current (the bloom and sputter of a cranked amp), a passive tone stack solved from its circuit, a push-pull power amp with sag, the speaker's impedance as the load and global negative feedback (**PRESENCE** / **DEPTH** take feedback away, like the real network). 8x oversampled. Fitted to measurements of real amps: harmonics against level, compression, how close quiet notes stay to loud ones, crest factor, spectrum. Knobs: **GAIN**, **BASS / MID / TREBLE**, **PRESENCE**, **DEPTH**, **MASTER**, **GATE**, **LEVEL**.

**NAM** (the fourth channel): any [Neural Amp Modeler](https://github.com/sdatkinson/NeuralAmpModelerCore) capture (A1 and A2, Full / **LITE**): **LOAD .NAM**, drop a file, or **TONE3000** to browse the catalog (sign in in your browser; the tone downloads and loads). Its own **INPUT**, post-EQ and **OUTPUT** (all at 5 = the capture as it is).

**DUAL**: a second rig - rig B with its own amp (channel, every knob, its own NAM capture) and its own cabinet (a model or two IRs). It is run from the **rig bar** on top of the AMP and CAB pages (the same on both): cards **A** (orange) and **B** (purple) with their amp and cabinet, **DUAL**, and **COPY A > B** (rig B becomes a copy of A - every channel's knobs, capture, IRs). A click on a card picks the rig both pages edit; with DUAL off B's card is faint, but B can still be picked and set up. Each card has a short **LEVEL** fader (bottom = off) and a **PAN** dial (equal power: hard left / right, or both centred and blended); **DBL** (double) on B delays it a few drifting ms like a second take. Rig A runs on the left channel and rig B on the right from AMP to CAB, mixed after the CAB (or right after AMP when no CAB follows it). DUAL off = one rig, exactly as before.

**CAB** - its own page with the same rig bar: the cabinet picked from a column of drawings (1x12, 2x12, 4x12 BRIT, 4x12 MOD) or IR, the response of the rig (the other one faint with DUAL), LOW / HIGH CUT, LEVEL or IR LEVEL.
- **1x12 OPEN**, **2x12 OPEN**, **4x12 BRIT** (warm, thick low-mids), **4x12 MOD** (modern, aggressive upper mids). Each is a spectrum averaged over its class of real cabinets, what a close mic hears (cone breakup, the back panel, the baffle) and the box's body - a decaying tail in six bands, fitted to ~190 real cab IRs. On 41 measured features the 4x12s sit inside the spread of real IRs as closely as real IRs do.
- **The speaker from the front**: drag the mic from the dust cap to the edge (**MIC**); a **DISTANCE** rail from the grille into the room, in cm.
- **IR**: two slots **IR 1 / IR 2** per rig, each a card with a response sparkline with the file, LOAD / TONE3000 / CLEAR / < >, drop a file on it; both responses drawn; a **1 ↔ 2** crossfader (time-aligned), **INV 2**. Every IR is matched to the models' loudness when it loads (real IRs from different packs within ~0.5 dB; they used to be 3-9 dB louder) and has its own **IR LEVEL**.

**SWARM** - modulation: one LFO, six engines (the mode cross-fades in 40 ms, no click):
- **CHORUS**: the bucket-brigade-coloured stereo chorus, exactly as before; **DEEP** = 8 voices with feedback.
- **FLANGER**: a swept short delay with feedback (below 0 = hollow); **THRU-0** = through-zero, the sweep passes the delayed dry for the full jet cancellation.
- **PHASER**: 4 all-pass stages (**8 STAGE**), FEEDBACK for the whistle.
- **VIBE**: a lamp and four unequal photocells - the lamp lights fast and dims slow, so the sweep is lopsided and throbs; **DEEP** = wider.
- **VIBRATO**: pitch only (MIX 100); **TAPE** adds a slow random wow and a darker wet.
- **ROTARY**: a horn and a drum spinning at their own speeds, two mics (WIDTH apart): Doppler, level and brightness swing; **FAST** spins them up and down with their weight; **HORN** = horn / drum balance.

The LFO: **WAVE** (sine, triangle, rounded square, ramp up / down, random glide), **RATE** or **SYNC** (4 bars .. 1/16, dotted, triplets; locked to the bar while the transport runs), **WIDTH** (0 = mono .. 100 = opposite). **DEPTH**, **MANUAL** (where the sweep sits), **FEEDBACK** (-100 .. +100 %), **MIX** (50 % = both at full level, the deepest notches), **RING** (the wet through a ring modulator).

**WINGS** - a rhythm engine on a step pattern: **STEPS** (1-16 levels), **FILL** patterns, **AMOUNT**, **SPEED** or **SYNC** + **DIV**, **HARD** (held steps) or smooth. The pattern plays:
- **TREMOLO**: the level (HARD = a gate), as before;
- **PAN**: low steps left, high steps right;
- **FILTER**: a resonant low-pass stepping open and shut (a synth-style sequenced filter);
- **STUTTER**: the level plus an **action** per step - **PLAY**, **REPEAT** (the step's first **SLICE** looped - a beat repeat), **REVERSE** (the step before, backwards), **HALF** (half speed, an octave down), **STOP** (a tape stop), **SCATTER** (one of them at random each time round).

**HOLD** loops the last SLICE (1/4 .. 1/64, or the whole step) for as long as it is held, in any mode and even with WINGS off - put it on VENOM / STING ("WINGS HOLD") or a MIDI pedal. The footswitch menus can also hold **SWARM DEEP / FAST** (the rotary's speed).

**COMB** - a 10-band graphic EQ. **CARVE** - a parametric EQ: 24 dB/oct cuts, shelves and up to eight bells, drag the nodes; the output spectrum runs behind the curve. Double-click the curve to add a bell there (or click a faint number in the band selector), right-click a node (long press on a touch screen) to remove it. **LISTEN** (or Alt + drag): while you drag a node you hear only its band - sweep it to find what rings, then cut it.

**HAUNT** - a stereo delay. Modes: **DIGITAL** (clean; a new time crossfades), **TAPE** (wow, flutter, head saturation, every repeat darker; a new time bends the pitch), **ANALOG** (bucket-brigade: the longer, the darker), **REVERSE** (every slice of TIME backwards). **MONO**, **PING-PONG** or **DUAL** (the right side at 3/4 of the time). **TIME** in ms, **SYNC** to the host (dotted and triplet values) or **TAP**; **FEEDBACK** up to 120% (self-oscillation, kept in check); **LOW CUT**, **HIGH CUT** (off at the ends: by default DIGITAL repeats are exact copies), **DRIVE** and **DIFFUSE** in the feedback path; **MOD** / **RATE**; **DUCK**; **HOLD** (an endless loop to play over - a stomp can switch it; let go, it goes back to FEEDBACK over **RELEASE**). **TRAILS** (on by default): switch HAUNT off, bypass the plug-in or let go of a footswitch and the repeats ring out; off, they fade over RELEASE.

**CRYPT** - a stereo reverb with ten types: **SPRING** (three dispersive springs - the drip and the boing of an amp's tank), **ROOM**, **CHAMBER**, **PLATE**, **HALL**, **ABYSS**, **BLOOM** (the tail swells up), **REVERSE** (rises and stops), **GATED** (full, then cut off) or your own **IR**. **MIX**, **DECAY**, **SIZE**, **PRE-DELAY**, **TONE**, **LOW CUT**, **MOD**, **DUCK** (the tail ducks while you play), **WIDTH**, **FREEZE** (the tail holds as a pad; let go, it goes back to DECAY over **RELEASE**), **TRAILS** (on by default: switched off or bypassed, the tail rings out; off, it fades over RELEASE). A scene with a shorter DECAY glides to it instead of cutting the tail. The **SPACE** box: **EARLY** (reflections), **DIFFUSION** (grainy to smooth), **LOW DECAY**, **SHIMMER** (the tail through a pitch shifter: +1 oct, +5th, +oct +5th, +2 oct, -1 oct - it climbs on every pass).

**Output**: **FREEZE** holds the last 400 ms of everything as a pad (its **Release** on right-click); **STOP** is a tape stop of everything (**Fall / Rise** on right-click). **LOOP** (under them) is a looper at the end of the chain, before VOLUME: tap = record, tap = the loop closes and plays, tap = overdub, tap = play; double tap = stop (a tap plays it from the start), hold 1 s = clear. It keeps playing whatever you switch - blocks, scenes, the plug-in bypassed. While HIVE's repeats sound it closes on a whole number of its steps. Up to 40 s; MIDI learn a pedal, or make VENOM / STING its button (their menus). A limiter keeps the output under -0.5 dBFS (**LIM** lamp).

**INPUT / GATE / VOLUME** (beside the stomp plate): **INPUT** sets how hard everything is hit - aim for peaks in the green, or press **LEARN** and play your loudest for 5 seconds. **GATE** is one noise gate for the whole chain right after INPUT: it opens a moment before the pick, lets a note's tail fade instead of chopping it, and pushes standing noise right down once it has been quiet for a moment; legato and tapping down to -50 dBFS pass. A pick out of silence opens it at once, a volume-knob swell gradually - no step.

## Presets

Click the preset name for the **browser**: a search field (name, category, description - and what the blocks are: "reverb", "chorus", "fuzz", "delay"...), then **FAVOURITES**, the factory categories and your **USER** presets. The star adds a favourite; a click loads a preset and leaves the browser open so you can audition; **Return** loads the first match, **Escape** closes.

**FACTORY**: 120 sound presets in nine categories - *Start here*, *Classic - clean, crunch, lead* (chorus and shimmer cleans, breakup, funk, hard-rock crunch, solos), *Modern metal & core* (deathcore, slam, hardcore, nu-metalcore, polished prog-djent, an industrial soundtrack monster, thall), *Delays & spaces*, *Ambient & synth* (pads, a trance gate, a synth lead and a synth bass out of a guitar, reverse swells, an organ, lo-fi beds), *Tricks & lasers* (laser zaps, a glitch stutter and a tape stop on the stomps, a kill switch, a robot, chiptune, footswitch pitch tricks), *Harmonies & pitch delays*, *Fuzz & textures*, *Chain tricks* - plus *Effects only - no amp* (13 presets without amp and cabinet, for your own amp). The presets made for a whole song come first in their category and have **named scenes** (RIFF / BREAKDOWN / LEAD / CLEAN, VERSE / CHORUS...), levelled against each other (a lead scene 2 LU over the rest); in the metal presets SHIFT A / B dive an octave / two, VENOM stops the whole output like a tape, STING freezes it. Levelled by perceived loudness (ITU-R BS.1770) on a real guitar recording: every sound preset sits around -15 LUFS, so the cleans don't vanish next to the high gain; the effects-only presets stay at unity against your input (they feed your amp). **USER**: your presets (**SAVE**, save as, import / export `.swpreset`). **Block presets**: right-click a tile.

Preset folder: `~/Library/Audio/Presets/Swarmness/` (macOS), `Documents\Swarmness\Presets\` (Windows), `~/.swarmness/presets/` (Linux).

## Building from source

CMake ≥ 3.22 and a C++17 compiler (Visual Studio 2022 / Xcode 15+ / GCC 11+); JUCE is fetched automatically.

```bash
cmake -B build -G Xcode                       # macOS; "Visual Studio 17 2022" -A x64 on Windows; Ninja on Linux
cmake --build build --config Release --target Swarmness_VST3 Swarmness_AU Swarmness_Standalone
cmake --build build --target SwarmnessTests && ./build/SwarmnessTests_artefacts/Release/SwarmnessTests
```

`SwarmnessTests` checks the DSP offline (every preset with the footswitches held, null tests, pitch accuracy, amps, cabinets, the tuner, state, CPU...) and the editor (the header and the stomp plate, MIDI learn on every page, the SMOKE picture, the rig bar, help mode, the compact window), and pins the sound of ten key presets ("golden" renders: level, crest, spectrum, how quiet notes sit; `--golden-update` after an intended change). `--screenshot out.png "Preset" scale page [mini | compact | compact-edit | help | nam | tuner | rig=1]` renders the editor. CI also runs pluginval and auval.

## Licence

Swarmness is released under the GNU GPL v3 or any later version - see [LICENSE](../LICENSE) and [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md). Support it on [Boosty](https://boosty.to/insectaudio).
