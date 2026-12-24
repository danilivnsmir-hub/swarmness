#include "PresetManager.h"
#include "../Version.h"
#include "../UndoHistory.h"
#include "../Parameters.h"
#include "../DSP/HiveBlock.h"
#include "../DSP/FlowGate.h"

const juce::String PresetManager::extension = ".swpreset";

namespace
{
    /** Footswitches and the footswitch mode are performance settings, not part of a sound. */
    bool isPresetParameter (const juce::String& id)
    {
        return ! isPerformanceParameter (id) && id != ParamIDs::switchMode;
    }

    constexpr int kMaxName = 64;
}

juce::String PresetManager::sanitiseName (const juce::String& name)
{
    return juce::File::createLegalFileName (name.trim()).substring (0, kMaxName).trim();
}

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& state)
    : apvts (state)
{
    initialiseFactoryPresets();
    moveUnsupportedPresets (getPresetsDirectory());
    renameShadowedPresets();
    takeSnapshot();
}

int PresetManager::moveUnsupportedPresets (const juce::File& dir)
{
    // The first Swarmness versions (the old 1.x / 2.x numbering) wrote presets into the same folder (normalised values, no "plugin" tag).
    // They cannot be read any more: move them into a sub-folder instead of listing broken presets.
    int moved = 0;
    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*" + extension))
    {
        const auto json = juce::JSON::parse (f);
        if (! json.isObject() || json["plugin"].toString() == "Swarmness")
            continue;   // (not an object: a file that cannot be read right now - locked, still in the cloud - stays)
        const auto oldDir = dir.getChildFile ("Old presets (unsupported)");
        oldDir.createDirectory();
        if (f.moveFileTo (oldDir.getNonexistentChildFile (f.getFileNameWithoutExtension(), extension, false)))
            ++moved;
    }
    return moved;
}

void PresetManager::renameShadowedPresets()
{
    // an update can bring a factory preset with the name of a user's own: the factory one would always win
    const auto dir = getPresetsDirectory();
    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*" + extension))
        if (const auto name = f.getFileNameWithoutExtension(); isFactoryPreset (name))
        {
            const bool starred = isFavourite (name);
            const auto renamed = dir.getNonexistentChildFile (name + " (user)", extension, false);
            if (f.moveFileTo (renamed) && starred)
                setFavourite (renamed.getFileNameWithoutExtension(), true);   // (which of the two was meant is not known: both keep the star)
        }
}

