#include "PresetManager.h"
#include "../Parameters.h"
#include "../DSP/FlowGate.h"

/*
 * The factory library around the classic presets: modern metal and core, tricks, ambient / synth
 * beds, the categories in the order a player looks for them, and the scenes - named parts of a song
 * (RIFF, BREAKDOWN, LEAD, CLEAN...) - of the presets made for playing a whole song.
 *
 * Values are a starting point dialled offline (the user tunes them on a real guitar). Choice indices:
 *   AMP 0 VELVET (clean) / 1 BRIT (crunch) / 2 STEEL (lead);  CAB 0 1x12 / 1 2x12 / 2 4x12 BRIT / 3 4x12 MOD
 *   WASP 0 TIGHT / 1 BOOST / 2 SMOOTH / 3 RASP;  SMOKE voice 0 DOWN / 1 MID / 2 UP
 *   CRYPT 0 ROOM 1 PLATE 2 HALL 3 ABYSS 5 SPRING 6 CHAMBER 7 BLOOM 8 REVERSE 9 GATED; shimmer 0 +OCT 1 +5TH 4 -OCT
 *   HAUNT mode 0 DIGITAL 1 TAPE 2 ANALOG 4 REVERSE (3 was LO-FI); stereo 0 MONO 1 PING-PONG 2 DUAL
 *   divisions 2 1/4  3 1/8  4 1/16  5 1/32  9 1/8D  (WINGS: the division is one cycle of its steps)
 *   SWARM mode 0 CHORUS 1 FLANGER 2 PHASER 3 VIBE 4 VIBRATO 5 ROTARY (DEEP = THRU-0 / 8 STAGE / TAPE / FAST);
 *   SWARM divisions 0 4 bars 1 2 bars 2 1/1 3 1/2 4 1/4 5 1/8 6 1/16
 * Scene overrides only list what differs from scene A; their levels come from PresetManager::sceneLevelTrims()
 * (tools/amplab/scene_trims.py: LEAD / SOLO scenes 2 LU over scene A, the others level with it).
 */

namespace
{
    const juce::String catClassic ("Classic - clean, crunch, lead"), catMetal ("Modern metal & core"),
                       catTricks ("Tricks & lasers"), catAmbient ("Ambient & synth"), catHive ("Harmonies & pitch delays"),
                       catTexture ("Fuzz & textures");

    /** HIVE's steps as a melody: a NOTE on every step (the MOVE holds, every repeat full level), SLIDE on the listed
        steps and on no other (so a scene's melody replaces scene A's completely). */
    PresetManager::ValueMap hiveMelody (std::initializer_list<int> notes, std::initializer_list<int> slides = {})
    {
        using namespace ParamIDs;
        PresetManager::ValueMap m;
        int k = 0;
        for (int n : notes)
        {
            m[trNotes[k]] = (float) n;
            m[trMoves[k]] = 0.0f;
            m[trLevels[k]] = 100.0f;
            ++k;
        }
        m[trSteps] = (float) k;
        for (int i = 0; i < 16; ++i)
            m[trSlides[i]] = 0.0f;
        for (int i : slides)
            m[trSlides[i]] = 1.0f;
        return m;
    }
}

