#include "PresetManager.h"
#include "../Parameters.h"
#include "../DSP/FlowGate.h"

/*
 * The factory presets. Few on purpose: every one has a job of its own, four named scenes that carry a song
 * (or four takes on its idea), and VENOM / STING wired to something worth stepping on.
 *
 * Values are a starting point dialled offline. Choice indices:
 *   AMP 0 VELVET (clean) / 1 BRIT (crunch) / 2 STEEL (lead);  CAB 0 1x12 / 1 2x12 / 2 4x12 BRIT / 3 4x12 MOD
 *   WASP 0 TIGHT / 1 BOOST / 2 SMOOTH / 3 RASP;  SMOKE circuit 0 JUMBO 1 RUST 2 TORN 3 OCTAVE 4 LOGIC, voice 0 DOWN / 1 MID / 2 UP
 *   CRYPT 0 ROOM 1 PLATE 2 HALL 3 ABYSS 5 SPRING 6 CHAMBER 7 BLOOM 8 REVERSE 9 GATED; shimmer 0 +OCT 1 +5TH 3 +2OCT 4 -OCT
 *   HAUNT mode 0 DIGITAL 1 TAPE 2 ANALOG 4 REVERSE; stereo 0 MONO 1 PING-PONG 2 DUAL
 *   divisions 0 1/1  1 1/2  2 1/4  3 1/8  4 1/16  5 1/32  7 1/8T  9 1/8D  (WINGS: the division is one cycle of its steps)
 *   SWARM mode 0 CHORUS 1 FLANGER 2 PHASER 3 VIBE 4 VIBRATO 5 ROTARY (DEEP = THRU-0 / 8 STAGE / TAPE / FAST)
 *   WINGS mode 0 TREMOLO 1 PAN 2 FILTER 3 STUTTER; actions 1 REPEAT 2 REVERSE 3 HALF 4 STOP 5 SCATTER; slice 2 1/16 3 1/32
 *   AUTO steps: 1 SHIFT A + 2 SHIFT B + 4 VENOM + 8 STING; run 0 ALWAYS 1 PICK 2 HOLD (any footswitch runs it, and does nothing else)
 *
 * Scenes list only what differs from scene A. Levels: presetLevelTrims() and sceneLevelTrims() (tools/amplab).
 * Names and descriptions never mention an artist, a band, a game or a real product.
 */

namespace
{
    using Map = PresetManager::ValueMap;

    Map operator+ (Map base, const Map& more)
    {
        for (const auto& [k, v] : more)
            base[k] = v;
        return base;
    }