//==============================================================================
void PresetManager::initialiseFactoryPresets()
{
    using namespace ParamIDs;

    // Presets store the sound; the footswitches (SHIFT A / B, VENOM) are played live.
    // Internal IDs: rb* = HIVE, stingMix = SHIFT MIX, fuzz* = SMOKE, flow* = WINGS, panic = ANGER,
    // chaos = FRENZY, speed = BUZZ, rbPrimary = DRONE, rbSecondary = QUEEN, rbMagic = TRAILS.
    // Wings division indices: 3 = 1/8, 4 = 1/16, 5 = 1/32
    const auto trailFill = hivePatternLegacy;   // a ready-made TRAILS step pattern (HiveBlock::Fill), expanded below
    const juce::String recipes ("Pitch tricks - footswitches");
    const juce::String basics ("Start here"), stingCat ("Pitch tricks - footswitches"), hiveCat ("Harmonies & pitch delays"),
                       texture ("Fuzz & textures"), attack ("Rhythm & glitch"), space ("Chain tricks"),
                       amps ("Rigs - clean, crunch, metal"), delays ("Delays & spaces");
    // AMP channels: 0 CLEAN, 1 CRUNCH, 2 LEAD. CAB types: 0 1x12, 1 2x12, 2 4x12 BRIT, 3 4x12 MOD
    // Chain slots (lower = earlier). Defaults: SMOKE 10, SHIFT 15, HIVE 20, WASP 22, AMP 23, CAB 26, SWARM 30, WINGS 40,
    // COMB 50, CARVE 60, CRYPT 70.
    const juce::String slotHive (Chain::slotIds[Chain::pitch]),   // 27 = after the CAB: a delay / harmony on a clean rig sits behind the amp
                       slotCrypt (Chain::slotIds[Chain::crypt]), slotCarve (Chain::slotIds[Chain::carve]),
                       slotComb (Chain::slotIds[Chain::comb]), slotSmoke (Chain::slotIds[Chain::smoke]);

    factoryPresets = {
        // ---------------------------------------------------------------- basics
        { "Init", basics, "Everything off: the plug-in is transparent. Start here.", {} },
        { "Clean Shift", basics, "Pure octave shifter on the clean modern engine (RAW off). Hold SHIFT A (+1 oct) / SHIFT B (+2 oct) for a clean, instant jump.",
          { { rise, 0 }, { fall, 0 }, { rbRaw, 0 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 } } },
        { "Slow Rise", basics, "RISE and FALL: hold a footswitch and the pitch sweeps up over ~1 s; release and it slides back down over ~1.5 s.",
          { { rise, 950 }, { fall, 1500 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 } } },
        { "Sticky Clean", amps, "HONEY into the VELVET clean: a compressor pedal in front of the amp - even picking, sticky sustain, a little SWARM.",
          { { hnOn, 1 }, { hnSustain, 65 }, { hnAttack, 70 }, { hnBlend, 100 }, { hnLevel, 1 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 3 }, { ampTreble, 6 }, { ampLevel, 6 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 30 },
            { swarmOn, 1 }, { swarmMix, 25 }, { swarmDepth, 35 } } },
        // ---------------------------------------------------------------- recipes
        { "Panic - Octave Panic", recipes, "Fuzz into a footswitch octave: SMOKE into SHIFT. Hold SHIFT A (+1 oct) or SHIFT B (+2 oct); ANGER sours it, FRENZY throws the pitch around, BUZZ grinds, RISE slides into the note.",
          { { rise, 25 }, { fall, 40 }, { panic, 55 }, { chaos, 20 }, { speed, 35 },
            { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 80 }, { fuzzTone, 55 }, { fuzzScoop, 35 }, { fuzzSag, 30 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 }, { revOn, 1 }, { revType, 0 }, { revMix, 12 }, { revDecay, 1.2f } } },
        { "Panic - Siren Sweep", recipes, "Slow RISE, fast FALL: hold SHIFT B and the note screams up two octaves into a ducked HALL; BUZZ adds the ring-mod / flanger grind. Tap the switch in rhythm for sirens.",
          { { rise, 220 }, { fall, 70 }, { panic, 30 }, { chaos, 8 }, { speed, 60 },
            { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 85 }, { fuzzTone, 50 }, { fuzzScoop, 45 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 2.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 30 }, { revOn, 1 }, { revType, 2 }, { revMix, 22 }, { revDecay, 3.5f }, { revDuck, 40 } } },
        { "Glitch Steps", recipes, "STEPS 'Glitch': 16 repeats, each doing something else - up, backwards, random, silent - chopped short by GATE and locked to 1/16.",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 55 }, { rbTracking, 90 }, { rbMagic, 70 }, { trailFill, 9 }, { trChop, 47 },
            { rbSync, 1 }, { rbDiv, 4 }, { rbTone, 60 }, { rbMix, 70 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 9 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 18 } } },
        { "Gallop Octaves", recipes, "STEPS 'Gallop' (x - x x): octave repeats in a gallop rhythm at 1/16 over a crunch amp - for tremolo-picked riffs.",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 55 }, { rbTracking, 85 }, { rbMagic, 60 }, { trailFill, 7 }, { trChop, 32 },
            { rbSync, 1 }, { rbDiv, 4 }, { rbTone, 60 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampLevel, 3 }, { ampGain, 4 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 },
            { slotHive, 27 }, { rbMix, 60 } } },
        // ----------------------------------------------------------------- SHIFT + MANGLE
        { "Killer Bee", stingCat, "The all-rounder: a bit of ANGER, FRENZY and BUZZ plus SMOKE in front. Hold SHIFT B (+2 oct) for the full shriek.",
          { { rise, 30 }, { panic, 45 }, { chaos, 30 }, { speed, 25 }, { fuzzOn, 1 }, { fuzz, 60 }, { fuzzTone, 55 }, { fuzzScoop, 50 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 } } },
        { "Stacked Octaves", stingCat, "STACK on: SHIFT A = +1 oct, SHIFT B = +2 oct. Hold A, then add B - a second voice splits off and both octaves ring together; let go of B and it merges back.",
          { { shStack, 1 }, { rise, 40 }, { fall, 120 }, { stingMix, 70 }, { panic, 10 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 }, { revOn, 1 }, { revType, 1 }, { revMix, 16 } } },
        { "Power Stack", stingCat, "STACK with SHIFT A = -1 oct and SHIFT B = +7 (fifth): hold both for a sub-octave power chord out of one note, into SMOKE after it.",
          { { shStack, 1 }, { shiftA, -12 }, { shiftB, 7 }, { rise, 0 }, { fall, 30 }, { stingMix, 55 },
            { fuzzOn, 1 }, { slotSmoke, 21 }, { fuzzVoice, 0 }, { fuzz, 70 }, { fuzzScoop, 35 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4 }, { ampBass, 6 }, { ampMid, 6 }, { ampTreble, 5 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 40 }, { cabDist, 20 }, { inGate, 30 } } },
        { "Dive Bomb", stingCat, "SHIFT A = -1 oct, SHIFT B = -2 oct with a long RISE and a snappy FALL: hold for a slow dive, release to snap back, into SMOKE and the amp.",
          { { shiftA, -12 }, { shiftB, -24 }, { rise, 450 }, { fall, 60 }, { panic, 15 }, { fuzzOn, 1 }, { slotSmoke, 21 }, { fuzzVoice, 0 }, { fuzz, 70 }, { fuzzTone, 35 }, { fuzzScoop, 30 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 2 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 } } },
        // ------------------------------------------------------------------ HIVE
        { "Harmony Fifth", hiveCat, "Tight, clean harmony on the modern engine (RAW off): a fifth above (DRONE) plus its octave (QUEEN), a touch of SWARM, a quarter-note HAUNT echo and a PLATE - a harmony lead ready to play. "
                                           "Scenes: FIFTH, TRIAD (a third and a fifth in MAJOR), OCTAVE, LEAD (a smooth drive, more echo).",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 7 }, { rbPrimary, 60 }, { rbSecondary, 25 }, { rbTracking, 95 }, { rbTone, 70 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 15 }, { revDecay, 2.5f }, { swarmOn, 1 }, { swarmMix, 20 }, { swarmDepth, 30 }, { dlOn, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 25 }, { dlMix, 20 }, { dlHighCut, 6500 }, { dlLowCut, 150 }, { dlDuck, 30 } } },
        { "Atonal Detune", hiveCat, "SNAP off: a quarter-tone-flat double. Instantly wrong in the best way.",
          { { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, -0.4f }, { rbPrimary, 85 }, { rbTracking, 100 }, { rbTone, 65 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { rbMix, 60 }, { revOn, 1 }, { revType, 0 }, { revMix, 15 } } },
        { "Honey Ladder", hiveCat, "TRAILS synced to 1/8 notes: an octave ladder that climbs in time with the song. "
                                         "Scenes: OCTAVES, FIFTHS, SCALE RUN (sixteenths up the major scale, chopped), FALLING (octaves down).",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 50 }, { rbTracking, 85 }, { rbMagic, 65 }, { rbSync, 1 }, { rbDiv, 3 }, { rbTone, 60 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { rbMix, 55 }, { revOn, 1 }, { revType, 1 }, { revMix, 20 }, { revDecay, 3 } } },
        { "Descending Spiral", hiveCat, "Negative PITCH with TRAILS: notes fall away in a spiral of fourths. "
                                                 "Scenes: FOURTHS, MINOR FALL (down the minor scale), SPIRAL (every frequency 40 Hz lower each time - "
                                                 "metallic, endless), ABYSS (a huge dark space).",
          { { rbOn, 1 }, { rbPitch, -5 }, { rbPrimary, 65 }, { rbTracking, 70 }, { rbMagic, 70 }, { rbTime, 240 }, { rbTone, 40 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { rbMix, 60 }, { revOn, 1 }, { revType, 2 }, { revMix, 25 }, { revDecay, 4 } } },
        { "Drowning Hive", hiveCat, "Atonal down-shift, loose tracking, a little MANGLE and long TRAILS through the deep SWARM into a dark ABYSS that SHIMMERs an octave down: moaning, gurgling, sinking. Hold STING to freeze it into a drone.",
          { { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, -1.7f }, { rbPrimary, 70 }, { rbSecondary, 30 }, { rbTracking, 35 },
            { rbMagic, 85 }, { rbTime, 320 }, { rbTone, 30 }, { swarmOn, 1 }, { swarmDeep, 1 }, { swarmMix, 55 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { rbMix, 70 }, { hvMangle, 25 }, { revOn, 1 }, { revType, 3 }, { revMix, 32 }, { revDecay, 6 }, { revTone, 30 }, { revShimmer, 30 }, { revShimmerPitch, 4 }, { stingOutFreeze, 1 } } },
        { "Bounce Trill", hiveCat, "STEPS 'Bounce' (DOWN / UP): the repeats flip between a fifth up and your note - a trill that stays in key and fades out. "
                                           "Scenes: FIFTH, TRILL (a step of the major scale), MINOR THIRD, OCTAVE.",
          { { rbOn, 1 }, { rbPitch, 7 }, { rbPrimary, 60 }, { rbTracking, 85 }, { rbMagic, 70 }, { trailFill, 1 }, { rbTime, 150 }, { rbTone, 60 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 15 } } },
        { "Reverse Hive", hiveCat, "STEPS 'Reverse': an octave voice whose repeats play backwards - ghostly swells that breathe in before every note, and a REVERSE HAUNT turns your phrases around behind them.",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 55 }, { rbTracking, 85 }, { rbMagic, 65 }, { trailFill, 3 }, { rbTime, 380 }, { rbTone, 50 }, { rbMix, 65 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4 }, { dlOn, 1 }, { dlMode, 4 }, { dlStereo, 2 }, { dlTime, 520 }, { dlFeedback, 30 }, { dlMix, 32 }, { dlHighCut, 7000 }, { dlLowCut, 150 } } },
        { "Pitch Delay", hiveCat, "HIVE as a delay: DRY feeds the repeats from your note, every repeat climbs a fifth (all UP) - the classic climbing pitch delay. DRONE off. "
                                         "Scenes: FIFTHS, MINOR RUN (up the minor scale in eighths), SPIRAL (50 Hz further each repeat), MELODY "
                                         "(the repeats play a phrase, two of them sliding).",
          { { rbOn, 1 }, { trDry, 1 }, { rbPrimary, 0 }, { rbPitch, 7 }, { rbTracking, 100 }, { rbMagic, 60 }, { rbTime, 320 }, { rbTone, 55 }, { rbMix, 50 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 } } },
        { "Dotted Echo", delays, "The classic dotted eighth: a clean DIGITAL HAUNT locked to 1/8D, every note answered between the beats - a clean amp, a little SWARM, a PLATE behind.",
          { { dlOn, 1 }, { dlMode, 0 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 38 }, { dlMix, 34 }, { dlHighCut, 7500 }, { dlLowCut, 120 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 6 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { swarmOn, 1 }, { swarmMix, 18 }, { swarmDepth, 30 }, { revOn, 1 }, { revType, 1 }, { revMix, 14 }, { revDecay, 2.2f } } },
        { "Venom Overload", hiveCat, "Long octave TRAILS on a crunch amp. Hold the VENOM footswitch: it takes off into self-oscillating squalls and drags SHIFT A in (LINK).",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 50 }, { rbTracking, 60 }, { rbMagic, 92 }, { rbTone, 45 }, { linkOct1, 1 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampLevel, 3 }, { ampGain, 4 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { revOn, 1 }, { revType, 2 }, { revMix, 20 }, { revDuck, 40 } } },
        // ------------------------------------------------------------- textures
        { "Swarm Cloud", texture, "DEEP SWARM over a barely-detuned double into a moving HALL: wide, seasick, huge. Hold STING to freeze the tail.",
          { { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, 0.2f }, { rbPrimary, 40 }, { rbTracking, 90 },
            { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 75 }, { swarmRate, 0.35f }, { swarmMix, 65 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { revOn, 1 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4.5f }, { revMod, 50 }, { stingFreeze, 1 } } },
        { "Jumbo Smoke", texture, "Jumbo fuzz: MID voice, huge sustain and a deep SCOOP - the wall-of-fuzz starting point.",
          { { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 90 }, { fuzzTone, 45 }, { fuzzScoop, 75 }, { fuzzSag, 55 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 } } },
        { "Doom Cathedral", texture, "DOWN voice: crushing low-mids and the full bottom end, a little CLEAN under it and a lot of SAG - every note sags and blooms into a ducked ABYSS that growls an octave below (SHIMMER -1 OCT). Hold STING to freeze the tail.",
          { { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 85 }, { fuzzTone, 35 }, { fuzzScoop, 15 }, { fuzzBlend, 20 }, { fuzzSag, 80 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4 }, { ampBass, 6 }, { ampMid, 6 }, { ampTreble, 5 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 40 }, { cabDist, 20 }, { inGate, 40 }, { revOn, 1 }, { revType, 3 }, { revMix, 24 }, { revDecay, 6 }, { revTone, 35 }, { revDuck, 55 }, { revLowCut, 200 }, { stingFreeze, 1 }, { revShimmer, 22 }, { revShimmerPitch, 4 } } },
        { "Glare Scream", texture, "UP voice with GLARE: tight, screaming upper mids and a gated octave-up that rips on hard picking.",
          { { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 75 }, { fuzzTone, 60 }, { fuzzScoop, 30 }, { fuzzGlare, 70 }, { fuzzSag, 15 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 } } },
        { "Smoked Out", texture, "SMOKE with GATE, heavy SAG and a little CRUSH: a dying battery - notes sag, bloom, then sputter and tear apart as they decay.",
          { { fuzzOn, 1 }, { fuzz, 85 }, { fuzzGate, 75 }, { fuzzTone, 45 }, { fuzzScoop, 50 }, { fuzzSag, 90 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 }, { fuzzCrush, 15 } } },
        { "Wing Beat Breakdown", texture, "Tempo-synced 1/16 hard WINGS gate on SMOKE. Hold SHIFT A for angry stabs.",
          { { rise, 0 }, { fall, 0 }, { panic, 30 }, { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 80 }, { fuzzScoop, 60 }, { fuzzBlend, 15 }, { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 4 }, { flowHard, 1 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4 }, { ampBass, 6 }, { ampMid, 6 }, { ampTreble, 5 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 40 }, { cabDist, 20 }, { inGate, 30 }, { fuzzCrush, 20 } } },
        { "Gallop Gate", texture, "WINGS as a pattern gate: the Gallop fill (on, off, on, on) over a quarter note - a rhythm the amp plays for you. Change DIV for the tempo feel.",
          { { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 2 }, { flowHard, 1 }, { flowAmount, 100 }, { wgSteps, 4 }, { wgLevels[0], 100 }, { wgLevels[1], 0 }, { wgLevels[2], 100 }, { wgLevels[3], 100 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 6 }, { cabOn, 1 }, { cabType, 2 } } },
        { "Glitch Wings", texture, "A 16-step Glitch pattern over one bar, smooth, on a crushed fuzz into a HALL: broken, stuttering textures that still follow the song.",
          { { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 60 }, { flowOn, 1 }, { flowSync, 1 }, { flowDiv, 0 }, { flowHard, 0 }, { flowAmount, 90 },
            { wgSteps, 16 }, { wgLevels[0], 100 }, { wgLevels[1], 80 }, { wgLevels[2], 0 }, { wgLevels[3], 100 }, { wgLevels[4], 60 }, { wgLevels[5], 0 }, { wgLevels[6], 100 }, { wgLevels[7], 70 },
            { wgLevels[8], 100 }, { wgLevels[9], 0 }, { wgLevels[10], 50 }, { wgLevels[11], 100 }, { wgLevels[12], 0 }, { wgLevels[13], 100 }, { wgLevels[14], 70 }, { wgLevels[15], 90 },
            { revOn, 1 }, { revType, 2 }, { revMix, 30 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 2.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 30 }, { fuzzCrush, 25 } } },
        { "Bitten Smoke", texture, "SMOKE with CRUSH: the fuzz through a 6-bit, 8 kHz grinder - digital splinters on top of the diodes, the CLEAN underneath keeps the note readable.",
          { { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 65 }, { fuzzScoop, 30 }, { fuzzBlend, 20 }, { fuzzCrush, 70 }, { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 3 }, { cabOn, 1 }, { cabType, 2 }, { inGate, 30 } } },
        { "Bell Swarm", texture, "SWARM DEEP with RING up: the chorus voices ring-modulated into metallic bells over the dry note - clangs and sum tones, a HALL behind it SHIMMERing a fifth up: a bell organ. Hold STING to freeze the bells.",
          { { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 40 }, { swarmRate, 0.4f }, { swarmMix, 60 }, { swarmRing, 72 }, { revOn, 1 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 }, { stingFreeze, 1 }, { revShimmer, 30 }, { revShimmerPitch, 1 } } },
        { "Ghost Swarm", texture, "Smooth WINGS tremolo, a quiet octave-up DRONE with trails and SWARM - eerie clean parts.",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 30 }, { rbMagic, 35 }, { rbTime, 300 }, { rbTracking, 85 }, { rbTone, 45 },
            { swarmOn, 1 }, { swarmMix, 35 }, { flowOn, 1 }, { flowHard, 0 }, { flowSpeed, 5.5f }, { flowAmount, 70 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { rbMix, 55 }, { revOn, 1 }, { revType, 2 }, { revMix, 30 }, { revDecay, 4 } } },
        // ---------------------------------------------------------- swarm attack
        { "Broken Radio", attack, "Atonal loose MANGLEd HIVE, crushed dark SMOKE after it and WINGS tremolo, bouncing through a dark, narrow, warbling TAPE echo: a dying transmission. Hold STING and it freezes on the last word.",
          { { rbOn, 1 }, { rbSnap, 0 }, { rbPitch, -2.6f }, { rbPrimary, 80 }, { rbTracking, 15 }, { rbTone, 30 },
            { fuzzOn, 1 }, { slotSmoke, 21 }, { fuzz, 45 }, { fuzzTone, 20 },
            { flowOn, 1 }, { flowHard, 0 }, { flowSpeed, 6.0f }, { flowAmount, 60 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 2 }, { ampBass, 3 }, { ampTreble, 4 }, { cabOn, 1 }, { cabType, 0 }, { cabMic, 60 }, { cabDist, 60 }, { rbMix, 70 }, { hvMangle, 40 }, { fuzzCrush, 40 }, { stingOutFreeze, 1 }, { dlOn, 1 }, { dlMode, 1 }, { dlStereo, 1 }, { dlTime, 290 }, { dlFeedback, 48 }, { dlMix, 38 }, { dlDrive, 55 }, { dlMod, 55 }, { dlLowCut, 350 }, { dlHighCut, 2600 } } },
        { "Hive Collapse", attack, "Everything at once, destroyed: HIVE fully wet and MANGLEd, a crushed, sagging SMOKE after it, LEAD underneath. Built for beds: hold STING and the whole output freezes into a pad to play over; VENOM drags it all two octaves up (HIVE runs INTO SHIFT).",
          { { panic, 40 }, { chaos, 40 }, { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 60 }, { rbMagic, 100 }, { rbTracking, 55 },
            { juce::String (Chain::slotIds[Chain::shift]), 25 },
            { fuzzOn, 1 }, { slotSmoke, 21 }, { fuzz, 75 }, { fuzzScoop, 60 }, { fuzzGlare, 40 }, { fuzzGate, 0 }, { linkOct2, 1 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 3 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 }, { hvMangle, 66 }, { rbMix, 100 }, { fuzzSag, 60 }, { fuzzCrush, 30 }, { fuzzTone, 45 }, { stingOutFreeze, 1 } } },
        // ------------------------------------------------------- chain, EQ & CRYPT
        { "Crypt Doom", space, "DOWN SMOKE into a huge dark ABYSS. CARVE cuts the mud under the fuzz and DUCK keeps the riffs clear - the tail blooms in the gaps.",
          { { fuzzOn, 1 }, { fuzzVoice, 0 }, { fuzz, 85 }, { fuzzTone, 40 }, { fuzzScoop, 20 }, { fuzzSag, 70 },
            { peqOn, 1 }, { peqHpFreq, 70 }, { peqB1Freq, 300 }, { peqB1Gain, -3 }, { peqB1Q, 1.2f }, { peqLpFreq, 9000 },
            { revOn, 1 }, { revType, 3 }, { revDecay, 7 }, { revMix, 32 }, { revTone, 35 }, { revLowCut, 180 }, { revDuck, 55 }, { revPreDelay, 40 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4 }, { ampBass, 6 }, { ampMid, 6 }, { ampTreble, 5 }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 40 }, { cabDist, 20 }, { inGate, 30 } } },
        { "Smoke in the Crypt", space, "Chain reordered: CRYPT runs INTO SMOKE. The fuzz eats the whole reverb - a sustaining, blooming wall of noise.",
          { { slotCrypt, 5 }, { revOn, 1 }, { revType, 2 }, { revDecay, 3.5f }, { revMix, 55 }, { revTone, 45 },
            { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 80 }, { fuzzScoop, 55 }, { fuzzSag, 40 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 } } },
        { "Tight Before Smoke", space, "CARVE moved in front of SMOKE: low cut and a mid push tighten the fuzz like a boost before an amp - palm mutes stay articulate.",
          { { slotCarve, 5 }, { peqOn, 1 }, { peqHpFreq, 120 }, { peqB2Freq, 900 }, { peqB2Gain, 5 }, { peqB2Q, 0.8f },
            { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 70 }, { fuzzScoop, 35 }, { fuzzGate, 10 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 2.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 30 } } },
        { "Comb Smile", space, "COMB after SMOKE: the classic scooped 'smile' - deep lows, carved mids, sizzling top.",
          { { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 75 }, { fuzzScoop, 20 },
            { geqOn, 1 }, { geqBands[1], 3 }, { geqBands[2], 4 }, { geqBands[3], 1 }, { geqBands[4], -4 },
            { geqBands[5], -5 }, { geqBands[6], -2 }, { geqBands[7], 3 }, { geqBands[8], 2 }, { geqBands[9], -6 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 2.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 30 } } },
        { "Hive Cathedral", space, "Octave-up HIVE voices with TRAILS drowning in a bright PLATE that SHIMMERs an octave up - choir-like, holy and wrong. Hold STING to freeze the choir.",
          { { rbOn, 1 }, { rbPitch, 12 }, { rbPrimary, 45 }, { rbSecondary, 20 }, { rbMagic, 45 }, { rbTime, 260 }, { rbTracking, 85 }, { rbTone, 55 },
            { revOn, 1 }, { revType, 1 }, { revDecay, 5 }, { revMix, 50 }, { revTone, 65 }, { revMod, 50 }, { revPreDelay, 25 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 },
            { slotHive, 27 }, { rbMix, 60 }, { stingFreeze, 1 }, { revShimmer, 25 } } },
        { "Parallel Smoke", space, "SMOKE on parallel path A, path B left empty = your dry signal. The A/B MIX at the merge blends clean attack and low end under a full fuzz.",
          { { juce::String (Chain::laneIds[Chain::smoke]), 1 }, { Chain::parallelMixIds[0], 35 },
            { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 90 }, { fuzzScoop, 60 }, { fuzzSag, 50 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 2.5 }, { ampMid, 5.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 30 } } },
        { "Split Swarm", space, "Parallel paths: SWARM on A; on B a fully wet TAPE echo into a fully wet HALL - the chorus stays tight, the echoes and the reverb never smear it; A / B MIX at the merge.",
          { { juce::String (Chain::laneIds[Chain::swarm]), 1 }, { juce::String (Chain::laneIds[Chain::crypt]), 2 }, { slotCrypt, 35 }, { Chain::parallelMixIds[0], 45 },
            { swarmOn, 1 }, { swarmDepth, 70 }, { swarmRate, 0.8f }, { swarmMix, 50 },
            { revOn, 1 }, { revType, 2 }, { revDecay, 4 }, { revMix, 100 }, { revTone, 55 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampTreble, 6 }, { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 25 }, { juce::String (Chain::laneIds[Chain::haunt]), 2 }, { juce::String (Chain::slotIds[Chain::haunt]), 34 }, { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 40 }, { dlMix, 100 }, { dlMod, 25 }, { dlHighCut, 5000 }, { dlLowCut, 150 } } },
        { "Chug Room", space, "SMOKE with a tight ROOM that ducks hard while you play - space between the chugs, dry and punchy on them.",
          { { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 70 }, { fuzzScoop, 45 }, { fuzzGate, 15 },
            { revOn, 1 }, { revType, 0 }, { revDecay, 1.1f }, { revMix, 35 }, { revDuck, 80 }, { revLowCut, 250 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampLevel, 0 }, { ampGain, 1.5 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 }, { ampMid, 5.5f } } },
        // ------------------------------------------------------------- rigs for the job (CLEAN = VELVET, CRUNCH = BRIT, LEAD = STEEL)
        { "Chorus Clean", amps, "The everyday clean: HONEY evens the picking, VELVET into an open 2x12, a touch of SWARM and a short ROOM. Verses, arpeggios, chords.",
          { { hnOn, 1 }, { hnSustain, 35 }, { hnAttack, 60 }, { hnBlend, 80 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampBass, 5 }, { ampMid, 5 }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 20 }, { cabDist, 30 },
            { swarmOn, 1 }, { swarmDepth, 35 }, { swarmRate, 0.5f }, { swarmMix, 30 },
            { revOn, 1 }, { revType, 0 }, { revMix, 18 }, { revDecay, 1.2f } } },
        { "Clean Clouds", amps, "Clean into a diffused ping-pong HAUNT and a huge, ducking BLOOM with deep SWARM: pads and swells that rise between the notes, not over them.",
          { { hnOn, 1 }, { hnSustain, 50 }, { hnAttack, 70 }, { hnBlend, 100 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 9 }, { ampGain, 2.5 }, { ampBass, 4.5f }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 40 },
            { swarmOn, 1 }, { swarmDeep, 1 }, { swarmDepth, 55 }, { swarmRate, 0.3f }, { swarmMix, 40 },
            { revOn, 1 }, { revType, 7 }, { revMix, 42 }, { revDecay, 7 }, { revPreDelay, 60 }, { revTone, 55 }, { revDuck, 45 }, { revMod, 50 }, { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 42 }, { dlMix, 24 }, { dlDiffuse, 55 }, { dlHighCut, 5500 }, { dlLowCut, 200 }, { dlMod, 20 }, { dlDuck, 35 } } },
        { "Shimmer Clean", amps, "Shimmer: an octave-up HIVE with long trails feeds a long HALL - the pad under the notes climbs an octave, and the HALL SHIMMERs a fifth on top - an organ that keeps ringing. Chords, slow lines.",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 12 }, { rbPrimary, 30 }, { rbTracking, 90 }, { rbMagic, 70 }, { rbTime, 400 }, { rbTone, 55 }, { rbMix, 40 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 9 }, { ampGain, 2.5 }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 35 },
            { revOn, 1 }, { revType, 2 }, { revMix, 45 }, { revDecay, 8 }, { revTone, 60 }, { revMod, 40 }, { revDuck, 30 },
            { slotHive, 27 }, { revShimmer, 30 }, { revShimmerPitch, 1 } } },
        { "Blues Drive", amps, "SMOOTH overdrive at a low DRIVE into VELVET on the edge: it breaks up when you dig in and cleans up with the volume knob. A 1x12, miked a little off, and the SPRING tank of a combo behind it.",
          { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 3 }, { drvVolume, 5 }, { drvBright, 5.5f }, { drvAttack, 3 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 5 }, { ampBass, 5 }, { ampMid, 5.5f }, { ampTreble, 5.5f }, { ampMaster, 4 }, { ampLevel, 0 },
            { cabOn, 1 }, { cabType, 0 }, { cabMic, 35 }, { cabDist, 25 },
            { revOn, 1 }, { revType, 5 }, { revMix, 18 }, { revDecay, 2.0f } } },
        { "Rock Rhythm", amps, "BRIT with the gain up for rock rhythm: barking mids, a tight bottom, the 4x12 miked straight. The chain GATE keeps the stops clean.",
          { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 6.5f }, { ampBass, 5.5f }, { ampMid, 6.5f }, { ampTreble, 6 }, { ampPresence, 6 }, { ampDepth, 5.5f }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 10 }, { inGate, 35 } } },
        { "Classic Fuzz Rock", amps, "A UP fuzz at half way into a barely-crunching BRIT: the fuzz does the hair, the amp the body. Riffs and lead with a '70s edge and a short TAPE slap.",
          { { fuzzOn, 1 }, { fuzzVoice, 2 }, { fuzz, 55 }, { fuzzTone, 55 }, { fuzzScoop, 25 }, { fuzzBlend, 15 }, { fuzzSag, 30 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 3 }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 5.5f }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 35 }, { cabDist, 15 }, { inGate, 30 }, { dlOn, 1 }, { dlMode, 1 }, { dlTime, 140 }, { dlFeedback, 15 }, { dlMix, 24 }, { dlMod, 15 } } },
        { "Modern Rhythm", amps, "The modern metal rhythm rig: TIGHT WASP as a boost in front of STEEL, PRESENCE and DEPTH up, the 4x12 MOD close to the cap, the chain GATE at 50 for stops.",
          { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1.5f }, { drvVolume, 7 }, { drvBright, 6 }, { drvAttack, 7 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 6.5f }, { ampPresence, 6 }, { ampDepth, 6.5f }, { ampMaster, 5.5f },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 20 }, { cabDist, 10 }, { cabLowCut, 80 }, { inGate, 42 } } },
        { "Djent Tight", amps, "Tighter still: the boost's ATTACK high, less gain on STEEL, more MASTER, a 90 Hz cut on the CAB and the chain GATE at 60 - chugs that stop dead.",
          { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1 }, { drvVolume, 7.5f }, { drvBright, 6.5f }, { drvAttack, 8.5f },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 5 }, { ampBass, 4.5f }, { ampMid, 5.5f }, { ampTreble, 6.5f }, { ampPresence, 6.5f }, { ampDepth, 6 }, { ampMaster, 6.5f },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 15 }, { cabDist, 10 }, { cabLowCut, 95 }, { inGate, 50 } } },
        { "Lead Singing", amps, "A lead that sustains: SMOOTH WASP into STEEL, a little HONEY in front for evenness, a quarter-note ping-pong HAUNT that ducks under the notes and a PLATE behind it.",
          { { hnOn, 1 }, { hnSustain, 30 }, { hnAttack, 50 }, { hnBlend, 70 },
            { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { drvBright, 6 }, { drvAttack, 4 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6.5f }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 6 }, { ampPresence, 5.5f }, { ampDepth, 5 }, { ampMaster, 5.5f },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 20 }, { cabLowCut, 90 },
            { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 32 }, { dlMix, 28 }, { dlHighCut, 5500 }, { dlLowCut, 150 }, { dlDuck, 45 }, { dlMod, 10 },
            { revOn, 1 }, { revType, 1 }, { revMix, 22 }, { revDecay, 2.5f }, { inGate, 40 } } },
        { "Slam Chug", amps, "Slam: a voice one semitone up at full level (MIX 50%) in front of STEEL with the gain up and the chain GATE at 55 - the clash gets the amp's grind, the stops are dead silent.",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, 1 }, { rbPrimary, 100 }, { rbTracking, 100 }, { rbMix, 50 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 7.5f }, { ampBass, 6.5f }, { ampMid, 4 }, { ampTreble, 5.5f }, { ampPresence, 5.5f }, { ampDepth, 7 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { cabLowCut, 70 }, { inGate, 46 } } },
        { "Sub Octave Metal", amps, "An octave under everything you play (HIVE -12 at full level, tight tracking) into STEEL: an eight-string out of a six - the chain GATE at 50.",
          { { rbOn, 1 }, { rbRaw, 0 }, { rbPitch, -12 }, { rbPrimary, 85 }, { rbTracking, 100 }, { rbMix, 50 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6.5f }, { ampBass, 6 }, { ampMid, 5 }, { ampTreble, 6 }, { ampPresence, 5.5f }, { ampDepth, 7 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 25 }, { cabDist, 10 }, { cabLowCut, 60 }, { inGate, 42 } } },
        { "Stoner Fuzz", amps, "MID fuzz into a BRIT at 3 with the bass up: thick, slow, sagging stoner riffs; the 4x12 miked off the cap for warmth, a SPRING behind it.",
          { { fuzzOn, 1 }, { fuzzVoice, 1 }, { fuzz, 70 }, { fuzzTone, 45 }, { fuzzScoop, 30 }, { fuzzSag, 55 }, { fuzzBlend, 10 },
            { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 3 }, { ampBass, 6.5f }, { ampMid, 5.5f }, { ampTreble, 5 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 40 }, { cabDist, 20 }, { inGate, 30 }, { revOn, 1 }, { revType, 5 }, { revMix, 16 }, { revDecay, 2.2f }, { revTone, 40 } } },
        { "Glass Clean", amps, "A clean polished like glass: a bright VELVET into a close-miked 1x12, HONEY lets the pick through, a wide chorus, a faint "
                               "ping-pong echo and a PLATE that shimmers an octave up - arpeggios that ring. Scenes: GLASS, ARPEGGIO (more echo), "
                               "SHIMMER (a long, shimmering space), DRIVE (a smooth drive in front).",
          { { hnOn, 1 }, { hnSustain, 50 }, { hnAttack, 70 }, { hnBlend, 60 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 2 }, { ampBass, 4 }, { ampMid, 4 }, { ampTreble, 7.5f }, { ampPresence, 7 }, { ampLevel, 12 }, { ampMaster, 4.5f },
            { cabOn, 1 }, { cabType, 0 }, { cabMic, 10 }, { cabDist, 15 },
            { swarmOn, 1 }, { swarmMix, 25 }, { swarmDepth, 30 }, { swarmRate, 0.35f }, { swarmWidth, 80 },
            { dlOn, 1 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 25 }, { dlMix, 12 }, { dlHighCut, 7000 }, { dlLowCut, 200 },
            { revOn, 1 }, { revType, 1 }, { revMix, 22 }, { revDecay, 3 }, { revShimmer, 12 } } },
        { "Brit Crunch", amps, "CRUNCH: bright, barking upper mids and a tight bottom - rock rhythm into the BRIT 4x12. Roll the guitar's volume back to clean it up.",
          { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 5 }, { ampBass, 5 }, { ampMid, 7 }, { ampTreble, 6.5f }, { ampPresence, 6 }, { ampLevel, -5 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 10 } } },
        { "Brit Doom", amps, "CRUNCH with the gain up and the lows in: thick, compressed low-mids for doom and stoner riffs. DEPTH for the thump, a dark ABYSS in the gaps.",
          { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 8 }, { ampBass, 7 }, { ampMid, 6.5f }, { ampTreble, 4.5f }, { ampDepth, 7 }, { ampMaster, 7 }, { ampLevel, -12.5f }, { cabOn, 1 }, { cabType, 2 }, { cabMic, 45 }, { cabDist, 25 },
            { revOn, 1 }, { revType, 3 }, { revMix, 20 }, { revDecay, 6 }, { revDuck, 60 }, { revLowCut, 200 }, { inGate, 35 } } },
        { "Steel Lead", amps, "LEAD: tight, cutting modern high gain. GATE keeps the stops clean, PRESENCE and DEPTH up for modern metal.",
          { { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 5 }, { ampBass, 5 }, { ampMid, 5 }, { ampTreble, 6.5f }, { ampPresence, 5.5f }, { ampDepth, 6 },
            { ampMaster, 5.5f }, { ampLevel, 2 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 25 }, { cabDist, 10 }, { cabLowCut, 80 }, { inGate, 35 } } },
        { "Hornet Lead", amps, "WASP boosting the LEAD amp, bright and tight, with the modern 4x12 miked close to the cap: a lead rig dialled in by ear.",
          { { input, 3 }, { drvOn, 1 }, { drvDrive, 1 }, { drvVolume, 7 }, { drvBright, 7 }, { drvAttack, 5 }, { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 5 }, { ampBass, 3.6f }, { ampMid, 4 }, { ampTreble, 7 }, { ampPresence, 5 }, { ampDepth, 6.6f },
            { ampLevel, -2.5f }, { ampMaster, 6 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 15 }, { cabDist, 25 }, { cabLowCut, 60 }, { cabLevel, 4.9f }, { inGate, 38 } } },
        { "Wasp Boost", amps, "The classic tight metal boost: WASP with DRIVE almost off and VOLUME up in front of the LEAD amp - the lows tightened before the amp, "
                              "more bite and a faster attack. Switch WASP off to hear the difference.",
          { { drvOn, 1 }, { drvDrive, 0.5f }, { drvVolume, 7.5f }, { drvBright, 5.5f }, { drvAttack, 6.5f }, { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 4.5f }, { ampBass, 5.5f }, { ampMid, 5.5f }, { ampTreble, 6 }, { ampPresence, 6 }, { ampDepth, 6 },
            { ampMaster, 5.5f }, { ampLevel, 5 }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 25 }, { cabDist, 10 }, { cabLowCut, 80 }, { inGate, 40 } } },
        { "Clean Push", amps, "WASP as a clean BOOST into the VELVET amp on the edge of breaking up: flat, no clipper, just more level - the amp does the grit. "
                              "DRIVE sets how hard it is pushed.",
          { { drvOn, 1 }, { drvCharacter, 1 }, { drvDrive, 5 }, { drvVolume, 5 }, { drvBright, 5 }, { drvAttack, 2 }, { ampOn, 1 }, { ampChannel, 0 }, { ampGain, 4.5 }, { ampBass, 5 }, { ampMid, 5 }, { ampTreble, 5.5f }, { ampMaster, 5 }, { ampLevel, -6 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 25 }, { cabDist, 20 } } },
        { "Smooth Lead", amps, "The classic SMOOTH overdrive into the BRIT amp: soft, symmetric clipping, the mids pushed - a singing, even lead that cleans up with the volume knob, a warm ANALOG echo and a ROOM behind it.",
          { { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 5.5f }, { drvVolume, 6 }, { drvBright, 6 }, { drvAttack, 3.5f }, { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 5 }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 5.5f }, { ampPresence, 5.5f }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 30 }, { dlOn, 1 }, { dlMode, 2 }, { dlTime, 380 }, { dlFeedback, 30 }, { dlMix, 24 }, { dlMod, 15 }, { revOn, 1 }, { revType, 0 }, { revMix, 14 }, { revDecay, 1.2f } } },
        { "Rasp Rhythm", amps, "RASP, the hard-clipping distortion, into a clean amp: the pedal is the whole sound - grainy, saturated, a tight ATTACK for riffs.",
          { { drvOn, 1 }, { drvCharacter, 3 }, { drvDrive, 6.5f }, { drvVolume, 5 }, { drvBright, 4.5f }, { drvAttack, 6 }, { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 3 }, { ampGain, 3 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 5 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 15 }, { inGate, 40 } } },
        { "Sludge Wall", amps, "LEAD scooped and huge: low MID, BASS and DEPTH up, the mic backed off the grille. Slow riffs, big stops.",
          { { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6 }, { ampBass, 7 }, { ampMid, 3 }, { ampTreble, 6 }, { ampPresence, 5.5f }, { ampDepth, 7.5f },
            { ampMaster, 6.5f }, { ampLevel, -0.5f }, { cabOn, 1 }, { cabType, 3 }, { cabMic, 35 }, { cabDist, 40 }, { inGate, 40 } } },
        // ------------------------------------------------------------- HAUNT and the CRYPT types (1.3)
        // HAUNT modes: 0 DIGITAL, 1 TAPE, 2 ANALOG, 4 REVERSE (3 was LO-FI); stereo: 0 MONO, 1 PING-PONG, 2 DUAL (right = 3/4 of the time).
        // CRYPT types: 5 SPRING, 6 CHAMBER, 7 BLOOM, 8 REVERSE, 9 GATED. Divisions: 2 = 1/4, 3 = 1/8, 9 = 1/8D.
        { "Haunted Lead", delays, "STEEL lead with a dotted-eighth TAPE echo that ducks while you play and comes up in the gaps, a PLATE behind it. "
                                  "Hold STING and the repeats loop forever - solo over them.",
          { { hnOn, 1 }, { hnSustain, 30 }, { hnAttack, 50 }, { hnBlend, 70 },
            { drvOn, 1 }, { drvCharacter, 2 }, { drvDrive, 4 }, { drvVolume, 6 }, { drvBright, 6 }, { drvAttack, 4 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6.5f }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 6 }, { ampPresence, 5.5f }, { ampDepth, 5 }, { ampMaster, 5.5f },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 30 }, { cabDist, 20 }, { cabLowCut, 90 },
            { dlOn, 1 }, { dlMode, 1 }, { dlSync, 1 }, { dlDiv, 9 }, { dlFeedback, 38 }, { dlMix, 30 }, { dlHighCut, 4500 }, { dlLowCut, 150 }, { dlMod, 25 }, { dlDuck, 55 },
            { revOn, 1 }, { revType, 1 }, { revMix, 18 }, { revDecay, 2.5f }, { inGate, 40 }, { stingDlHold, 1 } } },
        { "Ping-Pong Clean", delays, "VELVET clean with HONEY: quarter-note repeats bouncing left and right, a little darker on every pass, a short ROOM. Arpeggios that fill the stereo field.",
          { { hnOn, 1 }, { hnSustain, 40 }, { hnAttack, 60 }, { hnBlend, 80 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 6 }, { ampGain, 3 }, { ampBass, 5 }, { ampMid, 5 }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 20 }, { cabDist, 30 },
            { dlOn, 1 }, { dlMode, 0 }, { dlStereo, 1 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 42 }, { dlMix, 32 }, { dlHighCut, 5000 }, { dlLowCut, 200 }, { dlMod, 10 },
            { revOn, 1 }, { revType, 0 }, { revMix, 15 }, { revDecay, 1.2f } } },
        { "Analog Slap", delays, "BRIT crunch with one short ANALOG repeat - the slapback of rock'n'roll and country leads, thick and a little dark, a SPRING behind it.",
          { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4.5f }, { ampBass, 5 }, { ampMid, 6.5f }, { ampTreble, 6 }, { ampPresence, 5.5f }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 30 }, { cabDist, 15 },
            { dlOn, 1 }, { dlMode, 2 }, { dlTime, 110 }, { dlFeedback, 12 }, { dlMix, 34 }, { dlMod, 10 },
            { revOn, 1 }, { revType, 5 }, { revMix, 14 }, { revDecay, 1.8f } } },
        { "Tape Echo Dub", delays, "Clean chops into a saturated TAPE echo with the FEEDBACK high: the repeats darken, wobble and pile up - push FEEDBACK past 100% "
                                   "for the runaway. A SPRING tank behind it.",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 6 }, { ampGain, 3 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 5.5f }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 0 }, { cabMic, 25 }, { cabDist, 25 },
            { dlOn, 1 }, { dlMode, 1 }, { dlTime, 430 }, { dlFeedback, 68 }, { dlMix, 38 }, { dlDrive, 45 }, { dlMod, 35 }, { dlModRate, 0.6f },
            { dlHighCut, 3200 }, { dlLowCut, 180 },
            { revOn, 1 }, { revType, 5 }, { revMix, 22 }, { revDecay, 2.5f }, { revTone, 45 } } },
        { "Reverse Dream", delays, "Every phrase comes back backwards (REVERSE, DUAL) into a BLOOM that swells, with a SHIMMER an octave up. Slow chords - let them ring.",
          { { hnOn, 1 }, { hnSustain, 45 }, { hnAttack, 70 }, { hnBlend, 100 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 9 }, { ampGain, 2.5f }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 35 },
            { dlOn, 1 }, { dlMode, 4 }, { dlStereo, 2 }, { dlTime, 600 }, { dlFeedback, 30 }, { dlMix, 45 }, { dlHighCut, 7000 }, { dlLowCut, 150 },
            { revOn, 1 }, { revType, 7 }, { revMix, 40 }, { revDecay, 6 }, { revShimmer, 30 }, { revTone, 55 }, { revDuck, 25 }, { revMod, 45 } } },
        { "Surf Spring", delays, "VELVET bright and clean, the SPRING tank turned way up: drip on every note, boing on the low strings, a quick ANALOG slap underneath.",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 6 }, { ampGain, 3.5f }, { ampBass, 4.5f }, { ampMid, 5 }, { ampTreble, 7 }, { ampPresence, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 20 },
            { revOn, 1 }, { revType, 5 }, { revMix, 42 }, { revDecay, 3 }, { revTone, 60 }, { revSize, 55 },
            { dlOn, 1 }, { dlMode, 2 }, { dlTime, 95 }, { dlFeedback, 8 }, { dlMix, 22 } } },
        { "Angel Shimmer", delays, "A clean pad that climbs: a long HALL with SHIMMER an octave up and DUCK, a slow, diffused ping-pong in front. Swells and held chords; "
                                  "STING freezes the pad.",
          { { hnOn, 1 }, { hnSustain, 50 }, { hnAttack, 70 }, { hnBlend, 100 },
            { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 9 }, { ampGain, 2.5f }, { ampBass, 4.5f }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 15 }, { cabDist, 40 },
            { dlOn, 1 }, { dlMode, 0 }, { dlStereo, 1 }, { dlTime, 520 }, { dlFeedback, 45 }, { dlMix, 28 }, { dlDiffuse, 40 }, { dlHighCut, 6000 }, { dlLowCut, 250 }, { dlMod, 20 },
            { revOn, 1 }, { revType, 2 }, { revMix, 45 }, { revDecay, 8 }, { revShimmer, 55 }, { revTone, 55 }, { revDuck, 35 }, { revMod, 45 }, { revPreDelay, 30 },
            { stingFreeze, 1 } } },
        { "Gated Chug", delays, "STEEL rhythm with a GATED reverb: a burst of room on every hit, cut dead before the next - the '80s drum trick on palm mutes.",
          { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1.5f }, { drvVolume, 7 }, { drvBright, 6 }, { drvAttack, 7 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 6.5f }, { ampPresence, 6 }, { ampDepth, 6.5f }, { ampMaster, 5.5f },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 20 }, { cabDist, 10 }, { cabLowCut, 80 }, { inGate, 42 },
            { revOn, 1 }, { revType, 9 }, { revDecay, 0.7f }, { revMix, 28 }, { revLowCut, 200 }, { revTone, 55 }, { revDiffusion, 70 } } },
        { "Wide Rhythm Echo", delays, "Modern rhythm with a DUAL echo tucked under it: a quarter on the left, a dotted eighth on the right, ducked hard and cut below 300 Hz - "
                                      "width without blurring the riffs.",
          { { drvOn, 1 }, { drvCharacter, 0 }, { drvDrive, 1.5f }, { drvVolume, 7 }, { drvBright, 6 }, { drvAttack, 7 },
            { ampOn, 1 }, { ampChannel, 2 }, { ampGain, 6 }, { ampBass, 5.5f }, { ampMid, 5 }, { ampTreble, 6.5f }, { ampPresence, 6 }, { ampDepth, 6.5f }, { ampMaster, 5.5f },
            { cabOn, 1 }, { cabType, 3 }, { cabMic, 20 }, { cabDist, 10 }, { cabLowCut, 80 }, { inGate, 42 },
            { dlOn, 1 }, { dlMode, 0 }, { dlStereo, 2 }, { dlSync, 1 }, { dlDiv, 2 }, { dlFeedback, 28 }, { dlMix, 26 }, { dlDuck, 40 }, { dlLowCut, 300 }, { dlHighCut, 5000 } } },
        { "Lo-Fi Ghost", delays, "Clean through a dark, wobbling TAPE echo that smears into a DIFFUSE cloud, a CHAMBER behind it: a thin, haunted reflection of every phrase.",
          { { ampOn, 1 }, { ampChannel, 0 }, { ampLevel, 6 }, { ampGain, 3 }, { ampTreble, 6 }, { ampMaster, 5 },
            { cabOn, 1 }, { cabType, 1 }, { cabMic, 20 }, { cabDist, 30 },
            { dlOn, 1 }, { dlMode, 1 }, { dlTime, 340 }, { dlFeedback, 55 }, { dlMix, 40 }, { dlDiffuse, 65 }, { dlMod, 45 }, { dlDrive, 25 }, { dlModRate, 0.4f },
            { dlLowCut, 200 }, { dlHighCut, 3600 },
            { revOn, 1 }, { revType, 6 }, { revMix, 25 }, { revDecay, 2.2f } } },
        { "Math Echo", delays, "Tapped and fast-picked lines on a BRIT crunch with one crisp DIGITAL repeat as loud as the note (MIX 50%): the echo fills the gaps "
                                "between the notes, so the line sounds twice as fast. Set TIME to your tempo (or TAP it); no cuts, no MOD - every repeat a clean copy.",
          { { ampOn, 1 }, { ampChannel, 1 }, { ampGain, 4.5f }, { ampBass, 5 }, { ampMid, 6 }, { ampTreble, 6.5f }, { ampPresence, 6 }, { ampMaster, 6 },
            { cabOn, 1 }, { cabType, 2 }, { cabMic, 25 }, { cabDist, 15 }, { inGate, 30 },
            { dlOn, 1 }, { dlMode, 0 }, { dlTime, 250 }, { dlFeedback, 22 }, { dlMix, 50 },
            { revOn, 1 }, { revType, 0 }, { revMix, 12 }, { revDecay, 0.9f } } },
    };

    addLibraryPresets();

    // expand the step-pattern shortcuts
    for (auto& fp : factoryPresets)
        migrateLegacyValues (fp.values);
    defineFactoryScenes();   // before the effects-only copies: they take the scenes along

    // "Effects only - no amp": a handful of the effect presets without the rig, for players with their own amp
    const juce::String fxOnly ("Effects only - no amp");
    for (const char* src : { "Clean Shift", "Harmony Fifth", "Pitch Delay", "Dotted Echo", "Killer Bee", "Jumbo Smoke", "Swarm Cloud",
                             "Crypt Doom", "Wing Beat Breakdown", "Sticky Clean", "Ping-Pong Clean", "Tape Echo Dub", "Reverse Dream" })
        for (const auto& fp : factoryPresets)
            if (fp.name == src)
            {
                auto copy = fp;
                copy.category = fxOnly;
                copy.name = fp.name + " (FX)";
                for (auto id : { ampOn, ampChannel, ampGain, ampBass, ampMid, ampTreble, ampPresence, ampDepth, ampMaster, ampLevel, ampGate,
                                 cabOn, cabType, cabMic, cabDist, cabLowCut, cabLevel })
                {
                    copy.values.erase (id);
                    for (auto& sc : copy.sceneOverrides)
                        sc.erase (id);
                }
                factoryPresets.push_back (copy);
                break;
            }

    // Preset levels: trims measured offline on a real DI by integrated loudness (tools/amplab/trims_lufs.py):
    // every sound preset near -15 LUFS, the effects-only ones at unity; VOLUME shows the trim
    for (auto& fp : factoryPresets)
        if (auto it = presetLevelTrims().find (fp.name); it != presetLevelTrims().end())
            fp.values[output] = it->second;
    organiseFactoryPresets();
}

