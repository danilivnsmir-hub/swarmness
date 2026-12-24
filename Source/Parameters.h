#pragma once

#include <JuceHeader.h>
#include <algorithm>
#include <array>

/**
 * Central definition of every automatable parameter.
 *
 * Signal flow: INPUT -> a reorderable chain of blocks (see Chain below) -> OUTPUT.
 * HIVE = SHIFT (footswitches) + VOICES + TRAILS + MANGLE, see DSP/HiveBlock.h.
 * (internal IDs keep older names: rb = HIVE, fuzz = SMOKE, flow = WINGS,
 *  geq = COMB graphic EQ, peq = CARVE parametric EQ, rev = CRYPT reverb, dl = HAUNT delay)
 */
namespace ParamIDs
{
    // SHIFT - the footswitch shifter (IDs keep their original names so sessions / MIDI stay valid)
    // footswitches SHIFT A / SHIFT B (oct1 / oct2) transpose the signal while held
    inline constexpr const char* oct1        = "oct1";         // footswitch: SHIFT A
    inline constexpr const char* oct2        = "oct2";         // footswitch: SHIFT B
    inline constexpr const char* shiftA      = "shiftA";       // SHIFT A interval, semitones
    inline constexpr const char* shiftB      = "shiftB";       // SHIFT B interval, semitones
    inline constexpr const char* rise        = "rise";         // glide into the interval (footswitch down)
    inline constexpr const char* fall        = "fall";         // glide back home (footswitch released)
    inline constexpr const char* shOn        = "shOn";         // SHIFT A engaged permanently (power button)
    inline constexpr const char* stingMix    = "stingMix";     // SHIFT MIX: dry / shifted while engaged
    inline constexpr const char* shStack     = "shStack";      // A + B held: both intervals sound (off = B wins)
    inline constexpr const char* panic       = "panic";        // SHIFT ANGER
    inline constexpr const char* chaos       = "chaos";        // SHIFT FRENZY
    inline constexpr const char* speed       = "speed";        // SHIFT BUZZ
    inline constexpr const char* shSnap      = "shSnap";       // FRENZY jumps on 4ths / 5ths / octaves
    inline constexpr const char* shRaw       = "shRaw";        // RAW engine character
    inline constexpr const char* shDetune    = "shDetune";     // cents
    inline constexpr const char* shSync      = "shSync";       // 1.4.1: RISE / FALL as note values of the host tempo
    inline constexpr const char* shRiseDiv   = "shRiseDiv";
    inline constexpr const char* shFallDiv   = "shFallDiv";
    inline constexpr const char* shGrit      = "shGrit";       // 0.2.0: a broken, cheap shifter (rough splices, wandering pitch)
    inline constexpr const char* shCrush     = "shCrush";      // 0.2.0: sample-rate / bit reduction of the shifted voice