void PresetManager::addLibraryPresets()
{
    using namespace ParamIDs;
    const juce::String slotHive (Chain::slotIds[Chain::pitch]), slotWings (Chain::slotIds[Chain::wings]),
                       slotSmoke (Chain::slotIds[Chain::smoke]);
    const juce::String venomHive (venomBlock[Chain::pitch]), stingWings (stingBlock[Chain::wings]);
    // WINGS' choices: mode 3 STUTTER; actions 1 REPEAT 2 REVERSE 3 HALF 4 STOP 5 SCATTER; slice 2 1/16 3 1/32

    // the rigs the metal presets share: a tight boost into STEEL, the modern 4x12 close to the cap
    const ValueMap steelRig { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1.0f }, { drvVolume, 7.5f }, { drvBright, 6 }, { drvAttack, 8 },
                              { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6.5f }, { ampBass, 6 }, { ampMid, 4.5f }, { ampTreble, 6.5f },
                              { ampPresence, 6 }, { ampDepth, 7 }, { ampMaster, 6 },
                              { cabOn, 1 }, { cabType, 3 }, { cabMic, 20 }, { cabDist, 10 }, { cabLowCut, 75 }, { inGate, 50 },
                              // the stomps: VENOM = a tape stop of everything (breakdown ends), STING = freeze the output
                              { venomHive, 0 }, { venomOutStop, 1 }, { stingOutFreeze, 1 } };
    auto with = [] (ValueMap base, std::initializer_list<std::pair<const juce::String, float>> more)
    {
        for (const auto& [k, v] : more)
            base[k] = v;
        return base;
    };

    ValueMap roll, sequence;   // WINGS: a roll at the end of the bar; a 16-step filter line
    writeWingFill (roll, FlowGate::fillRoll);
    writeWingFill (sequence, FlowGate::fillGlitch);
    ValueMap scatter;            // HIVE: the repeats on random steps (FILL 'Scatter')
    writeTrailFill (scatter, 2);
    auto withMap = [] (ValueMap base, const ValueMap& more) { for (const auto& [k, v] : more) base[k] = v; return base; };

    std::vector<FactoryPreset> lib = {
        // ================================================================ classic additions
        { "Funk Chops", catClassic, "Snappy funk rhythm: HONEY squeezes every chop even, a bright VELVET into an open 2x12, the mids pushed and the boom cut. "
                                    "Scenes: CHOPS, TREMOLO (16ths), PHASE (a fast SWARM), LEAD (pushed, an analog echo).",
          { { hnOn, 1 }, { hnSustain, 55 }, { hnAttack, 35 }, { hnBlend, 100 }, { hnLevel, 4 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampBass, 4 }, { ampMid, 6 }, { ampTreble, 7 }, { ampPresence, 6 }, { ampMaster, 5 }, { ampLevel, 12 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 10 }, { cabDist, 20 },
            { geqOn, 1 }, { geqBands[2], -3 }, { geqBands[3], -1 }, { geqBands[5], 2 }, { geqBands[6], 3 },
            { revOn, 1 }, { revType, 0 }, { revMix, 10 }, { revDecay, 0.8f } } },
        { "Edge of Breakup", catClassic, "VELVET right where it starts to break up: clean when you play soft, hair when you dig in, a SPRING behind it. "
                                         "Scenes: EDGE, PUSHED (a clean boost in front), CLEAN, LEAD (smooth drive and a tape echo).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 5.5f }, { ampBass, 5 }, { ampMid, 5.5f }, { ampTreble, 6 }, { ampPresence, 5.5f }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 0 }, { cabMic, 25 }, { cabDist, 20 },
            { revOn, 1 }, { revType, 5 }, { revMix, 18 }, { revDecay, 2.2f } } },
        { "Vibe Clean", catClassic, "A warm clean through the lamp-and-photocell VIBE: the lopsided, throbbing swirl of late-60s ballads and slow blues. "
                                    "Scenes: VIBE, VIBRATO (wet only - the pitch wobble), FAST, DRIVE (a smooth drive into it).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 4 }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 6 }, { ampLevel, 9 },
            { cabOn, 1 }, { cabType, 0 }, { cabMic, 25 }, { cabDist, 25 },
            { swarmOn, 1 }, { swarmMode, 3 }, { swarmRate, 1.6f }, { swarmDepth, 70 }, { swarmMix, 50 }, { swarmWidth, 30 },
            { revOn, 1 }, { revType, 5 }, { revMix, 16 }, { revDecay, 2 } } },
        { "Rotary Clean", catClassic, "Clean chords through a rotating speaker: the horn and the drum turning slowly, FAST spins them up with their weight "
                                      "(right-click FAST to give it a MIDI pedal). Scenes: SLOW, FAST, CRUNCH (the amp pushed, fast), CHORALE (slow, a big room).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3.5f }, { ampTreble, 6 }, { ampLevel, 9 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 20 }, { cabDist, 30 },
            { swarmOn, 1 }, { swarmMode, 5 }, { swarmDepth, 70 }, { swarmMix, 100 }, { swarmWidth, 80 }, { swarmManual, 55 },
            { revOn, 1 }, { revType, 0 }, { revMix, 14 }, { revDecay, 1.2f } } },
        { "Jet Flanger", catClassic, "Hard-rock crunch under a slow through-zero flanger, swept over two bars of the tempo - the jet takeoff on a big chord. "
                                     "Scenes: JET, RIFF (no flanger), METALLIC (a fast, resonant flanger), LEAD.",
          { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 6 }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 6 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 20 }, { cabDist, 15 }, { inGate, 35 },
            { swarmOn, 1 }, { swarmMode, 1 }, { swarmDeep, 1 }, { swarmSync, 1 }, { swarmDiv, 1 }, { swarmDepth, 75 }, { swarmManual, 35 },
            { swarmMix, 50 }, { swarmWidth, 25 },
            { revOn, 1 }, { revType, 0 }, { revMix, 10 }, { revDecay, 0.9f } } },

        { "Clean + Dirt Blend", catClassic, "Two rigs in the middle: a VELVET clean on a 2x12 and STEEL's high gain on a 4x12 under it (DUAL), "
                                            "the clean's attack and shimmer over the dirt's body. Scenes: BLEND, CLEAN ONLY, DIRT UP, WIDE (left and right).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 6 }, { ampLevel, 9 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 20 }, { cabDist, 25 },
            { rigDual, 1 }, { rigAPan, 0 }, { rigBPan, 0 }, { rigBLevel, -8 },
            { ampBChannel, 2 }, { ampBGain, 6 }, { ampBBass, 5.5f }, { ampBMid, 5 }, { ampBTreble, 6 }, { ampBMaster, 6 },
            { cabBType, 3 }, { cabBMic, 20 }, { cabBDist, 10 }, { cabBLowCut, 80 },
            { inGate, 40 }, { revOn, 1 }, { revType, 0 }, { revMix, 12 }, { revDecay, 1.2f } } },

        // ================================================================ modern metal & core
        { "Deathcore Wall", catMetal, "Brutal, low and tight: the boost into STEEL, a sub octave under the riff for the weight of a lower tuning, the GATE closed hard. "
                                      "Scenes: RIFF, BREAKDOWN (more sub, tighter), TREM LEAD (an echo, no sub), AMBIENT (a clean interlude). "
                                      "SHIFT A / B dive an octave / two on the last chug; VENOM = tape stop of everything, STING = freeze.",
          with (steelRig, { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 45 }, { rbTracking, 100 }, { rbMix, 50 },
                            { shiftA, -12 }, { shiftB, -24 }, { rise, 260 }, { fall, 60 }, { inGate, 52 } }) },
        { "Dual Wall", catMetal, "Two amps hard left and right (DUAL): a cranked BRIT on a 4x12 BRIT and STEEL on a 4x12 MOD, the tight boost into both - "
                                 "the wide wall of a record. Scenes: RIFF, LEAD (STEEL up, an echo), NARROW (closer to the middle), CLEAN (both VELVET).",
          with (steelRig, { { ampChannel, 1 }, { ampGain, 7 }, { ampBass, 5.5f }, { ampMid, 6.5f }, { ampTreble, 6 }, { ampPresence, 6 }, { ampMaster, 6.5f },
                            { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 },
                            { rigDual, 1 }, { rigAPan, -80 }, { rigBPan, 80 },
                            { ampBChannel, 2 }, { ampBGain, 6.5f }, { ampBBass, 6 }, { ampBMid, 4.5f }, { ampBTreble, 6.5f }, { ampBPresence, 6 },
                            { ampBDepth, 7 }, { ampBMaster, 6 },
                            { cabBType, 3 }, { cabBMic, 20 }, { cabBDist, 10 }, { cabBLowCut, 75 } }) },
        { "Slam Pit", catMetal, "Slam: gurgling low mids, STEEL cranked, a sub octave fused under it and the gate shut between the hits. "
                                "Scenes: SLAM, DROP (the whole riff an octave down), LEAD, CLEAN. SHIFT B for a two-octave dive.",
          with (steelRig, { { ampGain, 7.5f }, { ampBass, 6.5f }, { ampMid, 5.5f }, { ampTreble, 5.5f }, { ampDepth, 7.5f },
                            { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 60 }, { rbTracking, 100 }, { rbMix, 50 },
                            { shiftA, -12 }, { shiftB, -24 }, { rise, 350 }, { fall, 40 }, { inGate, 56 } }) },
        { "Pit Hardcore", catMetal, "Modern hardcore: a cranked BRIT pushed by the tight boost - abrasive upper mids, not a wall of fizz, so dissonant chords stay readable. "
                                    "Scenes: RIFF, DISSONANT (a voice a semitone up), FEEDBACK (a runaway tape echo under it), BREAKDOWN.",
          { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 2 }, { drvVolume, 7 }, { drvBright, 6.5f }, { drvAttack, 7 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 8.5f }, { ampBass, 5.5f }, { ampMid, 6.5f }, { ampTreble, 6.5f }, { ampPresence, 6.5f }, { ampDepth, 6 }, { ampMaster, 7 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 15 }, { cabDist, 10 }, { cabLowCut, 70 }, { inGate, 45 },
            { revOn, 1 }, { revType, 0 }, { revMix, 10 }, { revDecay, 0.8f },
            { venomHive, 0 }, { venomOutStop, 1 }, { stingOutFreeze, 1 } } },
        { "Chainsaw Grind", catMetal, "The old-school 'chainsaw': a hard-clipping RASP into a BRIT at low gain with every EQ band of the grinder cranked - "
                                      "lows and upper mids up, the boxy low mids cut. Crusty hardcore, death metal, d-beat. "
                                      "Scenes: GRIND, SLUDGE (slower, more low end), FEEDBACK, CLEAN.",
          { { drvOn, 1 }, { drvCharacter, 3 }, { drvDrive, 7.5f }, { drvVolume, 6 }, { drvBright, 6 }, { drvAttack, 5 },
            { geqOn, 1 }, { geqBands[1], 6 }, { geqBands[2], 8 }, { geqBands[3], -2 }, { geqBands[4], -4 }, { geqBands[5], 7 }, { geqBands[6], 8 },
            { geqBands[7], 4 }, { geqBands[9], -4 }, { geqLevel, -6 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4 }, { ampBass, 5 }, { ampMid, 5 }, { ampTreble, 5.5f }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 45 },
            { venomHive, 0 }, { venomOutStop, 1 }, { stingOutFreeze, 1 } } },
        { "Noise Chaos", catMetal, "Chaotic, noisy hardcore: a fuzz into a cranked BRIT, an analog echo smearing it and a small ROOM. "
                                   "Scenes: CHAOS, MATHY (cleaner, for the angular parts), SQUALL (the echo runs away into noise), SLUDGE. "
                                   "VENOM = HIVE squalls, STING = freeze.",
          { { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 55 }, { fuzzTone, 55 }, { fuzzScoop, 25 }, { fuzzBlend, 30 }, { fuzzSag, 30 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 7 }, { ampBass, 5 }, { ampMid, 6.5f }, { ampTreble, 6 }, { ampMaster, 6.5f },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 20 }, { cabDist, 15 }, { inGate, 40 },
            { dlOn, 1 }, { dlMode, 2 }, { dlTime, 230 }, { dlFeedback, 55 }, { dlMix, 22 }, { dlMod, 30 },
            { revOn, 1 }, { revType, 0 }, { revMix, 14 }, { revDecay, 1.0f },
            { rbOn, 0 }, { rbPitch, 12 }, { rbPrimary, 50 }, { rbMagic, 92 }, { rbTone, 60 }, { slotHive, 27 }, { stingOutFreeze, 1 } } },
        { "Bounce Dive", catMetal, "Bouncy nu-metalcore: a tight STEEL rhythm built for pitch tricks - SHIFT A dives an octave, SHIFT B two, "
                                   "hold STING and the last 1/32 repeats (WINGS HOLD), VENOM for a tape stop. "
                                   "Scenes: BOUNCE, GLITCH (a broken 16-step chop with repeats, reverses and a stop), DROP (the riff an octave down), "
                                   "SQUEAL (an octave up with fuzz).",
          with (steelRig, { { ampGain, 6 }, { shiftA, -12 }, { shiftB, -24 }, { rise, 140 }, { fall, 30 }, { stingMix, 100 }, { shRaw, 0 },
                            { flowOn, 0 }, { flowSync, 1 }, { flowDiv, 4 }, { flowHard, 1 }, { flowAmount, 100 }, { wgSteps, 2 },
                            { wgSlice, 3 }, { stingWgHold, 1 }, { stingOutFreeze, 0 } }) },
        { "Glass Djent", catMetal, "Polished modern prog-metal: a tight, glassy STEEL with a little sub, built to switch to huge ambient cleans and glitchy squeals. "
                                   "Scenes: HEAVY, AMBIENT (clean, ping-pong, a shimmering BLOOM), SQUEAL (an octave up), GLITCH (a broken chop and a reverse echo).",
          with (steelRig, { { ampGain, 5.5f }, { ampBass, 5 }, { ampMid, 5.5f }, { ampTreble, 6.5f }, { ampPresence, 6.5f }, { ampDepth, 6 },
                            { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 25 }, { rbTracking, 100 }, { rbMix, 50 },
                            { shiftA, 12 }, { shiftB, 24 }, { rise, 60 }, { fall, 60 }, { inGate, 48 },
                            { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 1 }, { flowAmount, 100 },
                            { revOn, 1 }, { revType, 2 }, { revMix, 12 }, { revDecay, 2.5f }, { revDuck, 70 } }) },
        { "Demon Engine", catMetal, "An industrial soundtrack monster: DOWN fuzz with CRUSH into STEEL, a raw sub octave fused under it, the mids carved like a synth. "
                                    "Scenes: RIP (the riff), CHUG GATE (WINGS chops it in 16ths), SYNTH (crushed, resonant, ring-modulated), BEAST (two octaves down). "
                                    "VENOM = tape stop, STING = freeze.",
          { { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 80 }, { fuzzTone, 45 }, { fuzzScoop, 30 }, { fuzzSag, 40 }, { fuzzCrush, 30 }, { fuzzGate, 0 },
            { rbOn, 1 }, { rbRaw, 1 }, { rbPitch, -12 }, { rbPrimary, 70 }, { rbTracking, 100 }, { rbMix, 50 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 3 }, { ampBass, 6 }, { ampMid, 5 }, { ampTreble, 6 }, { ampDepth, 7 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 25 }, { cabDist, 10 }, { cabLowCut, 60 }, { inGate, 50 },
            { peqOn, 1 }, { peqB1Freq, 120 }, { peqB1Gain, 4 }, { peqB1Q, 1.0f }, { peqB2Freq, 2500 }, { peqB2Gain, 3 }, { peqB2Q, 1.2f },
            { flowSync, 1 }, { flowDiv, 2 }, { flowHard, 1 }, { flowAmount, 100 },
            { shiftA, -12 }, { shiftB, -24 }, { rise, 200 }, { fall, 50 },
            { venomHive, 0 }, { venomOutStop, 1 }, { stingOutFreeze, 1 } } },
        { "Thall Space", catMetal, "Huge, slow and floating heavy: a low, tight STEEL drowned in a ducked ABYSS and a dual echo that only blooms in the gaps. "
                                   "Scenes: THALL, AIR (more space), CLEAN, DRONE (the tail frozen under the riff).",
          with (steelRig, { { ampGain, 6 }, { ampBass, 6.5f }, { ampMid, 4 },
                            { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 40 }, { rbTracking, 100 }, { rbMix, 50 },
                            { revOn, 1 }, { revType, 3 }, { revMix, 30 }, { revDecay, 7 }, { revDuck, 75 }, { revLowCut, 250 }, { revTone, 40 },
                            { dlOn, 1 }, { dlStereo, 2 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 35 }, { dlMix, 22 }, { dlDuck, 80 }, { dlLowCut, 300 }, { dlHighCut, 4500 },
                            { stingOutFreeze, 0 }, { stingFreeze, 1 } }) },

        // ================================================================ tricks
        { "Laser Pew", catTricks, "Sci-fi zaps: hold SHIFT B on a note and it shoots up two octaves in a flash (SHIFT A: one), a fuzz and a 1/16 ping-pong behind. "
                                  "Tap the switch in rhythm for laser volleys.",
          { { shiftA, 12 }, { shiftB, 24 }, { rise, 70 }, { fall, 0 }, { stingMix, 100 }, { shRaw, 1 }, { speed, 25 },
            { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 60 }, { fuzzGlare, 30 }, { fuzzTone, 60 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 3 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 40 },
            { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 4 }, { dlFeedback, 45 }, { dlMix, 30 }, { dlHighCut, 9000 },
            { revOn, 1 }, { revType, 1 }, { revMix, 18 }, { revDecay, 2 } } },
        { "Laser Rain", catTricks, "A note becomes a cascade of rising zaps: HIVE repeats every 55 ms, each one an octave higher, through a fuzz and a little CRUSH.",
          { { rbOn, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbPitch, 12 }, { rbTracking, 100 }, { rbMagic, 80 }, { rbTime, 55 }, { rbTone, 70 }, { rbMix, 55 },
            { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 55 }, { fuzzCrush, 20 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 3 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 40 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 20 }, { revDecay, 2.5f } } },
        { "Kill Switch", catTricks, "A screaming lead with the kill-switch trick on STING: hold it and WINGS chops the note in 16ths, as hard as a toggle.",
          { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6 }, { drvBright, 6 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6.5f }, { ampMid, 6 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 20 }, { inGate, 40 },
            { flowOn, 0 }, { flowSync, 1 }, { flowDiv, 3 }, { flowHard, 1 }, { flowAmount, 100 }, { wgSteps, 2 }, { stingWings, 1 },
            { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 }, { dlDuck, 50 }, { dlHighCut, 5000 } } },
        { "Robot Voice", catTricks, "Metallic, talking robot: the deep SWARM ring-modulated, a crushed fuzz and a narrow resonant bell - single notes speak.",
          { { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 35 }, { swarmRate, 0.6f }, { swarmMix, 70 }, { swarmRing, 85 },
            { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 50 }, { fuzzCrush, 50 },
            { peqOn, 1 }, { peqHpFreq, 200 }, { peqB2Freq, 1200 }, { peqB2Gain, 9 }, { peqB2Q, 4 }, { peqLpFreq, 6000 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 3 }, { cabOn, 1 }, { cabType, 1 }, { inGate, 40 },
            { revOn, 1 }, { revType, 0 }, { revMix, 15 } } },
        { "8-Bit Arcade", catTricks, "Chiptune: an UP fuzz crushed to 8-bit splinters, an octave on top, a 1/16 echo - no amp, no cabinet, straight like a game console.",
          { { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 75 }, { fuzzCrush, 75 }, { fuzzTone, 55 },
            { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 45 }, { rbTracking, 100 }, { rbMix, 50 },
            { peqOn, 1 }, { peqHpFreq, 150 }, { peqLpFreq, 7000 }, { inGate, 40 },
            { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 4 }, { dlFeedback, 30 }, { dlMix, 22 } } },
        { "Stutter Riff", catTricks, "The tight metal rig and WINGS in STUTTER: every bar ends in a beat-repeat roll of its last quarter "
                                     "(1/32 slices). Scenes: ROLL, REVERSE END (the bar's end backwards), TAPE STOP END, SCATTER (a random repeat, "
                                     "reverse, half speed or stop on most steps).",
          withMap (with (steelRig, { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 1 }, { flowAmount, 100 }, { wgSlice, 3 } }), roll) },
        { "Phase Chug", catTricks, "The tight metal rig with an eight-stage PHASER locked to 1/8 of the tempo and a lot of feedback - "
                                   "every chug whistles through the sweep. Scenes: PHASE, RIFF (dry), SLOW SWEEP (two bars), VIBRATO (a seasick lead).",
          with (steelRig, { { swarmOn, 1 }, { swarmMode, 2 }, { swarmDeep, 1 }, { swarmSync, 1 }, { swarmDiv, 5 }, { swarmDepth, 70 },
                            { swarmManual, 45 }, { swarmFeedback, 60 }, { swarmMix, 50 }, { swarmWidth, 50 }, { swarmWave, 1 } }) },

        // ================================================================ ambient & synth
        { "Frozen Pad", catAmbient, "A wide pad behind clean chords: a long ABYSS that SHIMMERs an octave up, a deep SWARM; hold STING to freeze what rings and play over it. "
                                    "Scenes: PAD, SHIMMER (two octaves up), DARK (an octave down, darker), FROZEN (the tail held).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 2.5f }, { ampTreble, 6 }, { ampLevel, 9 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 40 },
            { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 45 }, { swarmRate, 0.25f }, { swarmMix, 40 },
            { revOn, 1 }, { revType, 3 }, { revMix, 55 }, { revDecay, 12 }, { revShimmer, 35 }, { revMod, 50 }, { revPreDelay, 40 }, { revLowCut, 200 },
            { stingFreeze, 1 } } },
        { "Trance Gate", catAmbient, "Chords into a big HALL, then WINGS chops the whole wash in 16ths - the reverb comes after the gate, so every pulse carries the room. "
                                     "Scenes: 16THS, 8THS, FREE (no gate), BROKEN (a 16-step pattern).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 2.5f }, { ampTreble, 6.5f }, { ampLevel, 9 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 30 },
            { revOn, 1 }, { revType, 2 }, { revMix, 45 }, { revDecay, 6 }, { revMod, 40 },
            { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 35 }, { dlMix, 22 },
            { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 3 }, { flowHard, 1 }, { flowAmount, 100 }, { wgSteps, 2 }, { slotWings, 80 } } },
        { "Square Synth Lead", catAmbient, "A synth lead out of a guitar: a hard UP fuzz is nearly a square wave, an octave layer, the top filtered off like a synth, "
                                           "no cabinet; an echo and a PLATE. Single notes.",
          { { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 85 }, { fuzzTone, 50 }, { fuzzScoop, 20 }, { fuzzCrush, 10 },
            { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 35 }, { rbTracking, 100 }, { rbMix, 50 },
            { peqOn, 1 }, { peqHpFreq, 120 }, { peqLpFreq, 4500 }, { peqB2Freq, 1500 }, { peqB2Gain, 4 }, { peqB2Q, 2 }, { inGate, 45 },
            { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 30 }, { dlMix, 22 },
            { revOn, 1 }, { revType, 1 }, { revMix, 18 }, { revDecay, 2 } } },
        { "Synth Bass", catAmbient, "A fat synth bass: an octave down at full level fused with a DOWN fuzz, the top filtered off - play single notes on the low strings.",
          { { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 70 }, { fuzzTone, 35 }, { fuzzScoop, 15 },
            { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 100 }, { rbTracking, 100 }, { rbMix, 70 },
            { peqOn, 1 }, { peqHpFreq, 35 }, { peqLpFreq, 1500 }, { peqB1Freq, 100 }, { peqB1Gain, 4 }, { peqB1Q, 1 }, { inGate, 45 } } },
        { "Reverse Swells", catAmbient, "Bowed, breathing swells: everything you play comes back backwards (a fully wet REVERSE echo) into a BLOOM. "
                                        "Scenes: SWELLS, DOUBLE (with the dry notes), SHIMMER, TAPE (worn and wobbling).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 2.5f }, { ampTreble, 6 }, { ampLevel, 9 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 35 },
            { dlOn, 1 }, { dlMode, 4 }, { dlStereo, 2 }, { dlTime, 700 }, { dlFeedback, 35 }, { dlMix, 100 }, { dlLowCut, 150 }, { dlHighCut, 7000 },
            { revOn, 1 }, { revType, 7 }, { revMix, 45 }, { revDecay, 6 }, { revMod, 45 } } },
        { "Drone Organ", catAmbient, "An organ out of single notes: HIVE adds a fifth and an octave, a deep SWARM moves it, a HALL SHIMMERs a fifth up. "
                                     "Hold STING to freeze the chord and play over it.",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 7 }, { rbPrimary, 55 }, { rbSecondary, 40 }, { rbTracking, 95 }, { rbTone, 55 }, { rbMix, 50 },
            { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 30 }, { swarmRate, 0.4f }, { swarmMix, 45 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 30 },
            { revOn, 1 }, { revType, 2 }, { revMix, 45 }, { revDecay, 8 }, { revShimmer, 30 }, { revShimmerPitch, 1 },
            { slotHive, 27 }, { stingFreeze, 1 } } },
        { "Lo-Fi Bed", catAmbient, "A worn cassette bed for arrangements: a dark, wobbling TAPE echo smeared into a cloud, a slow deep SWARM, a BLOOM - "
                                   "loops of chords that sound recorded years ago.",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 5.5f }, { ampLevel, 6 }, { cabOn, 1 }, { cabType, 0 }, { cabMic, 30 }, { cabDist, 30 },
            { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 50 }, { swarmRate, 0.2f }, { swarmMix, 45 },
            { dlOn, 1 }, { dlMode, 1 }, { dlTime, 420 }, { dlFeedback, 65 }, { dlMix, 45 }, { dlDiffuse, 70 }, { dlMod, 65 }, { dlModRate, 0.3f },
            { dlLowCut, 200 }, { dlHighCut, 3200 }, { dlDrive, 35 },
            { revOn, 1 }, { revType, 7 }, { revMix, 40 }, { revDecay, 5 } } },
        { "Sequenced Filter", catAmbient, "A synth line out of single notes: the UP fuzz as a square wave, an octave layer, and WINGS' FILTER "
                                          "stepping a resonant low-pass through a 16-step pattern over a bar. Scenes: SEQUENCE, 8THS (a plain "
                                          "open / shut), AUTO-PAN (the steps move it left and right instead), OPEN.",
          withMap ({ { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 80 }, { fuzzTone, 55 }, { fuzzScoop, 20 },
                     { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 35 }, { rbTracking, 100 }, { rbMix, 50 },
                     { peqOn, 1 }, { peqHpFreq, 100 }, { peqLpFreq, 7000 }, { inGate, 45 },
                     { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 0 }, { flowAmount, 75 }, { wgMode, 2 },
                     { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 },
                     { revOn, 1 }, { revType, 1 }, { revMix, 18 }, { revDecay, 2 } }, sequence) },
        { "Warped Tape", catAmbient, "Chords off a stretched tape: a wet-only VIBRATO with the slow random wow of a worn machine, a soft triangle wobble, a BLOOM behind. "
                                     "Scenes: WARPED, SEASICK (deeper, faster), CLEAN (no wobble), DREAM (a long shimmer).",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 5.5f }, { ampLevel, 9 }, { cabOn, 1 }, { cabType, 0 }, { cabMic, 30 }, { cabDist, 30 },
            { swarmOn, 1 }, { swarmMode, 4 }, { swarmDeep, 1 }, { swarmWave, 1 }, { swarmRate, 0.5f }, { swarmDepth, 35 }, { swarmMix, 100 }, { swarmWidth, 15 },
            { revOn, 1 }, { revType, 7 }, { revMix, 35 }, { revDecay, 4.5f } } },

        // ================================================================ 0.2.0: HIVE in key, melodies, SPIRAL; SHIFT's GRIT; LOOP
        { "Arpeggio Repeats", catHive, "Every note you pick plays itself back as a minor arpeggio in eighth notes: HIVE's repeats each land on their own "
                                       "NOTE (root, fifth, octave, minor third up top...), two of them SLIDE into place. Clean VELVET, a PLATE. STING is LOOP's "
                                       "button - loop an arpeggio, play over it. Scenes: MINOR ARP, MAJOR ARP, ALL SLIDES, OCTAVE JUMPS.",
          withMap ({ { rbOn, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbSecondary, 0 }, { rbRaw, 0 }, { rbTracking, 100 }, { rbMagic, 80 },
                     { rbSync, 1 }, { rbDiv, 3 }, { rbTone, 65 }, { rbMix, 50 }, { trChop, 15 },
                     { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 6 }, { ampLevel, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
                     { slotHive, 27 }, { swarmOn, 1 }, { swarmMix, 15 }, { swarmDepth, 30 },
                     { revOn, 1 }, { revType, 1 }, { revMix, 18 }, { revDecay, 2.5f }, { stingLoop, 1 } },
                   hiveMelody ({ 0, 7, 12, 15, 12, 7, 3, 7 }, { 3, 6 })) },
        { "Minor Ladder", catHive, "A staccato ladder that climbs the minor scale in sixteenths from every note: PITCH +2 is a step of the SCALE, "
                                   "not two semitones, so it never leaves the key. A crunchy BRIT, a ROOM. Scenes: MINOR, MAJOR, PENTATONIC, THIRDS "
                                   "(stacked thirds in minor).",
          { { rbOn, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbRaw, 0 }, { rbTracking, 100 }, { rbPitch, 2 }, { hvScale, 3 }, { trSteps, 8 },
            { rbMagic, 78 }, { rbSync, 1 }, { rbDiv, 4 }, { rbTone, 55 }, { rbMix, 50 }, { trChop, 30 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4.5f }, { ampMid, 6 }, { ampLevel, 3 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 0 }, { revMix, 15 }, { revDecay, 1.2f } } },
        { "Triad Choir", catHive, "One note in, a whole chord out: the DRONE a third up, QUEEN a third above it - in MAJOR they are always the third and "
                                  "fifth of the key, so every note gets its own triad. A light chorus, a HALL, a dotted echo. STING is LOOP's button: "
                                  "loop a chord progression, solo over it. Scenes: MAJOR, MINOR, POWER (fifth and octave), DARK (a fourth and an octave below).",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 4 }, { hvScale, 2 }, { rbPrimary, 70 }, { rbSecondary, 55 }, { hvQueen, 4 }, { rbTracking, 95 },
            { rbMix, 55 }, { rbTone, 60 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 6 }, { ampLevel, 3 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { swarmOn, 1 }, { swarmMix, 25 }, { swarmDepth, 35 },
            { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 25 }, { dlMix, 14 }, { dlHighCut, 6000 }, { dlLowCut, 150 }, { dlDuck, 40 },
            { revOn, 1 }, { revType, 2 }, { revMix, 28 }, { revDecay, 3.5f }, { stingLoop, 1 } } },
        { "Barber Pole", catHive, "SPIRAL: every repeat moves all its frequencies 30 Hz further instead of up a note - the harmonics stop lining up, "
                                  "it turns metallic and climbs round and round without arriving, sixteenths at the tempo. Scenes: RISE, FALL, FAST "
                                  "(70 Hz a step), BELLS (eighths, longer, a HALL).",
          { { rbOn, 1 }, { hvSpiral, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbRaw, 0 }, { rbTracking, 100 }, { rbPitch, 3 }, { trSteps, 8 },
            { rbMagic, 88 }, { rbSync, 1 }, { rbDiv, 4 }, { rbTone, 55 }, { rbMix, 55 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 6 }, { ampLevel, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 20 }, { revDecay, 2.5f } } },
        { "Shattered Hive", catTexture, "Harmonies smashed to pieces: HIVE fully wet with a broken, crushed engine (GRIT, CRUSH, MANGLE), its repeats "
                                        "scattered over the pentatonic, then a sagging, crushed SMOKE and LEAD underneath. Hold STING to freeze the "
                                        "wreckage into a pad. Scenes: SHATTER, CRUSHED, MELTDOWN (more chaos, longer trails), BROKEN CLEAN.",
          withMap ({ { rbOn, 1 }, { rbPitch, 7 }, { rbPrimary, 65 }, { rbSecondary, 30 }, { hvQueen, 2 }, { hvScale, 4 }, { rbTracking, 60 },
            { rbMagic, 80 }, { rbSync, 1 }, { rbDiv, 3 }, { rbTone, 50 }, { rbMix, 95 },
            { hvMangle, 55 }, { hvGrit, 65 }, { hvCrush, 50 },
            { fuzzOn, 1 }, { slotSmoke, 21 }, { fuzz, 65 }, { fuzzScoop, 50 }, { fuzzSag, 55 }, { fuzzCrush, 25 }, { fuzzTone, 45 }, { fuzzGate, 0 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 1.5f }, { ampMid, 5.5f }, { ampLevel, 3 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 },
            { inGate, 40 }, { stingOutFreeze, 1 } }, scatter) },
        { "Broken Octave", catTricks, "A cheap pitch pedal on its last legs: hold SHIFT A for an octave down, SHIFT B for an octave up - rough splices, "
                                      "a jittering pitch and a crushed converter (GRIT, CRUSH), each side a little apart (DETUNE), into a fuzz and BRIT. "
                                      "VENOM = a tape stop of everything, STING = freeze. Scenes: BROKEN, CRUSHED, WIDE, CLEAN SHIFT.",
          { { shiftA, -12 }, { shiftB, 12 }, { rise, 15 }, { fall, 40 }, { stingMix, 100 }, { shGrit, 55 }, { shCrush, 35 }, { shDetune, 20 },
            { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 55 }, { fuzzTone, 50 }, { fuzzScoop, 35 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4 }, { ampMid, 6 }, { ampLevel, 3 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 },
            { inGate, 40 }, { venomHive, 0 }, { venomOutStop, 1 }, { stingOutFreeze, 1 } } },
        { "Loop Layers", catAmbient, "Made for the looper: STING is LOOP's button - tap to record, tap to loop, tap to overdub, double tap to stop, hold to "
                                     "clear. A clean VELVET with an octave shimmering on top (HIVE), chorus, a dotted echo and a HALL; VENOM adds a "
                                     "smooth drive for the lines you play over the loop. Scenes: LAYERS, SHIMMER, LEAD.",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 30 }, { rbTracking, 95 }, { rbMix, 40 }, { rbTone, 55 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 2.5f }, { ampTreble, 6 }, { ampLevel, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 30 },
            { slotHive, 27 }, { swarmOn, 1 }, { swarmMix, 30 }, { swarmDepth, 40 }, { swarmRate, 0.6f },
            { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 },
            { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 25 }, { dlHighCut, 6000 }, { dlLowCut, 150 },
            { revOn, 1 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4 },
            { stingLoop, 1 }, { venomHive, 0 }, { juce::String (venomBlock[Chain::drive]), 1 } } },
        { "Rust Bucket", catTexture, "RUST, the leaky one: a warm, vocal fuzz into an almost clean BRIT. Pick softly or roll the guitar's volume back and it "
                                     "cleans up. VENOM = HIVE squalls, STING = freeze.",
          { { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzzVoice, 1 }, { fuzz, 60 }, { fuzzTone, 55 }, { fuzzScoop, 5 }, { fuzzSag, 50 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 2.5f }, { ampMid, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 35 },
            { revOn, 1 }, { revType, 0 }, { revMix, 14 }, { revDecay, 1.0f }, { stingOutFreeze, 1 } } },
        { "Torn Speaker", catTexture, "TORN: a starved fuzz that chokes on every hard pick and rips itself open again, with a little HOWL left hanging under "
                                      "the dying notes. SAG = how badly it tears. STING = a tape stop.",
          { { fuzzOn, 1 }, { fuzzCircuit, 2 }, { fuzzVoice, 1 }, { fuzz, 65 }, { fuzzTone, 50 }, { fuzzScoop, 15 }, { fuzzSag, 80 }, { fuzzGate, 20 }, { fuzzHowl, 35 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 3 }, { ampMid, 6 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 35 }, { stingOutStop, 1 } } },
        { "Octave Rip", catTexture, "OCTAVE: single notes up the neck jump an octave and scream, two notes at once ring against each other. A SPRING behind it.",
          { { fuzzOn, 1 }, { fuzzCircuit, 3 }, { fuzzVoice, 2 }, { fuzz, 65 }, { fuzzTone, 50 }, { fuzzScoop, 10 }, { fuzzGlare, 40 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 3 }, { ampMid, 6 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 35 },
            { revOn, 1 }, { revType, 5 }, { revMix, 22 }, { revDecay, 2 }, { stingOutFreeze, 1 } } },
        { "Dead Logic", catTexture, "LOGIC: the guitar as a square-wave machine with an octave below, one note at a time; play two and it argues with itself. "
                                    "A short echo keeps it moving. SHIFT A = an octave down.",
          { { fuzzOn, 1 }, { fuzzCircuit, 4 }, { fuzzVoice, 1 }, { fuzz, 60 }, { fuzzTone, 40 }, { fuzzScoop, 10 }, { shiftA, -12 }, { shiftB, 12 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampMid, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 35 },
            { dlOn, 1 }, { dlMode, 2 }, { dlTime, 260 }, { dlFeedback, 35 }, { dlMix, 22 }, { stingOutFreeze, 1 } } },
        { "Howling Hive", catTricks, "Hold STING and let go of the strings: SMOKE sings by itself (HOWL) and AUTO plays SHIFT A / B over it, a siren that runs "
                                     "on its own. Play into it and the note takes over. FUZZ moves its pitch, AUTO's panel its pattern. Without STING: a tight BRIT.",
          { { fuzzOn, 0 }, { fuzzCircuit, 0 }, { fuzzVoice, 1 }, { fuzz, 60 }, { fuzzTone, 45 }, { fuzzScoop, 20 }, { fuzzSag, 60 }, { fuzzHowl, 60 },
            { juce::String (stingBlock[Chain::smoke]), 1 }, { shiftA, 12 }, { shiftB, -12 }, { rise, 45 }, { fall, 30 }, { stingMix, 100 },
            { atOn, 1 }, { atRun, 2 }, { atSteps, 8 }, { atDiv, 4 }, { atStep[0], 8 }, { atStep[1], 9 }, { atStep[2], 8 }, { atStep[3], 10 },
            { atStep[4], 9 }, { atStep[5], 9 }, { atStep[6], 10 }, { atStep[7], 8 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 5 }, { ampMid, 6 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 35 },
            { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 4 }, { dlFeedback, 35 }, { dlMix, 18 } } },
    };
    for (auto& fp : lib)
    {
        fp.library = true;
        factoryPresets.push_back (std::move (fp));
    }
}