const std::map<juce::String, float>& PresetManager::presetLevelTrims()
{
    static const std::map<juce::String, float> trims {
        { "8-Bit Arcade", -6.0f },
        { "Analog Slap", -5.0f },
        { "Angel Shimmer", 11.0f },
        { "Arpeggio Repeats", 4.0f },
        { "Atonal Detune", 9.0f },
        { "Barber Pole", 5.0f },
        { "Bell Swarm", 7.5f },
        { "Bitten Smoke", -1.5f },
        { "Blues Drive", 7.0f },
        { "Bounce Dive", -3.0f },
        { "Bounce Trill", 9.0f },
        { "Brit Crunch", 2.0f },
        { "Brit Doom", 6.5f },
        { "Broken Octave", -5.0f },
        { "Broken Radio", 8.5f },
        { "Chainsaw Grind", -4.5f },
        { "Chorus Clean", 9.5f },
        { "Chug Room", -0.5f },
        { "Classic Fuzz Rock", -6.0f },
        { "Clean + Dirt Blend", 4.5f },
        { "Clean Clouds", 8.5f },
        { "Clean Push", 11.5f },
        { "Clean Shift", 10.0f },
        { "Comb Smile", -4.0f },
        { "Crypt Doom", -2.0f },
        { "Crypt Doom (FX)", -11.5f },
        { "Dead Logic", 4.5f },
        { "Deathcore Wall", -3.0f },
        { "Demon Engine", -11.0f },
        { "Descending Spiral", 8.5f },
        { "Dive Bomb", -2.5f },
        { "Djent Tight", -5.5f },
        { "Doom Cathedral", -3.0f },
        { "Dotted Echo", 5.0f },
        { "Dotted Echo (FX)", -2.0f },
        { "Drone Organ", 1.0f },
        { "Drowning Hive", 5.0f },
        { "Dual Wall", -3.5f },
        { "Edge of Breakup", 4.5f },
        { "Frozen Pad", 0.5f },
        { "Funk Chops", 5.5f },
        { "Gallop Gate", 2.0f },
        { "Gallop Octaves", -1.5f },
        { "Gated Chug", -2.0f },
        { "Ghost Swarm", 10.5f },
        { "Glass Clean", 10.5f },
        { "Glass Djent", -3.5f },
        { "Glitch Steps", 5.5f },
        { "Glitch Wings", 2.0f },
        { "Harmony Fifth", 8.0f },
        { "Harmony Fifth (FX)", -2.5f },
        { "Haunted Lead", -3.0f },
        { "Hive Cathedral", 6.5f },
        { "Hive Collapse", -2.0f },
        { "Honey Ladder", 9.5f },
        { "Hornet Lead", -6.0f },
        { "Jet Flanger", -1.0f },
        { "Jumbo Smoke", -2.5f },
        { "Jumbo Smoke (FX)", -10.0f },
        { "Killer Bee", -2.0f },
        { "Killer Bee (FX)", -10.0f },
        { "Laser Pew", -2.0f },
        { "Laser Rain", 1.0f },
        { "Lead Singing", -2.5f },
        { "Lo-Fi Bed", -2.0f },
        { "Lo-Fi Ghost", 3.0f },
        { "Loop Layers", 6.0f },
        { "Math Echo", -5.0f },
        { "Minor Ladder", -2.5f },
        { "Modern Rhythm", -1.5f },
        { "Noise Chaos", -7.0f },
        { "Octave Rip", -3.0f },
        { "Panic - Octave Panic", 0.5f },
        { "Panic - Siren Sweep", -0.5f },
        { "Parallel Smoke", 1.5f },
        { "Phase Chug", -1.5f },
        { "Ping-Pong Clean", 8.5f },
        { "Ping-Pong Clean (FX)", 1.5f },
        { "Pit Hardcore", -6.0f },
        { "Pitch Delay", 10.0f },
        { "Pitch Delay (FX)", -1.5f },
        { "Power Stack", -3.0f },
        { "Rasp Rhythm", 1.5f },
        { "Reverse Dream", 9.0f },
        { "Reverse Dream (FX)", 1.0f },
        { "Reverse Hive", 9.0f },
        { "Reverse Swells", 6.5f },
        { "Robot Voice", 1.0f },
        { "Rock Rhythm", -3.5f },
        { "Rotary Clean", 4.5f },
        { "Sequenced Filter", -8.5f },
        { "Shattered Hive", -3.5f },
        { "Shimmer Clean", 6.0f },
        { "Slam Chug", -5.0f },
        { "Slam Pit", -3.5f },
        { "Slow Rise", 10.0f },
        { "Sludge Wall", -5.5f },
        { "Smoke in the Crypt", -0.5f },
        { "Smoked Out", -1.5f },
        { "Smooth Lead", -5.0f },
        { "Split Swarm", 10.5f },
        { "Square Synth Lead", -9.0f },
        { "Stacked Octaves", 10.0f },
        { "Steel Lead", -5.5f },
        { "Sticky Clean", 11.5f },
        { "Sticky Clean (FX)", 4.0f },
        { "Stoner Fuzz", -6.0f },
        { "Stutter Riff", -3.0f },
        { "Sub Octave Metal", -6.5f },
        { "Surf Spring", 1.5f },
        { "Swarm Cloud", 6.0f },
        { "Swarm Cloud (FX)", -5.0f },
        { "Synth Bass", -9.5f },
        { "Tape Echo Dub", 1.5f },
        { "Tape Echo Dub (FX)", -6.0f },
        { "Thall Space", -2.5f },
        { "Torn Speaker", -2.0f },
        { "Trance Gate", 6.5f },
        { "Triad Choir", 7.0f },
        { "Venom Overload", -3.0f },
        { "Vibe Clean", 1.5f },
        { "Warped Tape", 2.5f },
        { "Wasp Boost", -7.5f },
        { "Wide Rhythm Echo", -1.5f },
        { "Wing Beat Breakdown (FX)", -8.0f },
    };
    return trims;
}