    // HIVE - voices + trails
    // VOICES
    inline constexpr const char* rbOn        = "rbOn";         // voices on
    inline constexpr const char* rbPitch     = "rbPitch";      // DRONE interval
    inline constexpr const char* rbSnap      = "rbSnap";
    inline constexpr const char* rbPrimary   = "rbPrimary";    // DRONE level
    inline constexpr const char* rbSecondary = "rbSecondary";  // QUEEN level
    inline constexpr const char* rbTracking  = "rbTracking";
    // TRAILS
    inline constexpr const char* rbMagic     = "rbMagic";      // TRAILS: regeneration
    inline constexpr const char* trSteps     = "trSteps";      // TRAILS step pattern length (1..16)
    inline constexpr const char* trChop      = "trChop";       // GATE: chops every step (0 = full repeats)
    inline constexpr const char* trDry       = "trDry";        // the repeats start from the input (a delay)
    inline constexpr const char* trLevels[]  { "trL1", "trL2", "trL3", "trL4", "trL5", "trL6", "trL7", "trL8",
                                               "trL9", "trL10", "trL11", "trL12", "trL13", "trL14", "trL15", "trL16" };
    inline constexpr const char* trMoves[]   { "trM1", "trM2", "trM3", "trM4", "trM5", "trM6", "trM7", "trM8",
                                               "trM9", "trM10", "trM11", "trM12", "trM13", "trM14", "trM15", "trM16" };
    inline constexpr const char* trNotes[]   { "trN1", "trN2", "trN3", "trN4", "trN5", "trN6", "trN7", "trN8",       // 0.2.0: a step's NOTE
                                               "trN9", "trN10", "trN11", "trN12", "trN13", "trN14", "trN15", "trN16" }; // (-25 = none)
    inline constexpr int trNoteOff = -25;
    inline constexpr const char* trSlides[]  { "trS1", "trS2", "trS3", "trS4", "trS5", "trS6", "trS7", "trS8",       // 0.2.0: a step glides into its repeat
                                               "trS9", "trS10", "trS11", "trS12", "trS13", "trS14", "trS15", "trS16" };
    inline constexpr const char* rbTime      = "rbTime";       // time between repeats (free)
    inline constexpr const char* rbSync      = "rbSync";       // repeats locked to the host tempo
    inline constexpr const char* rbDiv       = "rbDiv";        // repeat time (tempo division)
    inline constexpr const char* rbTone      = "rbTone";
    inline constexpr const char* magicHold   = "magicHold";    // footswitch: VENOM (self-oscillation)
    inline constexpr const char* linkOct1    = "linkOct1";     // VENOM also engages SHIFT A
    inline constexpr const char* linkOct2    = "linkOct2";     // VENOM also engages SHIFT B
    // 1.1: the stomps are configurable. STING is a second footswitch like VENOM; each stomp has, per
    // block (in Chain::Block order, SHIFT excluded - its A / B links are above), an action: - / On / Off
    // while held, plus CRYPT's FREEZE. Scene parameters, so every scene can wire them differently.
    inline constexpr const char* stingHold   = "stingHold";    // footswitch: STING
    inline constexpr const char* stingShiftA = "stingShiftA";  // STING also engages SHIFT A
    inline constexpr const char* stingShiftB = "stingShiftB";  // STING also engages SHIFT B
    inline constexpr const char* venomBlock[] { "venomPitch", "venomSmoke", "venomSwarm", "venomWings", "venomComb", "venomCarve",
                                                "venomCrypt", nullptr, "venomAmp", "venomCab", "venomDrive", "venomHoney", "venomHaunt" };
    inline constexpr const char* stingBlock[] { "stingPitch", "stingSmoke", "stingSwarm", "stingWings", "stingComb", "stingCarve",
                                                "stingCrypt", nullptr, "stingAmp", "stingCab", "stingDrive", "stingHoney", "stingHaunt" };
    inline constexpr const char* venomFreeze = "venomFreeze";
    inline constexpr const char* stingFreeze = "stingFreeze";
    // 1.1: HIVE STOP (tape stop of the repeats) - a switch, a time, and the stomps can drive it
    inline constexpr const char* hvStop      = "hvStop";
    inline constexpr const char* hvStopTime  = "hvStopTime";    // FALL
    inline constexpr const char* hvStopRise  = "hvStopRise";    // 1.2: RISE
    inline constexpr const char* venomStop   = "venomStop";
    inline constexpr const char* stingStop   = "stingStop";
    // 1.1: SMOKE CRUSH (bit / rate reduction of the fuzz) and SWARM RING (ring modulation of the voices)
    inline constexpr const char* fuzzCrush   = "fuzzCrush";
    inline constexpr const char* swarmRing   = "swarmRing";
    // 1.2: FREEZE and STOP of the whole output (after VOLUME), and the stomps can drive them
    // 1.2: one GATE for the whole chain, right after INPUT (the AMP / WASP gates stay for those who want them)
    inline constexpr const char* inGate        = "inGate";
    inline constexpr const char* outFreeze     = "outFreeze";
    inline constexpr const char* outStop       = "outStop";
    inline constexpr const char* outStopTime   = "outStopTime";   // FALL
    inline constexpr const char* outStopRise   = "outStopRise";   // RISE
    inline constexpr const char* outFreezeRelease = "outFreezeRelease"; // 1.4.1: how long the pad takes to fade once let go
    inline constexpr const char* venomOutFreeze = "venomOutFreeze";
    inline constexpr const char* stingOutFreeze = "stingOutFreeze";
    inline constexpr const char* outLoop       = "outLoop";        // 0.2.0: LOOP's button (pressed / not): rec / play / overdub
    inline constexpr const char* venomLoop     = "venomLoop";      // 0.2.0: VENOM / STING are LOOP's button
    inline constexpr const char* stingLoop     = "stingLoop";
    inline constexpr const char* venomOutStop   = "venomOutStop";
    inline constexpr const char* stingOutStop   = "stingOutStop";
    // MANGLE (on the voices and trails)
    inline constexpr const char* hvMangle    = "hvMangle";     // one knob: ANGER -> FRENZY -> BUZZ
    inline constexpr const char* rbRaw       = "rbRaw";        // RAW engine character
    inline constexpr const char* rbDetune    = "rbDetune";     // cents: fine offset / spread
    inline constexpr const char* hvScale     = "hvScale";      // 0.2.0: the scale the steps, FRENZY's jumps and QUEEN keep to (with SNAP)
    inline constexpr const char* hvGrit      = "hvGrit";       // 0.2.0: the cheap, broken shifter (rough splices, jitter)
    inline constexpr const char* hvCrush     = "hvCrush";      // 0.2.0: the voices through a crude converter
    inline constexpr const char* hvQueen     = "hvQueen";      // 0.2.0: QUEEN's interval from the DRONE
    inline constexpr const char* hvSpiral    = "hvSpiral";     // 0.2.0: UP / DOWN shift every frequency by PITCH x 10 Hz
    inline constexpr const char* rbMix       = "rbMix";        // dry / effect (50% = both full, 100% = effect only)

    // Removed when STING and HIVE became one block (read for migration only)
    inline constexpr const char* noiseDownLegacy   = "noiseDown";
    inline constexpr const char* stingRawLegacy    = "stingRaw";
    inline constexpr const char* stingDetuneLegacy = "stingDetune";
    // Beta.20-22: one PATTERN choice instead of the step pattern (values = HiveBlock fills 0..4)
    inline constexpr const char* hivePatternLegacy = "hivePattern";
    // Beta.20-24: FOLLOW (the chain order decides now: HIVE after SHIFT follows the shifted note)
    inline constexpr const char* hiveFollowLegacy  = "hiveFollow";
    // Beta.23-25: GATE as the part of each step that sounds (100 = open); now trChop (0 = open)
    inline constexpr const char* trGateLegacy      = "trGate";
    // Beta.25-27: HIVE had its own ANGER / FRENZY / BUZZ (now the single MANGLE knob)
    inline constexpr const char* hvAngerLegacy     = "hvAnger";
    inline constexpr const char* hvFrenzyLegacy    = "hvFrenzy";
    inline constexpr const char* hvBuzzLegacy      = "hvBuzz";

    // SWARM (chorus)
    inline constexpr const char* swarmOn     = "swarmOn";
    inline constexpr const char* swarmDeep   = "swarmDeep";
    inline constexpr const char* swarmRate   = "swarmRate";
    inline constexpr const char* swarmDepth  = "swarmDepth";
    inline constexpr const char* swarmMix    = "swarmMix";

    // SMOKE (fuzz)
    inline constexpr const char* fuzzOn      = "fuzzOn";
    inline constexpr const char* fuzzPostLegacy = "fuzzPost";  // removed in beta.16 (the chain order replaces it); read for migration only
    inline constexpr const char* fuzz        = "fuzz";
    inline constexpr const char* fuzzTone    = "fuzzTone";
    inline constexpr const char* fuzzGate    = "fuzzGate";
    inline constexpr const char* fuzzVoice   = "fuzzVoice";    // DOWN (doom low-mids) / MID / UP (screaming upper mids)
    inline constexpr const char* fuzzCircuit = "fuzzCircuit";  // JUMBO / RUST / TORN / OCTAVE / LOGIC (fuzzcircuits::Type)
    inline constexpr const char* fuzzHowl    = "fuzzHowl";     // self-oscillation
    inline constexpr const char* fuzzScoop   = "fuzzScoop";    // mid scoop depth
    inline constexpr const char* fuzzGlare   = "fuzzGlare";    // gated octave-up
    inline constexpr const char* fuzzBlend   = "fuzzBlend";    // clean signal under the fuzz
    inline constexpr const char* fuzzSag     = "fuzzSag";      // supply sag / bloom ("breathing")