void PresetManager::organiseFactoryPresets()
{
    using namespace ParamIDs;
    // the rigs that were one long category: the classic ones and the modern metal ones apart
    const std::map<juce::String, juce::String> moves {
        { "Modern Rhythm", catMetal }, { "Djent Tight", catMetal }, { "Slam Chug", catMetal }, { "Sub Octave Metal", catMetal },
        { "Steel Lead", catMetal }, { "Hornet Lead", catMetal }, { "Wasp Boost", catMetal }, { "Sludge Wall", catMetal }, { "Gated Chug", catMetal },
        { "Wide Rhythm Echo", catMetal },
        { "Clean Clouds", catAmbient }, { "Angel Shimmer", catAmbient }, { "Reverse Dream", catAmbient }, { "Swarm Cloud", catAmbient },
        { "Lo-Fi Ghost", catAmbient },
        // "Start here" is Init and a tour of the library now: the two SHIFT basics join the footswitch tricks
        { "Clean Shift", catTricks }, { "Slow Rise", catTricks } };
    for (auto& fp : factoryPresets)
    {
        if (auto it = moves.find (fp.name); it != moves.end())
            fp.category = it->second;
        else if (fp.category == "Rigs - clean, crunch, metal")
            fp.category = catClassic;
        else if (fp.category == "Pitch tricks - footswitches")
            fp.category = catTricks;
        else if (fp.category == "Rhythm & glitch")
            fp.category = "Fuzz & textures";
    }

    // the categories in the order a player looks for them (presets keep their order inside)
    // (inside a category the presets with scenes - ready for a whole song - come first, then the library's)
    const juce::StringArray order { "Start here", catClassic, catMetal, "Delays & spaces", catAmbient, catTricks,
                                    "Harmonies & pitch delays", "Fuzz & textures", "Chain tricks" };
    std::stable_sort (factoryPresets.begin(), factoryPresets.end(), [&order] (const FactoryPreset& a, const FactoryPreset& b)
    {
        auto rank = [&order] (const juce::String& c) { const int i = order.indexOf (c); return i < 0 ? order.size() : i; };
        if (rank (a.category) != rank (b.category))
            return rank (a.category) < rank (b.category);
        auto weight = [] (const FactoryPreset& p) { return p.sceneNames[1].isNotEmpty() ? 0 : (p.library ? 1 : 2); };
        return weight (a) < weight (b);
    });
}