juce::StringArray PresetManager::getFactoryPresetNames() const
{
    juce::StringArray names;
    for (const auto& fp : factoryPresets)
        names.add (fp.name);
    return names;
}

juce::StringArray PresetManager::getFactoryCategories() const
{
    juce::StringArray cats;
    for (const auto& fp : factoryPresets)
        cats.addIfNotAlreadyThere (fp.category);
    return cats;
}

juce::StringArray PresetManager::getFactoryPresetNames (const juce::String& category) const
{
    juce::StringArray names;
    for (const auto& fp : factoryPresets)
        if (fp.category == category)
            names.add (fp.name);
    // "Start here": after Init, a tour of the library - one finished sound per direction. They stay in their own
    // categories too (like FAVOURITES, a second place to find them); the bank's order and the arrows are unchanged.
    if (category == "Start here")
        for (const char* n : { "Chorus Clean", "Rock Rhythm", "Modern Rhythm", "Haunted Lead", "Frozen Pad", "Triad Choir",
                               "Arpeggio Repeats", "Loop Layers", "Hive Collapse" })
            if (isFactoryPreset (n))
                names.add (n);
    return names;
}

namespace
{
    juce::File favouritesFile() { return PresetManager::getPresetsDirectory().getChildFile ("favourites.txt"); }
}