    // WINGS (rhythmic gate)
    inline constexpr const char* flowOn      = "flowOn";
    inline constexpr const char* flowHard    = "flowHard";
    inline constexpr const char* flowSync    = "flowSync";
    inline constexpr const char* flowAmount  = "flowAmount";
    inline constexpr const char* flowSpeed   = "flowSpeed";
    inline constexpr const char* flowDiv     = "flowDiv";
    // 1.1: the step pattern (levels per step, like TRAILS)
    inline constexpr const char* wgSteps     = "wgSteps";
    inline constexpr const char* wgLevels[]  { "wgL1", "wgL2", "wgL3", "wgL4", "wgL5", "wgL6", "wgL7", "wgL8",
                                               "wgL9", "wgL10", "wgL11", "wgL12", "wgL13", "wgL14", "wgL15", "wgL16" };

    // HONEY (sustainer / compressor)
    inline constexpr const char* hnOn        = "hnOn";
    inline constexpr const char* hnSustain   = "hnSustain";    // threshold down + ratio up, one knob
    inline constexpr const char* hnAttack    = "hnAttack";
    inline constexpr const char* hnBlend     = "hnBlend";      // parallel blend
    inline constexpr const char* hnLevel     = "hnLevel";      // dB on top of the make-up
    inline constexpr const char* hnLimit     = "hnLimit";      // peak limiter after the compressor

    // COMB (10-band graphic EQ)
    inline constexpr const char* geqOn       = "geqOn";
    inline constexpr const char* geqLevel    = "geqLevel";
    inline constexpr const char* geqBands[]  { "geqB0", "geqB1", "geqB2", "geqB3", "geqB4",
                                               "geqB5", "geqB6", "geqB7", "geqB8", "geqB9" };

    // CARVE (parametric EQ): 24 dB/oct low / high cut, shelves and three bells
    inline constexpr const char* peqOn       = "peqOn";
    inline constexpr const char* peqHpFreq   = "peqHpFreq";
    inline constexpr const char* peqLpFreq   = "peqLpFreq";
    inline constexpr const char* peqLowFreq  = "peqLowFreq";
    inline constexpr const char* peqLowGain  = "peqLowGain";
    inline constexpr const char* peqB1Freq   = "peqB1Freq";
    inline constexpr const char* peqB1Gain   = "peqB1Gain";
    inline constexpr const char* peqB1Q      = "peqB1Q";
    inline constexpr const char* peqB2Freq   = "peqB2Freq";
    inline constexpr const char* peqB2Gain   = "peqB2Gain";
    inline constexpr const char* peqB2Q      = "peqB2Q";
    inline constexpr const char* peqB3Freq   = "peqB3Freq";
    inline constexpr const char* peqB3Gain   = "peqB3Gain";
    inline constexpr const char* peqB3Q      = "peqB3Q";
    inline constexpr const char* peqHighFreq = "peqHighFreq";
    inline constexpr const char* peqHighGain = "peqHighGain";

    // CRYPT (reverb: algorithmic FDN or a loaded impulse response)
    inline constexpr const char* revOn       = "revOn";
    inline constexpr const char* revType     = "revType";
    inline constexpr const char* revMix      = "revMix";
    inline constexpr const char* revDecay    = "revDecay";
    inline constexpr const char* revSize     = "revSize";
    inline constexpr const char* revPreDelay = "revPreDelay";
    inline constexpr const char* revTone     = "revTone";
    inline constexpr const char* revLowCut   = "revLowCut";
    inline constexpr const char* revMod      = "revMod";
    inline constexpr const char* revDuck     = "revDuck";
    inline constexpr const char* revFreeze   = "revFreeze";    // 1.1: hold the tail
    // 1.3: the space controls (appended)
    inline constexpr const char* revEarly     = "revEarly";      // early reflections (50 = the type's own)
    inline constexpr const char* revDiffusion = "revDiffusion";  // grainy <-> smooth (50 = the type's own)
    inline constexpr const char* revBass      = "revBass";       // LOW DECAY: how much longer the lows ring (x)
    inline constexpr const char* revWidth     = "revWidth";      // stereo width of the tail
    inline constexpr const char* revShimmer   = "revShimmer";    // pitch-shifted feedback into the tail
    inline constexpr const char* revShimmerPitch = "revShimmerPitch";
    // 1.4.1: the tail (appended)
    inline constexpr const char* revRelease   = "revRelease";    // FREEZE let go: back to DECAY over this; TRAILS off: the fade
    inline constexpr const char* revTrails    = "revTrails";     // the tail rings on when the block or the plug-in goes off

    // HAUNT (1.3: the delay)
    inline constexpr const char* dlOn        = "dlOn";
    inline constexpr const char* dlMode      = "dlMode";       // DIGITAL / TAPE / ANALOG / (3: old LO-FI = TAPE) / REVERSE
    inline constexpr const char* dlTime      = "dlTime";       // ms (free)
    inline constexpr const char* dlSync      = "dlSync";       // locked to the host tempo
    inline constexpr const char* dlDiv       = "dlDiv";        // tempo division
    inline constexpr const char* dlFeedback  = "dlFeedback";
    inline constexpr const char* dlMix       = "dlMix";
    inline constexpr const char* dlLowCut    = "dlLowCut";     // in the feedback path
    inline constexpr const char* dlHighCut   = "dlHighCut";
    inline constexpr const char* dlMod       = "dlMod";
    inline constexpr const char* dlModRate   = "dlModRate";
    inline constexpr const char* dlStereo    = "dlStereo";     // MONO / PING-PONG / DUAL
    inline constexpr const char* dlDrive     = "dlDrive";
    inline constexpr const char* dlDiffuse   = "dlDiffuse";
    inline constexpr const char* dlDuck      = "dlDuck";
    inline constexpr const char* dlHold      = "dlHold";       // endless repeat
    inline constexpr const char* dlRelease   = "dlRelease";    // 1.4.1: HOLD let go: back to FEEDBACK over this; TRAILS off: the fade
    inline constexpr const char* dlTrails    = "dlTrails";     // 1.4.1: the repeats ring on when the block or the plug-in goes off
    inline constexpr const char* venomDlHold = "venomDlHold";
    inline constexpr const char* stingDlHold = "stingDlHold";