    /** HIVE's steps as a melody: a NOTE on every step (every repeat full level), SLIDE on the listed steps only. */
    Map melody (std::initializer_list<int> notes, std::initializer_list<int> slides = {})
    {
        using namespace ParamIDs;
        Map m;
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

    /** WINGS' steps: levels 0..100. */
    Map wings (std::initializer_list<int> levels)
    {
        Map m;
        int k = 0;
        for (int l : levels)
            m[ParamIDs::wgLevels[k++]] = (float) l;
        m[ParamIDs::wgSteps] = (float) k;
        return m;
    }

    /** AUTO: a pattern of footswitch presses. */
    Map autoPattern (int run, int division, std::initializer_list<int> steps)
    {
        using namespace ParamIDs;
        Map m { { atOn, 1 }, { atRun, (float) run }, { atDiv, (float) division } };
        int k = 0;
        for (int s : steps)
            m[atStep[k++]] = (float) s;
        m[atSteps] = (float) k;
        return m;
    }

    /** What a stomp switches on while it is held. */
    juce::String venom (int block) { return ParamIDs::venomBlock[block]; }
    juce::String sting (int block) { return ParamIDs::stingBlock[block]; }
    juce::String slot (int block)  { return Chain::slotIds[block]; }
}

void PresetManager::initialiseFactoryPresets()
{
    using namespace ParamIDs;

    const juce::String venomHive (venomBlock[Chain::pitch]);

    // ==================================================================== building blocks
    // rigs
    const Map steel { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1.2f }, { drvVolume, 7.2f }, { drvBright, 6 }, { drvAttack, 7.5f },
                      { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 6.5f },
                      { ampPresence, 6 }, { ampDepth, 6.5f }, { ampMaster, 6 },
                      { cabOn, 1 }, { cabType, 3 }, { cabMic, 20 }, { cabDist, 10 }, { cabLowCut, 78 }, { inGate, 48 } };
    const Map brit { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 6 }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 6 }, { ampPresence, 6 },
                     { ampDepth, 5 }, { ampMaster, 6 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 22 }, { cabDist, 15 }, { inGate, 35 } };
    const Map velvet { { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampBass, 5 }, { ampMid, 5 }, { ampTreble, 6 }, { ampPresence, 5 },
                       { ampMaster, 5 }, { ampLevel, 8 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 } };
    // a fuzz wants a nearly clean amp behind it
    const Map fuzzBrit = brit + Map { { ampGain, 3 }, { ampLevel, 2 }, { inGate, 30 } };

    // scenes that many heavy presets need, each preset adds its own twist
    const Map toClean { { ampChannel, 0 }, { ampGain, 2.8f }, { ampBass, 4.5f }, { ampMid, 5 }, { ampLevel, 9 }, { drvOn, 0 }, { fuzzOn, 0 }, { rbOn, 0 },
                        { geqOn, 0 }, { inGate, 15 } };
    const Map toLead { { drvDrive, 3 }, { ampMid, 6.3f }, { dlOn, 1 }, { dlMode, 0 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 22 },
                       { dlDuck, 50 }, { dlHighCut, 5000 }, { dlLowCut, 200 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 }, { revDecay, 1.8f } };
    const Map subOctave { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 55 }, { rbTracking, 100 }, { rbMix, 50 } };

    // stomps: the end of a breakdown, and an echo thrown over the last word of a phrase
    const Map tapeStop { { venomOutStop, 1 } }, freezeOut { { stingOutFreeze, 1 } };
    const Map echoThrow { { sting (Chain::haunt), 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 55 }, { dlMix, 38 },
                          { dlHighCut, 4500 }, { dlLowCut, 250 }, { dlTrails, 1 } };

    struct Entry
    {
        const char *name, *category, *description;
        Map values;
        std::vector<std::pair<juce::String, Map>> scenes;
    };

    const char* const heavy = "Heavy rhythm";
    const char* const leads = "Leads";
    const char* const clean = "Clean & crunch";
    const char* const fuzzy = "Fuzz & noise";
    const char* const space = "Ambient & shoegaze";
    const char* const pitchy = "Pitch & glitch";

    const std::vector<Entry> library {
        { "Init", "Start here", "Everything off: the plug-in is transparent. Start here.", {}, {} },

        // ================================================================ heavy rhythm
        { "Modern Rhythm", heavy, "The one to start a heavy song with: TIGHT WASP as a boost in front of STEEL, close to the cap of a modern 4x12, a gate "
                                  "that lets stops be stops. VENOM = tape stop, STING = freeze.",
          Map { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1.5f }, { drvVolume, 7 }, { drvBright, 6 }, { drvAttack, 7 },
                { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 6.5f }, { ampPresence, 6 }, { ampDepth, 6.5f }, { ampMaster, 5.5f },
                { cabOn, 1 }, { cabType, 3 }, { cabMic, 20 }, { cabDist, 10 }, { cabLowCut, 80 }, { inGate, 42 } } + tapeStop + freezeOut,
          { { "RHYTHM", {} },
            { "LEAD", { { drvDrive, 3 }, { ampMid, 6 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 20 }, { dlDuck, 50 },
                        { dlHighCut, 5000 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } },
            { "BREAKDOWN", subOctave + Map { { inGate, 55 }, { ampBass, 6.5f }, { ampDepth, 7.5f } } },
            { "CLEAN", { { ampChannel, 0 }, { ampGain, 2.5f }, { ampLevel, 9 }, { drvOn, 0 }, { inGate, 20 }, { revOn, 1 }, { revType, 2 }, { revMix, 28 }, { revDecay, 3.5f },
                         { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 35 }, { dlMix, 22 } } } } },

        { "Piston", heavy, "Machine-tight syncopation for very low tunings: the lows cut before the amp, less gain than you think, the gate shut hard, all the "
                           "attack in the pick. VENOM drops the riff an octave, STING throws a dotted echo.",
          steel + Map { { ampGain, 4.8f }, { ampBass, 4 }, { ampMid, 6 }, { ampPresence, 7 }, { ampMaster, 6.8f }, { ampDepth, 5.5f }, { drvAttack, 9 }, { drvBright, 7 }, { drvDrive, 0.8f },
                        { drvVolume, 8 }, { cabMic, 12 }, { cabDist, 6 }, { cabLowCut, 98 }, { inGate, 56 },
                        { peqOn, 1 }, { peqB1Freq, 320 }, { peqB1Gain, -4 }, { peqB1Q, 1.2f }, { peqB2Freq, 1600 }, { peqB2Gain, 3 }, { peqB2Q, 0.9f },
                        { shiftA, -12 }, { shiftB, 12 }, { rise, 0 }, { fall, 0 }, { stingMix, 100 }, { linkOct1, 1 } } + echoThrow,
          { { "PISTON", {} },
            { "OFF GRID", wings ({ 100, 0, 100, 100, 0, 100, 100, 0, 100, 0, 100, 100, 0, 100, 0, 0 }) + Map { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 1 }, { flowAmount, 100 } } },
            { "LEAD", toLead + Map { { peqB1Gain, 0 }, { inGate, 40 }, { dlStereo, 1 }, { dlDiv, 3 } } },
            { "GLASS CLEAN", toClean + Map { { peqOn, 0 }, { hnOn, 1 }, { hnSustain, 55 }, { revOn, 1 }, { revType, 7 }, { revMix, 38 }, { revDecay, 5 }, { revShimmer, 20 },
                                             { dlOn, 1 }, { dlStereo, 1 }, { dlMode, 0 }, { dlFeedback, 40 }, { dlMix, 26 } } } } },

        { "Last Breakdown", heavy, "Built around the drop: a sub octave fused under a hard-gated STEEL. Hold VENOM on the last chug and it sinks two octaves; STING "
                                   "stops the tape.",
          steel + subOctave + Map { { ampGain, 7 }, { ampBass, 6.3f }, { ampMid, 4.3f }, { ampDepth, 7.8f }, { inGate, 56 }, { rbPrimary, 45 },
                                    { shiftA, -12 }, { shiftB, -24 }, { rise, 450 }, { fall, 40 }, { stingMix, 100 }, { linkOct2, 1 }, { stingOutStop, 1 }, { outStopTime, 1.2f } },
          { { "RIFF", {} },
            { "BREAKDOWN", { { rbPrimary, 90 }, { ampBass, 7 }, { ampGain, 6.5f }, { inGate, 60 }, { revOn, 1 }, { revType, 9 }, { revMix, 12 }, { revDecay, 0.5f } } },
            { "BLAST", { { rbOn, 0 }, { ampBass, 4.5f }, { ampMid, 5.5f }, { ampDepth, 5 }, { inGate, 45 } } },
            { "INTERLUDE", toClean + Map { { revOn, 1 }, { revType, 3 }, { revMix, 42 }, { revDecay, 9 }, { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 40 }, { dlMix, 25 } } } } },

        { "Two Amp Wall", heavy, "A double-tracked record from one guitar: a cranked BRIT on the left, STEEL a few milliseconds late on the right. "
                                 "VENOM = tape stop, STING = freeze.",
          steel + Map { { ampChannel, 1 }, { ampGain, 7 }, { ampMid, 6.5f }, { ampTreble, 6 }, { ampMaster, 6.5f }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 },
                        { rigDual, 1 }, { rigAPan, -85 }, { rigBPan, 85 }, { rigBDouble, 1 },
                        { ampBChannel, 2 }, { ampBGain, 6.2f }, { ampBBass, 6 }, { ampBMid, 4.8f }, { ampBTreble, 6.5f }, { ampBPresence, 6 }, { ampBDepth, 7 }, { ampBMaster, 6 },
                        { cabBType, 3 }, { cabBMic, 20 }, { cabBDist, 10 }, { cabBLowCut, 78 } } + tapeStop + freezeOut,
          { { "WALL", {} },
            { "FUZZ WALL", { { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzz, 45 }, { fuzzScoop, 0 }, { ampGain, 4.5f }, { ampBGain, 4 } } },
            { "LEAD", toLead + Map { { rigAPan, -30 }, { rigBPan, 30 }, { dlStereo, 2 } } },
            { "WIDE CLEAN", { { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 8 }, { ampBChannel, 0 }, { ampBGain, 3.5f }, { ampBLevel, 8 }, { drvOn, 0 }, { inGate, 15 },
                              { revOn, 1 }, { revType, 2 }, { revMix, 26 }, { revDecay, 3 } } } } },

        { "Buzzsaw", heavy, "The rotten Nordic saw: RASP flat out into a quiet BRIT with the lows and the upper mids of COMB pushed to the wall. Two strings, "
                            "one riff, no mercy. VENOM adds a runaway echo, STING freezes the filth.",
          brit + Map { { drvOn, 1 }, { drvCharacter, 3 }, { drvDrive, 8 }, { drvVolume, 6 }, { drvBright, 6 }, { drvAttack, 4.5f }, { ampGain, 3 }, { inGate, 42 },
                       { geqOn, 1 }, { geqBands[1], 5 }, { geqBands[2], 8 }, { geqBands[3], -2 }, { geqBands[4], -5 }, { geqBands[5], 7 }, { geqBands[6], 8 }, { geqBands[7], 3 },
                       { geqBands[9], -4 }, { geqLevel, -6 }, { venom (Chain::haunt), 1 }, { dlMode, 1 }, { dlTime, 290 }, { dlFeedback, 100 }, { dlMix, 28 }, { dlDrive, 45 } } + freezeOut,
          { { "SAW", {} },
            { "SLUDGE", { { drvDrive, 9 }, { drvAttack, 2 }, { geqBands[1], 8 }, { geqBands[5], 4 }, { geqBands[6], 5 }, { revOn, 1 }, { revType, 0 }, { revMix, 16 } } },
            { "LEAD", { { drvBright, 5 }, { geqBands[4], 0 }, { dlOn, 1 }, { dlFeedback, 35 }, { dlMix, 24 }, { dlTime, 380 }, { dlDrive, 20 }, { revOn, 1 }, { revType, 2 }, { revMix, 18 } } },
            { "GRAVE CLEAN", toClean + Map { { swarmOn, 1 }, { swarmDeep, 1 }, { swarmMix, 35 }, { revOn, 1 }, { revType, 5 }, { revMix, 28 } } } } },

        { "Pit Riff", heavy, "Dry, abrasive and right in front: a cranked BRIT with a tight boost, more upper mids than fizz, so ugly chords stay readable. "
                             "VENOM adds a voice a semitone up, STING = tape stop.",
          brit + Map { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 2.5f }, { drvVolume, 7 }, { drvBright, 6.5f }, { drvAttack, 7 }, { ampGain, 8.3f }, { ampMid, 7 }, { ampPresence, 7 },
                       { ampMaster, 7 }, { cabMic, 12 }, { cabDist, 8 }, { cabLowCut, 72 }, { inGate, 45 },
                       { venomHive, 1 }, { rbRaw, 1 }, { rbPitch, 1 }, { rbPrimary, 65 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 }, { stingOutStop, 1 } },
          { { "RIFF", {} },
            { "TWO STEP", { { ampGain, 6.5f }, { ampBass, 4 }, { inGate, 55 } } },
            { "FEEDBACK", { { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 95 }, { dlMix, 22 }, { dlDrive, 50 }, { dlLowCut, 200 } } },
            { "MOSH", subOctave + Map { { ampBass, 6.5f }, { ampMid, 5.5f }, { ampDepth, 7.5f }, { inGate, 56 } } } } },

        { "Tar Pit", heavy, "Slow, low and wide open: a dark BRIT on its knees with a sagging DOWN fuzz melted into it. Hold the chord, let it bloom. "
                            "VENOM thickens it with a sub octave, STING throws a tape echo.",
          brit + Map { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzzVoice, 0 }, { fuzz, 48 }, { fuzzTone, 38 }, { fuzzScoop, 0 }, { fuzzSag, 75 }, { fuzzBlend, 30 },
                       { ampGain, 7 }, { ampBass, 7 }, { ampMid, 6.5f }, { ampTreble, 4.5f }, { ampPresence, 4.5f }, { ampDepth, 7 }, { cabMic, 45 }, { cabDist, 22 }, { inGate, 25 },
                       { slot (Chain::swarm), 21 }, { venomHive, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 70 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 } } + echoThrow,
          { { "CRAWL", {} },
            { "CRUSH", { { fuzz, 80 }, { fuzzSag, 90 }, { ampGain, 5 }, { revOn, 1 }, { revType, 0 }, { revMix, 16 } } },
            { "PSYCH SOLO", { { fuzzVoice, 1 }, { fuzz, 65 }, { swarmOn, 1 }, { swarmMode, 3 }, { swarmRate, 1.3f }, { swarmDepth, 60 }, { swarmMix, 50 },
                              { dlOn, 1 }, { dlDiv, 2 }, { dlFeedback, 40 }, { dlMix, 26 } } },
            { "CAVE CLEAN", toClean + Map { { revOn, 1 }, { revType, 3 }, { revMix, 38 }, { revDecay, 6 }, { revTone, 35 } } } } },

        { "Assembly Line", heavy, "Industrial rhythm you do not have to play: WINGS cuts held chords into machine sixteenths, the fuzz is crushed like an old sampler. "
                                  "Works to the host's tempo. VENOM = tape stop, STING rolls the last thirty-second.",
          steel + wings ({ 100, 0, 100, 100 }) + Map { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzzVoice, 0 }, { fuzz, 60 }, { fuzzCrush, 45 }, { fuzzScoop, 20 }, { drvOn, 0 }, { ampGain, 3 },
                        { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 2 }, { flowHard, 1 }, { flowAmount, 100 }, { wgSlice, 3 }, { stingWgHold, 1 },
                        { peqOn, 1 }, { peqB1Freq, 110 }, { peqB1Gain, 4 }, { peqB2Freq, 2400 }, { peqB2Gain, 4 }, { peqB2Q, 1.5f } } + tapeStop,
          { { "MACHINE", {} },
            { "HAMMER", wings ({ 100, 100, 0, 100, 0, 0, 100, 0 }) + Map { { flowDiv, 1 }, { shOn, 1 }, { shiftA, -12 }, { stingMix, 50 } } },
            { "SYNTH LINE", wings ({ 100, 30, 70, 20, 100, 40, 85, 0 }) + Map { { wgMode, 2 }, { flowDiv, 1 }, { flowHard, 0 }, { fuzzCircuit, 4 }, { fuzzVoice, 1 }, { fuzzCrush, 20 } } },
            { "HOLD", { { flowOn, 0 }, { revOn, 1 }, { revType, 2 }, { revMix, 24 }, { revDecay, 4 }, { revDuck, 40 } } } } },

        { "Cold Tremolo", heavy, "Freezing tremolo-picked walls: a thin, bright BRIT with the bass taken out and a long icy HALL that turns fast picking into one "
                                 "sheet of sound. VENOM adds the fifth above, STING freezes the blizzard.",
          brit + Map { { drvOn, 1 }, { drvCharacter, 3 }, { drvDrive, 4 }, { drvVolume, 6.5f }, { drvBright, 7.5f }, { drvAttack, 6 }, { ampGain, 7.5f }, { ampBass, 3 }, { ampMid, 5 }, { ampTreble, 7.5f },
                       { ampPresence, 7.5f }, { cabMic, 8 }, { cabDist, 25 }, { cabLowCut, 130 }, { inGate, 25 }, { revOn, 1 }, { revType, 2 }, { revMix, 32 }, { revDecay, 4.5f }, { revTone, 65 }, { revLowCut, 300 },
                       { venomHive, 1 }, { rbRaw, 0 }, { rbPitch, 7 }, { rbPrimary, 55 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 }, { slot (Chain::pitch), 21 } } + freezeOut,
          { { "BLIZZARD", {} },
            { "MARCH", { { ampBass, 5.5f }, { cabLowCut, 80 }, { revMix, 14 }, { inGate, 42 } } },
            { "NORTH LEAD", { { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 40 }, { dlMix, 28 }, { revDecay, 7 }, { ampMid, 6.5f } } },
            { "FROST CLEAN", toClean + Map { { swarmOn, 1 }, { swarmMix, 45 }, { swarmDeep, 1 }, { revMix, 45 }, { revDecay, 8 } } } } },

        { "Hard Rock Stack", heavy, "A loud BRIT and nothing in the way: open chords, big riffs, a guitar volume that works. VENOM kicks in a boost for the solo, "
                                    "STING throws an echo.",
          brit + Map { { ampGain, 6.8f }, { ampMaster, 7.5f }, { ampTreble, 6.3f }, { inGate, 20 }, { revOn, 1 }, { revType, 0 }, { revMix, 9 }, { revDecay, 0.7f },
                       { venom (Chain::drive), 1 }, { drvCharacter, 1 }, { drvDrive, 5 }, { drvVolume, 6.5f } } + echoThrow,
          { { "RIFF", {} },
            { "VERSE", { { ampGain, 3.8f }, { revMix, 14 } } },
            { "SOLO", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { dlOn, 1 }, { dlMode, 2 }, { dlSync, 0 }, { dlTime, 370 }, { dlFeedback, 28 }, { dlMix, 20 } } },
            { "JET", { { swarmOn, 1 }, { swarmMode, 1 }, { swarmDeep, 1 }, { swarmSync, 1 }, { swarmDiv, 1 }, { swarmDepth, 75 }, { swarmManual, 35 }, { swarmMix, 50 } } } } },

        // ================================================================ leads
        { "Endless Sustain", leads, "A lead that does not let go: HONEY evens the note out, SMOOTH WASP rounds the attack, STEEL keeps it burning, a ducked echo fills the "
                                    "gaps. VENOM jumps an octave, STING freezes the note.",
          steel + toLead + Map { { hnOn, 1 }, { hnSustain, 60 }, { hnAttack, 45 }, { hnBlend, 80 }, { drvCharacter, 2 }, { drvDrive, 4.5f }, { drvVolume, 6 }, { drvAttack, 4 }, { drvBright, 5 },
                                 { ampMid, 7 }, { ampTreble, 5.5f }, { cabMic, 35 }, { inGate, 25 }, { dlStereo, 1 }, { dlDiv, 2 }, { shiftA, 12 }, { rise, 90 }, { fall, 60 }, { stingMix, 100 }, { linkOct1, 1 } } + freezeOut,
          { { "LEAD", {} },
            { "TAPPING", { { hnSustain, 75 }, { dlMode, 0 }, { dlStereo, 2 }, { dlDiv, 4 }, { dlFeedback, 15 }, { dlMix, 16 }, { revMix, 10 } } },
            { "FAR LEAD", { { dlMode, 1 }, { dlDiv, 9 }, { dlFeedback, 48 }, { dlMix, 34 }, { revType, 2 }, { revMix, 32 }, { revDecay, 5 } } },
            { "RHYTHM", { { hnOn, 0 }, { drvCharacter, 0 }, { drvDrive, 1.5f }, { drvVolume, 7 }, { ampMid, 5 }, { dlOn, 0 }, { revMix, 6 }, { inGate, 45 } } } } },

        { "Twin Guitars", leads, "The second guitarist: a harmony follows your line, made after the cabinet, so both voices stay clear. "
                                 "VENOM adds the octave on top while held, STING throws an echo.",
          steel + Map { { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { ampGain, 5 }, { ampMid, 7 }, { ampTreble, 5.8f }, { cabMic, 30 }, { inGate, 30 },
                        { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 4 }, { hvScale, 3 }, { rbPrimary, 85 }, { rbTracking, 100 }, { rbTone, 65 }, { rbMix, 50 }, { rbMagic, 0 }, { rbDetune, 4 },
                        { slot (Chain::pitch), 27 }, { shiftA, 12 }, { stingMix, 45 }, { rise, 0 }, { fall, 0 }, { linkOct1, 1 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } + echoThrow,
          { { "THIRDS", {} },
            { "FIFTHS", { { rbPitch, 7 }, { hvScale, 0 } } },
            { "FOURTH BELOW", { { rbPitch, -5 }, { hvScale, 0 } } },
            { "THREE VOICES", { { rbPitch, 4 }, { rbSecondary, 60 }, { hvQueen, 4 }, { rbPrimary, 70 } } } } },

        { "Cocked Filter", leads, "A pedal stuck halfway down: one loud, nasal peak that makes a simple line speak. VENOM opens it up, STING freezes the note.",
          brit + Map { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6.5f }, { ampGain, 7 }, { inGate, 30 },
                       { peqOn, 1 }, { peqB1Freq, 180 }, { peqB1Gain, -8 }, { peqB1Q, 0.7f }, { peqB2Freq, 950 }, { peqB2Gain, 13 }, { peqB2Q, 2.8f }, { peqB3Freq, 4200 }, { peqB3Gain, -7 }, { peqB3Q, 0.7f },
                       { slot (Chain::carve), 21 }, { venom (Chain::carve), 2 }, { revOn, 1 }, { revType, 0 }, { revMix, 14 } } + freezeOut,
          { { "NASAL", {} },
            { "THROAT", { { peqB2Freq, 520 }, { peqB2Gain, 14 } } },
            { "SCREECH", { { peqB2Freq, 2100 }, { peqB2Gain, 12 }, { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzz, 55 } } },
            { "TALKING", wings ({ 20, 60, 100, 60, 30, 90, 50, 70 }) + Map { { flowOn, 1 }, { wgMode, 2 }, { flowSync, 1 }, { flowDiv, 1 }, { flowHard, 0 }, { flowAmount, 85 } } } } },

        { "Lonely Tower", leads, "One guitar in a huge empty place: a smooth, half-broken amp, a dark tape echo and an ABYSS that opens only between the phrases. "
                                 "VENOM holds the echo going round, STING freezes the horizon.",
          velvet + Map { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5.5f }, { drvVolume, 6.5f }, { drvBright, 4.5f }, { ampGain, 5 }, { ampMid, 6.5f }, { ampLevel, 4 },
                         { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 45 }, { dlMix, 32 }, { dlMod, 30 }, { dlHighCut, 3800 }, { dlLowCut, 200 },
                         { revOn, 1 }, { revType, 3 }, { revMix, 36 }, { revDecay, 8 }, { revDuck, 55 }, { revLowCut, 250 },
                         { venomDlHold, 1 } } + freezeOut,
          { { "TOWER", {} },
            { "SHIMMER", { { revShimmer, 40 }, { revDuck, 30 } } },
            { "BACKWARDS", { { dlMode, 4 }, { dlSync, 0 }, { dlTime, 700 }, { dlMix, 55 }, { dlFeedback, 25 } } },
            { "CLOSE", { { revType, 0 }, { revMix, 18 }, { revDecay, 1 }, { revDuck, 0 }, { dlMix, 14 }, { dlFeedback, 20 } } } } },

        // ================================================================ clean & crunch
        { "Wide Clean", clean, "The big clean for a chorus or an intro: HONEY keeps the chords even, a slow SWARM spreads them, a PLATE holds them up. "
                               "VENOM = a push into breakup, STING = freeze.",
          velvet + Map { { hnOn, 1 }, { hnSustain, 45 }, { hnBlend, 75 }, { ampTreble, 6.5f }, { swarmOn, 1 }, { swarmRate, 0.5f }, { swarmDepth, 45 }, { swarmMix, 38 }, { swarmWidth, 100 },
                         { revOn, 1 }, { revType, 1 }, { revMix, 20 }, { revDecay, 2.4f }, { venom (Chain::drive), 1 }, { drvCharacter, 1 }, { drvDrive, 6 }, { drvVolume, 5.2f } } + freezeOut,
          { { "VERSE", {} },
            { "CHORUS", { { swarmDeep, 1 }, { swarmMix, 52 }, { revType, 2 }, { revMix, 30 }, { revDecay, 3.8f } } },
            { "ARPEGGIO", { { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 32 }, { dlHighCut, 7000 }, { swarmMix, 22 } } },
            { "GLASS", { { swarmOn, 0 }, { ampTreble, 7.5f }, { ampBass, 3.5f }, { ampPresence, 7 }, { revType, 6 }, { revMix, 18 } } } } },

        { "On the Edge", clean, "An amp exactly where it starts to give: play softly and it is clean, dig in and it barks. VENOM = a boost over the edge, "
                                "STING throws a tape echo.",
          velvet + Map { { ampGain, 5.8f }, { ampMid, 5.8f }, { ampMaster, 6.5f }, { ampLevel, 5 }, { cabType, 0 }, { cabMic, 25 }, { cabDist, 20 }, { revOn, 1 }, { revType, 5 }, { revMix, 15 },
                         { venom (Chain::drive), 1 }, { drvCharacter, 1 }, { drvDrive, 7 }, { drvVolume, 6 } } + echoThrow,
          { { "EDGE", {} },
            { "BARK", { { ampChannel, 1 }, { ampGain, 4.8f }, { ampLevel, 0 }, { ampTreble, 6.5f } } },
            { "TREMOLO", wings ({ 100, 70, 35, 70 }) + Map { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 3 }, { flowHard, 0 }, { flowAmount, 80 }, { revMix, 24 } } },
            { "SOLO", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { dlOn, 1 }, { dlSync, 0 }, { dlTime, 340 }, { dlFeedback, 30 }, { dlMix, 20 } } } } },

        { "Snap Funk", clean, "Sixteenths with a snap: a hard-working HONEY, the mud cut, the mids pushed. VENOM = a fast phaser, STING = a slap echo while held.",
          velvet + Map { { hnOn, 1 }, { hnSustain, 65 }, { hnAttack, 60 }, { hnLevel, 2 }, { ampBass, 3 }, { ampMid, 6.5f }, { ampTreble, 7 }, { ampPresence, 6.5f }, { cabMic, 5 },
                         { geqOn, 1 }, { geqBands[2], -3 }, { geqBands[3], -2 }, { geqBands[5], 2 }, { geqBands[6], 3 }, { revOn, 1 }, { revType, 0 }, { revMix, 9 }, { revDecay, 0.5f },
                         { venom (Chain::swarm), 1 }, { swarmMode, 2 }, { swarmRate, 1.1f }, { swarmDepth, 65 }, { swarmFeedback, 35 }, { swarmMix, 50 },
                         { sting (Chain::haunt), 1 }, { dlMode, 2 }, { dlTime, 110 }, { dlFeedback, 15 }, { dlMix, 35 } },
          { { "CHOPS", {} },
            { "QUACK", wings ({ 100, 25, 70, 15, 90, 40, 60, 20 }) + Map { { flowOn, 1 }, { wgMode, 2 }, { flowSync, 1 }, { flowDiv, 1 }, { flowHard, 0 }, { flowAmount, 75 } } },
            { "OCTAVE LINE", { { shOn, 1 }, { shiftA, -12 }, { stingMix, 45 }, { rise, 0 } } },
            { "DIRTY LEAD", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6.5f }, { ampGain, 5 }, { dlOn, 1 }, { dlTime, 330 }, { dlFeedback, 28 }, { dlMix, 20 } } } } },

        { "Lamp Lit Blues", clean, "Late-night blues: a small amp breathing through a slow, lopsided VIBE and a dripping SPRING. VENOM spins the rotary speaker up, STING throws an echo.",
          velvet + Map { { ampGain, 5 }, { ampMid, 6.5f }, { ampTreble, 5.5f }, { ampLevel, 5 }, { cabType, 0 }, { cabMic, 30 }, { swarmOn, 1 }, { swarmMode, 3 }, { swarmRate, 1.4f }, { swarmDepth, 65 }, { swarmMix, 50 },
                         { swarmWidth, 40 }, { venomSwDeep, 1 }, { revOn, 1 }, { revType, 5 }, { revMix, 20 }, { revDecay, 2.2f } } + echoThrow,
          { { "VIBE", {} },
            { "BURN", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5.5f }, { drvVolume, 6 } } },
            { "ORGAN SPEAKER", { { swarmMode, 5 }, { swarmMix, 100 }, { swarmDepth, 70 }, { swarmManual, 55 }, { swarmWidth, 85 }, { revType, 0 }, { revMix, 14 } } },
            { "PLAIN", { { swarmOn, 0 }, { ampGain, 4 } } } } },

        { "Drip Tank", clean, "Reverb you can hear the springs in: bright, bouncy, wet. Mute with the palm and let it drip. VENOM = deep tremolo, STING = freeze.",
          velvet + wings ({ 100, 75, 40, 75 }) + Map { { ampBass, 4 }, { ampTreble, 7.5f }, { ampPresence, 6.5f }, { cabMic, 5 }, { hnOn, 1 }, { hnSustain, 35 }, { revOn, 1 }, { revType, 5 }, { revMix, 46 }, { revDecay, 3.2f }, { revTone, 65 },
                         { venom (Chain::wings), 1 }, { flowSync, 1 }, { flowDiv, 3 }, { flowHard, 0 }, { flowAmount, 85 } } + freezeOut,
          { { "DRIP", {} },
            { "SLAPBACK", { { revMix, 20 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 120 }, { dlFeedback, 12 }, { dlMix, 38 } } },
            { "SPY THEME", { { ampGain, 5 }, { ampBass, 6 }, { swarmOn, 1 }, { swarmMode, 4 }, { swarmRate, 5 }, { swarmDepth, 25 }, { swarmMix, 100 } } },
            { "WIPEOUT", { { drvOn, 1 }, { drvCharacter, 1 }, { drvDrive, 7 }, { drvVolume, 7 }, { ampGain, 5.5f }, { revMix, 38 } } } } },

        { "Twang Slap", clean, "Roots, not nostalgia: a squeezed bright clean with one short tape slap glued to it. VENOM = the drive, STING = tremolo while held.",
          velvet + wings ({ 100, 60, 20, 60 }) + Map { { hnOn, 1 }, { hnSustain, 60 }, { hnAttack, 70 }, { ampGain, 4 }, { ampBass, 4 }, { ampTreble, 7 }, { cabType, 0 }, { cabMic, 12 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 135 }, { dlFeedback, 8 }, { dlMix, 32 }, { dlHighCut, 5500 },
                         { venom (Chain::drive), 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6.5f }, { sting (Chain::wings), 1 }, { flowSync, 0 }, { flowSpeed, 5.5f }, { flowHard, 0 }, { flowAmount, 75 } },
          { { "TWANG", {} },
            { "BARITONE", { { shOn, 1 }, { shiftA, -12 }, { stingMix, 100 }, { rise, 0 }, { ampBass, 5 }, { ampTreble, 7.5f } } },
            { "TRUCK STOP", { { ampChannel, 1 }, { ampGain, 5 }, { ampLevel, 0 }, { ampMid, 6.5f } } },
            { "PEDAL SWELL", { { dlTime, 420 }, { dlFeedback, 40 }, { dlMix, 40 }, { revOn, 1 }, { revType, 2 }, { revMix, 38 }, { revDecay, 5 }, { hnAttack, 5 }, { hnSustain, 85 } } } } },

        { "Jangle and Dirt", clean, "Two small amps for one song: a chiming clean on the left, a BRIT with hair on the right - a verse that is already wide, a chorus that needs one stomp. "
                                    "VENOM = a RUST fuzz into both, STING throws an echo.",
          velvet + Map { { rigDual, 1 }, { rigAPan, -65 }, { rigBPan, 65 }, { ampTreble, 7 }, { hnOn, 1 }, { hnSustain, 50 }, { hnBlend, 70 }, { inGate, 15 },
                         { ampBChannel, 1 }, { ampBGain, 4.2f }, { ampBBass, 5 }, { ampBMid, 6.5f }, { ampBTreble, 6 }, { ampBPresence, 6 }, { ampBMaster, 6 }, { cabBType, 2 }, { cabBMic, 25 }, { cabBDist, 15 },
                         { venom (Chain::smoke), 1 }, { fuzzCircuit, 1 }, { fuzz, 55 }, { fuzzScoop, 0 }, { revOn, 1 }, { revType, 0 }, { revMix, 14 } } + echoThrow,
          { { "JANGLE", {} },
            { "CHORUS DRIVE", { { ampChannel, 1 }, { ampGain, 5.5f }, { ampLevel, 0 }, { ampBGain, 6.5f }, { hnOn, 0 } } },
            { "NOISY SOLO", { { fuzzOn, 1 }, { fuzz, 65 }, { ampChannel, 1 }, { ampGain, 4 }, { ampLevel, 0 }, { rigAPan, -30 }, { rigBPan, 30 } } },
            { "DREAMY", { { swarmOn, 1 }, { swarmMix, 40 }, { revType, 2 }, { revMix, 32 }, { revDecay, 4 }, { ampBGain, 3 } } } } },

        { "Math Room", clean, "Tapping and odd meters: every note as loud as the last one, and a crisp repeat that turns four notes into eight. "
                              "VENOM holds the echo as a loop, STING stutters the last sixteenth.",
          velvet + Map { { hnOn, 1 }, { hnSustain, 78 }, { hnAttack, 30 }, { hnLevel, 2 }, { ampGain, 4.2f }, { ampMid, 6.5f }, { ampTreble, 7 }, { dlOn, 1 }, { dlMode, 0 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 18 }, { dlMix, 44 },
                         { revOn, 1 }, { revType, 0 }, { revMix, 14 }, { revDecay, 0.8f }, { slot (Chain::pitch), 27 }, { venomDlHold, 1 }, { flowSync, 1 }, { wgMode, 3 }, { wgSlice, 2 }, { stingWgHold, 1 }, { sting (Chain::wings), 1 } },
          { { "MATH", {} },
            { "PING PONG", { { dlStereo, 1 }, { dlDiv, 3 }, { dlFeedback, 35 } } },
            { "CRUNCH", { { ampChannel, 1 }, { ampGain, 5 }, { ampLevel, 0 }, { dlMix, 28 }, { inGate, 28 } } },
            { "OCTAVE BELLS", { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 60 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 } } } } },

        // ================================================================ fuzz & noise
        { "Jumbo Wall", fuzzy, "The big one: three diode stages, scooped, endless. Play barre chords and stand back. VENOM fills the mids for a solo, STING = freeze.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzzVoice, 1 }, { fuzz, 82 }, { fuzzTone, 50 }, { fuzzScoop, 70 }, { fuzzSag, 50 }, { ampBass, 6 }, { cabType, 3 },
                           { venom (Chain::carve), 1 }, { peqB2Freq, 800 }, { peqB2Gain, 9 }, { peqB2Q, 0.7f }, { slot (Chain::carve), 21 } } + freezeOut,
          { { "WALL", {} },
            { "QUIET VERSE", { { fuzzOn, 0 }, { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 8 }, { swarmOn, 1 }, { swarmMix, 35 }, { revOn, 1 }, { revType, 0 }, { revMix, 16 } } },
            { "SOLO", { { fuzzScoop, 15 }, { fuzz, 88 }, { dlOn, 1 }, { dlMode, 2 }, { dlTime, 400 }, { dlFeedback, 32 }, { dlMix, 24 } } },
            { "OUTRO", { { fuzzSag, 85 }, { swarmOn, 1 }, { swarmDeep, 1 }, { swarmMix, 45 }, { revOn, 1 }, { revType, 2 }, { revMix, 34 }, { revDecay, 5 }, { fuzzHowl, 35 } } } } },

        { "Rust Bucket", fuzzy, "RUST, the leaky one: warm, vocal, alive. Pick softly or roll the guitar's volume back and it cleans up. VENOM = a slow VIBE after it, STING throws a tape echo.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzzVoice, 1 }, { fuzz, 60 }, { fuzzTone, 55 }, { fuzzScoop, 5 }, { fuzzSag, 50 }, { cabType, 1 }, { inGate, 18 }, { revOn, 1 }, { revType, 0 }, { revMix, 12 },
                           { venom (Chain::swarm), 1 }, { swarmMode, 3 }, { swarmRate, 1.6f }, { swarmDepth, 70 }, { swarmMix, 50 }, { slot (Chain::swarm), 21 } } + echoThrow,
          { { "RIFF", {} },
            { "SOFT HANDS", { { fuzz, 25 }, { fuzzTone, 60 } } },
            { "LEAD", { { fuzz, 80 }, { ampMid, 7 }, { dlOn, 1 }, { dlSync, 0 }, { dlTime, 380 }, { dlFeedback, 32 }, { dlMix, 24 } } },
            { "GROAN", { { fuzz, 75 }, { fuzzSag, 85 }, { fuzzHowl, 45 }, { fuzzVoice, 0 } } } } },

        { "Torn Speaker", fuzzy, "TORN: a starved fuzz that chokes on every hard pick and rips itself open again. The harder you hit, the worse it gets - SAG is how badly. "
                                 "VENOM = a sub octave, STING = tape stop.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 2 }, { fuzzVoice, 1 }, { fuzz, 62 }, { fuzzTone, 50 }, { fuzzScoop, 12 }, { fuzzSag, 80 }, { fuzzGate, 15 },
                           { venomHive, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 80 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 }, { stingOutStop, 1 } },
          { { "TORN", {} },
            { "DYING", { { fuzzGate, 45 }, { fuzzTone, 40 }, { fuzzSag, 95 } } },
            { "TWO CONES", { { fuzzBlend, 45 }, { swarmOn, 1 }, { swarmMix, 35 }, { swarmRate, 0.3f } } },
            { "RADIO", { { fuzzCrush, 35 }, { peqOn, 1 }, { peqHpFreq, 350 }, { peqLpFreq, 3200 }, { peqB2Freq, 1300 }, { peqB2Gain, 6 } } } } },

        { "Octave Rip", fuzzy, "OCTAVE: single notes up the neck jump an octave and scream, two notes at once ring like a broken bell. VENOM = an octave down under it, STING = freeze.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 3 }, { fuzzVoice, 2 }, { fuzz, 65 }, { fuzzTone, 48 }, { fuzzScoop, 8 }, { fuzzGlare, 35 }, { revOn, 1 }, { revType, 5 }, { revMix, 18 },
                           { shiftA, -12 }, { stingMix, 60 }, { rise, 0 }, { fall, 0 }, { linkOct1, 1 } } + freezeOut,
          { { "RIP", {} },
            { "BELL", { { fuzz, 35 }, { fuzzTone, 60 }, { fuzzGlare, 0 }, { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 6 }, { swarmOn, 1 }, { swarmRing, 45 }, { swarmMix, 35 }, { revType, 2 }, { revMix, 30 } } },
            { "SOLO", { { fuzzVoice, 1 }, { fuzz, 80 }, { ampMid, 7 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 360 }, { dlFeedback, 34 }, { dlMix, 26 } } },
            { "TWO BELOW", { { shOn, 1 }, { shiftA, -24 }, { stingMix, 65 }, { fuzzVoice, 0 } } } } },

        { "Dead Logic", fuzzy, "LOGIC: the guitar as a square wave with an octave under it, one note at a time - play two and it argues with itself. "
                               "VENOM = the octave below, STING = tape stop.",
          velvet + Map { { fuzzOn, 1 }, { fuzzCircuit, 4 }, { fuzzVoice, 1 }, { fuzz, 60 }, { fuzzTone, 42 }, { fuzzScoop, 10 }, { inGate, 38 }, { ampLevel, 0 }, { cabType, 3 },
                           { shiftA, 12 }, { shiftB, -12 }, { rise, 0 }, { fall, 0 }, { stingMix, 100 }, { linkOct2, 1 }, { stingOutStop, 1 }, { dlOn, 1 }, { dlMode, 2 }, { dlTime, 240 }, { dlFeedback, 25 }, { dlMix, 16 } },
          { { "MONO", {} },
            { "SUB BASS", { { fuzz, 95 }, { fuzzTone, 10 }, { peqOn, 1 }, { peqLpFreq, 900 }, { dlOn, 0 } } },
            { "ARCADE", autoPattern (1, 5, { 1, 0, 1, 2, 1, 0, 2, 1 }) + Map { { fuzzCrush, 65 }, { fuzzTone, 65 }, { cabOn, 0 }, { peqOn, 1 }, { peqLpFreq, 6000 }, { dlFeedback, 40 } } },
            { "SEQUENCE", wings ({ 100, 20, 60, 10, 80, 30, 100, 0, 50, 90, 20, 70, 100, 10, 40, 80 }) + Map { { flowOn, 1 }, { wgMode, 2 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 0 }, { flowAmount, 95 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 26 } } } } },

        { "Procession", fuzzy, "Doom at walking pace: a DOWN fuzz that sags under its own weight, a dark ABYSS with an octave below in its tail, ducked so the riff stays in front. "
                               "VENOM = a sub octave, STING = freeze.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzzVoice, 0 }, { fuzz, 85 }, { fuzzTone, 34 }, { fuzzScoop, 12 }, { fuzzBlend, 20 }, { fuzzSag, 82 }, { ampBass, 6 }, { ampGain, 4 }, { cabMic, 42 }, { cabDist, 20 },
                           { revOn, 1 }, { revType, 3 }, { revMix, 24 }, { revDecay, 6 }, { revTone, 35 }, { revDuck, 55 }, { revLowCut, 200 }, { revShimmer, 25 }, { revShimmerPitch, 4 },
                           { venomHive, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 70 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 } } + freezeOut,
          { { "PROCESSION", {} },
            { "DRY RIFF", { { revOn, 0 }, { fuzz, 70 } } },
            { "MOURNING LEAD", { { fuzzVoice, 1 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 520 }, { dlFeedback, 42 }, { dlMix, 30 }, { revShimmer, 0 }, { revMix, 32 } } },
            { "TOLLING CLEAN", toClean + Map { { swarmOn, 1 }, { swarmRing, 25 }, { swarmMix, 30 }, { revMix, 45 }, { revDecay, 11 }, { revDuck, 0 } } } } },

        { "Howling Hive", fuzzy, "Let go of the strings and hold any footswitch: SMOKE feeds on itself (HOWL) and AUTO bends it with SHIFT A and B - a siren that plays itself. "
                                 "Play into it and the note takes over. Let go: a tight BRIT.",
          brit + autoPattern (2, 4, { 8, 9, 8, 10, 9, 9, 10, 8 }) + Map { { fuzzCircuit, 1 }, { fuzzVoice, 1 }, { fuzz, 70 }, { fuzzTone, 40 }, { fuzzScoop, 15 }, { fuzzSag, 60 }, { fuzzHowl, 60 }, { sting (Chain::smoke), 1 },
                 { shiftA, 12 }, { shiftB, -12 }, { rise, 45 }, { fall, 30 }, { stingMix, 100 }, { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 2 }, { drvVolume, 6.5f },
                 { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 4 }, { dlFeedback, 35 }, { dlMix, 16 }, { dlDuck, 50 } },
          { { "SIREN", {} },
            { "LOW GROAN", { { fuzz, 40 }, { shiftA, -5 }, { atDiv, 3 }, { rise, 180 }, { fuzzCircuit, 0 } } },
            { "PANIC", { { fuzzCircuit, 3 }, { atDiv, 5 }, { panic, 35 }, { chaos, 25 }, { rise, 0 } } },
            { "ALWAYS ON", { { fuzzOn, 1 }, { atOn, 0 }, { fuzzHowl, 45 } } } } },

        { "Static Wall", fuzzy, "Panic chords and everything falling over: a fuzz into a cranked BRIT and a dirty echo on the edge of running away. "
                                "VENOM pushes it over the edge, STING = freeze.",
          brit + Map { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzzVoice, 2 }, { fuzz, 48 }, { fuzzTone, 55 }, { fuzzScoop, 5 }, { fuzzBlend, 25 }, { ampGain, 7 }, { inGate, 38 },
                       { dlOn, 1 }, { dlMode, 2 }, { dlTime, 230 }, { dlFeedback, 55 }, { dlMix, 22 }, { dlMod, 30 }, { dlDrive, 30 }, { venomDlHold, 1 },
                       { revOn, 1 }, { revType, 0 }, { revMix, 12 }, { revDecay, 1 } } + freezeOut,
          { { "STATIC", {} },
            { "ANGULAR", { { fuzzOn, 0 }, { ampGain, 5 }, { dlMix, 10 }, { dlFeedback, 20 } } },
            { "SQUALL", { { dlFeedback, 108 }, { dlMix, 38 }, { dlDrive, 55 }, { revMix, 25 } } },
            { "WRONG PITCH", { { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, 0.6f }, { rbPrimary, 80 }, { rbTracking, 100 }, { rbMix, 50 }, { hvMangle, 45 }, { rbMagic, 0 } } } } },

        { "Velcro Riff", fuzzy, "A fuzz with a dying battery: the note rips, spits and shuts like velcro; the clean under it keeps the low string solid. Great with a bass-like riff. "
                                "VENOM = octave up, STING = tape stop.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzzVoice, 1 }, { fuzz, 88 }, { fuzzTone, 60 }, { fuzzScoop, 20 }, { fuzzGate, 72 }, { fuzzSag, 25 }, { fuzzBlend, 38 }, { inGate, 40 },
                           { shiftA, 12 }, { stingMix, 60 }, { rise, 0 }, { fall, 0 }, { linkOct1, 1 }, { stingOutStop, 1 } },
          { { "VELCRO", {} },
            { "BASS RIG", { { shOn, 1 }, { shiftA, -12 }, { stingMix, 100 }, { ampBass, 6.5f }, { linkOct1, 0 }, { cabMic, 45 } } },
            { "BLOOM", { { fuzzGate, 25 }, { fuzzSag, 70 } } },
            { "SPITTING SOLO", { { fuzzBlend, 0 }, { fuzzGlare, 45 }, { dlOn, 1 }, { dlTime, 330 }, { dlFeedback, 28 }, { dlMix, 22 } } } } },

        // (kept from the first library: the plug-in's signature mess)
        { "Hive Collapse", fuzzy, "Everything at once, destroyed: HIVE fully wet and MANGLEd, a crushed, sagging SMOKE after it, LEAD underneath. Built for beds: hold STING and the whole "
                                  "output freezes into a pad to play over; VENOM drags it all two octaves up.",
          { { panic, 40 }, { chaos, 40 }, { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 60 }, { rbMagic, 100 }, { rbTracking, 55 }, { slot (Chain::shift), 25 },
            { fuzzOn, 1 }, { slot (Chain::smoke), 21 }, { fuzz, 75 }, { fuzzScoop, 60 }, { fuzzGlare, 40 }, { fuzzGate, 0 }, { linkOct2, 1 }, { venomHive, 1 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 3 }, { ampGain, 1.5f }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 }, { hvMangle, 66 },
            { rbMix, 100 }, { fuzzSag, 60 }, { fuzzCrush, 30 }, { fuzzTone, 45 }, { stingOutFreeze, 1 } },
          { { "COLLAPSE", {} },
            { "SURVIVOR", { { rbMix, 45 }, { hvMangle, 25 }, { rbMagic, 70 } } },
            { "SHATTERED", { { hvGrit, 85 }, { hvCrush, 70 }, { fuzzCircuit, 2 } } },
            { "AFTERMATH", { { fuzzOn, 0 }, { ampChannel, 0 }, { ampGain, 3 }, { hvMangle, 20 }, { rbMix, 70 }, { revOn, 1 }, { revType, 3 }, { revMix, 42 }, { revDecay, 9 } } } } },

        // ================================================================ ambient & shoegaze
        { "Glide Wall", space, "Shoegaze in one stomp: a big soft fuzz into a reversed room, the whole thing swimming slightly out of tune. Strum constantly. "
                               "VENOM bends it all down and back, STING = freeze.",
          fuzzBrit + Map { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzzVoice, 1 }, { fuzz, 60 }, { fuzzTone, 48 }, { fuzzScoop, 25 }, { fuzzSag, 40 }, { cabType, 1 }, { cabDist, 35 },
                           { swarmOn, 1 }, { swarmMode, 4 }, { swarmRate, 0.9f }, { swarmDepth, 38 }, { swarmMix, 100 }, { swarmWidth, 60 }, { slot (Chain::swarm), 30 },
                           { revOn, 1 }, { revType, 8 }, { revMix, 46 }, { revDecay, 2.2f }, { revTone, 58 }, { shiftA, -2 }, { rise, 260 }, { fall, 260 }, { stingMix, 100 }, { linkOct1, 1 } } + freezeOut,
          { { "WALL", {} },
            { "VERSE", { { fuzzOn, 0 }, { ampChannel, 0 }, { ampGain, 3.5f }, { ampLevel, 8 }, { swarmMode, 0 }, { swarmMix, 50 }, { swarmDeep, 1 }, { revType, 1 }, { revMix, 32 } } },
            { "HALO LEAD", { { fuzz, 72 }, { revType, 2 }, { revDecay, 6 }, { revShimmer, 25 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 45 }, { dlMix, 32 } } },
            { "WHITE OUT", { { fuzz, 90 }, { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, 0.18f }, { rbPrimary, 80 }, { rbTracking, 90 }, { rbMix, 50 }, { rbMagic, 0 }, { revType, 3 }, { revMix, 55 }, { revDecay, 9 } } } } },

        { "Frozen Lake", space, "A pad out of any chord: the pick disappears, a shimmering ABYSS stays. STING holds the tail for as long as you stand on it, so you can play over it; "
                                "VENOM = freeze the whole output.",
          velvet + Map { { hnOn, 1 }, { hnSustain, 80 }, { hnAttack, 5 }, { swarmOn, 1 }, { swarmDeep, 1 }, { swarmRate, 0.25f }, { swarmDepth, 60 }, { swarmMix, 45 },
                         { dlOn, 1 }, { dlSync, 0 }, { dlTime, 480 }, { dlFeedback, 50 }, { dlMix, 50 }, { dlDiffuse, 90 }, { dlStereo, 2 },
                         { revOn, 1 }, { revType, 3 }, { revMix, 72 }, { revDecay, 12 }, { revShimmer, 35 }, { revMod, 45 }, { revLowCut, 180 }, { stingFreeze, 1 }, { venomOutFreeze, 1 } },
          { { "LAKE", {} },
            { "NORTHERN LIGHT", { { revShimmer, 60 }, { revShimmerPitch, 1 }, { revTone, 62 } } },
            { "UNDER ICE", { { revShimmerPitch, 4 }, { revTone, 28 }, { dlHighCut, 2500 } } },
            { "HELD", { { revFreeze, 1 }, { revMix, 50 } } } } },

        { "Slow Bloom", space, "Every note arrives late and leaves later: no attack, a BLOOM that swells behind it, repeats that smear into the next chord. "
                               "VENOM = an octave above, STING = freeze.",
          velvet + Map { { hnOn, 1 }, { hnSustain, 70 }, { hnAttack, 10 }, { ampGain, 2.5f }, { revOn, 1 }, { revType, 7 }, { revMix, 58 }, { revDecay, 7 }, { revSize, 80 }, { revPreDelay, 60 },
                         { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 48 }, { dlMix, 40 }, { dlDiffuse, 45 }, { dlMod, 35 }, { dlHighCut, 4200 },
                         { venomHive, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 42 }, { rbTracking, 95 }, { rbMix, 50 }, { rbMagic, 0 }, { slot (Chain::pitch), 27 } } + freezeOut,
          { { "BLOOM", {} },
            { "INHALE", { { dlMode, 4 }, { dlSync, 0 }, { dlTime, 800 }, { dlMix, 85 }, { dlFeedback, 20 }, { dlDiffuse, 0 } } },
            { "STRINGS", { { rbOn, 1 }, { rbPitch, 7 }, { rbSecondary, 45 }, { rbPrimary, 45 }, { rbTone, 45 }, { rbMix, 55 }, { swarmOn, 1 }, { swarmMix, 45 }, { swarmDeep, 1 } } },
            { "BURNT", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 7 }, { drvVolume, 5.5f }, { ampGain, 6 }, { ampLevel, 2 }, { revTone, 40 } } } } },

        { "Dotted Horizon", space, "The slow build of an instrumental: dotted echoes that knit a simple picked line together, and scenes that grow with the song. "
                                   "VENOM holds the echo, STING = freeze.",
          velvet + Map { { ampTreble, 6.5f }, { hnOn, 1 }, { hnSustain, 45 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlStereo, 1 }, { dlFeedback, 48 }, { dlMix, 42 }, { dlHighCut, 6500 }, { dlLowCut, 150 }, { dlMod, 15 },
                         { revOn, 1 }, { revType, 2 }, { revMix, 28 }, { revDecay, 4.5f }, { venomDlHold, 1 } } + freezeOut,
          { { "QUIET", {} },
            { "BUILD", { { drvOn, 1 }, { drvCharacter, 1 }, { drvDrive, 7 }, { drvVolume, 6.5f }, { ampGain, 5 }, { ampLevel, 3 }, { revMix, 32 } } },
            { "CLIMAX", { { fuzzOn, 1 }, { fuzzCircuit, 0 }, { fuzz, 62 }, { fuzzScoop, 15 }, { ampChannel, 1 }, { ampGain, 4 }, { ampLevel, 0 }, { revType, 3 }, { revDecay, 8 }, { revMix, 38 }, { inGate, 20 } } },
            { "AFTERGLOW", { { ampGain, 2 }, { ampTreble, 4.5f }, { dlMode, 1 }, { dlHighCut, 3000 }, { dlFeedback, 60 }, { revType, 3 }, { revMix, 50 }, { revDecay, 11 }, { revShimmer, 25 } } } } },

        { "Worn Cassette", space, "Found on a tape in a drawer: narrow, wobbling, soft at the edges. Good for an intro or a bed under a voice. VENOM = the tape stops, STING = freeze.",
          velvet + Map { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 3 }, { drvVolume, 5 }, { ampGain, 3.5f }, { swarmOn, 1 }, { swarmMode, 4 }, { swarmDeep, 1 }, { swarmRate, 0.7f }, { swarmDepth, 42 }, { swarmMix, 100 }, { swarmWidth, 20 },
                         { peqOn, 1 }, { peqHpFreq, 170 }, { peqLpFreq, 3600 }, { peqB2Freq, 900 }, { peqB2Gain, 3 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 330 }, { dlFeedback, 42 }, { dlMix, 26 }, { dlMod, 65 }, { dlHighCut, 2600 }, { dlDrive, 30 },
                         { revOn, 1 }, { revType, 6 }, { revMix, 20 }, { revDecay, 1.8f } } + tapeStop + freezeOut,
          { { "TAPE", {} },
            { "BAD BATTERIES", { { swarmDepth, 72 }, { swarmRate, 1.3f }, { swarmWave, 5 }, { dlMod, 90 } } },
            { "SAMPLER", { { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzz, 5 }, { fuzzCrush, 45 }, { fuzzBlend, 30 }, { swarmDepth, 25 } } },
            { "MEMORY", { { dlDiffuse, 80 }, { dlFeedback, 60 }, { dlMix, 45 }, { revType, 3 }, { revMix, 48 }, { revDecay, 8 } } } } },

        { "Chapel Organ", space, "Hold a chord and it becomes an organ: octave and fifth above, a turning speaker, a stone CHAMBER. VENOM spins the speaker fast, STING holds the chord.",
          velvet + Map { { hnOn, 1 }, { hnSustain, 85 }, { hnAttack, 5 }, { ampGain, 4 }, { ampTreble, 5 }, { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 80 }, { rbSecondary, 55 }, { hvQueen, 2 }, { rbTracking, 95 }, { rbTone, 58 }, { rbMix, 60 }, { rbMagic, 0 },
                         { slot (Chain::pitch), 21 }, { swarmOn, 1 }, { swarmMode, 5 }, { swarmDepth, 70 }, { swarmMix, 100 }, { swarmWidth, 85 }, { swarmManual, 55 }, { venomSwDeep, 1 }, { revOn, 1 }, { revType, 6 }, { revMix, 32 }, { revDecay, 3.2f } } + freezeOut,
          { { "ORGAN", {} },
            { "PIPES", { { swarmOn, 0 }, { rbPitch, -12 }, { hvQueen, 1 }, { rbSecondary, 70 }, { revType, 2 }, { revMix, 45 }, { revDecay, 7 } } },
            { "OVERDRIVEN", { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 6 }, { drvVolume, 6.5f }, { swarmDeep, 1 } } },
            { "ANGELS", { { swarmOn, 0 }, { revType, 3 }, { revMix, 60 }, { revDecay, 10 }, { revShimmer, 50 } } } } },

        { "Loop Garden", space, "Made for the looper: STING is LOOP's button - tap to record, tap to play, tap to add, double tap to stop, hold to clear. Four sounds that stack without mud; "
                                "VENOM = a drive for the line on top.",
          velvet + Map { { ampGain, 2.8f }, { swarmOn, 1 }, { swarmMix, 25 }, { swarmDepth, 40 }, { revOn, 1 }, { revType, 2 }, { revMix, 24 }, { revDecay, 3 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 30 }, { dlMix, 18 },
                         { stingLoop, 1 }, { venom (Chain::drive), 1 }, { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 4.8f } },
          { { "CHORDS", {} },
            { "BASS LINE", { { shOn, 1 }, { shiftA, -12 }, { stingMix, 100 }, { rise, 0 }, { swarmOn, 0 }, { dlOn, 0 }, { revMix, 8 }, { ampBass, 6.5f }, { ampTreble, 4.5f } } },
            { "HIGH SPARKLE", { { shOn, 1 }, { shiftA, 12 }, { stingMix, 100 }, { rise, 0 }, { ampBass, 3 }, { dlFeedback, 50 }, { dlMix, 38 }, { revMix, 42 }, { revDecay, 6 } } },
            { "SINGING LEAD", { { drvOn, 1 }, { ampGain, 5 }, { ampMid, 7 }, { dlMix, 28 }, { swarmOn, 0 } } } } },

        { "Deep Below", space, "Something large, moving slowly: every note answered by voices that sink and drift out of tune into a dark, endless space. "
                               "VENOM feeds the voices back into themselves, STING = freeze.",
          velvet + Map { { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, -1.7f }, { rbPrimary, 70 }, { rbSecondary, 35 }, { hvQueen, 6 }, { rbTracking, 35 }, { rbMagic, 80 }, { rbTime, 340 }, { rbTone, 30 }, { rbMix, 70 }, { hvMangle, 20 }, { venomHive, 1 },
                         { slot (Chain::pitch), 27 }, { swarmOn, 1 }, { swarmDeep, 1 }, { swarmMix, 50 }, { revOn, 1 }, { revType, 3 }, { revMix, 42 }, { revDecay, 9 }, { revTone, 30 }, { revShimmer, 30 }, { revShimmerPitch, 4 } } + freezeOut,
          { { "SINKING", {} },
            { "WHALES", { { rbPitch, 5 }, { rbSnap, 1 }, { hvGrit, 25 }, { rbTime, 620 }, { rbTone, 45 } } },
            { "PRESSURE", { { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 45 }, { fuzzSag, 80 }, { ampLevel, 2 }, { rbMagic, 70 } } },
            { "SURFACE", { { rbMix, 25 }, { revShimmerPitch, 0 }, { revTone, 55 }, { revMix, 32 } } } } },

        // ================================================================ pitch & glitch
        { "Groove Dive", pitchy, "Bouncing low riffs with tricks in the feet: SHIFT A dives an octave, SHIFT B jumps one up, VENOM rips it into a squealing octave fuzz, STING = tape stop.",
          steel + Map { { venom (Chain::smoke), 1 }, { fuzzCircuit, 3 }, { fuzzVoice, 2 }, { fuzz, 45 }, { fuzzScoop, 5 }, { linkOct2, 1 }, { shiftA, -12 }, { shiftB, 12 }, { rise, 110 }, { fall, 30 }, { stingMix, 100 }, { shRaw, 0 }, { stingOutStop, 1 }, { ampBass, 6.2f }, { ampDepth, 7.2f }, { inGate, 52 } },
          { { "BOUNCE", {} },
            { "DROP", { { shOn, 1 }, { rise, 0 }, { ampBass, 5 } } },
            { "SCRATCH", autoPattern (0, 4, { 1, 0, 2, 1, 0, 2, 0, 1 }) + Map { { rise, 40 }, { shGrit, 25 } } },
            { "EERIE VERSE", toClean + Map { { swarmOn, 1 }, { swarmMode, 1 }, { swarmRate, 0.2f }, { swarmDepth, 60 }, { swarmFeedback, 45 }, { swarmMix, 50 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 28 } } } } },

        { "Self Playing", pitchy, "Pick one note, get a riff: AUTO presses SHIFT A and B for you, starting over with every pick. Set the tempo, hold a power chord, listen. "
                                  "VENOM = tape stop, STING = freeze.",
          steel + autoPattern (1, 4, { 0, 1, 0, 2, 0, 1, 2, 1 }) + Map { { shiftA, 7 }, { shiftB, 12 }, { rise, 0 }, { fall, 0 }, { stingMix, 100 }, { shRaw, 0 }, { ampGain, 5 }, { inGate, 40 },
                          { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 25 }, { dlMix, 16 } } + tapeStop + freezeOut,
          { { "POWER ARP", {} },
            { "MINOR ARP", { { shiftA, 3 }, { shiftB, 7 } } },
            { "OCTAVE STAIRS", autoPattern (1, 3, { 0, 1, 2, 1, 0, 2, 1, 2 }) + Map { { shiftA, -12 }, { shiftB, 12 }, { rise, 60 }, { fall, 60 } } },
            { "CLEAN SEQUENCE", toClean + autoPattern (0, 4, { 0, 0, 1, 0, 2, 0, 1, 2, 0, 1, 0, 0, 2, 0, 1, 0 }) + Map { { dlFeedback, 45 }, { dlMix, 34 }, { revOn, 1 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4 } } } } },

        { "Laser Volley", pitchy, "Zaps for the end of a bar: hold SHIFT B on a note and it shoots up two octaves, SHIFT A falls two. VENOM = the same shot from the stomp, STING = freeze. In VOLLEY every pick fires a burst (AUTO).",
          steel + Map { { slot (Chain::pitch), 27 }, { linkOct2, 1 }, { shiftA, -24 }, { shiftB, 24 }, { rise, 70 }, { fall, 0 }, { stingMix, 100 }, { speed, 25 }, { fuzzOn, 1 }, { fuzzCircuit, 3 }, { fuzzVoice, 2 }, { fuzz, 45 }, { drvOn, 0 }, { ampGain, 3 },
                          { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 4 }, { dlFeedback, 45 }, { dlMix, 28 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } + freezeOut,
          { { "ZAP", {} },
            { "VOLLEY", autoPattern (1, 5, { 0, 2, 0, 2, 0, 1, 2, 0 }) + Map { { shCrush, 45 }, { shGrit, 30 }, { chaos, 25 } } },
            { "SLOW BEAM", { { rise, 700 }, { fall, 250 }, { swarmOn, 1 }, { swarmRing, 40 }, { swarmMix, 40 } } },
            { "CASCADE", { { rbOn, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbPitch, 12 }, { rbTracking, 100 }, { rbMagic, 80 }, { rbTime, 60 }, { rbMix, 50 }, { fuzzCircuit, 0 } } } } },

        { "Arpeggio Repeats", pitchy, "Every note you pick plays itself back as an arpeggio in eighths: HIVE's repeats each land on their own NOTE, two of them SLIDE into place. "
                                      "STING is LOOP's button - loop one arpeggio, play over it.",
          velvet + melody ({ 0, 7, 12, 15, 12, 7, 3, 7 }, { 3, 6 }) + Map { { rbOn, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbSecondary, 0 }, { rbRaw, 0 }, { rbTracking, 100 }, { rbMagic, 80 }, { rbSync, 1 }, { rbDiv, 3 }, { rbTone, 65 }, { rbMix, 50 }, { trChop, 15 },
                          { slot (Chain::pitch), 27 }, { swarmOn, 1 }, { swarmMix, 15 }, { swarmDepth, 30 }, { revOn, 1 }, { revType, 1 }, { revMix, 18 }, { revDecay, 2.5f }, { stingLoop, 1 }, { venomHive, 1 } },
          { { "MINOR", {} },
            { "MAJOR", melody ({ 0, 7, 12, 16, 12, 7, 4, 7 }, { 3, 6 }) },
            { "SUSPENDED", melody ({ 0, 5, 7, 12, 14, 12, 7, 5 }, { 0, 1, 2, 3, 4, 5, 6, 7 }) },
            { "FALLING OCTAVES", melody ({ 24, 12, 0, -12, 12, 0, -12, -24 }) + Map { { rbDiv, 4 }, { trChop, 40 } } } } },

        { "Barber Pole", pitchy, "A staircase that never arrives: every repeat moves all its frequencies a little further, so the note turns to metal while it climbs. "
                                 "VENOM lets it run, STING = freeze.",
          velvet + Map { { rbOn, 1 }, { hvSpiral, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbRaw, 0 }, { rbTracking, 100 }, { rbPitch, 3 }, { trSteps, 8 }, { rbMagic, 88 }, { rbSync, 1 }, { rbDiv, 4 }, { rbTone, 55 }, { rbMix, 55 }, { venomHive, 1 },
                         { slot (Chain::pitch), 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 20 }, { revDecay, 2.5f } } + freezeOut,
          { { "RISE", {} },
            { "FALL", { { rbPitch, -3 } } },
            { "BELLS", { { rbDiv, 3 }, { rbPitch, 8 }, { rbMagic, 92 }, { revType, 2 }, { revMix, 35 }, { revDecay, 5 } } },
            { "HEAVY SPIRAL", { { ampChannel, 2 }, { ampGain, 5 }, { ampLevel, 0 }, { cabType, 3 }, { rbPitch, -5 }, { rbMix, 45 }, { inGate, 35 } } } } },

        { "Broken Toy", pitchy, "A pitch pedal on its last legs: rough splices, a jittering octave, a converter that ran out of bits. Every pick presses its buttons for you (AUTO). VENOM holds the octave up, STING = tape stop.",
          brit + autoPattern (1, 4, { 0, 1, 0, 2, 1, 0, 0, 2, 2, 0, 1, 0, 2, 1, 0, 1 }) + Map { { shiftA, -12 }, { shiftB, 12 }, { rise, 15 }, { fall, 40 }, { stingMix, 100 }, { linkOct2, 1 }, { shGrit, 55 }, { shCrush, 35 }, { shDetune, 20 }, { fuzzOn, 1 }, { fuzzCircuit, 1 }, { fuzz, 45 }, { fuzzScoop, 10 },
                         { ampGain, 4 }, { ampLevel, 2 }, { stingOutStop, 1 } },
          { { "TOY", {} },
            { "OCTAVE STUCK", { { atOn, 0 }, { shOn, 1 }, { stingMix, 60 } } },
            { "MUSIC BOX", { { atOn, 0 }, { shOn, 1 }, { shiftA, 12 }, { fuzzOn, 0 }, { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 8 }, { shGrit, 25 }, { shCrush, 45 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 300 }, { dlFeedback, 40 }, { dlMix, 30 }, { dlMod, 60 }, { inGate, 10 } } },
            { "MELTDOWN", { { shOn, 1 }, { shGrit, 90 }, { shCrush, 75 }, { chaos, 50 }, { panic, 40 } } } } },

        { "Stutter Edit", pitchy, "The riff, already chopped by an editor: WINGS repeats, reverses and stops slices of what you play, in time. Play simple, sound impossible. "
                                  "VENOM = tape stop, STING repeats the last slice while held.",
          steel + wings ({ 100, 100, 100, 100, 100, 100, 100, 100 }) + Map { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 1 }, { flowAmount, 100 }, { wgMode, 3 }, { wgSlice, 3 }, { wgActions[5], 1 }, { wgActions[7], 1 }, { stingWgHold, 1 } } + tapeStop,
          { { "ROLL", {} },
            { "REWIND", { { wgActions[5], 0 }, { wgActions[3], 2 }, { wgActions[7], 2 } } },
            { "SHUFFLED", { { wgActions[1], 5 }, { wgActions[2], 5 }, { wgActions[4], 5 }, { wgActions[6], 5 }, { wgActions[7], 4 } } },
            { "UNTOUCHED", { { flowOn, 0 } } } } },

        { "Kill Switch", pitchy, "The toggle trick without the soldering iron: hold a screaming note, step on STING and WINGS chops it in hard sixteenths. VENOM = the octave squeal.",
          steel + wings ({ 100, 0 }) + Map { { drvCharacter, 2 }, { drvDrive, 5 }, { drvVolume, 6 }, { ampGain, 6.5f }, { ampMid, 6.5f }, { cabMic, 30 }, { inGate, 35 }, { slot (Chain::wings), 24 }, { sting (Chain::wings), 1 }, { flowSync, 1 }, { flowDiv, 3 }, { flowHard, 1 }, { flowAmount, 100 },
                          { shiftA, 24 }, { rise, 160 }, { fall, 90 }, { stingMix, 100 }, { linkOct1, 1 } },
          { { "SIXTEENTHS", {} },
            { "THIRTY SECONDS", { { flowDiv, 4 } } },
            { "GALLOP", wings ({ 100, 0, 100, 100 }) + Map { { flowDiv, 2 } } },
            { "WET SOLO", { { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 35 }, { dlMix, 26 }, { revOn, 1 }, { revType, 2 }, { revMix, 22 } } } } },

        { "Synth Machine", pitchy, "No guitar left: a square wave with a closing filter, sixteenths locked to the song. Single notes, please. VENOM = tape stop, STING = freeze.",
          Map { { fuzzOn, 1 }, { fuzzCircuit, 4 }, { fuzzVoice, 1 }, { fuzz, 40 }, { fuzzTone, 60 }, { fuzzScoop, 0 }, { fuzzSag, 10 }, { hnOn, 1 }, { hnSustain, 60 }, { inGate, 42 },
                { flowOn, 1 }, { wgMode, 2 }, { flowSync, 1 }, { flowDiv, 1 }, { flowHard, 0 }, { flowAmount, 80 }, { peqOn, 1 }, { peqLpFreq, 7000 }, { peqHpFreq, 45 },
                { swarmOn, 1 }, { swarmMix, 40 }, { swarmDeep, 1 }, { swarmRate, 0.4f }, { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 40 }, { dlMix, 26 }, { revOn, 1 }, { revType, 1 }, { revMix, 16 } }
              + wings ({ 100, 60, 40, 20, 90, 50, 30, 10 }) + tapeStop + freezeOut,
          { { "SEQUENCER", {} },
            { "SUPER LEAD", { { flowOn, 0 }, { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, 0.15f }, { rbPrimary, 80 }, { rbTracking, 100 }, { rbMix, 50 }, { rbMagic, 0 }, { peqLpFreq, 9000 } } },
            { "BASS", { { flowDiv, 2 }, { shOn, 1 }, { shiftA, -12 }, { stingMix, 100 }, { rise, 0 }, { peqLpFreq, 1100 }, { dlOn, 0 }, { swarmOn, 0 }, { revOn, 0 } } },
            { "TRANCE GATE", wings ({ 100, 0, 100, 100, 0, 100, 0, 100 }) + Map { { wgMode, 0 }, { flowDiv, 1 }, { flowHard, 1 }, { flowAmount, 100 }, { revType, 2 }, { revMix, 35 }, { revDecay, 5 } } } } },

        { "Spinning Room", pitchy, "Everything turns: a sweeping flanger, the echo bouncing, the picture moving from ear to ear. For the bridge where the song loses its mind. "
                                   "VENOM = tape stop, STING = freeze.",
          brit + wings ({ 0, 35, 70, 100, 70, 35 }) + Map { { ampGain, 5 }, { swarmOn, 1 }, { swarmMode, 1 }, { swarmDeep, 1 }, { swarmSync, 1 }, { swarmDiv, 2 }, { swarmDepth, 80 }, { swarmFeedback, 45 }, { swarmManual, 30 }, { swarmMix, 50 },
                         { flowOn, 1 }, { wgMode, 1 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 0 }, { flowAmount, 90 }, { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 3 }, { dlFeedback, 45 }, { dlMix, 26 } } + tapeStop + freezeOut,
          { { "SPIN", {} },
            { "SEASICK", { { swarmMode, 4 }, { swarmSync, 0 }, { swarmRate, 1.1f }, { swarmDepth, 65 }, { swarmMix, 100 } } },
            { "PHASED CHUG", { { ampChannel, 2 }, { ampGain, 5.5f }, { cabType, 3 }, { swarmMode, 2 }, { swarmDiv, 3 }, { flowOn, 0 }, { dlOn, 0 }, { inGate, 48 } } },
            { "WEIGHTLESS", { { ampChannel, 0 }, { ampGain, 3 }, { ampLevel, 8 }, { revOn, 1 }, { revType, 3 }, { revMix, 48 }, { revDecay, 9 }, { inGate, 10 } } } } },
    };

    factoryPresets.clear();
    for (const auto& e : library)
    {
        factoryPresets.push_back ({ e.name, e.category, e.description, e.values });
        auto& fp = factoryPresets.back();
        if (! e.scenes.empty())
        {
            // VENOM engages HIVE by default; here only where a preset says so
            fp.values.emplace (venomHive, 0.0f);
            juce::StringArray names;
            for (size_t k = 0; k < e.scenes.size() && k < (size_t) kScenes; ++k)
            {
                fp.sceneNames[k] = e.scenes[k].first;
                if (k > 0)
                    fp.sceneOverrides[k] = e.scenes[k].second;
                names.add (e.scenes[k].first);
            }
            fp.description << " Scenes: " << names.joinIntoString (", ") << ".";
        }
        migrateLegacyValues (fp.values);
    }

    // "Effects only - no amp": presets whose idea survives without the rig, for players with their own amp
    const juce::String fxOnly ("Effects only - no amp");
    for (const char* src : { "Jumbo Wall", "Rust Bucket", "Octave Rip", "Glide Wall", "Dotted Horizon", "Frozen Lake", "Slow Bloom",
                             "Arpeggio Repeats", "Drip Tank", "Self Playing" })
        for (size_t i = 0; i < library.size(); ++i)
            if (factoryPresets[i].name == src)
            {
                auto copy = factoryPresets[i];
                copy.category = fxOnly;
                copy.name << " (FX)";
                auto strip = [] (Map& m)
                {
                    for (int rig = 0; rig < 2; ++rig)
                    {
                        const auto& a = ampIdsFor (rig);
                        const auto& c = cabIdsFor (rig);
                        for (auto id : { a.channel, a.gain, a.bass, a.mid, a.treble, a.presence, a.depth, a.master, a.gate, a.level,
                                         c.type, c.mic, c.dist, c.lowCut, c.highCut, c.level })
                            m.erase (id);
                        for (int ch = 0; ch < 3; ++ch)
                        {
                            const auto& k = ampKnobsFor (rig, ch);
                            for (auto id : { k.gain, k.bass, k.mid, k.treble, k.presence, k.depth, k.master })
                                m.erase (id);
                        }
                    }
                    for (auto id : { ampOn, cabOn, rigDual })
                        m.erase (id);
                };
                strip (copy.values);
                for (auto& sc : copy.sceneOverrides)
                    strip (sc);
                factoryPresets.push_back (std::move (copy));
                break;
            }

    // VOLUME: measured offline (tools/amplab/trims_lufs.py), every sound near -15 LUFS, the effects-only ones at unity
    for (auto& fp : factoryPresets)
        if (auto it = presetLevelTrims().find (fp.name); it != presetLevelTrims().end())
            fp.values[output] = it->second;
}
