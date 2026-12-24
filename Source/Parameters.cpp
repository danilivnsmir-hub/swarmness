#include "Parameters.h"

namespace
{
    using Attr   = juce::AudioParameterFloatAttributes;
    using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
    using Group  = juce::AudioProcessorParameterGroup;

    constexpr int kVersion = 3;

    juce::ParameterID pid (const char* id) { return { id, kVersion }; }

    juce::NormalisableRange<float> skewedRange (float min, float max, float centre, float step = 0.0f)
    {
        juce::NormalisableRange<float> r (min, max, step);
        r.setSkewForCentre (centre);
        return r;
    }

    juce::NormalisableRange<float> percentRange() { return { 0.0f, 100.0f, 0.1f }; }

    std::unique_ptr<juce::AudioParameterFloat> cents (const char* id, const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat> (
            pid (id), name, juce::NormalisableRange<float> (-50.0f, 50.0f, 1.0f), 0.0f,
            Attr().withLabel ("ct").withStringFromValueFunction ([] (float v, int)
            {
                const int c = juce::roundToInt (v);
                return (c > 0 ? "+" : "") + juce::String (c) + " ct";
            }));
    }

    juce::String formatHz (float hz)
    {
        if (hz >= 1000.0f)
            return juce::String (hz / 1000.0f, 2) + " kHz";
        if (hz >= 100.0f)
            return juce::String (juce::roundToInt (hz)) + " Hz";
        return juce::String (hz, hz < 10.0f ? 2 : 1) + " Hz";
    }

    /** "+3.0 dB", "0.0 dB" (never "-0.0"), "-6.5 dB". */
    juce::String formatDb (float v)
    {
        if (std::abs (v) < 0.05f)
            v = 0.0f;
        return (v > 0.0f ? "+" : "") + juce::String (v, 1) + " dB";
    }