    // AMP (amp models CLEAN / CRUNCH / LEAD with CHARACTER, or a NAM capture)
    inline constexpr const char* ampOn       = "ampOn";
    inline constexpr const char* ampChannel  = "ampChannel";
    inline constexpr const char* ampGain     = "ampGain";
    inline constexpr const char* ampBass     = "ampBass";
    inline constexpr const char* ampMid      = "ampMid";
    inline constexpr const char* ampTreble   = "ampTreble";
    inline constexpr const char* ampPresence = "ampPresence";
    inline constexpr const char* ampDepth    = "ampDepth";
    inline constexpr const char* ampMaster   = "ampMaster";
    inline constexpr const char* ampGate     = "ampGate";
    inline constexpr const char* ampLevel    = "ampLevel";
    // NAM mode has its own knobs (5 = neutral: the capture's own level, flat EQ)
    inline constexpr const char* namInput    = "namInput";
    inline constexpr const char* namBass     = "namBass";
    inline constexpr const char* namMid      = "namMid";
    inline constexpr const char* namTreble   = "namTreble";
    inline constexpr const char* namPresence = "namPresence";
    inline constexpr const char* namDepth    = "namDepth";
    inline constexpr const char* namOutput   = "namOutput";
    inline constexpr const char* namLite     = "namLite";     // A2 captures: the Lite size (less CPU)

    // WASP (tight overdrive / boost, usually in front of the AMP)
    inline constexpr const char* drvOn       = "drvOn";
    inline constexpr const char* drvVolume   = "drvVolume";
    inline constexpr const char* drvDrive    = "drvDrive";
    inline constexpr const char* drvBright   = "drvBright";
    inline constexpr const char* drvAttack   = "drvAttack";
    inline constexpr const char* drvGate     = "drvGate";
    // WASP's NAM mode: a pedal capture instead of the WASP circuit (5 = the capture as it is)
    inline constexpr const char* drvNam       = "drvNam";
    inline constexpr const char* drvNamInput  = "drvNamInput";
    inline constexpr const char* drvNamOutput = "drvNamOutput";
    inline constexpr const char* drvNamLite   = "drvNamLite";
    inline constexpr const char* drvCharacter = "drvCharacter";   // 1.1: TIGHT / BOOST / SMOOTH / RASP

    // CAB (modelled cabinets or a loaded IR)
    inline constexpr const char* cabOn       = "cabOn";
    inline constexpr const char* cabType     = "cabType";
    inline constexpr const char* cabMic      = "cabMic";
    inline constexpr const char* cabDist     = "cabDist";
    inline constexpr const char* cabLowCut   = "cabLowCut";
    inline constexpr const char* cabHighCut  = "cabHighCut";
    inline constexpr const char* cabLevel    = "cabLevel";
    inline constexpr const char* cabIrMix    = "cabIrMix";     // two IR slots: 0 % = A only .. 100 % = B only
    inline constexpr const char* cabIrInvB   = "cabIrInvB";    // IR B polarity inverted

    // SWARM modulation engine (1.4, appended)
    inline constexpr const char* swarmMode     = "swarmMode";     // CHORUS / FLANGER / PHASER / VIBE / VIBRATO / ROTARY
    inline constexpr const char* swarmWave     = "swarmWave";
    inline constexpr const char* swarmSync     = "swarmSync";
    inline constexpr const char* swarmDiv      = "swarmDiv";
    inline constexpr const char* swarmFeedback = "swarmFeedback"; // -100 .. 100 %
    inline constexpr const char* swarmWidth    = "swarmWidth";
    inline constexpr const char* swarmManual   = "swarmManual";

    // WINGS rhythm engine (1.4, appended)
    inline constexpr const char* wgMode      = "wgMode";        // TREMOLO / PAN / FILTER / STUTTER
    inline constexpr const char* wgActions[] { "wgA1", "wgA2", "wgA3", "wgA4", "wgA5", "wgA6", "wgA7", "wgA8",
                                               "wgA9", "wgA10", "wgA11", "wgA12", "wgA13", "wgA14", "wgA15", "wgA16" };
    inline constexpr const char* wgSlice     = "wgSlice";       // REPEAT / HOLD loop length
    inline constexpr const char* wgHold      = "wgHold";
    inline constexpr const char* venomWgHold = "venomWgHold";  // the stomps: WINGS HOLD, SWARM DEEP / FAST
    inline constexpr const char* stingWgHold = "stingWgHold";
    inline constexpr const char* venomSwDeep = "venomSwDeep";
    inline constexpr const char* stingSwDeep = "stingSwDeep";

    // the rig, second round (1.4, appended)
    inline constexpr const char* cabIrLevel  = "cabIrLevel";   // the IRs' own level (the models keep cabLevel)