juce::StringArray PresetManager::getFavourites() const
{
    juce::StringArray names;
    names.addLines (favouritesFile().loadFileAsString());
    names.trim();
    names.removeEmptyStrings();
    names.removeDuplicates (false);
    // only presets that still exist
    juce::StringArray out;
    for (const auto& n : names)
        if (isFactoryPreset (n) || isUserPreset (n))
            out.add (n);
    return out;
}

bool PresetManager::isFavourite (const juce::String& name) const
{
    return getFavourites().contains (name);
}

void PresetManager::setFavourite (const juce::String& name, bool favourite)
{
    auto names = getFavourites();
    if (favourite) names.addIfNotAlreadyThere (name);
    else           names.removeString (name);
    getPresetsDirectory().createDirectory();
    favouritesFile().replaceWithText (names.joinIntoString ("\n") + "\n");
}

juce::String PresetManager::getPresetDescription (const juce::String& name) const
{
    for (const auto& fp : factoryPresets)
        if (fp.name == name)
            return fp.description;
    return {};
}

juce::StringArray PresetManager::getUserPresetNames() const
{
    juce::StringArray names;
    for (const auto& f : getPresetsDirectory().findChildFiles (juce::File::findFiles, false, "*" + extension))
        names.add (f.getFileNameWithoutExtension());
    names.sortNatural();
    return names;
}

juce::StringArray PresetManager::getAllPresetNames() const
{
    auto names = getFactoryPresetNames();
    for (const auto& n : getUserPresetNames())
        if (! names.contains (n))
            names.add (n);
    return names;
}

bool PresetManager::isFactoryPreset (const juce::String& name) const
{
    return getFactoryPresetNames().contains (name);
}

bool PresetManager::isUserPreset (const juce::String& name) const
{
    return ! isFactoryPreset (name) && getPresetsDirectory().getChildFile (name + extension).existsAsFile();
}

namespace { juce::File& presetsDirectoryOverride() { static juce::File f; return f; } }

void PresetManager::setPresetsDirectoryForTesting (const juce::File& dir) { presetsDirectoryOverride() = dir; }

juce::File PresetManager::getPresetsDirectory()
{
    if (presetsDirectoryOverride() != juce::File())
        return presetsDirectoryOverride();
   #if JUCE_MAC
    auto dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Audio/Presets/Swarmness");
   #elif JUCE_WINDOWS
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Swarmness/Presets");
   #else
    auto dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".swarmness/presets");
   #endif

    if (! dir.isDirectory())
        dir.createDirectory();
    return dir;
}

//==============================================================================
PresetManager::ValueMap PresetManager::captureValues() const
{
    ValueMap values;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (isPresetParameter (ranged->getParameterID()))
                values[ranged->getParameterID()] = ranged->convertFrom0to1 (ranged->getValue());
    return values;
}

void PresetManager::applyValues (const ValueMap& values, bool resetOthersToDefault)
{
    for (auto* param : apvts.processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
        if (ranged == nullptr || ! isPresetParameter (ranged->getParameterID()))
            continue;

        float normalised = -1.0f;
        if (auto it = values.find (ranged->getParameterID()); it != values.end())
            normalised = ranged->convertTo0to1 (it->second);
        else if (resetOthersToDefault)
            normalised = ranged->getDefaultValue();

        if (normalised >= 0.0f)   // (false for a NaN in a damaged file)
        {
            ranged->beginChangeGesture();
            ranged->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
            ranged->endChangeGesture();
        }
    }
}