    Attr hzAttr()
    {
        return Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return formatHz (v); });
    }

    Attr percentAttr()
    {
        return Attr().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + "%"; });
    }

    std::unique_ptr<juce::AudioParameterBool> toggle (const char* id, const juce::String& name, bool def)
    {
        return std::make_unique<juce::AudioParameterBool> (pid (id), name, def);
    }

    std::unique_ptr<juce::AudioParameterFloat> percent (const char* id, const juce::String& name, float def)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, percentRange(), def, percentAttr());
    }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using namespace ParamIDs;
    Layout layout;

    // ------------------------------------------------------------------ SHIFT and HIVE
    // (two groups, SHIFT first: the flat parameter order is the one hosts have always seen)
    auto shift = std::make_unique<Group> ("shift", "Shift", "|");
    auto hive = std::make_unique<Group> ("hive", "Hive", "|");
    auto intervalParam = [] (const char* id, const juce::String& name, int def)
    {
        return std::make_unique<juce::AudioParameterInt> (
            pid (id), name, -24, 24, def,
            juce::AudioParameterIntAttributes().withLabel ("st").withStringFromValueFunction ([] (int v, int) { return ParamChoices::intervalName (v); }));
    };
    auto glideTime = [] (const char* id, const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat> (
            pid (id), name, skewedRange (0.0f, 2000.0f, 250.0f, 1.0f), 30.0f,
            Attr().withLabel ("ms").withStringFromValueFunction ([] (float v, int)
            {
                return v >= 1000.0f ? juce::String (v / 1000.0f, 2) + " s" : juce::String (juce::roundToInt (v)) + " ms";
            }));
    };

    // SHIFT
    shift->addChild (toggle (oct1, "Shift A (footswitch)", false));
    shift->addChild (toggle (oct2, "Shift B (footswitch)", false));
    shift->addChild (intervalParam (shiftA, "Shift A Interval", 12));
    shift->addChild (intervalParam (shiftB, "Shift B Interval", 24));
    shift->addChild (glideTime (rise, "Rise"));
    shift->addChild (glideTime (fall, "Fall"));
    shift->addChild (toggle (shOn, "Shift On", false));
    shift->addChild (percent (stingMix, "Shift Mix", 100.0f));
    shift->addChild (toggle (shStack, "Shift Stack A+B", false));
    shift->addChild (percent (panic, "Shift Anger", 0.0f));
    shift->addChild (percent (chaos, "Shift Frenzy", 0.0f));
    shift->addChild (percent (speed, "Shift Buzz", 0.0f));
    shift->addChild (toggle (shSnap, "Shift Snap", true));
    shift->addChild (toggle (shRaw, "Shift Raw", true));
    shift->addChild (cents (shDetune, "Shift Detune"));

    // VOICES
    hive->addChild (toggle (rbOn, "Hive On", false));
    hive->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (rbPitch), "Hive Pitch", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 7.0f,
        Attr().withLabel ("st").withStringFromValueFunction ([] (float v, int)
        {
            // Whole semitones also show the interval name
            const float r = std::round (v);
            if (std::abs (v - r) < 0.005f)
                return ParamChoices::intervalName ((int) r);
            return (v > 0.0f ? "+" : "") + juce::String (v, 2) + " st";
        })));
    hive->addChild (toggle (rbSnap, "Hive Snap", true));
    hive->addChild (percent (rbPrimary, "Hive Drone", 60.0f));
    hive->addChild (percent (rbSecondary, "Hive Queen", 0.0f));
    hive->addChild (percent (rbTracking, "Hive Tracking", 80.0f));

    // TRAILS
    hive->addChild (percent (rbMagic, "Hive Trails", 0.0f));
    hive->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (rbTime), "Hive Time", skewedRange (40.0f, 1200.0f, 250.0f, 1.0f), 180.0f,
        Attr().withLabel ("ms").withStringFromValueFunction ([] (float v, int)
        {
            return v >= 1000.0f ? juce::String (v / 1000.0f, 2) + " s" : juce::String (juce::roundToInt (v)) + " ms";
        })));
    hive->addChild (toggle (rbSync, "Hive Sync", false));
    hive->addChild (std::make_unique<juce::AudioParameterChoice> (pid (rbDiv), "Hive Division", ParamChoices::divisions, 3));
    hive->addChild (percent (rbTone, "Hive Tone", 60.0f));
    hive->addChild (std::make_unique<juce::AudioParameterInt> (pid (trSteps), "Trails Steps", 1, 16, 8));
    hive->addChild (percent (trChop, "Trails Gate", 0.0f));
    hive->addChild (toggle (trDry, "Trails From Dry", false));
    for (int k = 0; k < 16; ++k)
    {
        hive->addChild (std::make_unique<juce::AudioParameterFloat> (
            pid (trLevels[k]), "Trails Step " + juce::String (k + 1) + " Level", percentRange(), 100.0f,
            Attr().withLabel ("%").withAutomatable (false)));
        hive->addChild (std::make_unique<juce::AudioParameterChoice> (
            pid (trMoves[k]), "Trails Step " + juce::String (k + 1) + " Move", ParamChoices::stepMoves, 1,
            juce::AudioParameterChoiceAttributes().withAutomatable (false)));
    }
    hive->addChild (toggle (magicHold, "Venom (footswitch)", false));
    hive->addChild (toggle (linkOct1, "Venom Links Shift A", false));
    hive->addChild (toggle (linkOct2, "Venom Links Shift B", false));

    // MANGLE
    hive->addChild (percent (hvMangle, "Hive Mangle", 0.0f));
    hive->addChild (toggle (rbRaw, "Hive Raw", true));
    hive->addChild (cents (rbDetune, "Hive Detune"));
    hive->addChild (percent (rbMix, "Hive Mix", 50.0f));

    // ------------------------------------------------------------------ SWARM
    auto swarm = std::make_unique<Group> ("swarm", "Swarm", "|");
    swarm->addChild (toggle (swarmOn, "Swarm On", false));
    swarm->addChild (toggle (swarmDeep, "Swarm Deep", false));
    swarm->addChild (std::make_unique<juce::AudioParameterFloat> (pid (swarmRate), "Swarm Rate",
                                                                  skewedRange (0.05f, 8.0f, 0.8f, 0.01f), 0.6f, hzAttr()));
    swarm->addChild (percent (swarmDepth, "Swarm Depth", 50.0f));
    swarm->addChild (percent (swarmMix, "Swarm Mix", 50.0f));

    // ------------------------------------------------------------------- FUZZ
    auto fz = std::make_unique<Group> ("fuzz", "Smoke", "|");
    fz->addChild (toggle (fuzzOn, "Smoke On", false));
    fz->addChild (percent (fuzz, "Smoke Fuzz", 70.0f));
    fz->addChild (percent (fuzzTone, "Smoke Tone", 50.0f));
    fz->addChild (std::make_unique<juce::AudioParameterChoice> (pid (fuzzVoice), "Smoke Voice", ParamChoices::fuzzVoices, 1));
    fz->addChild (percent (fuzzScoop, "Smoke Scoop", 40.0f));
    fz->addChild (percent (fuzzGlare, "Smoke Glare", 0.0f));
    fz->addChild (percent (fuzzGate, "Smoke Gate", 0.0f));
    fz->addChild (percent (fuzzBlend, "Smoke Clean", 0.0f));
    fz->addChild (percent (fuzzSag, "Smoke Sag", 40.0f));

    // ------------------------------------------------------------------- FLOW
    auto flow = std::make_unique<Group> ("flow", "Wings", "|");
    flow->addChild (toggle (flowOn, "Wings On", false));
    flow->addChild (toggle (flowHard, "Wings Hard", true));
    flow->addChild (toggle (flowSync, "Wings Sync", false));
    flow->addChild (percent (flowAmount, "Wings Amount", 100.0f));
    flow->addChild (std::make_unique<juce::AudioParameterFloat> (pid (flowSpeed), "Wings Speed",
                                                                 skewedRange (0.5f, 30.0f, 5.0f, 0.01f), 8.0f, hzAttr()));
    flow->addChild (std::make_unique<juce::AudioParameterChoice> (pid (flowDiv), "Wings Division", ParamChoices::divisions, 4));

    auto dbAttr = []
    {
        return Attr().withLabel ("dB").withStringFromValueFunction ([] (float v, int)
        {
            return formatDb (v);
        });
    };
    auto gainParam = [&] (const char* id, const juce::String& name, float maxDb)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, juce::NormalisableRange<float> (-maxDb, maxDb, 0.1f), 0.0f, dbAttr());
    };
    auto freqParam = [] (const char* id, const juce::String& name, float min, float max, float centre, float def)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, skewedRange (min, max, centre, 0.1f), def, hzAttr());
    };
    auto qParam = [] (const char* id, const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, skewedRange (0.3f, 10.0f, 1.2f, 0.01f), 1.0f,
                                                            Attr().withStringFromValueFunction ([] (float v, int) { return "Q " + juce::String (v, 2); }));
    };

    // ------------------------------------------------------------ COMB (graphic EQ)
    auto comb = std::make_unique<Group> ("comb", "Comb EQ", "|");
    comb->addChild (toggle (geqOn, "Comb On", false));
    for (int i = 0; i < 10; ++i)
    {
        const float hz = ParamRanges::geqBandHz[i];
        const auto label = hz >= 1000.0f ? juce::String (juce::roundToInt (hz / 1000.0f)) + "k" : juce::String (juce::roundToInt (hz));
        comb->addChild (gainParam (geqBands[i], "Comb " + label, ParamRanges::geqMaxDb));
    }
    comb->addChild (gainParam (geqLevel, "Comb Level", ParamRanges::geqMaxDb));

    // ---------------------------------------------------------- CARVE (parametric EQ)
    auto carve = std::make_unique<Group> ("carve", "Carve EQ", "|");
    carve->addChild (toggle (peqOn, "Carve On", false));
    carve->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (peqHpFreq), "Carve Low Cut", skewedRange (ParamRanges::peqHpOff, 1000.0f, 90.0f, 0.1f), ParamRanges::peqHpOff,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v <= ParamRanges::peqHpOff + 0.05f ? juce::String ("Off") : formatHz (v); })));
    carve->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (peqLpFreq), "Carve High Cut", skewedRange (1000.0f, ParamRanges::peqLpOff, 6000.0f, 1.0f), ParamRanges::peqLpOff,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v >= ParamRanges::peqLpOff - 0.5f ? juce::String ("Off") : formatHz (v); })));
    carve->addChild (freqParam (peqLowFreq, "Carve Low Shelf Freq", 30.0f, 600.0f, 120.0f, 100.0f));
    carve->addChild (gainParam (peqLowGain, "Carve Low Shelf Gain", ParamRanges::peqMaxDb));
    carve->addChild (freqParam (peqB1Freq, "Carve Bell 1 Freq", 30.0f, 16000.0f, 700.0f, 250.0f));
    carve->addChild (gainParam (peqB1Gain, "Carve Bell 1 Gain", ParamRanges::peqMaxDb));
    carve->addChild (qParam (peqB1Q, "Carve Bell 1 Q"));
    carve->addChild (freqParam (peqB2Freq, "Carve Bell 2 Freq", 30.0f, 16000.0f, 700.0f, 800.0f));
    carve->addChild (gainParam (peqB2Gain, "Carve Bell 2 Gain", ParamRanges::peqMaxDb));
    carve->addChild (qParam (peqB2Q, "Carve Bell 2 Q"));
    carve->addChild (freqParam (peqB3Freq, "Carve Bell 3 Freq", 30.0f, 16000.0f, 700.0f, 3000.0f));
    carve->addChild (gainParam (peqB3Gain, "Carve Bell 3 Gain", ParamRanges::peqMaxDb));
    carve->addChild (qParam (peqB3Q, "Carve Bell 3 Q"));
    carve->addChild (freqParam (peqHighFreq, "Carve High Shelf Freq", 1500.0f, 16000.0f, 5000.0f, 6000.0f));
    carve->addChild (gainParam (peqHighGain, "Carve High Shelf Gain", ParamRanges::peqMaxDb));

    // ----------------------------------------------------------------- CRYPT (reverb)
    auto crypt = std::make_unique<Group> ("crypt", "Crypt Reverb", "|");
    crypt->addChild (toggle (revOn, "Crypt On", false));
    crypt->addChild (std::make_unique<juce::AudioParameterChoice> (pid (revType), "Crypt Type", ParamChoices::reverbTypes, 2));
    crypt->addChild (percent (revMix, "Crypt Mix", 25.0f));
    crypt->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (revDecay), "Crypt Decay", skewedRange (0.2f, 20.0f, 2.5f, 0.01f), 2.5f,
        Attr().withLabel ("s").withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 10.0f ? 2 : 1) + " s"; })));
    crypt->addChild (percent (revSize, "Crypt Size", 60.0f));
    crypt->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (revPreDelay), "Crypt Pre-Delay", skewedRange (0.0f, 250.0f, 40.0f, 0.1f), 15.0f,
        Attr().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + " ms"; })));
    crypt->addChild (percent (revTone, "Crypt Tone", 50.0f));
    crypt->addChild (freqParam (revLowCut, "Crypt Low Cut", 20.0f, 800.0f, 150.0f, 150.0f));
    crypt->addChild (percent (revMod, "Crypt Mod", 30.0f));
    crypt->addChild (percent (revDuck, "Crypt Duck", 0.0f));

    // ------------------------------------------------------------------ AMP
    auto knob10 = [] (const char* id, const juce::String& name, float def)
    {
        return std::make_unique<juce::AudioParameterFloat> (
            pid (id), name, juce::NormalisableRange<float> (0.0f, 10.0f, 0.01f), def,
            Attr().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1); }));
    };
    auto levelParam = [&] (const char* id, const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, dbAttr());
    };
    auto amp = std::make_unique<Group> ("amp", "Amp", "|");
    amp->addChild (toggle (ampOn, "Amp On", false));
    amp->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ampChannel), "Amp Channel", ParamChoices::ampChannels, 1));
    amp->addChild (knob10 (ampGain, "Amp Gain", 5.0f));
    amp->addChild (knob10 (ampBass, "Amp Bass", 5.0f));
    amp->addChild (knob10 (ampMid, "Amp Mid", 5.0f));
    amp->addChild (knob10 (ampTreble, "Amp Treble", 5.0f));
    amp->addChild (knob10 (ampPresence, "Amp Presence", 5.0f));
    amp->addChild (knob10 (ampDepth, "Amp Depth", 5.0f));
    amp->addChild (knob10 (ampMaster, "Amp Master", 5.0f));
    amp->addChild (percent (ampGate, "Amp Gate", 0.0f));
    amp->addChild (levelParam (ampLevel, "Amp Level"));
    amp->addChild (knob10 (namInput, "Amp NAM Input", 5.0f));
    amp->addChild (knob10 (namBass, "NAM Bass", 5.0f));
    amp->addChild (knob10 (namMid, "NAM Mid", 5.0f));
    amp->addChild (knob10 (namTreble, "NAM Treble", 5.0f));
    amp->addChild (knob10 (namPresence, "NAM Presence", 5.0f));
    amp->addChild (knob10 (namDepth, "NAM Depth", 5.0f));
    amp->addChild (knob10 (namOutput, "Amp NAM Output", 5.0f));
    amp->addChild (toggle (namLite, "NAM A2 Lite", false));

    // ------------------------------------------------------------------ WASP
    auto drv = std::make_unique<Group> ("wasp", "Wasp", "|");
    drv->addChild (toggle (drvOn, "Wasp On", false));
    drv->addChild (knob10 (drvVolume, "Wasp Volume", 5.0f));
    drv->addChild (knob10 (drvDrive, "Wasp Drive", 3.0f));
    drv->addChild (knob10 (drvBright, "Wasp Bright", 5.0f));
    drv->addChild (knob10 (drvAttack, "Wasp Attack", 5.0f));
    drv->addChild (percent (drvGate, "Wasp Gate", 0.0f));
    drv->addChild (toggle (drvNam, "Wasp NAM Mode", false));
    drv->addChild (knob10 (drvNamInput, "Wasp NAM Input", 5.0f));
    drv->addChild (knob10 (drvNamOutput, "Wasp NAM Output", 5.0f));
    drv->addChild (toggle (drvNamLite, "Wasp NAM A2 Lite", false));

    // ------------------------------------------------------------------ CAB
    auto cab = std::make_unique<Group> ("cab", "Cab", "|");
    cab->addChild (toggle (cabOn, "Cab On", false));
    cab->addChild (std::make_unique<juce::AudioParameterChoice> (pid (cabType), "Cab Type", ParamChoices::cabTypes, 3));
    cab->addChild (percent (cabMic, "Cab Mic Position", 30.0f));
    cab->addChild (percent (cabDist, "Cab Mic Distance", 20.0f));
    cab->addChild (freqParam (cabLowCut, "Cab Low Cut", 20.0f, 400.0f, 80.0f, 60.0f));
    cab->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (cabHighCut), "Cab High Cut", skewedRange (2000.0f, 20000.0f, 7000.0f, 1.0f), 20000.0f,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v >= 19900.0f ? juce::String ("Off") : formatHz (v); })));
    cab->addChild (levelParam (cabLevel, "Cab Level"));
    cab->addChild (percent (cabIrMix, "Cab IR Mix A/B", 50.0f));
    cab->addChild (toggle (cabIrInvB, "Cab IR B Phase Invert", false));

    // ------------------------------------------------------------------ CHAIN ORDER
    auto chain = std::make_unique<Group> ("chain", "Chain", "|");
    auto slotParam = [] (int b) { return std::make_unique<juce::AudioParameterInt> (
            pid (Chain::slotIds[b]), juce::String ("Chain Slot ") + Chain::names[b], 0, Chain::slotMax, Chain::defaultSlots[b],
            juce::AudioParameterIntAttributes().withAutomatable (false)); };
    auto laneParam = [] (int b) { return std::make_unique<juce::AudioParameterChoice> (
            pid (Chain::laneIds[b]), juce::String ("Chain Lane ") + Chain::names[b],
            juce::StringArray { "Series", "Parallel A", "Parallel B" }, Chain::series,
            juce::AudioParameterChoiceAttributes().withAutomatable (false)); };
    // HONEY's and HAUNT's slot / lane sit in their own groups (added in 1.1 / 1.3, after everything else)
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (b != Chain::honey && b != Chain::haunt)
            chain->addChild (slotParam (b));
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (b != Chain::honey && b != Chain::haunt)
            chain->addChild (laneParam (b));
    for (int sp = 0; sp < Chain::maxSplits; ++sp)
        chain->addChild (std::make_unique<juce::AudioParameterFloat> (
            pid (Chain::parallelMixIds[sp]), "Split " + juce::String (sp + 1) + " Mix", percentRange(), 50.0f,
            Attr().withLabel ("%").withStringFromValueFunction ([] (float v, int)
            {
                const int b = juce::roundToInt (v);
                return "A " + juce::String (100 - b) + " / B " + juce::String (b);
            })));

    // ----------------------------------------------------------------- OUTPUT
    auto out = std::make_unique<Group> ("output", "Output", "|");
    out->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (input), "Input", juce::NormalisableRange<float> (ParamRanges::inputMinDb, ParamRanges::inputMaxDb, 0.1f), 0.0f,
        Attr().withLabel ("dB").withStringFromValueFunction ([] (float v, int)
        {
            return formatDb (v);
        })));
    out->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (output), "Volume", juce::NormalisableRange<float> (ParamRanges::outputMinDb, ParamRanges::outputMaxDb, 0.1f), 0.0f,
        Attr().withLabel ("dB").withStringFromValueFunction ([] (float v, int)
        {
            return formatDb (v);
        })));
    out->addChild (std::make_unique<juce::AudioParameterChoice> (pid (switchMode), "Footswitch Mode", ParamChoices::switchModes, 0));
    // meta: switching the scene changes other parameters
    out->addChild (std::make_unique<juce::AudioParameterChoice> (pid (scene), "Scene", ParamChoices::scenes, 0,
                                                                 juce::AudioParameterChoiceAttributes().withMeta (true)));
    out->addChild (toggle (bypass, "Bypass", false));

    // ------------------------------------------------------------------ HONEY (1.1: last, so the parameter order hosts saw before is unchanged)
    auto honey = std::make_unique<Group> ("honey", "Honey", "|");
    honey->addChild (toggle (hnOn, "Honey On", false));
    honey->addChild (percent (hnSustain, "Honey Sustain", 50.0f));
    honey->addChild (percent (hnAttack, "Honey Attack", 50.0f));
    honey->addChild (percent (hnBlend, "Honey Blend", 100.0f));
    honey->addChild (std::make_unique<juce::AudioParameterFloat> (pid (hnLevel), "Honey Level", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f, dbAttr()));
    honey->addChild (toggle (hnLimit, "Honey Limit", false));
    honey->addChild (slotParam (Chain::honey));
    honey->addChild (laneParam (Chain::honey));

    // ------------------------------------------------------------------ WASP character (1.1, appended for the same reason)
    auto drvCh = std::make_unique<Group> ("waspCharacter", "Wasp Character", "|");
    drvCh->addChild (std::make_unique<juce::AudioParameterChoice> (pid (drvCharacter), "Wasp Character", ParamChoices::waspCharacters, 0));

    // ------------------------------------------------------------------ WINGS steps (1.1, appended)
    auto wings = std::make_unique<Group> ("wingsSteps", "Wings Steps", "|");
    wings->addChild (std::make_unique<juce::AudioParameterInt> (pid (wgSteps), "Wings Steps", 1, 16, 2));
    for (int k = 0; k < 16; ++k)
        wings->addChild (std::make_unique<juce::AudioParameterFloat> (
            pid (wgLevels[k]), "Wings Step " + juce::String (k + 1) + " Level", percentRange(), k % 2 == 0 ? 100.0f : 0.0f,
            Attr().withLabel ("%").withAutomatable (false)));

    // ------------------------------------------------------------------ CRYPT freeze (1.1, appended)
    auto cryptFz = std::make_unique<Group> ("cryptFreeze", "Crypt Freeze", "|");
    cryptFz->addChild (toggle (revFreeze, "Crypt Freeze", false));

    // ------------------------------------------------------------------ STOMPS (1.1, appended): STING and what VENOM / STING engage
    auto stomps = std::make_unique<Group> ("stomps", "Stomps", "|");
    stomps->addChild (toggle (stingHold, "Sting (footswitch)", false));
    stomps->addChild (toggle (stingShiftA, "Sting Links Shift A", false));
    stomps->addChild (toggle (stingShiftB, "Sting Links Shift B", false));
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (venomBlock[b] != nullptr && b != Chain::haunt)
            stomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomBlock[b]), "Venom " + juce::String (Chain::names[b]),
                                                                            ParamChoices::stompActions, b == Chain::pitch ? 1 : 0));
    stomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomFreeze), "Venom Freeze", ParamChoices::stompActions, 0));
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (stingBlock[b] != nullptr && b != Chain::haunt)
            stomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingBlock[b]), "Sting " + juce::String (Chain::names[b]),
                                                                            ParamChoices::stompActions, 0));
    stomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingFreeze), "Sting Freeze", ParamChoices::stompActions, 0));

    // ------------------------------------------------------------------ HIVE STOP (1.1, appended)
    // Removed in 1.3 (the tape stop on the repeats): the parameters stay registered and do nothing, so
    // sessions, automation and MIDI maps from 1.1 / 1.2 load with every other parameter where it was
    auto hvSt = std::make_unique<Group> ("hiveStop", "Hive Stop", "|");
    hvSt->addChild (toggle (hvStop, "Hive Stop", false));
    hvSt->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (hvStopTime), "Hive Stop Time", skewedRange (0.1f, 3.0f, 0.8f, 0.01f), 0.8f,
        Attr().withLabel ("s").withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2) + " s"; })));
    hvSt->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomStop), "Venom Hive Stop", ParamChoices::stompActions, 0));
    hvSt->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingStop), "Sting Hive Stop", ParamChoices::stompActions, 0));

    // ------------------------------------------------------------------ SMOKE CRUSH + SWARM RING (1.1, appended)
    auto tricks = std::make_unique<Group> ("tricks", "Smoke Crush / Swarm Ring", "|");
    tricks->addChild (percent (fuzzCrush, "Smoke Crush", 0.0f));
    tricks->addChild (percent (swarmRing, "Swarm Ring", 0.0f));

    // ------------------------------------------------------------------ OUTPUT FREEZE / STOP (1.2, appended)
    auto inGateGroup = std::make_unique<Group> ("inputGate", "Gate", "|");
    inGateGroup->addChild (percent (inGate, "Gate", 0.0f));
    // the tape stops' RISE (1.2; the HIVE one unused since 1.3, kept for the parameter order)
    inGateGroup->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (hvStopRise), "Hive Stop Rise", skewedRange (0.1f, 3.0f, 0.6f, 0.01f), 0.6f,
        Attr().withLabel ("s").withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2) + " s"; })));
    inGateGroup->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (outStopRise), "Output Stop Rise", skewedRange (0.1f, 3.0f, 0.6f, 0.01f), 0.6f,
        Attr().withLabel ("s").withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2) + " s"; })));

    auto outHold = std::make_unique<Group> ("outputHold", "Output Freeze / Stop", "|");
    outHold->addChild (toggle (outFreeze, "Output Freeze", false));
    outHold->addChild (toggle (outStop, "Output Stop", false));
    outHold->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (outStopTime), "Output Stop Time", skewedRange (0.1f, 3.0f, 1.0f, 0.01f), 1.0f,
        Attr().withLabel ("s").withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2) + " s"; })));
    for (auto [id, name] : { std::pair { venomOutFreeze, "Venom Output Freeze" }, std::pair { stingOutFreeze, "Sting Output Freeze" },
                             std::pair { venomOutStop, "Venom Output Stop" }, std::pair { stingOutStop, "Sting Output Stop" } })
        outHold->addChild (std::make_unique<juce::AudioParameterChoice> (pid (id), name, ParamChoices::stompActions, 0));

    // ------------------------------------------------------------------ CRYPT space controls (1.3, appended)
    auto cryptSpace = std::make_unique<Group> ("cryptSpace", "Crypt Space", "|");
    cryptSpace->addChild (percent (revEarly, "Crypt Early", 50.0f));
    cryptSpace->addChild (percent (revDiffusion, "Crypt Diffusion", 50.0f));
    cryptSpace->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (revBass), "Crypt Low Decay", skewedRange (0.5f, 2.0f, 1.0f, 0.01f), 1.0f,
        Attr().withLabel ("x").withStringFromValueFunction ([] (float v, int) { return "x" + juce::String (v, 2); })));
    cryptSpace->addChild (std::make_unique<juce::AudioParameterFloat> (pid (revWidth), "Crypt Width", juce::NormalisableRange<float> (0.0f, 150.0f, 0.1f),
                                                                       100.0f, percentAttr()));
    cryptSpace->addChild (percent (revShimmer, "Crypt Shimmer", 0.0f));
    cryptSpace->addChild (std::make_unique<juce::AudioParameterChoice> (pid (revShimmerPitch), "Crypt Shimmer Interval", ParamChoices::shimmerIntervals, 0));

    // ------------------------------------------------------------------ HAUNT (1.3, appended): the delay
    auto haunt = std::make_unique<Group> ("haunt", "Haunt Delay", "|");
    haunt->addChild (toggle (dlOn, "Haunt On", false));
    haunt->addChild (std::make_unique<juce::AudioParameterChoice> (pid (dlMode), "Haunt Mode", ParamChoices::hauntModes, 0));
    haunt->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (dlTime), "Haunt Time", skewedRange (10.0f, 2000.0f, 400.0f, 0.1f), 380.0f,
        Attr().withLabel ("ms").withStringFromValueFunction ([] (float v, int)
        {
            return v >= 1000.0f ? juce::String (v / 1000.0f, 2) + " s" : juce::String (juce::roundToInt (v)) + " ms";
        })));
    haunt->addChild (toggle (dlSync, "Haunt Sync", false));
    haunt->addChild (std::make_unique<juce::AudioParameterChoice> (pid (dlDiv), "Haunt Division", ParamChoices::divisions, 9));
    haunt->addChild (std::make_unique<juce::AudioParameterFloat> (pid (dlFeedback), "Haunt Feedback", juce::NormalisableRange<float> (0.0f, 120.0f, 0.1f),
                                                                  35.0f, percentAttr()));
    haunt->addChild (percent (dlMix, "Haunt Mix", 30.0f));
    // the cuts are off at the ends of their ranges (the default: DIGITAL repeats are exact copies)
    haunt->addChild (std::make_unique<juce::AudioParameterFloat> (pid (dlLowCut), "Haunt Low Cut", skewedRange (20.0f, 1000.0f, 150.0f, 0.1f), 20.0f,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v <= 20.5f ? juce::String ("Off") : formatHz (v); })));
    haunt->addChild (std::make_unique<juce::AudioParameterFloat> (pid (dlHighCut), "Haunt High Cut", skewedRange (800.0f, 20000.0f, 5000.0f, 0.1f), 20000.0f,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v >= 19900.0f ? juce::String ("Off") : formatHz (v); })));
    haunt->addChild (percent (dlMod, "Haunt Mod", 0.0f));
    haunt->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (dlModRate), "Haunt Mod Rate", skewedRange (0.05f, 8.0f, 1.0f, 0.01f), 0.8f,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 1.0f ? 2 : 1) + " Hz"; })));
    haunt->addChild (std::make_unique<juce::AudioParameterChoice> (pid (dlStereo), "Haunt Stereo", ParamChoices::hauntStereo, 0));
    haunt->addChild (percent (dlDrive, "Haunt Drive", 0.0f));
    haunt->addChild (percent (dlDiffuse, "Haunt Diffuse", 0.0f));
    haunt->addChild (percent (dlDuck, "Haunt Duck", 0.0f));
    haunt->addChild (toggle (dlHold, "Haunt Hold", false));
    haunt->addChild (slotParam (Chain::haunt));
    haunt->addChild (laneParam (Chain::haunt));

    auto hauntStomps = std::make_unique<Group> ("hauntStomps", "Haunt Stomps", "|");
    hauntStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomBlock[Chain::haunt]), "Venom HAUNT", ParamChoices::stompActions, 0));
    hauntStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingBlock[Chain::haunt]), "Sting HAUNT", ParamChoices::stompActions, 0));
    hauntStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomDlHold), "Venom Haunt Hold", ParamChoices::stompActions, 0));
    hauntStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingDlHold), "Sting Haunt Hold", ParamChoices::stompActions, 0));

    // ------------------------------------------------------------------ SWARM ENGINE (1.4, appended)
    auto swarmEngine = std::make_unique<Group> ("swarmEngine", "Swarm Engine", "|");
    swarmEngine->addChild (std::make_unique<juce::AudioParameterChoice> (pid (swarmMode), "Swarm Mode", ParamChoices::swarmModes, 0));
    swarmEngine->addChild (std::make_unique<juce::AudioParameterChoice> (pid (swarmWave), "Swarm Wave", ParamChoices::swarmWaves, 0));
    swarmEngine->addChild (toggle (swarmSync, "Swarm Sync", false));
    swarmEngine->addChild (std::make_unique<juce::AudioParameterChoice> (pid (swarmDiv), "Swarm Division", ParamChoices::swarmDivisions, 2));
    swarmEngine->addChild (std::make_unique<juce::AudioParameterFloat> (pid (swarmFeedback), "Swarm Feedback",
                                                                        juce::NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f, percentAttr()));
    swarmEngine->addChild (percent (swarmWidth, "Swarm Width", 100.0f));
    swarmEngine->addChild (percent (swarmManual, "Swarm Manual", 50.0f));

    // ------------------------------------------------------------------ WINGS ENGINE (1.4, appended)
    auto wingsEngine = std::make_unique<Group> ("wingsEngine", "Wings Engine", "|");
    wingsEngine->addChild (std::make_unique<juce::AudioParameterChoice> (pid (wgMode), "Wings Mode", ParamChoices::wingsModes, 0));
    for (int k = 0; k < 16; ++k)
        wingsEngine->addChild (std::make_unique<juce::AudioParameterChoice> (pid (wgActions[k]), "Wings Action " + juce::String (k + 1),
                                                                             ParamChoices::wingActions, 0));
    wingsEngine->addChild (std::make_unique<juce::AudioParameterChoice> (pid (wgSlice), "Wings Slice", ParamChoices::wingSlices, 2));
    wingsEngine->addChild (toggle (wgHold, "Wings Hold", false));

    auto engineStomps = std::make_unique<Group> ("engineStomps", "Engine Stomps", "|");
    engineStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomWgHold), "Venom Wings Hold", ParamChoices::stompActions, 0));
    engineStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingWgHold), "Sting Wings Hold", ParamChoices::stompActions, 0));
    engineStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (venomSwDeep), "Venom Swarm Deep", ParamChoices::stompActions, 0));
    engineStomps->addChild (std::make_unique<juce::AudioParameterChoice> (pid (stingSwDeep), "Sting Swarm Deep", ParamChoices::stompActions, 0));

    // ------------------------------------------------------------------ RIG, second round (1.4, appended)
    auto cabMore = std::make_unique<Group> ("cabMore", "Cab More", "|");
    cabMore->addChild (levelParam (cabIrLevel, "Cab IR Level"));

    // ------------------------------------------------------------------ DUAL RIG (1.4, appended)
    auto rigLevel = [&] (const char* id, const juce::String& name)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, juce::NormalisableRange<float> (-60.0f, 6.0f, 0.1f, 2.0f), 0.0f,
            Attr().withLabel ("dB").withStringFromValueFunction ([] (float v, int) { return v <= -59.9f ? juce::String ("Off") : juce::String (v, 1) + " dB"; }));
    };
    auto rigPan = [&] (const char* id, const juce::String& name, float def)
    {
        return std::make_unique<juce::AudioParameterFloat> (pid (id), name, juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), def,
            Attr().withStringFromValueFunction ([] (float v, int)
            {
                const int k = juce::roundToInt (v);
                return k == 0 ? juce::String ("C") : (k < 0 ? "L " : "R ") + juce::String (std::abs (k));
            }));
    };
    auto rigMix = std::make_unique<Group> ("rigMix", "Rig Mix", "|");
    rigMix->addChild (toggle (rigDual, "Dual Rig", false));
    rigMix->addChild (rigLevel (rigALevel, "Rig A Level"));
    rigMix->addChild (rigPan (rigAPan, "Rig A Pan", -70.0f));
    rigMix->addChild (rigLevel (rigBLevel, "Rig B Level"));
    rigMix->addChild (rigPan (rigBPan, "Rig B Pan", 70.0f));
    rigMix->addChild (toggle (rigBDouble, "Rig B Double", false));

    auto ampB = std::make_unique<Group> ("ampB", "Amp B", "|");
    ampB->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ampBChannel), "Amp B Channel", ParamChoices::ampChannels, 1));
    ampB->addChild (knob10 (ampBGain, "Amp B Gain", 5.0f));
    ampB->addChild (knob10 (ampBBass, "Amp B Bass", 5.0f));
    ampB->addChild (knob10 (ampBMid, "Amp B Mid", 5.0f));
    ampB->addChild (knob10 (ampBTreble, "Amp B Treble", 5.0f));
    ampB->addChild (knob10 (ampBPresence, "Amp B Presence", 5.0f));
    ampB->addChild (knob10 (ampBDepth, "Amp B Depth", 5.0f));
    ampB->addChild (knob10 (ampBMaster, "Amp B Master", 5.0f));
    ampB->addChild (percent (ampBGate, "Amp B Gate", 0.0f));
    ampB->addChild (levelParam (ampBLevel, "Amp B Level"));
    ampB->addChild (knob10 (namBInput, "Amp B NAM Input", 5.0f));
    ampB->addChild (knob10 (namBBass, "Amp B NAM Bass", 5.0f));
    ampB->addChild (knob10 (namBMid, "Amp B NAM Mid", 5.0f));
    ampB->addChild (knob10 (namBTreble, "Amp B NAM Treble", 5.0f));
    ampB->addChild (knob10 (namBPresence, "Amp B NAM Presence", 5.0f));
    ampB->addChild (knob10 (namBDepth, "Amp B NAM Depth", 5.0f));
    ampB->addChild (knob10 (namBOutput, "Amp B NAM Output", 5.0f));
    ampB->addChild (toggle (namBLite, "Amp B NAM A2 Lite", false));

    auto cabB = std::make_unique<Group> ("cabB", "Cab B", "|");
    cabB->addChild (std::make_unique<juce::AudioParameterChoice> (pid (cabBType), "Cab B Type", ParamChoices::cabTypes, 3));
    cabB->addChild (percent (cabBMic, "Cab B Mic Position", 30.0f));
    cabB->addChild (percent (cabBDist, "Cab B Mic Distance", 20.0f));
    cabB->addChild (freqParam (cabBLowCut, "Cab B Low Cut", 20.0f, 400.0f, 80.0f, 60.0f));
    cabB->addChild (std::make_unique<juce::AudioParameterFloat> (
        pid (cabBHighCut), "Cab B High Cut", skewedRange (2000.0f, 20000.0f, 7000.0f, 1.0f), 20000.0f,
        Attr().withLabel ("Hz").withStringFromValueFunction ([] (float v, int) { return v >= 19900.0f ? juce::String ("Off") : formatHz (v); })));
    cabB->addChild (levelParam (cabBLevel, "Cab B Level"));
    cabB->addChild (levelParam (cabBIrLevel, "Cab B IR Level"));
    cabB->addChild (percent (cabBIrMix, "Cab B IR Mix 1/2", 50.0f));
    cabB->addChild (toggle (cabBIrInvB, "Cab B IR 2 Phase Invert", false));

    // CARVE: bells 4-8 and every bell's on / off (1.4, appended)
    auto carveMore = std::make_unique<Group> ("carveMore", "Carve Bands", "|");
    carveMore->addChild (freqParam (peqB4Freq, "Carve Bell 4 Freq", 30.0f, 16000.0f, 700.0f, 150.0f));
    carveMore->addChild (gainParam (peqB4Gain, "Carve Bell 4 Gain", ParamRanges::peqMaxDb));
    carveMore->addChild (qParam (peqB4Q, "Carve Bell 4 Q"));
    carveMore->addChild (freqParam (peqB5Freq, "Carve Bell 5 Freq", 30.0f, 16000.0f, 700.0f, 500.0f));
    carveMore->addChild (gainParam (peqB5Gain, "Carve Bell 5 Gain", ParamRanges::peqMaxDb));
    carveMore->addChild (qParam (peqB5Q, "Carve Bell 5 Q"));
    carveMore->addChild (freqParam (peqB6Freq, "Carve Bell 6 Freq", 30.0f, 16000.0f, 700.0f, 1500.0f));
    carveMore->addChild (gainParam (peqB6Gain, "Carve Bell 6 Gain", ParamRanges::peqMaxDb));
    carveMore->addChild (qParam (peqB6Q, "Carve Bell 6 Q"));
    carveMore->addChild (freqParam (peqB7Freq, "Carve Bell 7 Freq", 30.0f, 16000.0f, 700.0f, 5000.0f));
    carveMore->addChild (gainParam (peqB7Gain, "Carve Bell 7 Gain", ParamRanges::peqMaxDb));
    carveMore->addChild (qParam (peqB7Q, "Carve Bell 7 Q"));
    carveMore->addChild (freqParam (peqB8Freq, "Carve Bell 8 Freq", 30.0f, 16000.0f, 700.0f, 10000.0f));
    carveMore->addChild (gainParam (peqB8Gain, "Carve Bell 8 Gain", ParamRanges::peqMaxDb));
    carveMore->addChild (qParam (peqB8Q, "Carve Bell 8 Q"));
    carveMore->addChild (toggle (peqB1On, "Carve Bell 1 On", true));
    carveMore->addChild (toggle (peqB2On, "Carve Bell 2 On", true));
    carveMore->addChild (toggle (peqB3On, "Carve Bell 3 On", true));
    carveMore->addChild (toggle (peqB4On, "Carve Bell 4 On", false));
    carveMore->addChild (toggle (peqB5On, "Carve Bell 5 On", false));
    carveMore->addChild (toggle (peqB6On, "Carve Bell 6 On", false));
    carveMore->addChild (toggle (peqB7On, "Carve Bell 7 On", false));
    carveMore->addChild (toggle (peqB8On, "Carve Bell 8 On", false));

    // AMP: CRUNCH and LEAD keep their own knobs (1.4, appended; CLEAN plays the original ones)
    auto ampChannels = std::make_unique<Group> ("ampChannels", "Amp Channels", "|");
    ampChannels->addChild (knob10 (ampCrGain, "Amp Crunch Gain", 5.0f));
    ampChannels->addChild (knob10 (ampCrBass, "Amp Crunch Bass", 5.0f));
    ampChannels->addChild (knob10 (ampCrMid, "Amp Crunch Mid", 5.0f));
    ampChannels->addChild (knob10 (ampCrTreble, "Amp Crunch Treble", 5.0f));
    ampChannels->addChild (knob10 (ampCrPresence, "Amp Crunch Presence", 5.0f));
    ampChannels->addChild (knob10 (ampCrDepth, "Amp Crunch Depth", 5.0f));
    ampChannels->addChild (knob10 (ampCrMaster, "Amp Crunch Master", 5.0f));
    ampChannels->addChild (knob10 (ampLdGain, "Amp Lead Gain", 5.0f));
    ampChannels->addChild (knob10 (ampLdBass, "Amp Lead Bass", 5.0f));
    ampChannels->addChild (knob10 (ampLdMid, "Amp Lead Mid", 5.0f));
    ampChannels->addChild (knob10 (ampLdTreble, "Amp Lead Treble", 5.0f));
    ampChannels->addChild (knob10 (ampLdPresence, "Amp Lead Presence", 5.0f));
    ampChannels->addChild (knob10 (ampLdDepth, "Amp Lead Depth", 5.0f));
    ampChannels->addChild (knob10 (ampLdMaster, "Amp Lead Master", 5.0f));
    ampChannels->addChild (knob10 (ampBCrGain, "Amp B Crunch Gain", 5.0f));
    ampChannels->addChild (knob10 (ampBCrBass, "Amp B Crunch Bass", 5.0f));
    ampChannels->addChild (knob10 (ampBCrMid, "Amp B Crunch Mid", 5.0f));
    ampChannels->addChild (knob10 (ampBCrTreble, "Amp B Crunch Treble", 5.0f));
    ampChannels->addChild (knob10 (ampBCrPresence, "Amp B Crunch Presence", 5.0f));
    ampChannels->addChild (knob10 (ampBCrDepth, "Amp B Crunch Depth", 5.0f));
    ampChannels->addChild (knob10 (ampBCrMaster, "Amp B Crunch Master", 5.0f));
    ampChannels->addChild (knob10 (ampBLdGain, "Amp B Lead Gain", 5.0f));
    ampChannels->addChild (knob10 (ampBLdBass, "Amp B Lead Bass", 5.0f));
    ampChannels->addChild (knob10 (ampBLdMid, "Amp B Lead Mid", 5.0f));
    ampChannels->addChild (knob10 (ampBLdTreble, "Amp B Lead Treble", 5.0f));
    ampChannels->addChild (knob10 (ampBLdPresence, "Amp B Lead Presence", 5.0f));
    ampChannels->addChild (knob10 (ampBLdDepth, "Amp B Lead Depth", 5.0f));
    ampChannels->addChild (knob10 (ampBLdMaster, "Amp B Lead Master", 5.0f));

    // the tails (1.4.1, appended): RELEASE and TRAILS of CRYPT and HAUNT, the output FREEZE's release
    auto seconds = [] (float v, int) { return juce::String (v, v < 1.0f ? 2 : 1) + " s"; };
    auto cryptTails = std::make_unique<Group> ("cryptTails", "Crypt Tails", "|");
    cryptTails->addChild (std::make_unique<juce::AudioParameterFloat> (pid (revRelease), "Crypt Release", skewedRange (0.1f, 10.0f, 1.5f, 0.01f), 2.0f,
                                                                       Attr().withLabel ("s").withStringFromValueFunction (seconds)));
    cryptTails->addChild (toggle (revTrails, "Crypt Trails", true));
    auto hauntTails = std::make_unique<Group> ("hauntTails", "Haunt Tails", "|");
    hauntTails->addChild (std::make_unique<juce::AudioParameterFloat> (pid (dlRelease), "Haunt Release", skewedRange (0.1f, 10.0f, 1.5f, 0.01f), 1.5f,
                                                                       Attr().withLabel ("s").withStringFromValueFunction (seconds)));
    hauntTails->addChild (toggle (dlTrails, "Haunt Trails", true));
    auto outTails = std::make_unique<Group> ("outputTails", "Output Tails", "|");
    outTails->addChild (std::make_unique<juce::AudioParameterFloat> (pid (outFreezeRelease), "Output Freeze Release", skewedRange (0.3f, 8.0f, 2.0f, 0.01f), 2.0f,
                                                                     Attr().withLabel ("s").withStringFromValueFunction (seconds)));

    // SHIFT SYNC (1.4.1, appended): RISE / FALL as note values of the host tempo
    auto shiftSync = std::make_unique<Group> ("shiftSync", "Shift Sync", "|");
    shiftSync->addChild (toggle (shSync, "Shift Sync", false));
    shiftSync->addChild (std::make_unique<juce::AudioParameterChoice> (pid (shRiseDiv), "Shift Rise Division", ParamChoices::divisions, 3));
    shiftSync->addChild (std::make_unique<juce::AudioParameterChoice> (pid (shFallDiv), "Shift Fall Division", ParamChoices::divisions, 3));

    // SHIFT GRIT / CRUSH (0.2.0, appended)
    auto shiftGrit = std::make_unique<Group> ("shiftGrit", "Shift Grit", "|");
    shiftGrit->addChild (percent (shGrit, "Shift Grit", 0.0f));
    shiftGrit->addChild (percent (shCrush, "Shift Crush", 0.0f));

    // HIVE TRAILS: a NOTE per step (0.2.0, appended) - where the repeat lands, from the note the repeats start from
    auto trailsNotes = std::make_unique<Group> ("trailsNotes", "Hive Trails Notes", "|");
    for (int k = 0; k < 16; ++k)
        trailsNotes->addChild (std::make_unique<juce::AudioParameterInt> (
            pid (trNotes[k]), "Hive Step " + juce::String (k + 1) + " Note", trNoteOff, 24, trNoteOff,
            juce::AudioParameterIntAttributes().withLabel ("st").withAutomatable (false).withStringFromValueFunction ([] (int v, int)
            {
                return v <= trNoteOff ? juce::String::fromUTF8 ("\xe2\x80\x94") : ParamChoices::intervalName (v);
            })));

    // HIVE SCALE (0.2.0, appended): the scale the steps, FRENZY's jumps and QUEEN keep to (with SNAP); 4ths / 5ths = as before
    auto hiveScale = std::make_unique<Group> ("hiveScale", "Hive Scale", "|");
    hiveScale->addChild (std::make_unique<juce::AudioParameterChoice> (pid (hvScale), "Hive Scale", ParamChoices::hiveScales, 0));

    // HIVE GRIT / CRUSH (0.2.0, appended)
    auto hiveGrit = std::make_unique<Group> ("hiveGrit", "Hive Grit", "|");
    hiveGrit->addChild (percent (hvGrit, "Hive Grit", 0.0f));
    hiveGrit->addChild (percent (hvCrush, "Hive Crush", 0.0f));

    // LOOP (0.2.0, appended): the looper at the end of the chain - its button, and the stomps that can be it
    auto outLooper = std::make_unique<Group> ("outLooper", "Output Loop", "|");
    outLooper->addChild (toggle (outLoop, "Loop", false));
    outLooper->addChild (toggle (venomLoop, "Venom Loop", false));
    outLooper->addChild (toggle (stingLoop, "Sting Loop", false));

    // HIVE (0.2.0, appended): QUEEN's interval, SPIRAL, a SLIDE per step
    auto hiveMore = std::make_unique<Group> ("hiveMore", "Hive More", "|");
    hiveMore->addChild (std::make_unique<juce::AudioParameterChoice> (pid (hvQueen), "Hive Queen Interval", ParamChoices::queenIntervals, 0));
    hiveMore->addChild (toggle (hvSpiral, "Hive Spiral", false));
    for (int k = 0; k < 16; ++k)
        hiveMore->addChild (std::make_unique<juce::AudioParameterBool> (pid (trSlides[k]), "Hive Step " + juce::String (k + 1) + " Slide", false,
                                                                        juce::AudioParameterBoolAttributes().withAutomatable (false)));

    // AUTO (0.2.3, appended): the pattern that presses the footswitches. Out of the box: SHIFT A on every second step
    auto autoPattern = std::make_unique<Group> ("autoPattern", "Auto", "|");
    autoPattern->addChild (toggle (atOn, "Auto On", false));
    autoPattern->addChild (std::make_unique<juce::AudioParameterChoice> (pid (atRun), "Auto Run", ParamChoices::autoRuns, 0));
    autoPattern->addChild (std::make_unique<juce::AudioParameterInt> (pid (atSteps), "Auto Steps", 1, 16, 8));
    autoPattern->addChild (std::make_unique<juce::AudioParameterChoice> (pid (atDiv), "Auto Step Length", ParamChoices::divisions, 3));
    autoPattern->addChild (toggle (atSync, "Auto Sync", true));
    autoPattern->addChild (std::make_unique<juce::AudioParameterFloat> (pid (atTempo), "Auto Tempo",
        juce::NormalisableRange<float> (40.0f, 240.0f, 1.0f), 120.0f,
        Attr().withLabel ("BPM").withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + " BPM"; })));
    for (int k = 0; k < 16; ++k)
        autoPattern->addChild (std::make_unique<juce::AudioParameterInt> (pid (atStep[k]), "Auto Step " + juce::String (k + 1), 0, 15, k % 2 == 0 ? 1 : 0,
                                                                          juce::AudioParameterIntAttributes().withAutomatable (false)));

    // SMOKE (0.2.3, appended): the circuits, HOWL
    auto smokeMore = std::make_unique<Group> ("smokeMore", "Smoke More", "|");
    smokeMore->addChild (std::make_unique<juce::AudioParameterChoice> (pid (fuzzCircuit), "Smoke Circuit", ParamChoices::fuzzCircuits, 0));
    smokeMore->addChild (percent (fuzzHowl, "Smoke Howl", 0.0f));

    layout.add (std::move (shift), std::move (hive), std::move (swarm), std::move (fz), std::move (flow),
                std::move (comb), std::move (carve), std::move (crypt), std::move (amp), std::move (cab), std::move (drv), std::move (chain), std::move (out),
                std::move (honey), std::move (drvCh), std::move (wings), std::move (cryptFz), std::move (stomps), std::move (hvSt),
                std::move (tricks), std::move (inGateGroup), std::move (outHold), std::move (cryptSpace), std::move (haunt), std::move (hauntStomps),
                std::move (swarmEngine), std::move (wingsEngine), std::move (engineStomps),
                std::move (cabMore), std::move (rigMix), std::move (ampB), std::move (cabB), std::move (ampChannels), std::move (carveMore),
                std::move (cryptTails), std::move (hauntTails), std::move (outTails), std::move (shiftSync), std::move (shiftGrit), std::move (trailsNotes), std::move (hiveScale), std::move (hiveGrit),
                std::move (hiveMore), std::move (outLooper), std::move (autoPattern), std::move (smokeMore));
    return layout;
}