    // DUAL RIG (1.4, appended): a second amp and cabinet (rig B) and the mixer of the two
    inline constexpr const char* rigDual     = "rigDual";
    inline constexpr const char* rigALevel   = "rigALevel";
    inline constexpr const char* rigAPan     = "rigAPan";
    inline constexpr const char* rigBLevel   = "rigBLevel";
    inline constexpr const char* rigBPan     = "rigBPan";
    inline constexpr const char* rigBDouble  = "rigBDouble";   // B hears the guitar a little later, drifting (a second take)
    inline constexpr const char* ampBChannel  = "ampBChannel";
    inline constexpr const char* ampBGain     = "ampBGain";
    inline constexpr const char* ampBBass     = "ampBBass";
    inline constexpr const char* ampBMid      = "ampBMid";
    inline constexpr const char* ampBTreble   = "ampBTreble";
    inline constexpr const char* ampBPresence = "ampBPresence";
    inline constexpr const char* ampBDepth    = "ampBDepth";
    inline constexpr const char* ampBMaster   = "ampBMaster";
    inline constexpr const char* ampBGate     = "ampBGate";
    inline constexpr const char* ampBLevel    = "ampBLevel";
    inline constexpr const char* namBInput    = "namBInput";
    inline constexpr const char* namBBass     = "namBBass";
    inline constexpr const char* namBMid      = "namBMid";
    inline constexpr const char* namBTreble   = "namBTreble";
    inline constexpr const char* namBPresence = "namBPresence";
    inline constexpr const char* namBDepth    = "namBDepth";
    inline constexpr const char* namBOutput   = "namBOutput";
    inline constexpr const char* namBLite     = "namBLite";
    inline constexpr const char* cabBType     = "cabBType";
    inline constexpr const char* cabBMic      = "cabBMic";
    inline constexpr const char* cabBDist     = "cabBDist";
    inline constexpr const char* cabBLowCut   = "cabBLowCut";
    inline constexpr const char* cabBHighCut  = "cabBHighCut";
    inline constexpr const char* cabBLevel    = "cabBLevel";
    inline constexpr const char* cabBIrLevel  = "cabBIrLevel";
    inline constexpr const char* cabBIrMix    = "cabBIrMix";
    inline constexpr const char* cabBIrInvB   = "cabBIrInvB";

    /** A rig's amp parameters (0 = rig A: the original AMP ones, 1 = rig B) - the DSP, the page and copy A -> B walk these. */
    struct AmpIds { const char *channel, *gain, *bass, *mid, *treble, *presence, *depth, *master, *gate, *level,
                    *namInput, *namBass, *namMid, *namTreble, *namPresence, *namDepth, *namOutput, *namLite; };
    inline const AmpIds& ampIdsFor (int rig)
    {
        static const AmpIds ids[2] {
            { ampChannel, ampGain, ampBass, ampMid, ampTreble, ampPresence, ampDepth, ampMaster, ampGate, ampLevel,
              namInput, namBass, namMid, namTreble, namPresence, namDepth, namOutput, namLite },
            { ampBChannel, ampBGain, ampBBass, ampBMid, ampBTreble, ampBPresence, ampBDepth, ampBMaster, ampBGate, ampBLevel,
              namBInput, namBBass, namBMid, namBTreble, namBPresence, namBDepth, namBOutput, namBLite } };
        return ids[rig == 1 ? 1 : 0];
    }
    // AMP: each circuit channel keeps its own knobs (1.4, appended). CLEAN plays the original ones above (ampGain...,
    // ampBGain...); CRUNCH and LEAD have their own. Older presets and sessions copy theirs to every channel.
    inline constexpr const char* ampCrGain = "ampCrGain";
    inline constexpr const char* ampCrBass = "ampCrBass";
    inline constexpr const char* ampCrMid = "ampCrMid";
    inline constexpr const char* ampCrTreble = "ampCrTreble";
    inline constexpr const char* ampCrPresence = "ampCrPresence";
    inline constexpr const char* ampCrDepth = "ampCrDepth";
    inline constexpr const char* ampCrMaster = "ampCrMaster";
    inline constexpr const char* ampLdGain = "ampLdGain";
    inline constexpr const char* ampLdBass = "ampLdBass";
    inline constexpr const char* ampLdMid = "ampLdMid";
    inline constexpr const char* ampLdTreble = "ampLdTreble";
    inline constexpr const char* ampLdPresence = "ampLdPresence";
    inline constexpr const char* ampLdDepth = "ampLdDepth";
    inline constexpr const char* ampLdMaster = "ampLdMaster";
    inline constexpr const char* ampBCrGain = "ampBCrGain";
    inline constexpr const char* ampBCrBass = "ampBCrBass";
    inline constexpr const char* ampBCrMid = "ampBCrMid";
    inline constexpr const char* ampBCrTreble = "ampBCrTreble";
    inline constexpr const char* ampBCrPresence = "ampBCrPresence";
    inline constexpr const char* ampBCrDepth = "ampBCrDepth";
    inline constexpr const char* ampBCrMaster = "ampBCrMaster";
    inline constexpr const char* ampBLdGain = "ampBLdGain";
    inline constexpr const char* ampBLdBass = "ampBLdBass";
    inline constexpr const char* ampBLdMid = "ampBLdMid";
    inline constexpr const char* ampBLdTreble = "ampBLdTreble";
    inline constexpr const char* ampBLdPresence = "ampBLdPresence";
    inline constexpr const char* ampBLdDepth = "ampBLdDepth";
    inline constexpr const char* ampBLdMaster = "ampBLdMaster";
    // CARVE: up to eight bells (1.4, appended). Bells 1-3 are the original ones, there by default; 4-8 wait to be added
    inline constexpr const char* peqB4Freq = "peqB4Freq";
    inline constexpr const char* peqB4Gain = "peqB4Gain";
    inline constexpr const char* peqB4Q = "peqB4Q";
    inline constexpr const char* peqB5Freq = "peqB5Freq";
    inline constexpr const char* peqB5Gain = "peqB5Gain";
    inline constexpr const char* peqB5Q = "peqB5Q";
    inline constexpr const char* peqB6Freq = "peqB6Freq";
    inline constexpr const char* peqB6Gain = "peqB6Gain";
    inline constexpr const char* peqB6Q = "peqB6Q";
    inline constexpr const char* peqB7Freq = "peqB7Freq";
    inline constexpr const char* peqB7Gain = "peqB7Gain";
    inline constexpr const char* peqB7Q = "peqB7Q";
    inline constexpr const char* peqB8Freq = "peqB8Freq";
    inline constexpr const char* peqB8Gain = "peqB8Gain";
    inline constexpr const char* peqB8Q = "peqB8Q";
    inline constexpr const char* peqB1On = "peqB1On";
    inline constexpr const char* peqB2On = "peqB2On";
    inline constexpr const char* peqB3On = "peqB3On";
    inline constexpr const char* peqB4On = "peqB4On";
    inline constexpr const char* peqB5On = "peqB5On";
    inline constexpr const char* peqB6On = "peqB6On";
    inline constexpr const char* peqB7On = "peqB7On";
    inline constexpr const char* peqB8On = "peqB8On";
    struct PeqBellIds { const char *on, *freq, *gain, *q; };
    inline constexpr int peqMaxBells = 8;
    /** CARVE's bell i (0..7). */
    inline const PeqBellIds& peqBell (int i)
    {
        static const PeqBellIds ids[peqMaxBells] {
            { peqB1On, peqB1Freq, peqB1Gain, peqB1Q }, { peqB2On, peqB2Freq, peqB2Gain, peqB2Q }, { peqB3On, peqB3Freq, peqB3Gain, peqB3Q },
            { peqB4On, peqB4Freq, peqB4Gain, peqB4Q }, { peqB5On, peqB5Freq, peqB5Gain, peqB5Q }, { peqB6On, peqB6Freq, peqB6Gain, peqB6Q },
            { peqB7On, peqB7Freq, peqB7Gain, peqB7Q }, { peqB8On, peqB8Freq, peqB8Gain, peqB8Q } };
        return ids[juce::jlimit (0, peqMaxBells - 1, i)];
    }