juce::StringArray PresetManager::parameterIdsOf (int block) const
{
    // groups of the layout -> blocks (the appended groups go to their blocks too; "tricks" holds one knob of each)
    static const std::map<juce::String, int> groups {
        { "shift", Chain::shift }, { "hive", Chain::pitch }, { "hiveStop", Chain::pitch }, { "swarm", Chain::swarm }, { "fuzz", Chain::smoke },
        { "flow", Chain::wings }, { "wingsSteps", Chain::wings }, { "comb", Chain::comb }, { "carve", Chain::carve }, { "crypt", Chain::crypt },
        { "cryptFreeze", Chain::crypt }, { "amp", Chain::amp }, { "wasp", Chain::drive }, { "waspCharacter", Chain::drive }, { "cab", Chain::cab },
        { "honey", Chain::honey }, { "cryptSpace", Chain::crypt }, { "haunt", Chain::haunt }, { "swarmEngine", Chain::swarm }, { "wingsEngine", Chain::wings },
        { "cabMore", Chain::cab },
        { "rigMix", Chain::amp }, { "ampB", Chain::amp }, { "cabB", Chain::cab }, { "ampChannels", Chain::amp }, { "carveMore", Chain::carve },
        { "cryptTails", Chain::crypt }, { "hauntTails", Chain::haunt }, { "shiftSync", Chain::shift }, { "shiftGrit", Chain::shift }, { "trailsNotes", Chain::pitch }, { "hiveScale", Chain::pitch }, { "hiveGrit", Chain::pitch }, { "hiveMore", Chain::pitch } };
    juce::StringArray ids;
    std::function<void (const juce::AudioProcessorParameterGroup&, int)> walk = [&] (const juce::AudioProcessorParameterGroup& g, int owner)
    {
        for (auto* node : g)
        {
            if (auto* sub = node->getGroup())
            {
                auto it = groups.find (sub->getID());
                walk (*sub, it != groups.end() ? it->second : -1);
            }
            else if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (node->getParameter()))
            {
                const auto id = ranged->getParameterID();
                int mine = owner;
                if (id == ParamIDs::fuzzCrush) mine = Chain::smoke;
                if (id == ParamIDs::swarmRing) mine = Chain::swarm;
                if (mine == block && isPresetParameter (id) && ! id.startsWith ("chain") && ! id.startsWith ("lane"))
                    ids.add (id);
            }
        }
    };
    walk (apvts.processor.getParameterTree(), -1);
    return ids;
}

juce::String PresetManager::copyBlock (int block) const
{
    juce::String text = "swarmness-block:" + juce::String (Chain::names[block]) + "\n";
    for (const auto& id : parameterIdsOf (block))
        if (auto* p = apvts.getParameter (id))
            text << id << "=" << juce::String (p->convertFrom0to1 (p->getValue()), 4) << "\n";
    return text;
}

bool PresetManager::clipboardHoldsBlock (const juce::String& text, int block)
{
    const auto header = text.upToFirstOccurrenceOf ("\n", false, false).trimEnd();   // CR / LF either way
    return header == "swarmness-block:" + juce::String (Chain::names[block]);
}

bool PresetManager::pasteBlock (int block, const juce::String& text)
{
    if (! clipboardHoldsBlock (text, block))
        return false;
    const auto allowed = parameterIdsOf (block);
    ValueMap values;
    for (const auto& line : juce::StringArray::fromLines (text))
    {
        const auto id = line.upToFirstOccurrenceOf ("=", false, false).trim();
        if (line.contains ("=") && allowed.contains (id))
            values[id] = line.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
    }
    // a block saved by an older version: its values as this one reads them, and only this block's
    migrateLegacyValues (values);
    for (auto it = values.begin(); it != values.end();)
        it = allowed.contains (it->first) ? std::next (it) : values.erase (it);
    const UndoHistory::Transaction step (undo, juce::String ("PASTE ") + Chain::names[block]);
    applyValues (values, false);
    return ! values.empty();
}

juce::StringArray PresetManager::blockPresetSources (int block) const
{
    const char* powerId = nullptr;
    switch (block)
    {
        case Chain::pitch: powerId = ParamIDs::rbOn; break;   case Chain::smoke: powerId = ParamIDs::fuzzOn; break;
        case Chain::swarm: powerId = ParamIDs::swarmOn; break; case Chain::wings: powerId = ParamIDs::flowOn; break;
        case Chain::comb:  powerId = ParamIDs::geqOn; break;   case Chain::carve: powerId = ParamIDs::peqOn; break;
        case Chain::crypt: powerId = ParamIDs::revOn; break;   case Chain::shift: powerId = ParamIDs::shOn; break;
        case Chain::amp:   powerId = ParamIDs::ampOn; break;   case Chain::cab:   powerId = ParamIDs::cabOn; break;
        case Chain::drive: powerId = ParamIDs::drvOn; break;   case Chain::honey: powerId = ParamIDs::hnOn; break;
        case Chain::haunt: powerId = ParamIDs::dlOn; break;
        default: return {};
    }
    juce::StringArray names;
    for (const auto& fp : factoryPresets)
        if (! fp.name.endsWith (" (FX)"))
            if (auto it = fp.values.find (powerId); it != fp.values.end() && it->second > 0.5f)
                names.add (fp.name);
    return names;
}

bool PresetManager::applyBlockFromPreset (int block, const juce::String& presetName)
{
    const UndoHistory::Transaction step (undo, juce::String (Chain::names[juce::jlimit (0, Chain::numBlocks - 1, block)]) + " FROM " + presetName);
    for (const auto& fp : factoryPresets)
        if (fp.name == presetName)
        {
            // the preset's values for this block, defaults for what it does not set
            ValueMap values;
            for (const auto& id : parameterIdsOf (block))
                if (auto* p = apvts.getParameter (id))
                {
                    auto it = fp.values.find (id);
                    values[id] = it != fp.values.end() ? it->second : p->convertFrom0to1 (p->getDefaultValue());
                }
            applyValues (values, false);
            return true;
        }
    return false;
}

juce::File PresetManager::blockPresetsDirectory (int block)
{
    return getPresetsDirectory().getChildFile ("Blocks").getChildFile (Chain::names[juce::jlimit (0, Chain::numBlocks - 1, block)]);
}

juce::StringArray PresetManager::getUserBlockPresets (int block) const
{
    juce::StringArray names;
    for (const auto& f : blockPresetsDirectory (block).findChildFiles (juce::File::findFiles, false, "*.swarmblock"))
        names.add (f.getFileNameWithoutExtension());
    names.sort (true);
    return names;
}

bool PresetManager::saveUserBlockPreset (int block, const juce::String& name)
{
    const auto clean = sanitiseName (name);
    if (clean.isEmpty())
        return false;
    auto dir = blockPresetsDirectory (block);
    dir.createDirectory();
    return dir.getChildFile (clean + ".swarmblock").replaceWithText (copyBlock (block), false, false, "\n");
}

bool PresetManager::loadUserBlockPreset (int block, const juce::String& name)
{
    const auto f = blockPresetsDirectory (block).getChildFile (name + ".swarmblock");
    return f.existsAsFile() && pasteBlock (block, f.loadFileAsString());
}

bool PresetManager::deleteUserBlockPreset (int block, const juce::String& name)
{
    return blockPresetsDirectory (block).getChildFile (name + ".swarmblock").deleteFile();
}

void PresetManager::takeSnapshot()
{
    std::map<juce::String, float> values;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (isPresetParameter (ranged->getParameterID()))
                values[ranged->getParameterID()] = ranged->getValue();

    const juce::ScopedLock sl (lock);
    snapshot = std::move (values);
    savedScenes = scenes;
    if (! scenes[(size_t) currentScene].empty())
        savedScenes[(size_t) currentScene] = captureSceneValues();
}

juce::String PresetManager::getCurrentPresetName() const
{
    const juce::ScopedLock sl (lock);
    return currentName;
}

void PresetManager::setCurrentName (const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    currentName = name;
}

bool PresetManager::isDirty() const
{
    const juce::ScopedLock sl (lock);
    for (int k = 0; k < kScenes; ++k)
        if (k != currentScene && scenes[(size_t) k] != savedScenes[(size_t) k])
            return true;
    if (sceneNames != savedSceneNames)
        return true;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (auto it = snapshot.find (ranged->getParameterID()); it != snapshot.end())
                if (std::abs (it->second - ranged->getValue()) > 1.0e-4f)
                    return true;
    return false;
}

void PresetManager::restoreFromState (const juce::String& presetName)
{
    setCurrentName (presetName.isNotEmpty() ? presetName : juce::String ("Init"));
    takeSnapshot();
}

//==============================================================================
juce::var PresetManager::toJson (const juce::String& name, const ValueMap& values) const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("name", name);
    root->setProperty ("plugin", "Swarmness");
    root->setProperty ("version", SWARMNESS_VERSION_LABEL);

    auto* params = new juce::DynamicObject();
    for (const auto& [id, value] : values)
        params->setProperty (id, value);
    root->setProperty ("parameters", juce::var (params));
    if (onSaveExtras)
        onSaveExtras (*root);

    return juce::var (root);
}

bool PresetManager::fromJson (const juce::var& json, juce::String& name, ValueMap& values)
{
    auto* params = json["parameters"].getDynamicObject();
    if (params == nullptr)
        return false;

    name = json["name"].toString();
    for (const auto& prop : params->getProperties())
        if (prop.value.isDouble() || prop.value.isInt() || prop.value.isInt64() || prop.value.isBool())
            values[prop.name.toString()] = (float) (double) prop.value;
    migrateLegacyValues (values);
    return true;
}

void PresetManager::writeTrailFill (ValueMap& values, int fill)
{
    const auto pattern = HiveBlock::makeFill (fill);
    values[ParamIDs::trSteps] = (float) pattern.numSteps;
    for (size_t k = 0; k < (size_t) HiveBlock::kMaxSteps; ++k)
    {
        values[ParamIDs::trLevels[k]] = 100.0f * pattern.level[k];
        values[ParamIDs::trMoves[k]] = (float) pattern.move[k];
    }
}

void PresetManager::writeWingFill (ValueMap& values, int fill)
{
    const auto pattern = FlowGate::makeFill (fill);
    values[ParamIDs::wgSteps] = (float) pattern.numSteps;
    bool actions = false;
    for (size_t k = 0; k < (size_t) FlowGate::kMaxSteps; ++k)
    {
        values[ParamIDs::wgLevels[k]] = 100.0f * pattern.level[k];
        values[ParamIDs::wgActions[k]] = (float) pattern.move[k];
        actions = actions || pattern.move[k] != FlowGate::actPlay;
    }
    if (actions)
        values[ParamIDs::wgMode] = (float) FlowGate::stutter;   // the actions only play in STUTTER
}