void PresetManager::defineFactoryScenes()
{
    using namespace ParamIDs;
    ValueMap glitch16;   // a broken 16-step chop over one bar
    writeWingFill (glitch16, FlowGate::fillGlitch);
    auto withGlitch = [&glitch16] (ValueMap m) { for (const auto& [k, v] : glitch16) m[k] = v; return m; };

    // ---------------------------------------------------------------- classic
    addFactoryScenes ("Chorus Clean", {
        { "VERSE", {} },
        { "CHORUS", { { swarmDeep, 1 }, { swarmMix, 40 }, { revType, 2 }, { revMix, 28 }, { revDecay, 3.5f },
                      { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 30 }, { dlMix, 20 }, { dlHighCut, 6000 } } },
        { "ARPEGGIO", { { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 32 }, { dlHighCut, 7000 }, { swarmMix, 20 } } },
        { "CRUNCH", { { ampGain, 6 }, { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 3 }, { drvVolume, 6 }, { swarmMix, 15 } } } });
    addFactoryScenes ("Funk Chops", {
        { "CHOPS", {} },
        { "TREMOLO", { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 4 }, { flowHard, 0 }, { flowAmount, 60 } } },
        { "PHASE", { { swarmOn, 1 }, { swarmMode, 2 }, { swarmRate, 0.9f }, { swarmDepth, 60 }, { swarmFeedback, 30 }, { swarmMix, 50 } } },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { ampGain, 5 },
                    { dlOn, 1 }, { dlMode, 2 }, { dlTime, 320 }, { dlFeedback, 25 }, { dlMix, 20 } } } });
    addFactoryScenes ("Edge of Breakup", {
        { "EDGE", {} },
        { "PUSHED", { { drvOn, 1 }, { drvCharacter, 1 }, { drvDrive, 6 }, { drvVolume, 5 } } },
        { "CLEAN", { { ampGain, 3 } } },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6 },
                    { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 22 }, { dlMod, 20 } } } });
    addFactoryScenes ("Vibe Clean", {
        { "VIBE", {} },
        { "VIBRATO", { { swarmMix, 100 }, { swarmRate, 4.5f }, { swarmDepth, 55 } } },
        { "FAST", { { swarmRate, 5.5f }, { swarmDepth, 55 } } },
        { "DRIVE", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6 }, { ampGain, 5 } } } });
    addFactoryScenes ("Rotary Clean", {
        { "SLOW", {} },
        { "FAST", { { swarmDeep, 1 } } },
        { "CRUNCH", { { swarmDeep, 1 }, { ampGain, 6.5f }, { ampLevel, 0 } } },
        { "CHORALE", { { revType, 2 }, { revMix, 30 }, { revDecay, 3.5f } } } });
    addFactoryScenes ("Jet Flanger", {
        { "JET", {} },
        { "RIFF", { { swarmOn, 0 } } },
        { "METALLIC", { { swarmDeep, 0 }, { swarmSync, 0 }, { swarmRate, 1.2f }, { swarmDepth, 50 }, { swarmFeedback, 75 }, { swarmManual, 20 } } },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6.5f }, { swarmMix, 30 },
                    { dlOn, 1 }, { dlMode, 2 }, { dlTime, 360 }, { dlFeedback, 28 }, { dlMix, 20 } } } });
    addFactoryScenes ("Clean + Dirt Blend", {
        { "BLEND", {} },
        { "CLEAN ONLY", { { rigBLevel, -60 } } },
        { "DIRT UP", { { rigBLevel, 0 } } },
        { "WIDE", { { rigAPan, -70 }, { rigBPan, 70 }, { rigBLevel, -3 } } } });
    addFactoryScenes ("Dual Wall", {
        { "RIFF", {} },
        { "LEAD", { { rigBLevel, 2 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 18 }, { dlHighCut, 5000 } } },
        { "NARROW", { { rigAPan, -30 }, { rigBPan, 30 } } },
        { "CLEAN", { { ampChannel, 0 }, { ampBChannel, 0 }, { ampGain, 3 }, { ampBGain, 3 }, { drvOn, 0 }, { inGate, 30 },
                     { revOn, 1 }, { revType, 0 }, { revMix, 15 } } } });
    addFactoryScenes ("Blues Drive", {
        { "DRIVE", {} },
        { "CLEAN", { { drvOn, 0 }, { ampGain, 3 }, { ampLevel, 6 } } },
        { "LEAD", { { drvDrive, 5.5f }, { drvVolume, 6 },
                    { dlOn, 1 }, { dlMode, 2 }, { dlTime, 380 }, { dlFeedback, 25 }, { dlMix, 20 } } } });
    addFactoryScenes ("Rock Rhythm", {
        { "RHYTHM", {} },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 3 }, { drvVolume, 6.5f }, { ampMid, 7 },
                    { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 }, { dlDuck, 50 }, { dlHighCut, 5000 },
                    { revOn, 1 }, { revType, 1 }, { revMix, 15 } } },
        { "CLEAN", { { ampGain, 2.5f }, { ampLevel, 6 }, { revOn, 1 }, { revType, 0 }, { revMix, 14 } } },
        { "BIG CHORUS", { { revOn, 1 }, { revType, 0 }, { revMix, 14 }, { revDecay, 1.2f },
                          { dlOn, 1 }, { dlStereo, 2 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 20 }, { dlMix, 14 }, { dlDuck, 70 } } } });
    addFactoryScenes ("Brit Crunch", {
        { "CRUNCH", {} },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 2 }, { drvVolume, 7 },
                    { dlOn, 1 }, { dlMode, 2 }, { dlTime, 360 }, { dlFeedback, 30 }, { dlMix, 20 } } },
        { "CLEAN", { { ampGain, 2.5f }, { ampLevel, 6 } } } });
    addFactoryScenes ("Lead Singing", {
        { "LEAD", {} },
        { "AMBIENT LEAD", { { dlMode, 1 }, { dlStereo, 0 }, { dlDiv, 9 }, { dlFeedback, 45 }, { dlMix, 32 }, { dlDuck, 30 },
                            { revType, 2 }, { revMix, 30 }, { revDecay, 5 }, { revShimmer, 20 } } },
        { "RHYTHM", { { drvDrive, 1.5f }, { drvCharacter, 0 }, { drvVolume, 7 }, { dlOn, 0 }, { revMix, 10 } } },
        { "CLEAN", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { revType, 2 }, { revMix, 25 } } } });

    // ---------------------------------------------------------------- modern metal
    addFactoryScenes ("Modern Rhythm", {
        { "RHYTHM", {} },
        { "LEAD", { { drvDrive, 3 }, { ampMid, 6 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 }, { dlDuck, 50 },
                    { dlHighCut, 5000 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } },
        { "BREAKDOWN", { { inGate, 55 }, { ampBass, 6.5f }, { ampDepth, 7.5f }, { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 55 },
                         { rbTracking, 100 }, { rbMix, 50 } } },
        { "CLEAN", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { inGate, 20 }, { revOn, 1 }, { revType, 2 }, { revMix, 28 }, { revDecay, 3.5f },
                     { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 35 }, { dlMix, 22 } } } });
    addFactoryScenes ("Djent Tight", {
        { "DJENT", {} },
        { "LEAD", { { drvDrive, 3 }, { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 30 }, { dlMix, 18 }, { dlDuck, 60 },
                    { revOn, 1 }, { revType, 2 }, { revMix, 14 }, { revDuck, 60 } } },
        { "AMBIENT", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { inGate, 20 }, { revOn, 1 }, { revType, 7 }, { revMix, 40 }, { revDecay, 6 },
                       { revShimmer, 25 }, { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 28 }, { dlDiffuse, 30 } } } });
    addFactoryScenes ("Deathcore Wall", {
        { "RIFF", {} },
        { "BREAKDOWN", { { rbPrimary, 85 }, { inGate, 58 }, { ampBass, 7 }, { ampDepth, 7.5f } } },
        { "TREM LEAD", { { rbOn, 0 }, { drvDrive, 3 }, { ampMid, 5.5f }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 25 }, { dlMix, 18 },
                         { dlDuck, 60 }, { revOn, 1 }, { revType, 2 }, { revMix, 18 }, { revDuck, 50 } } },
        { "AMBIENT", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { rbOn, 0 }, { inGate, 20 },
                       { revOn, 1 }, { revType, 3 }, { revMix, 40 }, { revDecay, 9 }, { revShimmer, 20 },
                       { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 40 }, { dlMix, 25 } } } });
    addFactoryScenes ("Slam Pit", {
        { "SLAM", {} },
        { "DROP", { { shOn, 1 }, { stingMix, 100 }, { shRaw, 0 }, { rbPrimary, 30 } } },
        { "LEAD", { { rbOn, 0 }, { drvDrive, 3 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 25 }, { dlMix, 18 }, { dlDuck, 60 },
                    { revOn, 1 }, { revType, 1 }, { revMix, 14 } } },
        { "CLEAN", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { rbOn, 0 }, { inGate, 20 }, { revOn, 1 }, { revType, 2 }, { revMix, 30 } } } });
    addFactoryScenes ("Pit Hardcore", {
        { "RIFF", {} },
        { "DISSONANT", { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 1 }, { rbPrimary, 45 }, { rbTracking, 100 }, { rbMix, 50 } } },
        { "FEEDBACK", { { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 95 }, { dlMix, 20 }, { dlDrive, 50 }, { dlLowCut, 200 } } },
        { "BREAKDOWN", { { inGate, 55 }, { ampBass, 6.5f }, { ampMid, 5.5f }, { ampDepth, 7 } } } });
    addFactoryScenes ("Chainsaw Grind", {
        { "GRIND", {} },
        { "SLUDGE", { { geqBands[1], 8 }, { geqBands[2], 9 }, { ampBass, 6.5f }, { revOn, 1 }, { revType, 0 }, { revMix, 14 } } },
        { "FEEDBACK", { { dlOn, 1 }, { dlMode, 1 }, { dlTime, 300 }, { dlFeedback, 100 }, { dlMix, 18 }, { dlDrive, 40 } } },
        { "CLEAN", { { drvOn, 0 }, { geqOn, 0 }, { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 9 }, { inGate, 20 }, { revOn, 1 }, { revType, 5 }, { revMix, 20 } } } });
    addFactoryScenes ("Noise Chaos", {
        { "CHAOS", {} },
        { "MATHY", { { fuzzOn, 0 }, { ampGain, 5 }, { dlMix, 12 }, { dlFeedback, 25 } } },
        { "SQUALL", { { dlFeedback, 110 }, { dlMix, 35 }, { dlDrive, 50 }, { revMix, 25 } } },
        { "SLUDGE", { { fuzz, 80 }, { fuzzVoice, 0 }, { fuzzSag, 70 }, { ampBass, 6.5f }, { dlOn, 0 }, { revType, 3 }, { revMix, 20 }, { revDuck, 60 } } } });
    addFactoryScenes ("Bounce Dive", {
        { "BOUNCE", {} },
        { "GLITCH", withGlitch ({ { flowOn, 1 }, { flowDiv, 0 }, { flowHard, 1 }, { flowAmount, 100 }, { wgMode, 3 }, { wgSlice, 3 },
                                  { wgActions[4], 1 }, { wgActions[7], 2 }, { wgActions[10], 5 }, { wgActions[11], 1 }, { wgActions[15], 4 } }) },
        { "DROP", { { shOn, 1 }, { shiftA, -12 } } },
        { "SQUEAL", { { shOn, 1 }, { shiftA, 12 }, { stingMix, 60 }, { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 45 }, { fuzzGlare, 50 } } } });
    addFactoryScenes ("Glass Djent", {
        { "HEAVY", {} },
        { "AMBIENT", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { rbOn, 0 }, { inGate, 20 }, { revType, 7 }, { revMix, 45 }, { revDecay, 7 },
                       { revShimmer, 30 }, { revDuck, 0 }, { swarmOn, 1 }, { swarmDeep, 1 }, { swarmMix, 30 },
                       { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 40 }, { dlMix, 28 }, { dlDiffuse, 40 } } },
        { "SQUEAL", { { shOn, 1 }, { stingMix, 60 }, { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 40 }, { fuzzGlare, 40 }, { revMix, 18 } } },
        { "GLITCH", withGlitch ({ { flowOn, 1 }, { dlOn, 1 }, { dlMode, 4 }, { dlTime, 400 }, { dlFeedback, 30 }, { dlMix, 30 } }) } });
    addFactoryScenes ("Demon Engine", {
        { "RIP", {} },
        { "CHUG GATE", { { flowOn, 1 }, { wgSteps, 4 }, { wgLevels[0], 100 }, { wgLevels[1], 100 }, { wgLevels[2], 0 }, { wgLevels[3], 100 } } },
        { "SYNTH", { { fuzzCrush, 70 }, { peqB2Freq, 900 }, { peqB2Gain, 9 }, { peqB2Q, 4 }, { swarmOn, 1 }, { swarmRing, 50 }, { swarmMix, 35 } } },
        { "BEAST", { { shOn, 1 }, { shiftA, -12 }, { stingMix, 60 }, { rbPrimary, 90 } } } });
    addFactoryScenes ("Thall Space", {
        { "THALL", {} },
        { "AIR", { { revMix, 45 }, { revDecay, 10 }, { dlMix, 30 }, { dlFeedback, 45 } } },
        { "CLEAN", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { rbOn, 0 }, { inGate, 20 }, { revMix, 45 }, { revDuck, 30 }, { revShimmer, 25 } } },
        { "DRONE", { { revFreeze, 1 } } } });
    addFactoryScenes ("Steel Lead", {
        { "LEAD", {} },
        { "SOLO", { { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 35 }, { dlMix, 22 }, { dlDuck, 50 }, { dlHighCut, 5000 },
                    { revOn, 1 }, { revType, 2 }, { revMix, 18 }, { revDuck, 40 } } },
        { "SHRED", { { dlOn, 1 }, { dlMode, 0 }, { dlStereo, 2 }, { dlSync, 1 }, { dlDiv, 4 }, { dlFeedback, 15 }, { dlMix, 14 }, { dlDuck, 70 } } } });

    // ---------------------------------------------------------------- tricks / ambient
    addFactoryScenes ("Phase Chug", {
        { "PHASE", {} },
        { "RIFF", { { swarmOn, 0 } } },
        { "SLOW SWEEP", { { swarmDiv, 1 }, { swarmFeedback, 40 }, { swarmWave, 0 } } },
        { "VIBRATO", { { swarmMode, 4 }, { swarmDeep, 0 }, { swarmSync, 0 }, { swarmRate, 6 }, { swarmDepth, 45 }, { swarmMix, 100 },
                       { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 } } } });
    addFactoryScenes ("Stutter Riff", {
        { "ROLL", {} },
        { "REVERSE END", { { wgSteps, 4 }, { wgActions[3], 2 }, { wgActions[6], 0 }, { wgActions[7], 0 } } },
        { "TAPE STOP END", { { wgSteps, 4 }, { wgActions[3], 4 }, { wgActions[6], 0 }, { wgActions[7], 0 } } },
        { "SCATTER", { { wgActions[1], 5 }, { wgActions[2], 5 }, { wgActions[4], 5 }, { wgActions[5], 5 }, { wgActions[6], 5 }, { wgActions[7], 5 } } } });
    addFactoryScenes ("Sequenced Filter", {
        { "SEQUENCE", {} },
        { "8THS", { { wgSteps, 8 }, { wgLevels[0], 100 }, { wgLevels[1], 0 }, { wgLevels[2], 100 }, { wgLevels[3], 0 },
                    { wgLevels[4], 100 }, { wgLevels[5], 0 }, { wgLevels[6], 100 }, { wgLevels[7], 0 }, { flowHard, 1 } } },
        { "AUTO-PAN", { { wgMode, 1 }, { flowAmount, 90 } } },
        { "OPEN", { { flowOn, 0 } } } });
    addFactoryScenes ("Warped Tape", {
        { "WARPED", {} },
        { "SEASICK", { { swarmDepth, 60 }, { swarmRate, 1.4f } } },
        { "CLEAN", { { swarmOn, 0 } } },
        { "DREAM", { { revType, 3 }, { revMix, 45 }, { revDecay, 9 }, { revShimmer, 25 } } } });
    addFactoryScenes ("Frozen Pad", {
        { "PAD", {} },
        { "SHIMMER", { { revShimmer, 60 }, { revShimmerPitch, 3 } } },
        { "DARK", { { revShimmerPitch, 4 }, { revTone, 30 }, { swarmRate, 0.15f } } },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Trance Gate", {
        { "8THS", {} },
        { "16THS", { { flowDiv, 4 } } },
        { "FREE", { { flowOn, 0 } } },
        { "BROKEN", withGlitch ({ { flowDiv, 0 } }) } });
    addFactoryScenes ("Reverse Swells", {
        { "SWELLS", {} },
        { "DOUBLE", { { dlMix, 55 } } },
        { "SHIMMER", { { revType, 3 }, { revShimmer, 40 }, { revMix, 50 } } },
        { "TAPE", { { dlMode, 1 }, { dlMod, 40 }, { dlTime, 450 }, { dlMix, 60 } } } });

    addFactoryScenes ("Glass Clean", {
        { "GLASS", {} },
        { "ARPEGGIO", { { dlFeedback, 40 }, { dlMix, 28 } } },
        { "SHIMMER", { { revType, 3 }, { revMix, 40 }, { revDecay, 8 }, { revShimmer, 35 } } },
        { "DRIVE", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { ampGain, 3.5f } } } });

    // ---------------------------------------------------------------- the rest of the playing library gets scenes too (0.2.0)
    auto plus = [] (ValueMap base, const ValueMap& more) { for (const auto& [k, v] : more) base[k] = v; return base; };
    // the library's usual moves: a lead (smooth drive, an echo, a plate), a clean (VELVET, a room), the metal ones
    const ValueMap classicLead { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { dlOn, 1 }, { dlMode, 2 }, { dlSync, 0 },
                                 { dlTime, 360 }, { dlFeedback, 28 }, { dlMix, 20 }, { revOn, 1 }, { revType, 1 }, { revMix, 15 } };
    const ValueMap classicClean { { fuzzOn, 0 }, { drvOn, 0 }, { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 6 }, { inGate, 0 },
                                  { revOn, 1 }, { revType, 0 }, { revMix, 14 } };
    const ValueMap metalLead { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 3 }, { ampMid, 6 }, { dlOn, 1 }, { dlStereo, 0 }, { dlSync, 1 }, { dlDiv, 9 },
                               { dlFeedback, 30 }, { dlMix, 20 }, { dlDuck, 50 }, { dlHighCut, 5000 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } };
    const ValueMap metalClean { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { rbOn, 0 }, { fuzzOn, 0 }, { inGate, 20 },
                                { revOn, 1 }, { revType, 2 }, { revMix, 28 }, { revDecay, 3.5f },
                                { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 35 }, { dlMix, 22 } };
    const ValueMap metalBreakdown { { inGate, 55 }, { ampBass, 6.5f }, { ampDepth, 7.5f }, { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 },
                                    { rbPrimary, 55 }, { rbTracking, 100 }, { rbMix, 50 } };
    const ValueMap ambientWash { { revType, 3 }, { revMix, 38 }, { revDecay, 7 }, { revShimmer, 20 } };

    // classic
    addFactoryScenes ("Sticky Clean", {
        { "CLEAN", {} },
        { "CHORUS", { { swarmMix, 45 }, { swarmDepth, 50 }, { revOn, 1 }, { revType, 2 }, { revMix, 22 }, { revDecay, 3 } } },
        { "ARPEGGIO", { { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 35 }, { dlMix, 26 }, { dlHighCut, 6500 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } },
        { "CRUNCH", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { ampGain, 5 } } } });
    addFactoryScenes ("Shimmer Clean", {
        { "SHIMMER", {} },
        { "PLAIN", { { rbOn, 0 }, { revMix, 22 }, { revDecay, 3 }, { revShimmer, 0 } } },
        { "DARK", { { revShimmerPitch, 4 }, { revTone, 35 } } },
        { "REVERSE", { { dlOn, 1 }, { dlMode, 4 }, { dlStereo, 2 }, { dlTime, 600 }, { dlFeedback, 30 }, { dlMix, 40 } } } });
    addFactoryScenes ("Classic Fuzz Rock", {
        { "RIFF", {} },
        { "LEAD", { { fuzz, 70 }, { dlMode, 1 }, { dlTime, 380 }, { dlFeedback, 30 }, { dlMix, 22 }, { revOn, 1 }, { revType, 1 }, { revMix, 15 } } },
        { "WALL", { { fuzzVoice, 1 }, { fuzz, 75 }, { revOn, 1 }, { revType, 0 }, { revMix, 14 } } },
        { "CLEAN", plus (classicClean, { { dlOn, 0 }, { revType, 5 }, { revMix, 18 } }) } });
    addFactoryScenes ("Stoner Fuzz", {
        { "RIFF", {} },
        { "DOOM", { { fuzzVoice, 0 }, { fuzz, 85 }, { revType, 3 }, { revMix, 25 }, { revDecay, 5 } } },
        { "LEAD", { { dlOn, 1 }, { dlMode, 1 }, { dlTime, 420 }, { dlFeedback, 35 }, { dlMix, 25 } } },
        { "CLEAN", plus (classicClean, { { revType, 5 }, { revMix, 20 } }) } });
    addFactoryScenes ("Brit Doom", {
        { "RIFF", {} },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 2 }, { drvVolume, 7 }, { dlOn, 1 }, { dlMode, 2 }, { dlTime, 450 }, { dlFeedback, 30 }, { dlMix, 22 } } },
        { "CLEAN", plus (classicClean, { { revType, 3 }, { revMix, 30 }, { revDecay, 5 } }) } });
    addFactoryScenes ("Clean Push", {
        { "PUSH", {} },
        { "CLEAN", plus (classicClean, { { ampGain, 3 } }) },
        { "LEAD", plus (classicLead, { { drvDrive, 5 }, { drvVolume, 6.5f } }) } });
    addFactoryScenes ("Smooth Lead", {
        { "LEAD", {} },
        { "AMBIENT LEAD", { { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 45 }, { dlMix, 32 }, { revType, 2 }, { revMix, 30 }, { revDecay, 5 }, { revShimmer, 15 } } },
        { "RHYTHM", { { drvDrive, 3 }, { dlOn, 0 }, { revMix, 10 } } },
        { "CLEAN", plus (classicClean, { { dlOn, 0 }, { revType, 2 }, { revMix, 22 } }) } });
    addFactoryScenes ("Rasp Rhythm", {
        { "RHYTHM", {} },
        { "LEAD", { { drvDrive, 7.5f }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 }, { dlDuck, 50 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } },
        { "CLEAN", plus (classicClean, { { ampGain, 3 } }) } });

    // modern metal
    addFactoryScenes ("Slam Chug", {
        { "CHUG", {} },
        { "BREAKDOWN", plus (metalBreakdown, { { rbPrimary, 70 } }) },
        { "LEAD", plus (metalLead, { { rbOn, 0 } }) },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Sub Octave Metal", {
        { "RIFF", {} },
        { "TIGHT", { { rbOn, 0 } } },
        { "LEAD", plus (metalLead, { { rbOn, 0 } }) },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Hornet Lead", {
        { "LEAD", {} },
        { "AMBIENT LEAD", { { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 28 }, { revOn, 1 }, { revType, 2 }, { revMix, 25 }, { revDecay, 4 } } },
        { "RHYTHM", { { ampGain, 6.5f }, { drvDrive, 1.5f } } },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Wasp Boost", {
        { "RIFF", {} },
        { "BREAKDOWN", metalBreakdown },
        { "LEAD", metalLead },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Sludge Wall", {
        { "WALL", {} },
        { "FUZZ WALL", { { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 60 }, { fuzzScoop, 40 }, { revOn, 1 }, { revType, 3 }, { revMix, 20 }, { revDecay, 5 } } },
        { "LEAD", metalLead },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Gated Chug", {
        { "CHUG", {} },
        { "OPEN ROOM", { { revType, 2 }, { revMix, 22 }, { revDecay, 2.5f } } },
        { "LEAD", plus (metalLead, { { revType, 1 } }) },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Wide Rhythm Echo", {
        { "RHYTHM", {} },
        { "DRY", { { dlOn, 0 } } },
        { "LEAD", plus (metalLead, { { dlStereo, 1 }, { dlFeedback, 35 }, { dlMix, 26 } }) },
        { "CLEAN", metalClean } });

    // delays & spaces
    addFactoryScenes ("Dotted Echo", {
        { "DOTTED", {} },
        { "QUARTER", { { dlDiv, 2 } } },
        { "AMBIENT", plus (ambientWash, { { dlFeedback, 50 }, { dlMix, 40 } }) },
        { "DRIVE", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 } } } });
    addFactoryScenes ("Haunted Lead", {
        { "LEAD", {} },
        { "AMBIENT LEAD", plus (ambientWash, { { dlFeedback, 50 }, { dlMix, 38 } }) },
        { "RHYTHM", { { drvDrive, 2 }, { dlMix, 15 }, { revMix, 10 } } },
        { "CLEAN", metalClean } });
    addFactoryScenes ("Ping-Pong Clean", {
        { "PING-PONG", {} },
        { "EIGHTHS", { { dlDiv, 3 } } },
        { "WASH", { { dlFeedback, 55 }, { revType, 2 }, { revMix, 35 }, { revDecay, 5 } } },
        { "DRIVE", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 } } } });
    addFactoryScenes ("Analog Slap", {
        { "SLAP", {} },
        { "DOUBLE", { { dlTime, 60 }, { dlFeedback, 0 }, { dlMix, 40 }, { dlStereo, 2 } } },
        { "LEAD", { { dlTime, 380 }, { dlFeedback, 30 }, { dlMix, 24 }, { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 } } },
        { "CLEAN", { { ampGain, 2.5f } } } });
    addFactoryScenes ("Tape Echo Dub", {
        { "DUB", {} },
        { "RUNAWAY", { { dlFeedback, 95 }, { dlMix, 45 } } },
        { "WARBLE", { { dlMod, 55 } } },
        { "SHORT", { { dlTime, 220 }, { dlFeedback, 35 } } } });
    addFactoryScenes ("Surf Spring", {
        { "SURF", {} },
        { "DRIP", { { revMix, 60 }, { revDecay, 4 } } },
        { "TREMOLO", { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 3 }, { flowHard, 0 }, { flowAmount, 60 } } },
        { "DRY", { { revMix, 20 }, { dlMix, 12 } } } });
    addFactoryScenes ("Math Echo", {
        { "MATH", {} },
        { "DOTTED", { { dlSync, 1 }, { dlDiv, 9 } } },
        { "QUARTER", { { dlSync, 1 }, { dlDiv, 2 } } },
        { "CLEAN", { { ampChannel, 0 }, { ampGain, 2.5f }, { inGate, 0 } } } });

    // ambient & synth
    addFactoryScenes ("Square Synth Lead", {
        { "LEAD", {} },
        { "OCTAVE UP", { { rbPrimary, 60 } } },
        { "DARK", { { peqLpFreq, 2500 } } },
        { "LONG", { { dlFeedback, 45 }, { dlMix, 30 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4 } } } });
    addFactoryScenes ("Synth Bass", {
        { "BASS", {} },
        { "SUB", { { rbMix, 90 } } },
        { "BRIGHT", { { peqLpFreq, 3000 } } },
        { "GATED 16THS", { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 4 }, { flowHard, 1 }, { flowAmount, 100 } } } });
    addFactoryScenes ("Drone Organ", {
        { "ORGAN", {} },
        { "FIFTH", { { rbSecondary, 0 } } },
        { "DARK", { { rbPitch, -5 }, { revShimmerPitch, 4 }, { revTone, 35 } } },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Lo-Fi Bed", {
        { "BED", {} },
        { "CLOSER", { { dlMix, 22 }, { revMix, 20 } } },
        { "WARBLE", { { dlMod, 85 }, { swarmDepth, 70 } } },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Swarm Cloud", {
        { "CLOUD", {} },
        { "DEEPER", { { swarmDepth, 90 }, { swarmRate, 0.25f } } },
        { "SHIMMER", ambientWash },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Clean Clouds", {
        { "CLOUDS", {} },
        { "SHIMMER", { { revShimmer, 35 } } },
        { "DARK", { { revTone, 30 }, { revShimmerPitch, 4 }, { revShimmer, 25 } } },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Reverse Dream", {
        { "DREAM", {} },
        { "FORWARD", { { dlMode, 0 }, { dlMix, 25 } } },
        { "SHIMMER UP", { { revShimmer, 55 } } },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Angel Shimmer", {
        { "ANGEL", {} },
        { "FIFTH", { { revShimmerPitch, 1 } } },
        { "LOW", { { revShimmerPitch, 4 } } },
        { "FROZEN", { { revFreeze, 1 } } } });
    addFactoryScenes ("Lo-Fi Ghost", {
        { "GHOST", {} },
        { "WARBLE", { { dlMod, 80 } } },
        { "CLOSER", { { dlMix, 20 } } },
        { "FROZEN", { { revFreeze, 1 } } } });

    // ---------------------------------------------------------------- HIVE, with the 0.2.0 tools (scale, QUEEN, SPIRAL, NOTE / SLIDE)
    addFactoryScenes ("Harmony Fifth", {
        { "FIFTH", {} },
        { "TRIAD", { { rbPitch, 4 }, { hvScale, 2 }, { hvQueen, 4 }, { rbSecondary, 45 } } },
        { "OCTAVE", { { rbPitch, 12 }, { rbSecondary, 0 } } },
        { "LEAD", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { dlMix, 26 }, { dlFeedback, 32 } } } });
    addFactoryScenes ("Honey Ladder", {
        { "OCTAVES", {} },
        { "FIFTHS", { { rbPitch, 7 } } },
        { "SCALE RUN", { { rbPitch, 2 }, { hvScale, 2 }, { rbDiv, 4 }, { trChop, 30 } } },
        { "FALLING", { { rbPitch, -12 } } } });
    addFactoryScenes ("Descending Spiral", {
        { "FOURTHS", {} },
        { "MINOR FALL", { { rbPitch, -2 }, { hvScale, 3 } } },
        { "SPIRAL", { { hvSpiral, 1 }, { rbPitch, -4 }, { rbMagic, 82 } } },
        { "ABYSS", { { revType, 3 }, { revMix, 40 }, { revDecay, 8 } } } });
    addFactoryScenes ("Bounce Trill", {
        { "FIFTH", {} },
        { "TRILL", { { rbPitch, 2 }, { hvScale, 2 } } },
        { "MINOR THIRD", { { rbPitch, 3 }, { hvScale, 3 } } },
        { "OCTAVE", { { rbPitch, 12 } } } });
    addFactoryScenes ("Pitch Delay", {
        { "FIFTHS", {} },
        { "MINOR RUN", { { rbPitch, 2 }, { hvScale, 3 }, { rbSync, 1 }, { rbDiv, 3 } } },
        { "SPIRAL", { { hvSpiral, 1 }, { rbPitch, 5 } } },
        { "MELODY", hiveMelody ({ 0, 7, 12, 7, 5, 3, 0, -5 }, { 2, 5 }) } });

    // ---------------------------------------------------------------- 0.2.0
    addFactoryScenes ("Arpeggio Repeats", {
        { "MINOR ARP", {} },
        { "MAJOR ARP", hiveMelody ({ 0, 7, 12, 16, 12, 7, 4, 7 }, { 3, 6 }) },
        { "ALL SLIDES", hiveMelody ({ 0, 7, 12, 15, 12, 7, 3, 7 }, { 0, 1, 2, 3, 4, 5, 6, 7 }) },
        { "OCTAVE JUMPS", hiveMelody ({ 0, 12, 24, 12, 0, -12, 0, 12 }) } });
    addFactoryScenes ("Minor Ladder", {
        { "MINOR", {} },
        { "MAJOR", { { hvScale, 2 } } },
        { "PENTATONIC", { { hvScale, 4 }, { rbPitch, 3 } } },
        { "THIRDS", { { rbPitch, 4 }, { trSteps, 6 }, { rbDiv, 3 } } } });
    addFactoryScenes ("Triad Choir", {
        { "MAJOR", {} },
        { "MINOR", { { hvScale, 3 }, { rbPitch, 3 } } },
        { "POWER", { { rbPitch, 7 }, { hvQueen, 0 }, { rbSecondary, 40 } } },
        { "DARK", { { rbPitch, -5 }, { hvQueen, 6 }, { rbSecondary, 45 }, { revType, 3 }, { revMix, 35 }, { revDecay, 6 }, { revTone, 35 } } } });
    addFactoryScenes ("Barber Pole", {
        { "RISE", {} },
        { "FALL", { { rbPitch, -3 } } },
        { "FAST", { { rbPitch, 7 } } },
        { "BELLS", { { rbDiv, 3 }, { rbPitch, 2 }, { rbMagic, 92 }, { revType, 2 }, { revMix, 35 }, { revDecay, 5 } } } });
    addFactoryScenes ("Shattered Hive", {
        { "SHATTER", {} },
        { "CRUSHED", { { hvCrush, 90 }, { hvGrit, 85 } } },
        { "MELTDOWN", { { hvMangle, 85 }, { rbMagic, 92 } } },
        { "BROKEN CLEAN", { { fuzzOn, 0 }, { ampChannel, 0 }, { ampGain, 3 }, { hvGrit, 35 }, { hvCrush, 15 }, { rbMix, 60 }, { inGate, 20 },
                            { revOn, 1 }, { revType, 2 }, { revMix, 25 }, { revDecay, 3 } } } });
    addFactoryScenes ("Broken Octave", {
        { "BROKEN", {} },
        { "CRUSHED", { { shCrush, 85 }, { shGrit, 75 } } },
        { "WIDE", { { shDetune, 45 }, { shGrit, 30 } } },
        { "CLEAN SHIFT", { { shGrit, 0 }, { shCrush, 0 }, { shDetune, 0 } } } });
    addFactoryScenes ("Loop Layers", {
        { "LAYERS", {} },
        { "SHIMMER", { { revType, 3 }, { revMix, 40 }, { revDecay, 8 }, { revShimmer, 30 } } },
        { "LEAD", { { drvOn, 1 }, { rbOn, 0 }, { dlFeedback, 30 }, { dlMix, 20 }, { revMix, 20 } } } });
}