    struct AmpKnobIds { const char *gain, *bass, *mid, *treble, *presence, *depth, *master; };
    /** A rig's knobs for a channel (0 CLEAN, 1 CRUNCH, 2 LEAD; NAM has its own namX knobs, it gets CLEAN's here). */
    inline const AmpKnobIds& ampKnobsFor (int rig, int channel)
    {
        static const AmpKnobIds ids[2][3] {
            { { ampGain, ampBass, ampMid, ampTreble, ampPresence, ampDepth, ampMaster },
              { ampCrGain, ampCrBass, ampCrMid, ampCrTreble, ampCrPresence, ampCrDepth, ampCrMaster },
              { ampLdGain, ampLdBass, ampLdMid, ampLdTreble, ampLdPresence, ampLdDepth, ampLdMaster } },
            { { ampBGain, ampBBass, ampBMid, ampBTreble, ampBPresence, ampBDepth, ampBMaster },
              { ampBCrGain, ampBCrBass, ampBCrMid, ampBCrTreble, ampBCrPresence, ampBCrDepth, ampBCrMaster },
              { ampBLdGain, ampBLdBass, ampBLdMid, ampBLdTreble, ampBLdPresence, ampBLdDepth, ampBLdMaster } } };
        return ids[rig == 1 ? 1 : 0][juce::jlimit (0, 2, channel == 3 ? 0 : channel)];
    }

    /** A rig's cabinet parameters (0 = rig A: the original CAB ones, 1 = rig B). */
    struct CabIds { const char *type, *mic, *dist, *lowCut, *highCut, *level, *irLevel, *irMix, *irInvB; };
    inline const CabIds& cabIdsFor (int rig)
    {
        static const CabIds ids[2] {
            { cabType, cabMic, cabDist, cabLowCut, cabHighCut, cabLevel, cabIrLevel, cabIrMix, cabIrInvB },
            { cabBType, cabBMic, cabBDist, cabBLowCut, cabBHighCut, cabBLevel, cabBIrLevel, cabBIrMix, cabBIrInvB } };
        return ids[rig == 1 ? 1 : 0];
    }

    // OUTPUT / GLOBAL
    inline constexpr const char* input       = "input";        // input sensitivity (compensated at the output)
    inline constexpr const char* output      = "output";
    // AUTO: a step pattern that presses the footswitches
    inline constexpr const char* atOn        = "atOn";
    inline constexpr const char* atRun       = "atRun";        // ALWAYS / PICK / HOLD
    inline constexpr const char* atSteps     = "atSteps";
    inline constexpr const char* atDiv       = "atDiv";        // a step's length
    inline constexpr const char* atSync      = "atSync";       // the host's tempo (off, or a host without one: TEMPO)
    inline constexpr const char* atTempo     = "atTempo";
    inline constexpr const char* atStep[]    { "atS1", "atS2", "atS3", "atS4", "atS5", "atS6", "atS7", "atS8",      // bits: SHIFT A, SHIFT B, VENOM, STING
                                               "atS9", "atS10", "atS11", "atS12", "atS13", "atS14", "atS15", "atS16" };
    inline constexpr const char* switchMode  = "switchMode";   // footswitch behaviour: momentary / latch
    inline constexpr const char* scene       = "scene";        // current scene A..D of the preset
    inline constexpr const char* bypass      = "bypass";
}

namespace ParamRanges
{
    inline constexpr float outputMinDb = -24.0f;
    inline constexpr float outputMaxDb = 12.0f;
    inline constexpr float inputMinDb  = -18.0f;
    inline constexpr float inputMaxDb  = 18.0f;
}