void PresetManager::migrateLegacyValues (ValueMap& values)
{
    using namespace ParamIDs;
    auto has = [&values] (const char* id) { return values.find (id) != values.end(); };
    auto get = [&values] (const char* id, float def) { auto it = values.find (id); return it != values.end() ? it->second : def; };

    // 1.4.1: HAUNT's LO-FI is gone - an old LO-FI setting opens on TAPE
    if (auto it = values.find (dlMode); it != values.end() && juce::roundToInt (it->second) == 3)
        it->second = 1.0f;

    // 1.4: CRUNCH and LEAD got their own knobs. Before, one set served every channel: copy it to them
    for (int rig = 0; rig < 2; ++rig)
    {
        const auto& clean = ampKnobsFor (rig, 0);
        const char* const from[] { clean.gain, clean.bass, clean.mid, clean.treble, clean.presence, clean.depth, clean.master };
        for (int ch = 1; ch <= 2; ++ch)
        {
            const auto& own = ampKnobsFor (rig, ch);
            const char* const to[] { own.gain, own.bass, own.mid, own.treble, own.presence, own.depth, own.master };
            for (int k = 0; k < 7; ++k)
                if (has (from[k]) && ! has (to[k]))
                    values[to[k]] = values[from[k]];
        }
    }

    // Beta.19 and older: STING had DIVE and its own RAW / DETUNE
    const bool fromSting = ! has (shiftA) && ! has (shiftB);
    if (fromSting && get (noiseDownLegacy, 0.0f) > 0.5f)
    {
        values[shiftA] = -12.0f;
        values[shiftB] = -24.0f;
    }

    // Beta.25: SHIFT split off HIVE again, each with its own MANGLE / RAW / DETUNE / SNAP.
    // Beta.20-24 shared one set, so both blocks get a copy; STING values (beta.19) go to SHIFT.
    if (! has (shRaw))
    {
        if (fromSting && (has (stingRawLegacy) || has (stingDetuneLegacy)))
        {
            values[shRaw] = get (stingRawLegacy, 1.0f);
            values[shDetune] = get (stingDetuneLegacy, 0.0f);
        }
        else
        {
            values[shRaw] = get (rbRaw, 1.0f);
            values[shDetune] = get (rbDetune, 0.0f);
            values[hvAngerLegacy] = get (panic, 0.0f);
            values[hvFrenzyLegacy] = get (chaos, 0.0f);
            values[hvBuzzLegacy] = get (speed, 0.0f);
        }
        values[shSnap] = get (rbSnap, 1.0f);
    }
    // SHIFT goes where HIVE was (same slot: SHIFT sorts first), on the same lane
    if (! has (Chain::slotIds[Chain::shift]))
    {
        values[Chain::slotIds[Chain::shift]] = get (Chain::slotIds[Chain::pitch], (float) Chain::defaultSlots[Chain::pitch]);
        values[Chain::laneIds[Chain::shift]] = get (Chain::laneIds[Chain::pitch], 0.0f);
    }
    values.erase (hiveFollowLegacy);

    // v3.1: AMP and CAB join the chain right after HIVE (on the main line)
    if (! has (Chain::slotIds[Chain::amp]) && has (Chain::slotIds[Chain::pitch]))
    {
        const float hiveSlot = get (Chain::slotIds[Chain::pitch], (float) Chain::defaultSlots[Chain::pitch]);
        values[Chain::slotIds[Chain::amp]] = juce::jmin ((float) Chain::slotMax, hiveSlot + 3.0f);
        values[Chain::slotIds[Chain::cab]] = juce::jmin ((float) Chain::slotMax, hiveSlot + 6.0f);
    }

    // v3.1: WASP (overdrive) joins right in front of the AMP (same slot: WASP sorts first), same lane
    if (! has (Chain::slotIds[Chain::drive]) && has (Chain::slotIds[Chain::amp]))
    {
        values[Chain::slotIds[Chain::drive]] = get (Chain::slotIds[Chain::amp], (float) Chain::defaultSlots[Chain::amp]);
        values[Chain::laneIds[Chain::drive]] = get (Chain::laneIds[Chain::amp], 0.0f);
    }

    // Beta.25-27: HIVE's ANGER / FRENZY / BUZZ -> the single MANGLE knob
    if (has (hvAngerLegacy) || has (hvFrenzyLegacy) || has (hvBuzzLegacy))
    {
        if (! has (hvMangle))
            values[hvMangle] = 100.0f * HiveBlock::mangleFromParts (get (hvAngerLegacy, 0.0f) * 0.01f, get (hvFrenzyLegacy, 0.0f) * 0.01f,
                                                                   get (hvBuzzLegacy, 0.0f) * 0.01f);
        values.erase (hvAngerLegacy);
        values.erase (hvFrenzyLegacy);
        values.erase (hvBuzzLegacy);
    }

    // GATE turned the right way round: 0 = full repeats, more = shorter chops
    if (auto it = values.find (trGateLegacy); it != values.end())
    {
        if (! has (trChop))
            values[trChop] = juce::jlimit (0.0f, 100.0f, (100.0f - it->second) / 0.95f);
        values.erase (it);
    }
    values.erase (noiseDownLegacy);
    values.erase (stingRawLegacy);
    values.erase (stingDetuneLegacy);

    // Beta.20-22: one PATTERN choice -> the same pattern as TRAILS steps
    if (auto it = values.find (hivePatternLegacy); it != values.end())
    {
        const int fill = juce::jlimit (0, (int) HiveBlock::numFills - 1, juce::roundToInt (it->second));
        values.erase (it);
        if (! has (trMoves[0]))
            writeTrailFill (values, fill);
    }

    // 1.3: HAUNT (the delay) joins right in front of CRYPT (same slot: HAUNT sorts first), same lane
    if (! has (Chain::slotIds[Chain::haunt]) && has (Chain::slotIds[Chain::crypt]))
    {
        values[Chain::slotIds[Chain::haunt]] = get (Chain::slotIds[Chain::crypt], (float) Chain::defaultSlots[Chain::crypt]);
        values[Chain::laneIds[Chain::haunt]] = get (Chain::laneIds[Chain::crypt], 0.0f);
    }

    // Before the reorderable chain, SMOKE had a PRE / POST switch.
    if (auto it = values.find (ParamIDs::fuzzPostLegacy); it != values.end())
    {
        if (it->second > 0.5f && values.find (Chain::slotIds[Chain::smoke]) == values.end())
            values[Chain::slotIds[Chain::smoke]] = (float) Chain::legacyPostSmokeSlot;
        values.erase (it);
    }
}

bool PresetManager::loadPreset (const juce::String& name)
{
    const UndoHistory::Transaction step (undo, "LOAD " + name, true);
    for (const auto& fp : factoryPresets)
    {
        if (fp.name == name)
        {
            applyValues (fp.values, true);
            loadScenesFromJson ({});
            applyFactoryScenes (fp);
            setCurrentName (name);
            takeSnapshot();
            return true;
        }
    }

    auto file = getPresetsDirectory().getChildFile (name + extension);
    if (! file.existsAsFile())
        return false;

    juce::String storedName;
    ValueMap values;
    const auto json = juce::JSON::parse (file);
    if (! fromJson (json, storedName, values))
        return false;

    applyValues (values, true);
    loadScenesFromJson (json);
    if (onLoadExtras)
        onLoadExtras (json);
    setCurrentName (name);
    takeSnapshot();
    return true;
}

void PresetManager::loadNextPreset (bool userBank)     { stepPreset (userBank, 1); }
void PresetManager::loadPreviousPreset (bool userBank) { stepPreset (userBank, -1); }

void PresetManager::stepPreset (bool userBank, int delta)
{
    const auto names = userBank ? getUserPresetNames() : getFactoryPresetNames();
    if (names.isEmpty()) return;
    const int idx = names.indexOf (getCurrentPresetName());
    const int n = names.size();
    const int next = idx < 0 ? (delta > 0 ? 0 : n - 1) : ((idx + delta) % n + n) % n;
    loadPreset (names[next]);
}

bool PresetManager::saveUserPreset (const juce::String& rawName)
{
    const auto name = sanitiseName (rawName);
    if (name.isEmpty() || isFactoryPreset (name))
        return false;

    auto file = getPresetsDirectory().getChildFile (name + extension);
    if (! file.replaceWithText (juce::JSON::toString (presetJson (name))))
        return false;

    setCurrentName (name);
    takeSnapshot();
    return true;
}

bool PresetManager::deleteUserPreset (const juce::String& name)
{
    if (! isUserPreset (name))
        return false;

    const int idx = getUserPresetNames().indexOf (name);

    if (! getPresetsDirectory().getChildFile (name + extension).deleteFile())
        return false;

    // Stay in the user bank if possible: move to the neighbouring user preset, else back to Init.
    if (getCurrentPresetName() == name)
    {
        const auto remaining = getUserPresetNames();
        loadPreset (remaining.isEmpty() ? juce::String ("Init")
                                        : remaining[juce::jlimit (0, remaining.size() - 1, idx - 1)]);
    }
    return true;
}

bool PresetManager::importPreset (const juce::File& file)
{
    juce::String name;
    ValueMap values;
    const auto json = juce::JSON::parse (file);
    if (! fromJson (json, name, values))
        return false;

    if (name.isEmpty())
        name = file.getFileNameWithoutExtension();
    name = sanitiseName (name);
    // never over an existing user preset: "Name (2)", "Name (3)"... (a long name makes room for the suffix)
    const auto base = name;
    auto with = [&base] (const juce::String& suffix) { return base.substring (0, kMaxName - suffix.length()).trimEnd() + suffix; };
    if (isFactoryPreset (name))
        name = with (" (imported)");
    for (int k = 2; isUserPreset (name) || isFactoryPreset (name); ++k)
        name = with (" (" + juce::String (k) + ")");

    applyValues (values, true);
    loadScenesFromJson (json);
    if (onLoadExtras)
        onLoadExtras (json);
    return saveUserPreset (name);
}

bool PresetManager::exportPreset (const juce::File& file)
{
    return file.replaceWithText (juce::JSON::toString (presetJson (file.getFileNameWithoutExtension())));
}

//==============================================================================
bool PresetManager::isSceneParameter (const juce::String& id)
{
    if (! isPresetParameter (id))
        return false;
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (id == Chain::slotIds[b] || id == Chain::laneIds[b])
            return false;   // the chain order / routing is shared by all scenes
    return true;
}

PresetManager::ValueMap PresetManager::captureSceneValues() const
{
    ValueMap values;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (isSceneParameter (ranged->getParameterID()))
                values[ranged->getParameterID()] = ranged->convertFrom0to1 (ranged->getValue());
    return values;
}

void PresetManager::resetScenes()
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& sc : scenes) sc.clear();
        for (auto& sc : savedScenes) sc.clear();
        for (auto& n : sceneNames) n.clear();
        savedSceneNames = sceneNames;
        currentScene = 0;
    }
    if (auto* p = apvts.getParameter (ParamIDs::scene))
        p->setValueNotifyingHost (0.0f);
}

void PresetManager::loadScenesFromJson (const juce::var& json)
{
    resetScenes();
    const juce::ScopedLock sl (lock);
    scenes[0] = captureSceneValues();
    if (auto* list = json["scenes"].getArray())
        for (int k = 1; k < juce::jmin (kScenes, list->size()); ++k)
            if (auto* obj = (*list)[k].getDynamicObject())
            {
                ValueMap values;
                for (const auto& prop : obj->getProperties())
                    if (const float v = (float) (double) prop.value; std::isfinite (v))
                        values[prop.name.toString()] = v;
                if (values.empty())
                    continue;
                migrateLegacyValues (values);
                // a scene only holds scene parameters; anything missing comes from scene A
                ValueMap full = scenes[0];
                for (const auto& [id, v] : values)
                    if (full.find (id) != full.end())
                        full[id] = v;
                scenes[(size_t) k] = std::move (full);
            }
    savedScenes = scenes;
    if (auto* names = json["sceneNames"].getArray())
        for (int k = 0; k < juce::jmin (kScenes, names->size()); ++k)
            sceneNames[(size_t) k] = (*names)[k].toString().substring (0, kMaxSceneName);
    savedSceneNames = sceneNames;
}

juce::var PresetManager::presetJson (const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    scenes[(size_t) currentScene] = captureSceneValues();
    auto values = captureValues();
    for (const auto& [id, v] : scenes[0])
        values[id] = v;   // the preset's own parameters = scene A
    auto json = toJson (name, values);
    bool any = false;
    juce::Array<juce::var> list;
    for (int k = 0; k < kScenes; ++k)
    {
        auto* obj = new juce::DynamicObject();
        if (k > 0 && ! scenes[(size_t) k].empty())
        {
            any = true;
            for (const auto& [id, v] : scenes[(size_t) k])
                obj->setProperty (id, v);
        }
        list.add (juce::var (obj));
    }
    if (any)
        json.getDynamicObject()->setProperty ("scenes", list);
    bool named = false;
    for (const auto& n : sceneNames)
        named = named || n.isNotEmpty();
    if (named)
        json.getDynamicObject()->setProperty ("sceneNames", sceneNamesToVar());
    return json;
}

juce::String PresetManager::getSceneName (int index) const
{
    const juce::ScopedLock sl (lock);
    return sceneNames[(size_t) juce::jlimit (0, kScenes - 1, index)];
}

void PresetManager::setSceneName (int index, const juce::String& name)
{
    const UndoHistory::Transaction step (undo, "RENAME SCENE");
    const juce::ScopedLock sl (lock);
    sceneNames[(size_t) juce::jlimit (0, kScenes - 1, index)] = name.trim().toUpperCase().substring (0, kMaxSceneName);
}

juce::var PresetManager::sceneNamesToVar() const
{
    const juce::ScopedLock sl (lock);
    juce::Array<juce::var> list;
    for (const auto& n : sceneNames)
        list.add (n);
    return list;
}

void PresetManager::sceneNamesFromVar (const juce::var& v)
{
    const juce::ScopedLock sl (lock);
    for (auto& n : sceneNames) n.clear();
    if (auto* list = v.getArray())
        for (int k = 0; k < juce::jmin (kScenes, list->size()); ++k)
            sceneNames[(size_t) k] = (*list)[k].toString().substring (0, kMaxSceneName);
    savedSceneNames = sceneNames;
}

void PresetManager::addFactoryScenes (const juce::String& preset, std::initializer_list<std::pair<juce::String, ValueMap>> scenesAtoD)
{
    for (auto& fp : factoryPresets)
        if (fp.name == preset)
        {
            int k = 0;
            juce::StringArray names;
            for (const auto& [name, overrides] : scenesAtoD)
            {
                if (k >= kScenes) break;
                fp.sceneNames[(size_t) k] = name;
                fp.sceneOverrides[(size_t) k] = k == 0 ? ValueMap {} : overrides;
                names.add (name);
                ++k;
            }
            // the description names the scenes (unless it already tells them in its own words)
            if (! fp.description.contains ("Scenes:"))
                fp.description = fp.description.trimEnd() + " Scenes: " + names.joinIntoString (", ") + ".";
            return;
        }
    jassertfalse;   // no such preset
}

std::vector<std::pair<juce::String, std::array<juce::String, PresetManager::kScenes>>> PresetManager::factoryPresetScenes() const
{
    std::vector<std::pair<juce::String, std::array<juce::String, kScenes>>> list;
    for (const auto& fp : factoryPresets)
        if (fp.sceneNames[0].isNotEmpty())
            list.push_back ({ fp.name, fp.sceneNames });
    return list;
}