namespace ParamChoices
{
    inline const juce::StringArray switchModes { "Momentary", "Latch" };
    inline const juce::StringArray scenes      { "A", "B", "C", "D" };
    inline const juce::StringArray autoRuns    { "Always", "Pick", "Hold" };
    inline const juce::StringArray fuzzVoices  { "Down", "Mid", "Up" };
    inline const juce::StringArray fuzzCircuits { "Jumbo", "Rust", "Torn", "Octave", "Logic" };
    // (1.3 appended five types; the selector shows them in its own order)
    inline const juce::StringArray reverbTypes { "Room", "Plate", "Hall", "Abyss", "IR", "Spring", "Chamber", "Bloom", "Reverse", "Gated" };
    inline const juce::StringArray shimmerIntervals { "+1 Oct", "+5th", "+Oct +5th", "+2 Oct", "-1 Oct" };
    inline constexpr int shimmerSemitones[] { 12, 7, 19, 24, -12 };
    // (index 3 was LO-FI, removed in 1.4.1: it plays as TAPE; the index stays so REVERSE keeps its value in old sessions)
    inline const juce::StringArray hauntModes  { "Digital", "Tape", "Analog", "Tape", "Reverse" };
    inline const juce::StringArray hauntStereo { "Mono", "Ping-Pong", "Dual" };
    inline const juce::StringArray wingsModes  { "Tremolo", "Pan", "Filter", "Stutter" };
    inline const juce::StringArray wingActions { "Play", "Repeat", "Reverse", "Half", "Stop", "Scatter" };
    inline const juce::StringArray wingSlices  { "1/4", "1/8", "1/16", "1/32", "1/64", "Step" };
    /** A SLICE in quarter notes (0 = the step's own length). */
    inline double wingSliceInBeats (int index)
    {
        static constexpr double beats[] { 1.0, 0.5, 0.25, 0.125, 0.0625, 0.0 };
        return beats[juce::jlimit (0, (int) std::size (beats) - 1, index)];
    }
    inline const juce::StringArray swarmModes  { "Chorus", "Flanger", "Phaser", "Vibe", "Vibrato", "Rotary" };
    inline const juce::StringArray swarmWaves  { "Sine", "Triangle", "Square", "Ramp Up", "Ramp Down", "Random" };
    /** SWARM's tempo values reach down to four bars (a slow flanger sweep). */
    inline const juce::StringArray swarmDivisions { "4 bars", "2 bars", "1/1", "1/2", "1/4", "1/8", "1/16",
                                                    "1/2T", "1/4T", "1/8T", "1/2D", "1/4D", "1/8D" };
    inline double swarmDivisionInBeats (int index)
    {
        static constexpr double beats[] { 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25,
                                          4.0 / 3.0, 2.0 / 3.0, 1.0 / 3.0, 3.0, 1.5, 0.75 };
        return beats[juce::jlimit (0, (int) std::size (beats) - 1, index)];
    }
    inline const juce::StringArray ampChannels { "Clean", "Crunch", "Lead", "NAM" };
    inline const juce::StringArray cabTypes    { "1x12 Open", "2x12 Open", "4x12 Brit", "4x12 Modern", "IR" };
    inline const juce::StringArray waspCharacters { "Tight", "Boost", "Smooth", "Rasp" };
    /** Ready-made WINGS step patterns, in FlowGate::Fill order. */
    inline const juce::StringArray wingFills { "Pulse", "Offbeat", "Gallop", "Triplet", "Ramp Up", "Ramp Down", "Stutter", "Glitch",
                                               "Roll", "Reverse End", "Stop End", "Scatter" };
    /** What a stomp (VENOM / STING) does to a block while held. */
    inline const juce::StringArray stompActions { "-", "On", "Off" };
    inline const juce::StringArray stepMoves { "Hold", "Up", "Down", "Random", "Reverse", "Stutter" };
    /** Ready-made TRAILS step patterns, in HiveBlock::Fill order. */
    inline const juce::StringArray trailFills { "Ladder", "Bounce", "Scatter", "Reverse", "Swell",
                                                "Echo", "Stutter", "Gallop", "Offbeat", "Glitch" };

    /** "+7 5th", "-1 oct", "+2 oct", "+19 5th+oct" ... */
    inline juce::String intervalName (int st)
    {
        static const char* names[] = { "unison", "m2", "M2", "m3", "M3", "4th", "tritone", "5th", "m6", "M6", "m7", "M7" };
        const int a = std::abs (st);
        const juce::String sign = st < 0 ? "-" : "+";
        if (a == 0)
            return "0 unison";
        if (a % 12 == 0)
            return sign + juce::String (a / 12) + " oct";
        return sign + juce::String (a) + " " + names[a % 12] + (a > 12 ? "+oct" : "");
    }

    /** Short footswitch caption: "+1 OCT", "-2 OCT", "+5TH", "-4TH", "+7 ST" ... */
    inline juce::String shiftCaption (int st)
    {
        const int a = std::abs (st);
        const juce::String sign = st < 0 ? "-" : "+";
        if (a == 0) return "SHIFT";
        if (a % 12 == 0) return sign + juce::String (a / 12) + " OCT";
        if (a == 7) return sign + "5TH";
        if (a == 5) return sign + "4TH";
        return sign + juce::String (a) + " ST";
    }
    inline const juce::StringArray hiveScales  { "4ths / 5ths", "Chromatic", "Major", "Minor", "Pentatonic", "Whole-tone", "Octaves" };
    inline const juce::StringArray queenIntervals { "Octave", "2 Octaves", "5th", "4th", "3rd", "5th below", "Octave below" };
    inline const juce::StringArray divisions   { "1/1", "1/2", "1/4", "1/8", "1/16", "1/32",
                                                 "1/4T", "1/8T", "1/16T", "1/8D", "1/16D" };

    /** Length of each tempo division, in quarter notes. */
    inline double divisionInBeats (int index)
    {
        static constexpr double beats[] { 4.0, 2.0, 1.0, 0.5, 0.25, 0.125,
                                          2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 0.75, 0.375 };
        return beats[juce::jlimit (0, (int) std::size (beats) - 1, index)];
    }
}

namespace ParamRanges
{
    inline constexpr float geqBandHz[] { 31.25f, 62.5f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f };
    inline constexpr float geqMaxDb  = 12.0f;
    inline constexpr float peqMaxDb  = 18.0f;
    inline constexpr float peqHpOff  = 10.0f;      // low cut at its minimum = off
    inline constexpr float peqLpOff  = 22000.0f;   // high cut at its maximum = off
}

/**
 * The reorderable effect chain. Every block exists once, so the host always sees the same
 * parameters; each block has a (non-automatable) slot parameter and the chain is the blocks
 * sorted by slot (ties: default order). Any combination of slot values is a valid chain, and
 * blocks added in later versions just get a default slot in between.
 */
namespace Chain
{
    // (pitch = HIVE; SHIFT was split off in beta.25 and sits right before HIVE by default)
    // (AMP and CAB came in v3.1, between HIVE and SWARM - where an amp sits on a pedalboard)
    // (WASP, the overdrive, came in v3.1 too, right in front of the AMP)
    // (HONEY, the compressor, came in 1.1 and sits first by default)
    // (HAUNT, the delay, came in 1.3, right in front of CRYPT)
    enum Block : int { pitch = 0, smoke, swarm, wings, comb, carve, crypt, shift, amp, cab, drive, honey, haunt, numBlocks };

    inline constexpr const char* slotIds[numBlocks] { "chainPitch", "chainSmoke", "chainSwarm", "chainWings",
                                                      "chainComb", "chainCarve", "chainCrypt", "chainShift",
                                                      "chainAmp", "chainCab", "chainDrive", "chainHoney", "chainHaunt" };
    // HONEY, SMOKE, SHIFT, HIVE, WASP, AMP, CAB, SWARM, WINGS, COMB, CARVE, HAUNT, CRYPT
    inline constexpr int defaultSlots[numBlocks] { 20, 10, 30, 40, 50, 60, 70, 15, 23, 26, 22, 8, 65 };
    inline constexpr int slotMax = 99;
    inline constexpr int legacyPostSmokeSlot = 35;   // old "SMOKE POST" = after SWARM, before WINGS

    inline constexpr const char* names[numBlocks]     { "HIVE", "SMOKE", "SWARM", "WINGS", "COMB", "CARVE", "CRYPT", "SHIFT", "AMP", "CAB", "WASP", "HONEY", "HAUNT" };
    inline constexpr const char* subtitles[numBlocks] { "HARMONIES", "FUZZ", "MODULATION", "RHYTHM", "GRAPHIC EQ", "PARAM EQ", "REVERB", "PITCH SHIFT",
                                                        "AMPLIFIER", "CABINET", "OVERDRIVE", "SUSTAIN", "DELAY" };

    using Order = std::array<int, numBlocks>;

    /** Blocks sorted by slot value (ties keep the default order). The default slots all differ, so this is a
        total order and std::sort needs no stable_sort (which allocates - this runs on the audio thread). */
    inline Order orderFromSlots (const std::array<float, numBlocks>& slots) noexcept
    {
        Order order;
        for (int i = 0; i < numBlocks; ++i)
            order[(size_t) i] = i;
        std::sort (order.begin(), order.end(), [&] (int a, int b)
        {
            const int sa = juce::roundToInt (slots[(size_t) a]), sb = juce::roundToInt (slots[(size_t) b]);
            return sa != sb ? sa < sb : defaultSlots[a] < defaultSlots[b];
        });
        return order;
    }

    /** Where a block sits: in the main (series) line, or on parallel path A (upper) / B (lower). */
    enum Lane : int { series = 0, pathA, pathB };
    inline constexpr const char* laneIds[numBlocks] { "lanePitch", "laneSmoke", "laneSwarm", "laneWings",
                                                      "laneComb", "laneCarve", "laneCrypt", "laneShift",
                                                      "laneAmp", "laneCab", "laneDrive", "laneHoney", "laneHaunt" };
    /** A / B balance of each split, numbered left to right (a fifth split shares the fourth's mix). */
    inline constexpr int maxSplits = 4;
    inline constexpr const char* parallelMixIds[maxSplits] { "chainParMix", "chainParMix2", "chainParMix3", "chainParMix4" };

    using Lanes = std::array<int, numBlocks>;

    /** Order + lanes: everything the audio thread needs to route the chain. */
    struct Layout
    {
        Order order {};
        Lanes lanes {};
        bool operator== (const Layout& o) const noexcept { return order == o.order && lanes == o.lanes; }
        bool operator!= (const Layout& o) const noexcept { return ! (*this == o); }
    };

    /**
     * The routing a layout means: a sequence of stages, each either one series block or a split
     * (path A || path B, then a merge). Parallel blocks that follow each other in the order form
     * one split; a series block between them starts a new one:
     *     FX1 -> [FX2 || FX3] -> FX4 -> [FX5 || FX6] -> FX7
     * An empty path carries the dry signal (parallel blend).
     */
    struct Stage
    {
        bool parallel = false;
        int block = -1;                      // series stage
        std::array<int, numBlocks> a {}, b {};
        int numA = 0, numB = 0;
        int split = -1;                      // index of the split (its MIX parameter)
    };

    struct Plan
    {
        std::array<Stage, numBlocks> stages {};
        int numStages = 0, numSplits = 0;
    };

    inline Plan planFor (const Layout& l) noexcept
    {
        Plan p;
        for (int blk : l.order)
        {
            const int lane = l.lanes[(size_t) blk];
            if (lane == series)
            {
                auto& st = p.stages[(size_t) p.numStages++];
                st = {};
                st.block = blk;
                continue;
            }
            if (p.numStages == 0 || ! p.stages[(size_t) p.numStages - 1].parallel)
            {
                auto& st = p.stages[(size_t) p.numStages++];
                st = {};
                st.parallel = true;
                st.split = juce::jmin (p.numSplits++, maxSplits - 1);
            }
            auto& st = p.stages[(size_t) p.numStages - 1];
            if (lane == pathA) st.a[(size_t) st.numA++] = blk;
            else               st.b[(size_t) st.numB++] = blk;
        }
        return p;
    }

    inline Order defaultOrder() noexcept
    {
        std::array<float, numBlocks> slots;
        for (int i = 0; i < numBlocks; ++i)
            slots[(size_t) i] = (float) defaultSlots[i];
        return orderFromSlots (slots);
    }

    /** Slot values that realise an order: evenly spread over 0..slotMax, so the last blocks never pile up
        on slotMax (where ties would fall back to the default order). */
    inline constexpr int slotSpacing = slotMax / (numBlocks + 1);
    inline std::array<float, numBlocks> slotsForOrder (const Order& order) noexcept
    {
        std::array<float, numBlocks> slots {};
        for (int pos = 0; pos < numBlocks; ++pos)
            slots[(size_t) order[(size_t) pos]] = (float) (slotSpacing * (pos + 1));
        return slots;
    }
}

/** The footswitches: SHIFT A / B, VENOM, STING - they follow MOMENTARY / LATCH. */
inline bool isFootswitchParameter (const juce::String& id)
{
    return id == ParamIDs::oct1 || id == ParamIDs::oct2 || id == ParamIDs::magicHold || id == ParamIDs::stingHold;
}

/** Performance switches: not stored in presets (like a pedal's footswitch position). */
inline bool isPerformanceParameter (const juce::String& id)
{
    return id == ParamIDs::bypass || isFootswitchParameter (id) || id == ParamIDs::scene || id == ParamIDs::outLoop;
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