const std::map<juce::String, float>& PresetManager::sceneLevelTrims()
{
    // measured on a real DI by integrated loudness: LEAD / SOLO scenes 2 LU over scene A, the others level with it
    static const std::map<juce::String, float> trims {
        { "Analog Slap/C", 2.5f },
        { "Analog Slap/D", 2.5f },
        { "Barber Pole/D", -2.5f },
        { "Blues Drive/B", 3.0f },
        { "Bounce Dive/B", 2.5f },
        { "Bounce Dive/C", -0.5f },
        { "Brit Crunch/B", 0.5f },
        { "Brit Crunch/C", -7.5f },
        { "Brit Doom/B", 1.0f },
        { "Brit Doom/C", -6.5f },
        { "Chainsaw Grind/B", -1.5f },
        { "Chainsaw Grind/C", -1.5f },
        { "Chainsaw Grind/D", 1.0f },
        { "Chorus Clean/B", -2.0f },
        { "Chorus Clean/C", -1.0f },
        { "Chorus Clean/D", -8.0f },
        { "Classic Fuzz Rock/B", 1.5f },
        { "Classic Fuzz Rock/D", 7.5f },
        { "Clean + Dirt Blend/B", 2.5f },
        { "Clean + Dirt Blend/C", -6.5f },
        { "Clean + Dirt Blend/D", -4.0f },
        { "Clean Push/B", -6.0f },
        { "Clean Push/C", 1.0f },
        { "Deathcore Wall/C", 1.0f },
        { "Demon Engine/B", 1.0f },
        { "Demon Engine/D", 1.5f },
        { "Descending Spiral/D", -2.0f },
        { "Djent Tight/B", 2.0f },
        { "Djent Tight/C", 2.5f },
        { "Dotted Echo (FX)/C", -4.0f },
        { "Dotted Echo (FX)/D", -7.5f },
        { "Dotted Echo/C", -3.5f },
        { "Dotted Echo/D", -4.0f },
        { "Dual Wall/B", 0.5f },
        { "Dual Wall/C", -0.5f },
        { "Dual Wall/D", 9.0f },
        { "Edge of Breakup/B", -1.0f },
        { "Edge of Breakup/C", 5.0f },
        { "Funk Chops/B", 2.5f },
        { "Funk Chops/D", -8.5f },
        { "Gated Chug/C", 2.0f },
        { "Gated Chug/D", 4.5f },
        { "Glass Clean/C", -3.0f },
        { "Glass Clean/D", -14.0f },
        { "Glass Djent/B", -1.0f },
        { "Glass Djent/D", 1.5f },
        { "Harmony Fifth (FX)/D", -6.0f },
        { "Harmony Fifth/D", -1.5f },
        { "Haunted Lead/B", -2.5f },
        { "Haunted Lead/C", -1.5f },
        { "Haunted Lead/D", 5.0f },
        { "Hornet Lead/B", -2.5f },
        { "Hornet Lead/C", -2.0f },
        { "Hornet Lead/D", -1.5f },
        { "Jet Flanger/B", -2.0f },
        { "Jet Flanger/C", -4.0f },
        { "Jet Flanger/D", -0.5f },
        { "Lead Singing/B", -1.0f },
        { "Lead Singing/C", -1.5f },
        { "Lead Singing/D", 6.0f },
        { "Lo-Fi Bed/B", 4.0f },
        { "Lo-Fi Ghost/C", 2.0f },
        { "Loop Layers/B", -2.0f },
        { "Loop Layers/C", -1.5f },
        { "Math Echo/D", 11.5f },
        { "Modern Rhythm/B", 1.0f },
        { "Modern Rhythm/D", 3.0f },
        { "Noise Chaos/B", 3.0f },
        { "Noise Chaos/C", -1.5f },
        { "Phase Chug/B", -1.5f },
        { "Phase Chug/D", -2.0f },
        { "Ping-Pong Clean (FX)/C", -2.0f },
        { "Ping-Pong Clean (FX)/D", -8.5f },
        { "Ping-Pong Clean/C", -1.5f },
        { "Ping-Pong Clean/D", -5.5f },
        { "Pit Hardcore/C", -1.0f },
        { "Rasp Rhythm/B", 1.5f },
        { "Rasp Rhythm/C", 3.5f },
        { "Reverse Dream (FX)/B", 1.0f },
        { "Reverse Dream/B", 1.0f },
        { "Reverse Swells/B", -3.5f },
        { "Reverse Swells/D", -5.0f },
        { "Rock Rhythm/B", 1.0f },
        { "Rock Rhythm/C", -2.5f },
        { "Rotary Clean/C", 2.5f },
        { "Rotary Clean/D", -0.5f },
        { "Shattered Hive/D", 10.5f },
        { "Shimmer Clean/B", 1.5f },
        { "Shimmer Clean/D", -1.5f },
        { "Slam Chug/C", 1.5f },
        { "Slam Chug/D", 4.5f },
        { "Slam Pit/B", -1.0f },
        { "Slam Pit/C", 2.0f },
        { "Slam Pit/D", 4.5f },
        { "Sludge Wall/B", -1.5f },
        { "Sludge Wall/D", 4.0f },
        { "Smooth Lead/B", -2.5f },
        { "Smooth Lead/D", 6.0f },
        { "Square Synth Lead/B", -2.5f },
        { "Square Synth Lead/C", -2.0f },
        { "Square Synth Lead/D", -4.0f },
        { "Sticky Clean (FX)/B", -2.5f },
        { "Sticky Clean (FX)/C", -1.5f },
        { "Sticky Clean (FX)/D", -9.0f },
        { "Sticky Clean/B", -2.0f },
        { "Sticky Clean/C", -1.5f },
        { "Sticky Clean/D", -11.0f },
        { "Stoner Fuzz/C", 1.0f },
        { "Stoner Fuzz/D", 8.0f },
        { "Sub Octave Metal/C", 3.0f },
        { "Sub Octave Metal/D", 6.0f },
        { "Surf Spring/C", 2.5f },
        { "Surf Spring/D", 2.5f },
        { "Swarm Cloud (FX)/C", -1.0f },
        { "Swarm Cloud/C", -1.0f },
        { "Synth Bass/B", 2.0f },
        { "Synth Bass/D", 3.0f },
        { "Tape Echo Dub (FX)/B", -3.0f },
        { "Tape Echo Dub (FX)/D", 1.0f },
        { "Tape Echo Dub/B", -3.0f },
        { "Tape Echo Dub/D", 1.0f },
        { "Thall Space/C", 3.0f },
        { "Trance Gate/C", -3.0f },
        { "Triad Choir/D", -1.0f },
        { "Vibe Clean/B", -1.0f },
        { "Vibe Clean/D", -4.0f },
        { "Warped Tape/D", -2.5f },
        { "Wasp Boost/C", 1.5f },
        { "Wasp Boost/D", 9.0f },
        { "Wide Rhythm Echo/C", 1.0f },
        { "Wide Rhythm Echo/D", 3.5f },
    };
    return trims;
}

juce::StringArray PresetManager::factorySceneProblems() const
{
    juce::StringArray problems;
    for (const auto& fp : factoryPresets)
        for (int k = 1; k < kScenes; ++k)
        {
            for (const auto& [id, v] : fp.sceneOverrides[(size_t) k])
                if (id != "+output" && (! isSceneParameter (id) || apvts.getParameter (id) == nullptr))
                    problems.add (fp.name + " / " + juce::String::charToString ((juce::juce_wchar) ('A' + k)) + ": " + id);
            if (! fp.sceneOverrides[(size_t) k].empty() && fp.sceneNames[(size_t) k].isEmpty())
                problems.add (fp.name + ": scene " + juce::String::charToString ((juce::juce_wchar) ('A' + k)) + " has no name");
        }
    return problems;
}

void PresetManager::applyFactoryScenes (const FactoryPreset& fp)
{
    const juce::ScopedLock sl (lock);
    for (int k = 1; k < kScenes; ++k)
    {
        const auto& over = fp.sceneOverrides[(size_t) k];
        if (over.empty())
            continue;
        ValueMap full = scenes[0];
        for (const auto& [id, v] : over)
        {
            if (id == "+output")
                full[ParamIDs::output] = juce::jlimit (ParamRanges::outputMinDb, ParamRanges::outputMaxDb, full[ParamIDs::output] + v);
            else if (full.find (id) != full.end())
                full[id] = v;
            else
                jassertfalse;   // not a scene parameter (chain order, a typo...)
        }
        // the scenes were written when one set of amp knobs served every channel: a knob they turn goes to the channel
        // the scene plays (CLEAN's own stays as in scene A)
        for (int rig = 0; rig < 2; ++rig)
        {
            const auto chIt = full.find (ParamIDs::ampIdsFor (rig).channel);
            const int ch = chIt != full.end() ? juce::roundToInt (chIt->second) : 0;
            if (ch != 1 && ch != 2)
                continue;
            const auto& clean = ParamIDs::ampKnobsFor (rig, 0);
            const auto& own = ParamIDs::ampKnobsFor (rig, ch);
            const char* const from[] { clean.gain, clean.bass, clean.mid, clean.treble, clean.presence, clean.depth, clean.master };
            const char* const to[] { own.gain, own.bass, own.mid, own.treble, own.presence, own.depth, own.master };
            for (int k = 0; k < 7; ++k)
                if (const auto o = over.find (from[k]); o != over.end() && over.find (to[k]) == over.end() && full.find (to[k]) != full.end())
                {
                    full[to[k]] = o->second;
                    full[from[k]] = scenes[0][from[k]];
                }
        }
        if (auto it = sceneLevelTrims().find (fp.name + "/" + juce::String::charToString ((juce::juce_wchar) ('A' + k))); it != sceneLevelTrims().end())
            full[ParamIDs::output] = juce::jlimit (ParamRanges::outputMinDb, ParamRanges::outputMaxDb, full[ParamIDs::output] + it->second);
        scenes[(size_t) k] = std::move (full);
    }
    sceneNames = fp.sceneNames;
    savedScenes = scenes;
    savedSceneNames = sceneNames;
}

bool PresetManager::isSceneUsed (int index) const
{
    const juce::ScopedLock sl (lock);
    return index == currentScene || ! scenes[(size_t) juce::jlimit (0, kScenes - 1, index)].empty();
}

void PresetManager::selectScene (int index)
{
    const UndoHistory::Suppress playing (undo);   // switching scenes is playing, not an edit
    index = juce::jlimit (0, kScenes - 1, index);
    ValueMap target;
    {
        const juce::ScopedLock sl (lock);
        if (index == currentScene)
            return;
        scenes[(size_t) currentScene] = captureSceneValues();
        if (scenes[(size_t) index].empty())
        {
            // a new scene starts as a copy of the one you come from
            scenes[(size_t) index] = scenes[(size_t) currentScene];
            if (savedScenes[(size_t) index].empty())
                savedScenes[(size_t) index] = scenes[(size_t) index];
        }
        currentScene = index;
        target = scenes[(size_t) index];
    }
    // only what differs: parameters already on the scene's value are left alone
    // (outside the lock: the host hears about these changes and may save meanwhile)
    for (const auto& [id, v] : target)
        if (auto* p = apvts.getParameter (id))
            if (std::abs (p->convertFrom0to1 (p->getValue()) - v) > 1.0e-5f * juce::jmax (1.0f, std::abs (v)))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->convertTo0to1 (v)));
                p->endChangeGesture();
            }
    syncSceneSnapshot();
    if (auto* p = apvts.getParameter (ParamIDs::scene))
        if (juce::roundToInt (p->convertFrom0to1 (p->getValue())) != index)
            p->setValueNotifyingHost (p->convertTo0to1 ((float) index));
}

void PresetManager::copyCurrentSceneTo (int index)
{
    const UndoHistory::Transaction step (undo, "COPY SCENE", true);
    index = juce::jlimit (0, kScenes - 1, index);
    const juce::ScopedLock sl (lock);
    if (index != currentScene)
        scenes[(size_t) index] = captureSceneValues();
}

void PresetManager::syncSceneSnapshot()
{
    const juce::ScopedLock sl (lock);
    for (const auto& [id, v] : savedScenes[(size_t) currentScene])
        if (auto* p = apvts.getParameter (id))
            snapshot[id] = p->convertTo0to1 (v);
}

juce::var PresetManager::scenesToVar()
{
    const juce::ScopedLock sl (lock);
    scenes[(size_t) currentScene] = captureSceneValues();
    juce::Array<juce::var> list;
    for (const auto& sc : scenes)
    {
        auto* obj = new juce::DynamicObject();
        for (const auto& [id, v] : sc)
            obj->setProperty (id, v);
        list.add (juce::var (obj));
    }
    return list;
}

void PresetManager::scenesFromVar (const juce::var& v, int current)
{
    const juce::ScopedLock sl (lock);
    for (auto& sc : scenes) sc.clear();
    if (auto* list = v.getArray())
        for (int k = 0; k < juce::jmin (kScenes, list->size()); ++k)
            if (auto* obj = (*list)[k].getDynamicObject())
            {
                for (const auto& prop : obj->getProperties())
                    scenes[(size_t) k][prop.name.toString()] = (float) (double) prop.value;
                if (! scenes[(size_t) k].empty())
                    migrateLegacyValues (scenes[(size_t) k]);
            }
    currentScene = juce::jlimit (0, kScenes - 1, current);
    savedScenes = scenes;
}
