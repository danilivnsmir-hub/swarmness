#include "PluginProcessor.h"
#include "Version.h"
#include "PluginEditor.h"
#include "DSP/IrTools.h"

namespace
{
    inline void updatePeak (std::atomic<float>& meter, float value) noexcept
    {
        auto prev = meter.load (std::memory_order_relaxed);
        while (value > prev && ! meter.compare_exchange_weak (prev, value, std::memory_order_relaxed)) {}
    }

    inline bool on (const std::atomic<float>* v) noexcept { return v->load() > 0.5f; }
    inline float pct (const std::atomic<float>* v) noexcept { return v->load() * 0.01f; }
}

//==============================================================================
SwarmnessAudioProcessor::SwarmnessAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    licence.validateIfDue();   // the stored licence is checked online once a month (background)
    auto get = [this] (const char* id)
    {
        auto* v = apvts.getRawParameterValue (id);
        jassert (v != nullptr);
        return v;
    };

    namespace id = ParamIDs;
    p.oct1 = get (id::oct1);             p.oct2 = get (id::oct2);               p.shiftA = get (id::shiftA);  p.shiftB = get (id::shiftB);
    p.shStack = get (id::shStack);       p.shSnap = get (id::shSnap);           p.shRaw = get (id::shRaw);    p.shDetune = get (id::shDetune);
    p.hvMangle = get (id::hvMangle);
    p.trSteps = get (id::trSteps);       p.trChop = get (id::trChop);         p.trDry = get (id::trDry);             p.shOn = get (id::shOn);
    for (int k = 0; k < 16; ++k)
    {
        p.trLevels[(size_t) k] = get (id::trLevels[k]);
        p.trMoves[(size_t) k] = get (id::trMoves[k]);
    }
    p.rise = get (id::rise);             p.panic = get (id::panic);             p.chaos = get (id::chaos);
    p.speed = get (id::speed);           p.fall = get (id::fall);               p.stingMix = get (id::stingMix);
    p.rbDetune = get (id::rbDetune);     p.rbRaw = get (id::rbRaw);
    p.rbOn = get (id::rbOn);             p.rbPitch = get (id::rbPitch);         p.rbSnap = get (id::rbSnap);
    p.rbPrimary = get (id::rbPrimary);   p.rbSecondary = get (id::rbSecondary); p.rbTone = get (id::rbTone);
    p.rbTracking = get (id::rbTracking); p.rbMagic = get (id::rbMagic);         p.magicHold = get (id::magicHold);
    p.linkOct1 = get (id::linkOct1);     p.linkOct2 = get (id::linkOct2);
    p.rbMix = get (id::rbMix);           p.rbTime = get (id::rbTime);         p.rbSync = get (id::rbSync);           p.rbDiv = get (id::rbDiv);
    p.swarmOn = get (id::swarmOn);       p.swarmDeep = get (id::swarmDeep);     p.swarmRate = get (id::swarmRate);
    p.swarmDepth = get (id::swarmDepth); p.swarmMix = get (id::swarmMix);
    p.swarmMode = get (id::swarmMode);   p.swarmWave = get (id::swarmWave);     p.swarmSync = get (id::swarmSync);
    p.swarmDiv = get (id::swarmDiv);     p.swarmFeedback = get (id::swarmFeedback); p.swarmWidth = get (id::swarmWidth);
    p.swarmManual = get (id::swarmManual);
    p.wgMode = get (id::wgMode);         p.wgSlice = get (id::wgSlice);         p.wgHold = get (id::wgHold);
    for (int k = 0; k < 16; ++k)
        p.wgActions[(size_t) k] = get (id::wgActions[k]);
    p.venomWgHold = get (id::venomWgHold); p.stingWgHold = get (id::stingWgHold);
    p.venomSwDeep = get (id::venomSwDeep); p.stingSwDeep = get (id::stingSwDeep);
    p.fuzzOn = get (id::fuzzOn);         p.fuzz = get (id::fuzz);
    p.fuzzTone = get (id::fuzzTone);     p.fuzzGate = get (id::fuzzGate);       p.fuzzVoice = get (id::fuzzVoice);
    p.fuzzScoop = get (id::fuzzScoop);   p.fuzzGlare = get (id::fuzzGlare);     p.fuzzBlend = get (id::fuzzBlend);   p.fuzzSag = get (id::fuzzSag);
    p.flowOn = get (id::flowOn);         p.flowHard = get (id::flowHard);       p.flowSync = get (id::flowSync);
    p.flowAmount = get (id::flowAmount); p.flowSpeed = get (id::flowSpeed);     p.flowDiv = get (id::flowDiv);
    p.wgSteps = get (id::wgSteps);
    for (int k = 0; k < 16; ++k)
        p.wgLevels[(size_t) k] = get (id::wgLevels[k]);
    p.hnOn = get (id::hnOn);             p.hnSustain = get (id::hnSustain);     p.hnAttack = get (id::hnAttack);
    p.hnBlend = get (id::hnBlend);       p.hnLevel = get (id::hnLevel);         p.hnLimit = get (id::hnLimit);
    p.output = get (id::output);         p.input = get (id::input);           p.bypass = get (id::bypass);

    p.geqOn = get (id::geqOn);           p.geqLevel = get (id::geqLevel);
    for (int b = 0; b < swarm::GraphicEq::numBands; ++b)
        p.geqBands[(size_t) b] = get (id::geqBands[b]);
    p.peqOn = get (id::peqOn);           p.peqHpFreq = get (id::peqHpFreq);     p.peqLpFreq = get (id::peqLpFreq);
    p.peqLowFreq = get (id::peqLowFreq); p.peqLowGain = get (id::peqLowGain);   p.peqHighFreq = get (id::peqHighFreq); p.peqHighGain = get (id::peqHighGain);
    for (int b = 0; b < id::peqMaxBells; ++b)
    {
        const auto& bell = id::peqBell (b);
        p.peqBellOn[(size_t) b] = get (bell.on);
        p.peqBellFreq[(size_t) b] = get (bell.freq);
        p.peqBellGain[(size_t) b] = get (bell.gain);
        p.peqBellQ[(size_t) b] = get (bell.q);
    }
    p.revOn = get (id::revOn);           p.revType = get (id::revType);         p.revMix = get (id::revMix);
    p.revDecay = get (id::revDecay);     p.revSize = get (id::revSize);         p.revPreDelay = get (id::revPreDelay);
    p.revTone = get (id::revTone);       p.revLowCut = get (id::revLowCut);     p.revMod = get (id::revMod);         p.revDuck = get (id::revDuck);
    p.revFreeze = get (id::revFreeze);
    p.revRelease = get (id::revRelease); p.revTrails = get (id::revTrails); p.dlRelease = get (id::dlRelease); p.dlTrails = get (id::dlTrails);
    p.outFreezeRelease = get (id::outFreezeRelease);
    p.shSync = get (id::shSync); p.shRiseDiv = get (id::shRiseDiv); p.shFallDiv = get (id::shFallDiv);
    p.shGrit = get (id::shGrit); p.shCrush = get (id::shCrush);
    for (size_t k = 0; k < p.trNotes.size(); ++k)
        p.trNotes[k] = get (id::trNotes[k]);
    p.hvScale = get (id::hvScale); p.hvGrit = get (id::hvGrit); p.hvCrush = get (id::hvCrush);
    for (size_t k = 0; k < p.trSlides.size(); ++k)
        p.trSlides[k] = get (id::trSlides[k]);
    p.hvQueen = get (id::hvQueen); p.hvSpiral = get (id::hvSpiral);
    p.outLoop = get (id::outLoop); p.venomLoop = get (id::venomLoop); p.stingLoop = get (id::stingLoop);
    p.revEarly = get (id::revEarly);     p.revDiffusion = get (id::revDiffusion); p.revBass = get (id::revBass);
    p.revWidth = get (id::revWidth);     p.revShimmer = get (id::revShimmer);   p.revShimmerPitch = get (id::revShimmerPitch);
    p.dlOn = get (id::dlOn);             p.dlMode = get (id::dlMode);           p.dlTime = get (id::dlTime);         p.dlSync = get (id::dlSync);
    p.dlDiv = get (id::dlDiv);           p.dlFeedback = get (id::dlFeedback);   p.dlMix = get (id::dlMix);           p.dlLowCut = get (id::dlLowCut);
    p.dlHighCut = get (id::dlHighCut);   p.dlMod = get (id::dlMod);             p.dlModRate = get (id::dlModRate);   p.dlStereo = get (id::dlStereo);
    p.dlDrive = get (id::dlDrive);       p.dlDiffuse = get (id::dlDiffuse);     p.dlDuck = get (id::dlDuck);         p.dlHold = get (id::dlHold);
    p.venomDlHold = get (id::venomDlHold); p.stingDlHold = get (id::stingDlHold);
    p.stingHold = get (id::stingHold);   p.stingShiftA = get (id::stingShiftA);   p.stingShiftB = get (id::stingShiftB);
    for (int b = 0; b < Chain::numBlocks; ++b)
    {
        p.venomBlock[(size_t) b] = id::venomBlock[b] != nullptr ? get (id::venomBlock[b]) : nullptr;
        p.stingBlock[(size_t) b] = id::stingBlock[b] != nullptr ? get (id::stingBlock[b]) : nullptr;
    }
    p.venomFreeze = get (id::venomFreeze); p.stingFreeze = get (id::stingFreeze);
    p.fuzzCrush = get (id::fuzzCrush); p.swarmRing = get (id::swarmRing);
    p.inGate = get (id::inGate); p.outStopRise = get (id::outStopRise);
    p.outFreeze = get (id::outFreeze); p.outStop = get (id::outStop); p.outStopTime = get (id::outStopTime);
    p.venomOutFreeze = get (id::venomOutFreeze); p.stingOutFreeze = get (id::stingOutFreeze);
    p.venomOutStop = get (id::venomOutStop); p.stingOutStop = get (id::stingOutStop);
    for (int rig = 0; rig < 2; ++rig)
        for (int ch = 0; ch < 3; ++ch)
        {
            const auto& k = id::ampKnobsFor (rig, ch);
            p.ampKnobs[(size_t) rig][(size_t) ch] = { get (k.gain), get (k.bass), get (k.mid), get (k.treble), get (k.presence), get (k.depth), get (k.master) };
        }
    p.ampOn = get (id::ampOn);           p.ampChannel = get (id::ampChannel);   p.ampGain = get (id::ampGain);
    p.ampBass = get (id::ampBass);       p.ampMid = get (id::ampMid);           p.ampTreble = get (id::ampTreble);   p.ampPresence = get (id::ampPresence);
    p.ampDepth = get (id::ampDepth);     p.ampMaster = get (id::ampMaster);     p.ampGate = get (id::ampGate);       p.ampLevel = get (id::ampLevel);
    p.namInput = get (id::namInput);     p.namBass = get (id::namBass);         p.namMid = get (id::namMid);         p.namTreble = get (id::namTreble);
    p.namPresence = get (id::namPresence); p.namDepth = get (id::namDepth);     p.namOutput = get (id::namOutput);
    p.namLite = get (id::namLite);
    p.drvOn = get (id::drvOn);           p.drvVolume = get (id::drvVolume);     p.drvDrive = get (id::drvDrive);     p.drvBright = get (id::drvBright);
    p.drvAttack = get (id::drvAttack);   p.drvGate = get (id::drvGate);
    p.drvNam = get (id::drvNam);         p.drvNamInput = get (id::drvNamInput); p.drvNamOutput = get (id::drvNamOutput); p.drvNamLite = get (id::drvNamLite);
    p.drvCharacter = get (id::drvCharacter);
    p.cabOn = get (id::cabOn);           p.cabType = get (id::cabType);         p.cabMic = get (id::cabMic);         p.cabDist = get (id::cabDist);
    p.cabLowCut = get (id::cabLowCut);   p.cabHighCut = get (id::cabHighCut);   p.cabLevel = get (id::cabLevel);
    p.cabIrMix = get (id::cabIrMix);     p.cabIrInvB = get (id::cabIrInvB);
    p.cabIrLevel = get (id::cabIrLevel);
    for (int r = 0; r < 2; ++r)
    {
        const auto& a = id::ampIdsFor (r);
        p.amp[(size_t) r] = { get (a.channel), get (a.gain), get (a.bass), get (a.mid), get (a.treble), get (a.presence), get (a.depth), get (a.master),
                              get (a.gate), get (a.level), get (a.namInput), get (a.namBass), get (a.namMid), get (a.namTreble), get (a.namPresence),
                              get (a.namDepth), get (a.namOutput), get (a.namLite) };
        const auto& c = id::cabIdsFor (r);
        p.cab[(size_t) r] = { get (c.type), get (c.mic), get (c.dist), get (c.lowCut), get (c.highCut), get (c.level), get (c.irLevel), get (c.irMix), get (c.irInvB) };
    }
    p.rigDual = get (id::rigDual);       p.rigBDouble = get (id::rigBDouble);
    p.rigLevel = { get (id::rigALevel), get (id::rigBLevel) };
    p.rigPan = { get (id::rigAPan), get (id::rigBPan) };
    for (int b = 0; b < Chain::numBlocks; ++b)
    {
        p.chainSlots[(size_t) b] = get (Chain::slotIds[b]);
        p.chainLanes[(size_t) b] = get (Chain::laneIds[b]);
    }
    for (int sp = 0; sp < Chain::maxSplits; ++sp)
        p.parMix[(size_t) sp] = get (Chain::parallelMixIds[sp]);

    bypassParam = dynamic_cast<juce::AudioParameterBool*> (apvts.getParameter (id::bypass));
    for (auto* param : getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            learnableParams.add (ranged);
    apvts.addParameterListener (id::scene, this);
    jassert (bypassParam != nullptr);

    presetManager = std::make_unique<PresetManager> (apvts);
    presetManager->onSaveExtras = [this] (juce::DynamicObject& json)
    {
        std::vector<std::pair<juce::String, juce::File>> files { { "reverbIR", getReverbIRFile() } };
        for (int k = 0; k < numNamSlots; ++k) files.push_back ({ namKey (k), getNamModelFile (k) });
        for (int k = 0; k < 4; ++k)           files.push_back ({ cabIrKey (k), getCabIRFile (k) });
        for (const auto& [key, file] : files)
            if (const auto ref = fileReference (key, file); ref.isNotEmpty())
                json.setProperty (key, ref);
    };
    presetManager->onLoadExtras = [this] (const juce::var& json)
    {
        // A preset that used an impulse response brings it back (if the file is still there).
        const auto path = json["reverbIR"].toString();
        if (path.isNotEmpty() && juce::File::isAbsolutePath (path) && juce::File (path).existsAsFile())
            loadReverbIR (juce::File (path));
        // the AMP capture and the CAB IR too (a preset without them keeps what is loaded)
        auto existing = [&json] (const char* key) { const auto f = json[key].toString(); return f.isNotEmpty() && juce::File::isAbsolutePath (f) && juce::File (f).existsAsFile() ? juce::File (f) : juce::File(); };
        for (int k = 0; k < numNamSlots; ++k)
            if (const auto f = existing (namKey (k)); f != juce::File())
                loadNamModel (f, k);
        for (int k = 0; k < 4; ++k)
            if (const auto f = existing (cabIrKey (k)); f != juce::File())
                loadCabIR (f, k);
    };
    tone3000.onDownloaded = [this] (const Tone3000::Download& d)
    {
        const UndoHistory::Transaction step (undo.get(), "TONE3000 " + d.toneTitle);
        // loading a tone means you want to hear it
        auto select = [this] (const char* id, int index)
        {
            if (auto* param = apvts.getParameter (id))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost (param->convertTo0to1 ((float) index));
                param->endChangeGesture();
            }
        };
        for (const auto& f : d.files)
        {
            const bool ok = d.target == Tone3000::Target::cab ? loadCabIR (f, tone3000CabSlot).isEmpty()
                                                              : loadNamModel (f, d.target == Tone3000::Target::pedal ? (int) namPedal : tone3000AmpSlot).isEmpty();
            if (ok)
            {
                if (d.target == Tone3000::Target::amp)
                    select (ParamIDs::ampIdsFor (tone3000AmpSlot == namAmpB ? 1 : 0).channel, AmpBlock::nam);
                else if (d.target == Tone3000::Target::pedal)
                {
                    select (ParamIDs::drvNam, 1);
                    select (ParamIDs::drvOn, 1);
                }
                else
                    select (ParamIDs::cabIdsFor (tone3000CabSlot >= 2 ? 1 : 0).type, CabBlock::ir);
                break;
            }
        }
    };
    // undo / redo: the sound as a snapshot (the parameters, the captures and IRs, the scenes, the preset's name)
    UndoHistory::Host undoHost;
    undoHost.capture = [this]
    {
        UndoHistory::Snapshot s;
        for (auto* param : getParameters())
            s.values.push_back (param->getValue());
        s.files.add (getReverbIRFile().getFullPathName());
        for (int k = 0; k < numNamSlots; ++k) s.files.add (getNamModelFile (k).getFullPathName());
        for (int k = 0; k < 4; ++k)           s.files.add (getCabIRFile (k).getFullPathName());
        s.scenes = juce::JSON::toString (presetManager->scenesToVar(), true);
        s.sceneNames = juce::JSON::toString (presetManager->sceneNamesToVar(), true);
        s.presetName = presetManager->getCurrentPresetName();
        return s;
    };
    undoHost.restore = [this] (const UndoHistory::Snapshot& to, const std::vector<int>& changed, bool files, bool scenes, bool preset)
    {
        const auto& params = getParameters();
        if (scenes)
        {
            int current = 0;
            for (int i = 0; i < params.size(); ++i)
                if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (params[i]); ranged != nullptr && ranged->getParameterID() == ParamIDs::scene)
                    current = juce::roundToInt (ranged->convertFrom0to1 (to.values[(size_t) i]));
            presetManager->scenesFromVar (juce::JSON::parse (to.scenes), current);
        }
        for (int i : changed)
            if (i >= 0 && i < params.size())
            {
                params[i]->beginChangeGesture();
                params[i]->setValueNotifyingHost (to.values[(size_t) i]);
                params[i]->endChangeGesture();
            }
        if (files)
        {
            auto put = [&to] (int index) { return index < to.files.size() ? juce::File (to.files[index]) : juce::File(); };
            if (put (0) != getReverbIRFile())
            {
                if (put (0).existsAsFile()) loadReverbIR (put (0)); else clearReverbIR();
            }
            for (int k = 0; k < numNamSlots; ++k)
                if (put (1 + k) != getNamModelFile (k))
                {
                    if (put (1 + k).existsAsFile()) loadNamModel (put (1 + k), k); else clearNamModel (k);
                }
            for (int k = 0; k < 4; ++k)
                if (put (1 + numNamSlots + k) != getCabIRFile (k))
                {
                    if (put (1 + numNamSlots + k).existsAsFile()) loadCabIR (put (1 + numNamSlots + k), k); else clearCabIR (k);
                }
        }
        if (to.sceneNames != juce::JSON::toString (presetManager->sceneNamesToVar(), true))
            presetManager->sceneNamesFromVar (juce::JSON::parse (to.sceneNames));
        if (preset && to.presetName != presetManager->getCurrentPresetName())
            presetManager->restoreFromState (to.presetName);
    };
    undo = std::make_unique<UndoHistory> (*this, std::move (undoHost));
    undo->setPerformanceParameters ({ ParamIDs::oct1, ParamIDs::oct2, ParamIDs::magicHold, ParamIDs::stingHold, ParamIDs::bypass,
                                      ParamIDs::scene, ParamIDs::outFreeze, ParamIDs::outStop, ParamIDs::revFreeze, ParamIDs::dlHold,
                                      ParamIDs::wgHold, ParamIDs::outLoop });
    presetManager->undo = undo.get();

    housekeeper = std::make_unique<Housekeeper> (*this);
    housekeeper->startThread (juce::Thread::Priority::low);
}

//==============================================================================
bool SwarmnessAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    const auto& in  = layouts.getMainInputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    // mono -> mono, stereo -> stereo, and mono guitar -> stereo (SWARM / HIVE spread)
    return in == out || (in == juce::AudioChannelSet::mono() && out == juce::AudioChannelSet::stereo());
}

void SwarmnessAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    maxBlockSize = juce::jmax (1, samplesPerBlock);

    fuzzStage.prepare (sampleRate, maxBlockSize);
    shift.prepare (sampleRate, maxBlockSize);
    hive.prepare (sampleRate, maxBlockSize);
    honey.prepare (sampleRate, maxBlockSize);
    swarmEngine.prepare (sampleRate, maxBlockSize);
    flow .prepare (sampleRate);
    comb .prepare (sampleRate);
    carve.prepare (sampleRate);
    crypt.prepare (sampleRate, maxBlockSize);
    haunt.prepare (sampleRate, maxBlockSize);
    amp.prepare (sampleRate, maxBlockSize);
    ampR.prepare (sampleRate, maxBlockSize);
    ampRBuffer.setSize (1, maxBlockSize, false, false, true);
    doubleLine.assign ((size_t) juce::nextPowerOfTwo ((int) (0.05 * sampleRate) + 8), 0.0f);
    doublePos = 0;
    doubleDelay = 0.0f;
    doubleWalk.reset();
    dualMix.reset (sampleRate, 0.03);
    dualMixBuf.assign ((size_t) maxBlockSize, 0.0f);
    rigScratch.setSize (1, maxBlockSize, false, false, true);
    for (int r = 0; r < 2; ++r)
    {
        rigGain[(size_t) r].reset (sampleRate, 0.03);
        rigPanSm[(size_t) r].reset (sampleRate, 0.03);
        rigGain[(size_t) r].setCurrentAndTargetValue (p.rigLevel[(size_t) r]->load() <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (p.rigLevel[(size_t) r]->load()));
        rigPanSm[(size_t) r].setCurrentAndTargetValue (p.rigPan[(size_t) r]->load() * 0.01f);
    }
    dualMix.setCurrentAndTargetValue (p.rigDual->load() > 0.5f && getTotalNumOutputChannels() > 1 ? 1.0f : 0.0f);
    {
        const juce::ScopedLock sl (cabModelLock);
        cab.prepare (sampleRate, maxBlockSize);
        cabB.prepare (sampleRate, maxBlockSize);
    }
    wasp.prepare (sampleRate, maxBlockSize);
    tunerTap.prepare (sampleRate);
    updateCabModel (true);
    applySlowSettings();   // a restored IR MIX / Lite size is in place before the first block
    cab.commitPending();   // the cabinet is running from the first block (an offline bounce starts right away)
    cabB.commitPending();

    // Only SMOKE (oversampling) adds latency, and it is there wherever SMOKE sits in the chain.
    // the plug-in's latency: every block's own (SMOKE's oversampling, the gates' lookahead in AMP and WASP),
    // whatever the order - parallel paths are padded to the series total
    int latency = 0;
    for (int b = 0; b < Chain::numBlocks; ++b)
        latency += blockLatency (b);
    inputGate.prepare (sampleRate, maxBlockSize, 0.001);
    latency += inputGate.lookaheadSamples();   // the GATE after INPUT looks ahead too
    dryDelay.setMaximumDelayInSamples (latency + 8);
    dryDelay.prepare ({ sampleRate, (juce::uint32) maxBlockSize, 2 });
    dryDelay.setDelay ((float) latency);
    dryBuffer.setSize (2, maxBlockSize, false, false, true);
    inputGainTrack.assign ((size_t) maxBlockSize, 1.0f);
    bypassTrack.assign ((size_t) maxBlockSize, 0.0f);

    auto init = [sampleRate] (juce::SmoothedValue<float>& s, double seconds, float value)
    {
        s.reset (sampleRate, seconds);
        s.setCurrentAndTargetValue (value);
    };
    init (outputGainSmoothed, 0.03, juce::Decibels::decibelsToGain (p.output->load()));
    init (tunerGain, 0.02, 1.0f);
    init (inputGainSmoothed,  0.03, juce::Decibels::decibelsToGain (p.input->load()));
    init (bypassSmoothed,     0.02, on (p.bypass) ? 1.0f : 0.0f);
    init (trailsGain,         0.02, on (p.bypass) ? 0.0f : 1.0f);
    init (licenceGate,        0.05, licence.isAuthorised() ? 0.0f : 1.0f);
    limiterGain = 1.0f;
    limiterRelease = (float) (1.0 - std::exp (-1.0 / (0.12 * sampleRate)));
    outputHold.prepare (sampleRate, maxBlockSize);
    looper.prepare (sampleRate);
    init (chainFade,          0.008, 1.0f);
    for (int sp = 0; sp < Chain::maxSplits; ++sp)
        init (parMixSmoothed[(size_t) sp], 0.03, pct (p.parMix[(size_t) sp]));
    activeLayout = getRequestedLayout();
    pathBBuffer.setSize (2, maxBlockSize, false, false, true);
    for (auto& split : pathAlign)
        for (auto& d : split)
        {
            d.setMaximumDelayInSamples (latency + 8);
            d.prepare ({ sampleRate, (juce::uint32) maxBlockSize, 2 });
        }
    applyPathAlignment();

    setLatencySamples (latency);

    for (auto& m : meters.input)  m = 0.0f;
    for (auto& m : meters.output) m = 0.0f;
}

void SwarmnessAudioProcessor::releaseResources()
{
    fuzzStage.reset();
    shift.reset();
    hive.reset();
    honey.reset();
    swarmEngine.reset();
    comb.reset();
    carve.reset();
    crypt.reset();
    haunt.reset();
    amp.reset();
    ampR.reset();
    cab.reset();
    cabB.reset();
    wasp.reset();
    dryDelay.reset();
    inputGate.reset();
}

//==============================================================================
void SwarmnessAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    handleMidi (midiMessages);

    juce::ScopedNoDenormals noDenormals;

    const int numChannels = juce::jmin (buffer.getNumChannels(), 2);
    const int numSamples  = buffer.getNumSamples();

    // Mono in, stereo out: duplicate the guitar into both channels; other extra outputs are cleared.
    const int numIns = getTotalNumInputChannels();
    for (int i = numIns; i < getTotalNumOutputChannels(); ++i)
    {
        if (numIns == 1 && i == 1)
            buffer.copyFrom (1, 0, buffer, 0, 0, numSamples);
        else
            buffer.clear (i, 0, numSamples);
    }

    if (numSamples == 0 || numChannels == 0)
        return;

    // Standalone: the guitar is on one channel of the interface (or a pair). AUTO: a channel that stays
    // silent (40 dB under the other for a while) is ignored and the live one feeds both sides
    if ((wrapperType == wrapperType_Standalone || standaloneInput) && numChannels == 2)
    {
        auto mode = getInputSource();
        if (mode == InputSource::automatic)
        {
            const float decay = std::exp (-(float) numSamples / (0.5f * (float) currentSampleRate));
            for (int ch = 0; ch < 2; ++ch)
                inputEnv[ch] = juce::jmax (buffer.getMagnitude (ch, 0, numSamples), inputEnv[ch] * decay);
            if (inputEnv[1] < inputEnv[0] * 0.01f && inputEnv[0] > 1.0e-4f)      mode = InputSource::left;
            else if (inputEnv[0] < inputEnv[1] * 0.01f && inputEnv[1] > 1.0e-4f) mode = InputSource::right;
            else                                                                  mode = InputSource::stereo;
        }
        if (mode == InputSource::left)       buffer.copyFrom (1, 0, buffer, 0, 0, numSamples);
        else if (mode == InputSource::right) buffer.copyFrom (0, 0, buffer, 1, 0, numSamples);
    }

    // Hosts may occasionally exceed the announced block size: process in safe chunks.
    if (numSamples > maxBlockSize)
    {
        for (int start = 0; start < numSamples; start += maxBlockSize)
        {
            const int n = juce::jmin (maxBlockSize, numSamples - start);
            juce::AudioBuffer<float> sub (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), start, n);
            juce::MidiBuffer dummy;
            processBlock (sub, dummy);
        }
        return;
    }

    auto* const* audio = buffer.getArrayOfWritePointers();
    tunerTap.push (audio, numChannels, numSamples);   // the raw guitar, while the tuner is open

    // Latency-aligned dry copy (for Mix and Bypass)
    for (int ch = 0; ch < numChannels; ++ch)
    {
        const float* src = buffer.getReadPointer (ch);
        float* dst = dryBuffer.getWritePointer (ch);
        for (int i = 0; i < numSamples; ++i)
        {
            dryDelay.pushSample (ch, src[i]);
            dst[i] = dryDelay.popSample (ch);
        }
    }

    // Host tempo / position (for the tempo-synced HIVE repeats and WINGS gate)
    struct { double bpm = 120.0; std::optional<double> ppq; } transport;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            transport.bpm = juce::jlimit (20.0, 400.0, pos->getBpm().orFallback (120.0));
            if (pos->getIsPlaying())
                if (auto q = pos->getPpqPosition())
                    transport.ppq = *q;
        }

    // ---- INPUT gain (how hard everything after it is hit). A NaN / Inf from the host never gets in:
    // once inside a feedback loop (CRYPT, the HIVE trails, the AMP) it would silence the plug-in.
    inputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (p.input->load()));
    if (int left = learnSamplesLeft.load(); left > 0)
    {
        // INPUT LEARN: the loudest raw peak over the listening time
        float pk = learnPeak.load();
        for (int ch = 0; ch < numChannels; ++ch)
            pk = juce::jmax (pk, buffer.getMagnitude (ch, 0, numSamples));
        learnPeak.store (std::isfinite (pk) ? pk : 0.0f);
        left -= numSamples;
        learnSamplesLeft.store (juce::jmax (0, left));
        if (left <= 0)
        {
            const float wanted = -12.0f - juce::Decibels::gainToDecibels (juce::jmax (1.0e-5f, learnPeak.load()));
            pendingInputDb.store (juce::jlimit (ParamRanges::inputMinDb, ParamRanges::inputMaxDb, wanted));
            triggerAsyncUpdate();
        }
    }
    for (int i = 0; i < numSamples; ++i)
    {
        const float g = inputGainSmoothed.getNextValue();
        inputGainTrack[(size_t) i] = g;
        for (int ch = 0; ch < numChannels; ++ch)
            audio[ch][i] = std::isfinite (audio[ch][i]) ? audio[ch][i] * g : 0.0f;
    }

    // ---- GATE: one gate for the whole chain, keyed from the guitar right here (1 ms lookahead, always delayed)
    {
        const float* curve = inputGate.compute (audio, numChannels, numSamples, pct (p.inGate));
        inputGate.delayInPlace (audio, numChannels, numSamples);
        if (curve != nullptr)
            for (int ch = 0; ch < numChannels; ++ch)
                juce::FloatVectorOperations::multiply (audio[ch], curve, numSamples);
    }

    for (int ch = 0; ch < numChannels; ++ch)
        updatePeak (meters.input[(size_t) ch], buffer.getMagnitude (ch, 0, numSamples));

    // Footswitches behave like real momentary pedals: holding one always engages its effect,
    // even while the plug-in is bypassed (ON off) or the HIVE section is switched off.
    BlockContext ctx;
    ctx.bpm = transport.bpm;
    ctx.ppq = transport.ppq;
    ctx.magicHeld = on (p.magicHold);
    ctx.stingHeld = on (p.stingHold);
    // LINK mini switches: the VENOM / STING stomps can drag the octaves in with them.
    ctx.oct1Held = on (p.oct1) || (ctx.magicHeld && on (p.linkOct1)) || (ctx.stingHeld && on (p.stingShiftA));
    ctx.oct2Held = on (p.oct2) || (ctx.magicHeld && on (p.linkOct2)) || (ctx.stingHeld && on (p.stingShiftB));
    // what the stomps do to the blocks while held: On engages, Off disengages (Off wins when both say something)
    auto action = [] (const std::atomic<float>* a) { return a == nullptr ? 0 : (int) a->load(); };
    auto forceOf = [&] (int venomAction, int stingAction)
    {
        const int v = ctx.magicHeld ? venomAction : 0, s = ctx.stingHeld ? stingAction : 0;
        if (v == 2 || s == 2) return -1;
        return v == 1 || s == 1 ? 1 : 0;
    };
    for (int b = 0; b < Chain::numBlocks; ++b)
        ctx.force[(size_t) b] = forceOf (action (p.venomBlock[(size_t) b]), action (p.stingBlock[(size_t) b]));
    ctx.freezeForce = forceOf (action (p.venomFreeze), action (p.stingFreeze));
    ctx.hauntHoldForce = forceOf (action (p.venomDlHold), action (p.stingDlHold));
    ctx.wingsHoldForce = forceOf (action (p.venomWgHold), action (p.stingWgHold));
    ctx.swarmDeepForce = forceOf (action (p.venomSwDeep), action (p.stingSwDeep));
    ctx.outFreezeForce = forceOf (action (p.venomOutFreeze), action (p.stingOutFreeze));
    ctx.outStopForce = forceOf (action (p.venomOutStop), action (p.stingOutStop));
    ctx.venom = ctx.force[Chain::pitch] > 0;
    const bool anySwitchHeld = ctx.oct1Held || ctx.oct2Held || ctx.magicHeld || ctx.stingHeld;
    {
        const std::atomic<float>* powers[Chain::numBlocks] { p.rbOn, p.fuzzOn, p.swarmOn, p.flowOn, p.geqOn, p.peqOn, p.revOn, p.shOn, p.ampOn, p.cabOn, p.drvOn, p.hnOn, p.dlOn };
        unsigned mask = 0;
        for (int b = 0; b < Chain::numBlocks; ++b)
            if (b == Chain::shift ? (ctx.oct1Held || ctx.oct2Held || on (p.shOn)) : ctx.engaged (b, on (powers[b])))
                mask |= 1u << b;
        meters.engagedBlocks.store (mask, std::memory_order_relaxed);
    }

    // ---- BYPASS: the dry signal passes, and the chain is fed silence - so what still rings in it (CRYPT, HAUNT)
    // rings on over the dry (TRAILS), or fades over its RELEASE. (The NOISE return glide after a footswitch is
    // allowed to finish first.)
    ctx.bypassed = on (p.bypass) && ! anySwitchHeld && ! (shift.isEngaged() && ! on (p.shOn));
    bypassSmoothed.setTargetValue (ctx.bypassed ? 1.0f : 0.0f);
    for (int i = 0; i < numSamples; ++i)
        bypassTrack[(size_t) i] = bypassSmoothed.getNextValue();
    if (bypassTrack[0] > 0.0f || bypassTrack[(size_t) numSamples - 1] > 0.0f)
        for (int ch = 0; ch < numChannels; ++ch)
            for (int i = 0; i < numSamples; ++i)
                audio[ch][i] *= 1.0f - bypassTrack[(size_t) i];

    // ---- the chain:  pre -> split -> [path A || path B] -> merge -> post.
    // A new order / routing is faded in: dip the output, swap, come back (~8 ms each way).
    if (getRequestedLayout() != activeLayout && chainFade.getTargetValue() > 0.5f)
        chainFade.setTargetValue (0.0f);

    const auto plan = Chain::planFor (activeLayout);
    rigCabFollows = cabFollowsAmp (plan);
    rigPairPending = false;
    for (int sp = 0; sp < Chain::maxSplits; ++sp)
        parMixSmoothed[(size_t) sp].setTargetValue (pct (p.parMix[(size_t) sp]));

    for (int si = 0; si < plan.numStages; ++si)
    {
        const auto& stage = plan.stages[(size_t) si];
        if (! stage.parallel)
        {
            processChainBlock (stage.block, ctx, audio, numChannels, numSamples);
            continue;
        }

        // split: path A works in place, path B on a copy
        for (int ch = 0; ch < numChannels; ++ch)
            pathBBuffer.copyFrom (ch, 0, audio[ch], numSamples);
        float* pathB[2] = { pathBBuffer.getWritePointer (0), pathBBuffer.getWritePointer (1) };

        for (int i = 0; i < stage.numA; ++i)
            processChainBlock (stage.a[(size_t) i], ctx, audio, numChannels, numSamples);
        for (int i = 0; i < stage.numB; ++i)
            processChainBlock (stage.b[(size_t) i], ctx, pathB, numChannels, numSamples);

        // Keep both paths time-aligned (SMOKE's oversampling, the gates' lookahead) so they never comb-filter:
        // each path is padded by the other's latency (applyPathAlignment), so the split takes as long as series
        auto align = [numChannels, numSamples] (juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None>& d, float* const* x)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                for (int i = 0; i < numSamples; ++i)
                {
                    d.pushSample (ch, x[ch][i]);
                    x[ch][i] = d.popSample (ch);
                }
        };
        const int sp = juce::jlimit (0, Chain::maxSplits - 1, stage.split);
        if (pathAlignSamples[(size_t) sp][0] > 0) align (pathAlign[(size_t) sp][0], audio);
        if (pathAlignSamples[(size_t) sp][1] > 0) align (pathAlign[(size_t) sp][1], pathB);

        // merge: linear balance, so identical paths add up to exactly the input level
        auto& mix = parMixSmoothed[(size_t) stage.split];
        for (int i = 0; i < numSamples; ++i)
        {
            const float m = mix.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
                audio[ch][i] += m * (pathB[ch][i] - audio[ch][i]);
        }
    }

    // mixes of splits that are not in the chain just follow their parameter
    for (int sp = plan.numSplits; sp < Chain::maxSplits; ++sp)
        parMixSmoothed[(size_t) sp].setCurrentAndTargetValue (pct (p.parMix[(size_t) sp]));

    if (chainFade.isSmoothing() || chainFade.getCurrentValue() < 1.0f)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = chainFade.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
                audio[ch][i] *= g;
        }
        if (chainFade.getCurrentValue() <= 0.0f && ! chainFade.isSmoothing())
        {
            activeLayout = getRequestedLayout();
            applyPathAlignment();
            chainFade.setTargetValue (1.0f);
        }
    }
    meters.reverbLevel.store (juce::jmax (meters.reverbLevel.load (std::memory_order_relaxed), crypt.getWetLevel()), std::memory_order_relaxed);
    meters.delayLevel.store (juce::jmax (meters.delayLevel.load (std::memory_order_relaxed), haunt.getWetLevel()), std::memory_order_relaxed);

    // ---- LOOP: the looper at the end of the chain, before VOLUME (it follows VOLUME; switching blocks, scenes or the plug-in
    // off does not touch it). Its button, or VENOM / STING wired to it: held in MOMENTARY, each press in LATCH. It closes on
    // a whole number of HIVE's steps while HIVE's repeats sound
    {
        const bool momentary = apvts.getRawParameterValue (ParamIDs::switchMode)->load() < 0.5f;
        const double snap = hive.getStepSamples();
        bool down = on (p.outLoop);
        bool latchedPress = false;
        for (auto [wired, held, was] : { std::tuple<bool, bool, bool*> { on (p.venomLoop), ctx.magicHeld, &loopMagicWas },
                                         std::tuple<bool, bool, bool*> { on (p.stingLoop), ctx.stingHeld, &loopStingWas } })
        {
            if (wired && momentary)                 down = down || held;
            else if (wired && held != *was)         latchedPress = true;
            *was = held;
        }
        if (latchedPress)
        {
            looper.setPressed (true, snap);
            looper.setPressed (false, snap);
        }
        looper.setPressed (down, snap);
        looper.process (audio, numChannels, numSamples);
        meters.loopState.store ((int) looper.getState(), std::memory_order_relaxed);
        meters.loopPosition.store (looper.getPosition(), std::memory_order_relaxed);
        meters.loopSeconds.store ((float) looper.getSeconds(), std::memory_order_relaxed);
    }

    // ---- OUTPUT gain + bypass: the dry comes in over the chain; the chain's output (only tails by now) stays
    // while CRYPT / HAUNT ring, then goes, so a bypass without tails is exactly the dry signal
    outputGainSmoothed.setTargetValue (juce::Decibels::decibelsToGain (p.output->load()));
    licenceGate.setTargetValue (licence.isAuthorised() ? 0.0f : 1.0f);   // the trial over: the dry signal passes
    if (! ctx.bypassed)
        trailsGain.setTargetValue (1.0f);   // (on a ramp: whatever still sounds in the chain comes back in smoothly)
    else if (! bypassSmoothed.isSmoothing() && crypt.isIdle() && haunt.isIdle() && looper.isSilent())
        trailsGain.setTargetValue (0.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        const float g = outputGainSmoothed.getNextValue();
        const float b = bypassTrack[(size_t) i];
        const float keep = 1.0f - b * (1.0f - trailsGain.getNextValue());
        const float lg = licenceGate.getNextValue();
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const float dry = dryBuffer.getSample (ch, i);
            const float mixed = audio[ch][i] * g * keep + b * dry;
            audio[ch][i] = mixed + lg * (dry - mixed);
        }
    }

    // FREEZE / STOP of the whole output (after VOLUME, before the limiter)
    {
        const bool fz = ctx.outFreezeForce > 0 || (ctx.outFreezeForce == 0 && on (p.outFreeze));
        const bool st = ctx.outStopForce > 0 || (ctx.outStopForce == 0 && on (p.outStop));
        outputHold.setParams (fz, st, p.outStopTime->load(), p.outStopRise->load(), p.outFreezeRelease->load());
        if (! outputHold.isIdle())
            outputHold.process (audio, numChannels, numSamples);
        else
            outputHold.process (audio, numChannels, numSamples);   // keeps the buffer primed (cheap)
    }

    // Safety: never let a NaN/Inf escape, and keep self-oscillation from blowing up speakers.
    for (int ch = 0; ch < numChannels; ++ch)
    {
        float* d = audio[ch];
        for (int i = 0; i < numSamples; ++i)
        {
            if (! std::isfinite (d[i]))
                d[i] = 0.0f;
            else if (std::abs (d[i]) > 2.0f)
                d[i] = 2.0f * std::tanh (d[i] * 0.5f);
        }
    }

    // Output limiter: a brickwall at -0.5 dBFS (instant attack, 120 ms release, linked) - the fuzz into the
    // reverb must not clip the interface; below the ceiling it does nothing. Bypassed, it stays while the chain's
    // tails are in the mix and until it has let go, then it is out of the way (the bypass is the dry signal exactly)
    if (limiterGain > 0.9999f)
        limiterGain = 1.0f;
    if (bypassSmoothed.getCurrentValue() < 0.999f || trailsGain.getCurrentValue() > 0.0f || limiterGain < 1.0f)
    {
        constexpr float ceiling = 0.944f;
        float worst = 1.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            float pk = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                pk = juce::jmax (pk, std::abs (audio[ch][i]));
            const float needed = pk > ceiling ? ceiling / pk : 1.0f;
            if (needed < limiterGain) limiterGain = needed;                                   // down at once
            else                      limiterGain += limiterRelease * (needed - limiterGain);  // back up slowly
            worst = juce::jmin (worst, limiterGain);
            for (int ch = 0; ch < numChannels; ++ch)
                audio[ch][i] *= limiterGain;
        }
        meters.limiterGr.store (juce::jmax (meters.limiterGr.load (std::memory_order_relaxed), -juce::Decibels::gainToDecibels (worst)), std::memory_order_relaxed);
    }

    // TUNER with MUTE: silent while it is open (a short fade)
    tunerGain.setTargetValue (tunerTap.active.load() && tunerTap.mute.load() ? 0.0f : 1.0f);
    if (tunerGain.isSmoothing() || tunerGain.getTargetValue() < 0.5f)
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = tunerGain.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
                audio[ch][i] *= g;
        }

    for (int ch = 0; ch < numChannels; ++ch)
        updatePeak (meters.output[(size_t) ch], buffer.getMagnitude (ch, 0, numSamples));

    spectrumTap.push (audio[0], numChannels > 1 ? audio[1] : nullptr, numSamples);
}

int SwarmnessAudioProcessor::blockLatency (int block) const noexcept
{
    switch (block)
    {
        case Chain::smoke: return fuzzStage.getLatencySamples();
        case Chain::amp:   return amp.getLatencySamples();
        case Chain::drive: return wasp.getLatencySamples();
        default:           return 0;
    }
}

void SwarmnessAudioProcessor::applyPathAlignment() noexcept
{
    for (auto& s : pathAlignSamples) s = { 0, 0 };
    const auto plan = Chain::planFor (activeLayout);
    for (int k = 0; k < plan.numStages; ++k)
    {
        const auto& stage = plan.stages[(size_t) k];
        if (! stage.parallel) continue;
        int latA = 0, latB = 0;
        for (int i = 0; i < stage.numA; ++i) latA += blockLatency (stage.a[(size_t) i]);
        for (int i = 0; i < stage.numB; ++i) latB += blockLatency (stage.b[(size_t) i]);
        const int sp = juce::jlimit (0, Chain::maxSplits - 1, stage.split);
        pathAlignSamples[(size_t) sp] = { latB, latA };   // A waits for B's blocks and vice versa
    }
    for (size_t sp = 0; sp < pathAlign.size(); ++sp)
        for (size_t side = 0; side < 2; ++side)
        {
            pathAlign[sp][side].setDelay ((float) pathAlignSamples[sp][side]);
            pathAlign[sp][side].reset();
        }
}

//==============================================================================
void SwarmnessAudioProcessor::processChainBlock (int block, const BlockContext& ctx, float* const* audio, int numChannels, int numSamples) noexcept
{
    switch (block)
    {
        case Chain::shift: processShift (ctx, audio, numChannels, numSamples); break;
        case Chain::pitch: processHive (ctx, audio, numChannels, numSamples); break;
        case Chain::smoke: processSmoke (ctx, audio, numChannels, numSamples); break;
        case Chain::wings: processWings (ctx, audio, numChannels, numSamples); break;

        case Chain::honey:
        {
            HoneyBlock::Settings s;
            s.on = ctx.engaged (Chain::honey, on (p.hnOn));
            s.sustain = pct (p.hnSustain);
            s.attack = pct (p.hnAttack);
            s.blend = pct (p.hnBlend);
            s.levelDb = p.hnLevel->load();
            s.limit = on (p.hnLimit);
            honey.setParams (s);
            {
                float peakIn = 0.0f;
                if (s.on)
                    for (int ch = 0; ch < juce::jmin (numChannels, 2); ++ch)
                        for (int i = 0; i < numSamples; ++i)
                            peakIn = juce::jmax (peakIn, std::abs (audio[ch][i]));
                // the highest peak since the editor last took it (a compare-exchange: its reset is never lost)
                if (std::isfinite (peakIn))
                    for (float seen = meters.honeyIn.load (std::memory_order_relaxed);
                         peakIn > seen && ! meters.honeyIn.compare_exchange_weak (seen, peakIn, std::memory_order_relaxed);)
                        ;
            }
            honey.process (audio, numChannels, numSamples);
            meters.honeyGr.store (honey.gainReductionDb());
            break;
        }

        case Chain::swarm:
        {
            ModEngine::Settings ms;
            ms.mode = (int) p.swarmMode->load();
            ms.depth = pct (p.swarmDepth);
            ms.mix = ctx.engaged (Chain::swarm, on (p.swarmOn)) ? pct (p.swarmMix) : 0.0f;
            ms.deep = ctx.swarmDeepForce > 0 || (ctx.swarmDeepForce == 0 && on (p.swarmDeep));
            ms.ring = pct (p.swarmRing);
            ms.wave = (int) p.swarmWave->load();
            ms.feedback = p.swarmFeedback->load() * 0.01f;
            ms.width = pct (p.swarmWidth);
            ms.manual = pct (p.swarmManual);
            ms.rateHz = p.swarmRate->load();
            if (on (p.swarmSync))
            {
                ms.syncBeats = ParamChoices::swarmDivisionInBeats ((int) p.swarmDiv->load());
                ms.rateHz = (float) (ctx.bpm / 60.0 / ms.syncBeats);
                if (ctx.ppq.has_value())
                    ms.ppq = *ctx.ppq - (double) getLatencySamples() / currentSampleRate * ctx.bpm / 60.0; // align with PDC
            }
            swarmEngine.setParams (ms);
            swarmEngine.process (audio, numChannels, numSamples);
            meters.swarmPhase.store (swarmEngine.getPhase());
            meters.swarmRotor.store (swarmEngine.getHornHz());
            break;
        }

        case Chain::comb:
        {
            std::array<float, swarm::GraphicEq::numBands> gains {};
            for (size_t b = 0; b < gains.size(); ++b)
                gains[b] = p.geqBands[b]->load();
            comb.setParams (ctx.engaged (Chain::comb, on (p.geqOn)), gains, p.geqLevel->load());
            comb.process (audio, numChannels, numSamples);
            break;
        }

        case Chain::carve:
        {
            swarm::ParametricEq::Settings s;
            s.hpHz = p.peqHpFreq->load();
            s.lpHz = p.peqLpFreq->load();
            s.lowHz = p.peqLowFreq->load();
            s.lowDb = p.peqLowGain->load();
            s.highHz = p.peqHighFreq->load();
            s.highDb = p.peqHighGain->load();
            for (size_t b = 0; b < (size_t) ParamIDs::peqMaxBells; ++b)
            {
                s.bellOn[b] = p.peqBellOn[b]->load() > 0.5f;
                s.bellHz[b] = p.peqBellFreq[b]->load();
                s.bellDb[b] = p.peqBellGain[b]->load();
                s.bellQ[b]  = p.peqBellQ[b]->load();
            }
            carve.setParams (ctx.engaged (Chain::carve, on (p.peqOn)), s);
            carve.setListen (carveListenHz.load (std::memory_order_relaxed), carveListenQ.load (std::memory_order_relaxed));
            carve.process (audio, numChannels, numSamples);
            break;
        }

        case Chain::crypt:
        {
            ReverbStage::Settings s;
            s.on = ctx.engaged (Chain::crypt, on (p.revOn)) && ! ctx.bypassed;
            s.type = (int) p.revType->load();
            s.mix = pct (p.revMix);
            s.decay = p.revDecay->load();
            s.size = pct (p.revSize);
            s.preDelayMs = p.revPreDelay->load();
            s.tone = pct (p.revTone);
            s.lowCutHz = p.revLowCut->load();
            s.mod = pct (p.revMod);
            s.duck = pct (p.revDuck);
            s.freeze = ctx.freezeForce > 0 || (ctx.freezeForce == 0 && on (p.revFreeze));
            s.release = p.revRelease->load();
            s.trails = on (p.revTrails);
            s.early = pct (p.revEarly);
            s.diffusion = pct (p.revDiffusion);
            s.bass = p.revBass->load();
            s.width = pct (p.revWidth);
            s.shimmer = pct (p.revShimmer);
            s.shimmerSemitones = ParamChoices::shimmerSemitones[juce::jlimit (0, (int) std::size (ParamChoices::shimmerSemitones) - 1,
                                                                              (int) p.revShimmerPitch->load())];
            crypt.setParams (s);
            crypt.process (audio, numChannels, numSamples);
            break;
        }

        case Chain::haunt:
        {
            HauntBlock::Settings s;
            s.on = ctx.engaged (Chain::haunt, on (p.dlOn)) && ! ctx.bypassed;
            s.mode = (int) p.dlMode->load();
            s.stereo = (int) p.dlStereo->load();
            s.timeMs = on (p.dlSync) ? HauntBlock::syncedMs (ParamChoices::divisionInBeats ((int) p.dlDiv->load()), ctx.bpm)
                                     : p.dlTime->load();
            s.feedback = pct (p.dlFeedback);
            s.mix = pct (p.dlMix);
            s.lowCutHz = p.dlLowCut->load();
            s.highCutHz = p.dlHighCut->load();
            s.mod = pct (p.dlMod);
            s.modRateHz = p.dlModRate->load();
            s.drive = pct (p.dlDrive);
            s.diffuse = pct (p.dlDiffuse);
            s.duck = pct (p.dlDuck);
            s.hold = ctx.hauntHoldForce > 0 || (ctx.hauntHoldForce == 0 && on (p.dlHold));
            s.release = p.dlRelease->load();
            s.trails = on (p.dlTrails);
            meters.delayMs.store (s.timeMs, std::memory_order_relaxed);
            haunt.setParams (s);
            haunt.process (audio, numChannels, numSamples);
            break;
        }

        case Chain::amp:
        {
            const bool ampEngaged = ctx.engaged (Chain::amp, on (p.ampOn));
            amp.setParams (ampSettingsFor (0, ampEngaged));
            ampR.setParams (ampSettingsFor (1, ampEngaged));
            // STEREO: an amp per side, so stereo effects in front of it stay wide (a real rig: two amps).
            // Switching cross-fades the right side from the left amp's output to its own amp.
            // DUAL: rig A's amp on the left, rig B's on the right (the guitar on each side); the mixer after the cabinets
            // (or right here, when no CAB follows) puts them together. Switching fades the pair in / out (dualMix).
            const bool stereo = numChannels > 1 && on (p.rigDual) && ampEngaged;   // (AMP bypassed: one plain path)
            if (! stereo)
                ampRWarmUp = 0;
            else if (dualMix.getCurrentValue() <= 0.0f && ! dualMix.isSmoothing() && ampRWarmUp <= 0 && ! ampRWarming)
            {
                ampR.reset();   // it starts from silence: 50 ms to settle (coupling caps, sag) before it is faded in
                cabB.reset();
                ampRWarmUp = (int) (0.05 * currentSampleRate);
                ampRWarming = true;
            }
            // ... and until rig B's IR (if it has one) is playing, so B never comes in as its model first (at most 1 s)
            if (ampRWarming && (ampRWarmUp -= numSamples) <= 0 && (cabB.isReadyToPlay() || ampRWarmUp < -(int) currentSampleRate))
                ampRWarming = false;
            dualMix.setTargetValue (stereo && ! ampRWarming ? 1.0f : 0.0f);
            if (numChannels < 2 || (! stereo && ! dualMix.isSmoothing()))
            {
                dualMix.setCurrentAndTargetValue (0.0f);
                amp.process (audio, numChannels, numSamples);
                meters.ampPeak[0].store (juce::FloatVectorOperations::findMaximum (audio[0], numSamples), std::memory_order_relaxed);
                meters.ampPeak[1].store (0.0f, std::memory_order_relaxed);
            }
            else
            {
                float* r = ampRBuffer.getWritePointer (0);
                juce::FloatVectorOperations::copy (r, audio[1], numSamples);
                doubleTrack (r, numSamples, on (p.rigBDouble) ? 0.5f : 0.0f);
                // rig A on the left - both of its channels fed (with the left), so that when DUAL ends the amp's second
                // channel (gate lookahead, NAM post EQ) carries on from the present, not from when DUAL began
                float* sideA = rigScratch.getWritePointer (0);
                juce::FloatVectorOperations::copy (sideA, audio[0], numSamples);
                float* left[2] { audio[0], sideA };
                float* right[1] { r };
                amp.process (left, 2, numSamples);
                ampR.process (right, 1, numSamples);
                for (int i = 0; i < numSamples; ++i)
                    dualMixBuf[(size_t) i] = dualMix.getNextValue();
                meters.ampPeak[0].store (juce::FloatVectorOperations::findMaximum (audio[0], numSamples), std::memory_order_relaxed);
                meters.ampPeak[1].store (juce::FloatVectorOperations::findMaximum (r, numSamples), std::memory_order_relaxed);
                juce::FloatVectorOperations::copy (audio[1], r, numSamples);   // the right channel carries rig B now
                // paired with the CAB while it is on, or still fading out (each cabinet fades on its own side)
                if (rigCabFollows && (ctx.engaged (Chain::cab, on (p.cabOn)) || cab.isActive() || cabB.isActive()))
                    rigPairPending = true;
                else
                    processRigMixer (audio[0], audio[1], numSamples);
            }
            break;
        }

        case Chain::drive:
        {
            DriveBlock::Settings s;
            s.on = ctx.engaged (Chain::drive, on (p.drvOn));
            s.volume = p.drvVolume->load() * 0.1f;
            s.drive = p.drvDrive->load() * 0.1f;
            s.bright = p.drvBright->load() * 0.1f;
            s.attack = p.drvAttack->load() * 0.1f;
            s.gate = pct (p.drvGate);
            s.character = (int) p.drvCharacter->load();
            s.nam = on (p.drvNam);
            s.namInput = p.drvNamInput->load() * 0.1f;
            s.namOutput = p.drvNamOutput->load() * 0.1f;
            wasp.setParams (s);
            wasp.process (audio, numChannels, numSamples);
            break;
        }

        case Chain::cab:
        {
            const bool cabEngaged = ctx.engaged (Chain::cab, on (p.cabOn));
            cab.setParams (cabSettingsFor (0, cabEngaged));
            cabB.setParams (cabSettingsFor (1, cabEngaged));
            if (rigPairPending && numChannels > 1)
            {
                // DUAL: rig A's cabinet on the left, rig B's on the right, then the mixer
                // (cab A runs both its channels on the left, like amp A: its second channel stays current for after DUAL)
                float* sideA = rigScratch.getWritePointer (0);
                juce::FloatVectorOperations::copy (sideA, audio[0], numSamples);
                float* left[2] { audio[0], sideA };
                float* right[1] { audio[1] };
                cab.process (left, 2, numSamples);
                cabB.process (right, 1, numSamples);
                processRigMixer (audio[0], audio[1], numSamples);
                rigPairPending = false;
            }
            else
                cab.process (audio, numChannels, numSamples);
            break;
        }

        default: break;
    }
}

void SwarmnessAudioProcessor::processSmoke (const BlockContext& ctx, float* const* audio, int numChannels, int numSamples) noexcept
{
    FuzzStage::Settings s;
    s.fuzz  = pct (p.fuzz);
    s.tone  = pct (p.fuzzTone);
    s.scoop = pct (p.fuzzScoop);
    s.glare = pct (p.fuzzGlare);
    s.gate  = pct (p.fuzzGate);
    s.blend = pct (p.fuzzBlend);
    s.sag   = pct (p.fuzzSag);
    s.crush = pct (p.fuzzCrush);
    s.voice = (int) p.fuzzVoice->load();
    fuzzStage.setParams (ctx.engaged (Chain::smoke, on (p.fuzzOn)), s);
    fuzzStage.process (audio, numChannels, numSamples);
}

void SwarmnessAudioProcessor::processShift (const BlockContext& ctx, float* const* audio, int numChannels, int numSamples) noexcept
{
    ShiftBlock::Settings s;
    s.shiftA = ctx.oct1Held || on (p.shOn);   // power button = SHIFT A latched
    s.shiftB = ctx.oct2Held;
    s.stack = on (p.shStack);
    s.shiftASemis = std::round (p.shiftA->load());
    s.shiftBSemis = std::round (p.shiftB->load());
    if (on (p.shSync))
    {
        // SYNC: RISE / FALL as note values of the host tempo
        const double msPerBeat = 60000.0 / ctx.bpm;
        s.riseMs = (float) (ParamChoices::divisionInBeats ((int) p.shRiseDiv->load()) * msPerBeat);
        s.fallMs = (float) (ParamChoices::divisionInBeats ((int) p.shFallDiv->load()) * msPerBeat);
    }
    else
    {
        s.riseMs = p.rise->load();
        s.fallMs = p.fall->load();
    }
    s.mix = pct (p.stingMix);
    s.grit = pct (p.shGrit);
    s.crush = pct (p.shCrush);
    s.anger = pct (p.panic);
    s.frenzy = pct (p.chaos);
    s.buzz = pct (p.speed);
    s.snap = on (p.shSnap);
    s.raw = on (p.shRaw);
    s.detuneCents = p.shDetune->load();

    shift.setParams (s);
    shift.process (audio, numChannels, numSamples);
    meters.pitchSemitones.store (shift.getSemitones(), std::memory_order_relaxed);
    meters.noiseEngaged.store (shift.isEngaged(), std::memory_order_relaxed);
    meters.stackSemitones.store (shift.getStackSemitones(), std::memory_order_relaxed);
    meters.stackOn.store (shift.isStacked(), std::memory_order_relaxed);
}

void SwarmnessAudioProcessor::processHive (const BlockContext& ctx, float* const* audio, int numChannels, int numSamples) noexcept
{
    HiveBlock::Settings s;
    s.venom = ctx.venom;
    s.voicesOn = ctx.engaged (Chain::pitch, on (p.rbOn));
    s.snap = on (p.rbSnap);
    s.pitchSemis = p.rbPitch->load();
    s.drone = pct (p.rbPrimary);
    s.queen = pct (p.rbSecondary);
    s.tracking = pct (p.rbTracking);

    s.trails = pct (p.rbMagic);
    s.tone = pct (p.rbTone);
    const double divBeats = ParamChoices::divisionInBeats ((int) p.rbDiv->load());
    s.repeatSeconds = on (p.rbSync) ? (float) (divBeats * 60.0 / ctx.bpm) : p.rbTime->load() * 0.001f;
    s.steps.numSteps = (int) std::lround (p.trSteps->load());
    for (size_t k = 0; k < (size_t) HiveBlock::kMaxSteps; ++k)
    {
        s.steps.level[k] = pct (p.trLevels[k]);
        s.steps.move[k] = (int) p.trMoves[k]->load();
        s.steps.note[k] = (int) std::lround (p.trNotes[k]->load());
        s.steps.slide[k] = on (p.trSlides[k]);
    }
    s.gate = 1.0f - 0.95f * pct (p.trChop);
    s.fromDry = on (p.trDry);
    // SYNC while the host plays: the steps follow the song grid instead of restarting on every note
    s.hostStep = on (p.rbSync) && ctx.ppq.has_value() ? *ctx.ppq / divBeats : -1.0;

    const auto mangle = HiveBlock::mangleFor (pct (p.hvMangle));
    s.anger = mangle.anger;
    s.frenzy = mangle.frenzy;
    s.buzz = mangle.buzz;
    s.raw = on (p.rbRaw);
    s.detuneCents = p.rbDetune->load();
    s.mix = pct (p.rbMix);
    s.scale = (int) p.hvScale->load();
    s.grit = pct (p.hvGrit);
    s.crush = pct (p.hvCrush);
    s.queenInterval = (int) p.hvQueen->load();
    s.spiral = on (p.hvSpiral);

    hive.setParams (s);
    hive.process (audio, numChannels, numSamples);
    meters.trailStep.store (hive.getCurrentStep(), std::memory_order_relaxed);
}

void SwarmnessAudioProcessor::processWings (const BlockContext& ctx, float* const* audio, int numChannels, int numSamples) noexcept
{
    const bool flowOn = ctx.engaged (Chain::wings, on (p.flowOn));
    flow.setParams (flowOn ? pct (p.flowAmount) : 0.0f, on (p.flowHard));
    flow.setMode ((int) p.wgMode->load());
    flow.setEngaged (flowOn);
    flow.setHold (ctx.wingsHoldForce > 0 || (ctx.wingsHoldForce == 0 && on (p.wgHold)));
    {
        std::array<int, 16> acts {};
        for (int k = 0; k < 16; ++k)
            acts[(size_t) k] = (int) p.wgActions[(size_t) k]->load();
        flow.setActions (acts);
        const double beats = ParamChoices::wingSliceInBeats ((int) p.wgSlice->load());
        flow.setSliceSamples (beats > 0.0 ? (int) (beats * 60.0 / ctx.bpm * currentSampleRate) : 0);
    }
    {
        swarm::StepPattern pat;
        pat.numSteps = (int) p.wgSteps->load();
        for (int k = 0; k < 16; ++k)
            pat.level[(size_t) k] = pct (p.wgLevels[(size_t) k]);
        flow.setPattern (pat);
    }

    if (on (p.flowSync))
    {
        std::optional<double> ppq;
        if (ctx.ppq.has_value())
            ppq = *ctx.ppq - (double) getLatencySamples() / currentSampleRate * ctx.bpm / 60.0; // align with PDC
        flow.setSynced (ParamChoices::divisionInBeats ((int) p.flowDiv->load()), ctx.bpm, ppq);
    }
    else
    {
        flow.setRateHz (p.flowSpeed->load());
    }

    if (flowOn || ! flow.isIdle())
        flow.process (audio, numChannels, numSamples);
    else
        flow.listen (audio, numChannels, numSamples);
    meters.wingStep.store (flowOn ? flow.getCurrentStep() : -1, std::memory_order_relaxed);
}

AmpBlock::Settings SwarmnessAudioProcessor::ampSettingsFor (int rig, bool engaged) const noexcept
{
    const auto& a = p.amp[(size_t) (rig == 1 ? 1 : 0)];
    AmpBlock::Settings s;
    s.on = engaged;
    s.channel = juce::jlimit (0, 3, (int) a.channel->load());
    // the picked channel's own knobs (NAM has its own namX ones below; it carries CLEAN's here)
    const auto& k = p.ampKnobs[(size_t) (rig == 1 ? 1 : 0)][(size_t) (s.channel == 3 ? 0 : s.channel)];
    s.gain = k[0]->load() * 0.1f;
    s.bass = k[1]->load() * 0.1f;
    s.mid = k[2]->load() * 0.1f;
    s.treble = k[3]->load() * 0.1f;
    s.presence = k[4]->load() * 0.1f;
    s.depth = k[5]->load() * 0.1f;
    s.master = k[6]->load() * 0.1f;
    s.gate = a.gate->load() * 0.01f;
    s.levelDb = a.level->load();
    s.namInput = a.namInput->load() * 0.1f;
    s.namBass = a.namBass->load() * 0.1f;
    s.namMid = a.namMid->load() * 0.1f;
    s.namTreble = a.namTreble->load() * 0.1f;
    s.namPresence = a.namPresence->load() * 0.1f;
    s.namDepth = a.namDepth->load() * 0.1f;
    s.namOutput = a.namOutput->load() * 0.1f;
    return s;
}

CabBlock::Settings SwarmnessAudioProcessor::cabSettingsFor (int rig, bool engaged) const noexcept
{
    const auto& c = p.cab[(size_t) (rig == 1 ? 1 : 0)];
    CabBlock::Settings s;
    s.on = engaged;
    s.type = juce::jlimit (0, (int) CabBlock::numTypes - 1, (int) c.type->load());
    s.mic = c.mic->load() * 0.01f;
    s.distance = c.dist->load() * 0.01f;
    s.lowCutHz = c.lowCut->load();
    s.highCutHz = c.highCut->load();
    s.levelDb = c.level->load();
    s.irLevelDb = c.irLevel->load();
    return s;
}

void SwarmnessAudioProcessor::doubleTrack (float* right, int numSamples, float amount) noexcept
{
    const int size = (int) doubleLine.size();
    if (size == 0)
        return;
    const int mask = size - 1;
    const float msToSamples = 0.001f * (float) currentSampleRate;
    const float walkCoeff = modwave::RandomWalk::coeffFor (0.25f, currentSampleRate);
    const float glide = 1.0f - std::exp (-1.0f / (0.05f * (float) currentSampleRate));   // DOUBLE turned: no zipper
    for (int i = 0; i < numSamples; ++i)
    {
        doubleLine[(size_t) doublePos] = right[i];
        doublePhase += 0.25f / (float) currentSampleRate;
        if (doublePhase >= 1.0f)
        {
            doublePhase -= 1.0f;
            doubleWalk.next (doubleRng);
        }
        const float wander = doubleWalk.process (walkCoeff);
        // 0 .. 12 ms late, wandering +/- 3 ms (a few cents of drift, like two takes)
        const float target = amount * (12.0f + 3.0f * wander) * msToSamples;
        doubleDelay += glide * (target - doubleDelay);
        if (doubleDelay > 0.01f)
        {
            const float pos = (float) doublePos - doubleDelay;
            const float fl = std::floor (pos);
            const int i1 = (int) fl;
            const float frac = pos - fl;
            right[i] = swarm::hermite (doubleLine[(size_t) ((i1 - 1) & mask)], doubleLine[(size_t) (i1 & mask)],
                                       doubleLine[(size_t) ((i1 + 1) & mask)], doubleLine[(size_t) ((i1 + 2) & mask)], frac);
        }
        doublePos = (doublePos + 1) & mask;
    }
}

//==============================================================================
Chain::Layout SwarmnessAudioProcessor::getRequestedLayout() const noexcept
{
    std::array<float, Chain::numBlocks> slots {};
    Chain::Layout l;
    for (size_t b = 0; b < slots.size(); ++b)
    {
        slots[b] = p.chainSlots[b]->load();
        l.lanes[b] = juce::jlimit (0, 2, juce::roundToInt (p.chainLanes[b]->load()));
    }
    l.order = Chain::orderFromSlots (slots);
    return l;
}

void SwarmnessAudioProcessor::setChainLayout (const Chain::Layout& layout)
{
    const UndoHistory::Transaction step (undo.get(), "CHAIN ORDER");
    const auto slots = Chain::slotsForOrder (layout.order);
    auto set = [this] (const char* id, float value)
    {
        if (auto* param = apvts.getParameter (id))
        {
            const float norm = param->convertTo0to1 (value);
            if (std::abs (param->getValue() - norm) > 1.0e-6f)
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost (norm);
                param->endChangeGesture();
            }
        }
    };
    for (int b = 0; b < Chain::numBlocks; ++b)
    {
        set (Chain::slotIds[b], slots[(size_t) b]);
        set (Chain::laneIds[b], (float) layout.lanes[(size_t) b]);
    }
}

void SwarmnessAudioProcessor::setChainOrder (const Chain::Order& order)
{
    auto l = getRequestedLayout();
    l.order = order;
    setChainLayout (l);
}

//==============================================================================
juce::String SwarmnessAudioProcessor::loadReverbIR (const juce::File& file)
{
    const UndoHistory::Transaction step (undo.get(), "LOAD IR " + file.getFileNameWithoutExtension());
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
        return "Can't read \"" + file.getFileName() + "\" (WAV / AIFF / FLAC / OGG)";

    // Up to 12 s (long enough for any hall or cathedral); stereo IRs keep their width.
    const auto maxLength = (juce::int64) (reader->sampleRate * 12.0);
    const int length = (int) juce::jmin (reader->lengthInSamples, maxLength);
    if (length < 16 || reader->sampleRate <= 0.0)
        return "\"" + file.getFileName() + "\" is too short";

    const int channels = reader->numChannels > 1 ? 2 : 1;
    juce::AudioBuffer<float> ir (2, length);
    ir.clear();
    reader->read (&ir, 0, length, 0, true, channels > 1);
    if (channels == 1)
        ir.copyFrom (1, 0, ir, 0, 0, length);
    if (const auto problem = irtools::sanitise (ir, reader->sampleRate); problem.isNotEmpty())
        return "\"" + file.getFileName() + "\": " + problem;
    ir.applyGain ((float) (ReverbStage::kIrLevel / std::sqrt (irtools::energy (ir))));

    const int irLength = ir.getNumSamples();
    // Envelope for the editor (peak per slice, normalised)
    std::vector<float> envelope (256, 0.0f);
    const int slice = juce::jmax (1, irLength / (int) envelope.size());
    float maxPeak = 1.0e-9f;
    for (size_t k = 0; k < envelope.size(); ++k)
    {
        const int from = (int) k * slice;
        if (from >= irLength) break;
        const int n = juce::jmin (slice, irLength - from);
        envelope[k] = juce::jmax (ir.getMagnitude (0, from, n), ir.getMagnitude (1, from, n));
        maxPeak = juce::jmax (maxPeak, envelope[k]);
    }
    for (auto& v : envelope)
        v /= maxPeak;

    const double seconds = (double) irLength / reader->sampleRate;
    crypt.setImpulseResponse (std::move (ir), reader->sampleRate);

    const juce::ScopedLock sl (irInfoLock);
    reverbIREnvelope = std::move (envelope);
    reverbIRSeconds = seconds;
    reverbIRFile = file;
    missingFiles.erase ("reverbIR");
    reverbIRDescription = file.getFileNameWithoutExtension() + "  -  " + juce::String ((double) irLength / reader->sampleRate, 1) + " s, "
                        + (channels > 1 ? "stereo" : "mono");
    return {};
}

void SwarmnessAudioProcessor::clearReverbIR()
{
    const UndoHistory::Transaction step (undo.get(), "CLEAR IR");
    crypt.clearImpulseResponse();
    const juce::ScopedLock sl (irInfoLock);
    reverbIRFile = juce::File();
    missingFiles.erase ("reverbIR");
    reverbIRDescription.clear();
    reverbIREnvelope.clear();
    reverbIRSeconds = 0.0;
}

std::vector<float> SwarmnessAudioProcessor::getReverbIREnvelope() const
{
    const juce::ScopedLock sl (irInfoLock);
    return reverbIREnvelope;
}

double SwarmnessAudioProcessor::getReverbIRSeconds() const
{
    const juce::ScopedLock sl (irInfoLock);
    return reverbIRSeconds;
}

juce::File SwarmnessAudioProcessor::getReverbIRFile() const
{
    const juce::ScopedLock sl (irInfoLock);
    return reverbIRFile;
}

juce::String SwarmnessAudioProcessor::getReverbIRDescription() const
{
    const juce::ScopedLock sl (irInfoLock);
    return reverbIRDescription;
}

//==============================================================================
juce::String SwarmnessAudioProcessor::loadNamModel (const juce::File& file, int slot)
{
    const UndoHistory::Transaction step (undo.get(), "LOAD " + file.getFileNameWithoutExtension());
    slot = juce::jlimit (0, (int) numNamSlots - 1, slot);
    if (! file.existsAsFile())
        return "Can't find \"" + file.getFileName() + "\"";
    if (file.getSize() > 64 * 1024 * 1024)
        return "\"" + file.getFileName() + "\" is too big for a NAM capture";
    std::string error;
    auto model = NamModel::load (file.loadFileAsString().toStdString(), error);
    if (model == nullptr)
        return "\"" + file.getFileName() + "\": " + juce::String (error.empty() ? "not a NAM capture" : error);

    // name from the capture's metadata when it has one
    juce::String name = file.getFileNameWithoutExtension();
    if (auto json = juce::JSON::parse (file); json.isObject())
    {
        const auto meta = json["metadata"];
        const auto metaName = meta["name"].toString();
        if (metaName.isNotEmpty())
            name = metaName;
    }
    auto desc = name + "  -  " + juce::String (model->getArchitecture()) + ", "
              + juce::String (model->getSampleRate() / 1000.0, 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") + " kHz";
    if (model->hasInputLevel())
        desc << ", calibrated " << juce::String (model->getInputLevelDbu(), 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".") << " dBu";
    if (slot == namPedal)     wasp.setNamModel (std::move (model));
    else if (slot == namAmpB) ampR.setNamModel (std::move (model));
    else                      amp.setNamModel (std::move (model));

    const juce::ScopedLock sl (irInfoLock);
    namFile[(size_t) slot] = file;
    missingFiles.erase (namKey (slot));
    namDescription[(size_t) slot] = desc;
    return {};
}

void SwarmnessAudioProcessor::clearNamModel (int slot)
{
    const UndoHistory::Transaction step (undo.get(), "CLEAR CAPTURE");
    slot = juce::jlimit (0, (int) numNamSlots - 1, slot);
    if (slot == namPedal)     wasp.setNamModel (nullptr);
    else if (slot == namAmpB) ampR.setNamModel (nullptr);
    else                      amp.setNamModel (nullptr);
    const juce::ScopedLock sl (irInfoLock);
    namFile[(size_t) slot] = juce::File();
    missingFiles.erase (namKey (slot));
    namDescription[(size_t) slot].clear();
}

juce::File SwarmnessAudioProcessor::getNamModelFile (int slot) const
{
    const juce::ScopedLock sl (irInfoLock);
    return namFile[(size_t) juce::jlimit (0, (int) numNamSlots - 1, slot)];
}

juce::String SwarmnessAudioProcessor::getNamModelDescription (int slot) const
{
    const juce::ScopedLock sl (irInfoLock);
    return namDescription[(size_t) juce::jlimit (0, (int) numNamSlots - 1, slot)];
}

juce::String SwarmnessAudioProcessor::loadCabIR (const juce::File& file, int slot)
{
    const UndoHistory::Transaction step (undo.get(), "LOAD IR " + file.getFileNameWithoutExtension());
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
        return "Can't read \"" + file.getFileName() + "\" (WAV / AIFF / FLAC / OGG)";
    // cabinet IRs are short: up to 1 s (a longer file is a room - the rest is cut off)
    const int length = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 1.0));
    if (length < 16 || reader->sampleRate <= 0.0)
        return "\"" + file.getFileName() + "\" is too short";

    // a stereo IR plays in stereo (left into left, right into right); two identical channels are one
    juce::AudioBuffer<float> ir (reader->numChannels > 1 ? 2 : 1, length);
    ir.clear();
    reader->read (&ir, 0, length, 0, true, ir.getNumChannels() > 1);
    if (ir.getNumChannels() > 1)
    {
        double diff = 0.0, sum = 0.0;
        for (int i = 0; i < length; ++i)
        {
            const double l = ir.getSample (0, i), r = ir.getSample (1, i);
            diff += (l - r) * (l - r);
            sum += l * l + r * r;
        }
        if (diff <= sum * 1.0e-6)
            ir.setSize (1, length, true);
    }
    if (const auto problem = irtools::sanitise (ir, reader->sampleRate); problem.isNotEmpty())
        return "\"" + file.getFileName() + "\": " + problem;
    const auto desc = file.getFileNameWithoutExtension() + "  -  " + juce::String (juce::roundToInt ((double) ir.getNumSamples() / reader->sampleRate * 1000.0)) + " ms, "
                    + juce::String (reader->sampleRate / 1000.0, reader->sampleRate == std::floor (reader->sampleRate / 1000.0) * 1000.0 ? 0 : 1) + " kHz"
                    + (ir.getNumChannels() > 1 ? ", stereo" : "");
    slot = juce::jlimit (0, 3, slot);
    (slot >= 2 ? cabB : cab).setUserIR (std::move (ir), reader->sampleRate, slot % 2);

    const juce::ScopedLock sl (irInfoLock);
    cabIRFile[(size_t) slot] = file;
    missingFiles.erase (cabIrKey (slot));
    cabIRDescription[(size_t) slot] = desc;
    return {};
}

void SwarmnessAudioProcessor::clearCabIR (int slot)
{
    const UndoHistory::Transaction step (undo.get(), "CLEAR IR");
    slot = juce::jlimit (0, 3, slot);
    (slot >= 2 ? cabB : cab).clearUserIR (slot % 2);
    const juce::ScopedLock sl (irInfoLock);
    cabIRFile[(size_t) slot] = juce::File();
    missingFiles.erase (cabIrKey (slot));
    cabIRDescription[(size_t) slot].clear();
}

void SwarmnessAudioProcessor::restoreFileReference (const juce::String& key, const juce::String& path)
{
    int slot = 0;
    bool cabSlot = false;
    for (int k = 0; k < 4; ++k)
        if (key == cabIrKey (k)) { cabSlot = true; slot = k; }
    if (! cabSlot)
        for (int k = 0; k < numNamSlots; ++k)
            if (key == namKey (k)) slot = k;
    juce::String error = "not found";
    if (path.isNotEmpty() && juce::File::isAbsolutePath (path) && juce::File (path).existsAsFile())
    {
        const juce::File file (path);
        error = key == "reverbIR" ? loadReverbIR (file) : cabSlot ? loadCabIR (file, slot) : loadNamModel (file, slot);
        if (error.isEmpty())
            return;
    }
    if (key == "reverbIR") clearReverbIR();
    else if (cabSlot)      clearCabIR (slot);
    else                   clearNamModel (slot);
    if (path.isEmpty())
        return;

    // keep the reference and say so where the file's name would be
    const juce::ScopedLock sl (irInfoLock);
    missingFiles[key] = path;
    const auto note = (error == "not found" ? "Missing: " : "Can't load: ") + juce::File (path).getFileName();
    if (key == "reverbIR") reverbIRDescription = note;
    else if (cabSlot)      cabIRDescription[(size_t) slot] = note;
    else                   namDescription[(size_t) slot] = note;
}

juce::String SwarmnessAudioProcessor::fileReference (const juce::String& key, const juce::File& loaded) const
{
    if (loaded != juce::File())
        return loaded.getFullPathName();
    const juce::ScopedLock sl (irInfoLock);
    const auto it = missingFiles.find (key);
    return it != missingFiles.end() ? it->second : juce::String();
}

juce::File SwarmnessAudioProcessor::getCabIRFile (int slot) const
{
    const juce::ScopedLock sl (irInfoLock);
    return cabIRFile[(size_t) juce::jlimit (0, 3, slot)];
}

juce::String SwarmnessAudioProcessor::getCabIRDescription (int slot) const
{
    const juce::ScopedLock sl (irInfoLock);
    return cabIRDescription[(size_t) juce::jlimit (0, 3, slot)];
}

void SwarmnessAudioProcessor::browseTone3000 (Tone3000::Target target, Tone3000::Architecture arch, int slot)
{
    if (target == Tone3000::Target::cab)
        tone3000CabSlot = juce::jlimit (0, 3, slot);
    if (target == Tone3000::Target::amp)
        tone3000AmpSlot = slot == namAmpB ? (int) namAmpB : (int) namAmpA;
    if (target != Tone3000::Target::cab)
        lastTone3000Architecture = arch;
    tone3000.start (target, arch);
}

namespace
{
    /** The file before / after `current` among the files with the same extension in its folder. */
    juce::File neighbour (const juce::File& current, const juce::String& wildcard, int direction)
    {
        if (! current.existsAsFile())
            return {};
        auto files = current.getParentDirectory().findChildFiles (juce::File::findFiles, false, wildcard);
        if (files.size() < 2)
            return {};
        files.sort();
        const int i = files.indexOf (current);
        return files[(juce::jmax (0, i) + direction + files.size()) % files.size()];
    }
}

void SwarmnessAudioProcessor::stepNamModel (int direction, int slot)
{
    const auto next = neighbour (getNamModelFile (slot), "*.nam", direction);
    if (next.existsAsFile())
        loadNamModel (next, slot);
}

void SwarmnessAudioProcessor::copyRig (int from, int to)
{
    from = from == 1 ? 1 : 0;
    to = to == 1 ? 1 : 0;
    if (from == to)
        return;
    const UndoHistory::Transaction step (undo.get(), from == 0 ? "COPY A > B" : "COPY B > A");
    auto copy = [this] (const char* src, const char* dst)
    {
        auto* s = apvts.getParameter (src);
        auto* d = apvts.getParameter (dst);
        if (s == nullptr || d == nullptr)
            return;
        d->beginChangeGesture();
        d->setValueNotifyingHost (s->getValue());
        d->endChangeGesture();
    };
    const auto& a = ParamIDs::ampIdsFor (from); const auto& b = ParamIDs::ampIdsFor (to);
    for (auto [s, d] : { std::pair { a.channel, b.channel }, { a.gain, b.gain }, { a.bass, b.bass }, { a.mid, b.mid }, { a.treble, b.treble },
                         { a.presence, b.presence }, { a.depth, b.depth }, { a.master, b.master }, { a.gate, b.gate }, { a.level, b.level },
                         { a.namInput, b.namInput }, { a.namBass, b.namBass }, { a.namMid, b.namMid }, { a.namTreble, b.namTreble },
                         { a.namPresence, b.namPresence }, { a.namDepth, b.namDepth }, { a.namOutput, b.namOutput }, { a.namLite, b.namLite } })
        copy (s, d);
    for (int ch = 1; ch <= 2; ++ch)   // CRUNCH's and LEAD's own knobs (CLEAN's went above)
    {
        const auto& x = ParamIDs::ampKnobsFor (from, ch); const auto& y = ParamIDs::ampKnobsFor (to, ch);
        for (auto [s, d] : { std::pair { x.gain, y.gain }, { x.bass, y.bass }, { x.mid, y.mid }, { x.treble, y.treble },
                             { x.presence, y.presence }, { x.depth, y.depth }, { x.master, y.master } })
            copy (s, d);
    }
    const auto& c = ParamIDs::cabIdsFor (from); const auto& e = ParamIDs::cabIdsFor (to);
    for (auto [s, d] : { std::pair { c.type, e.type }, { c.mic, e.mic }, { c.dist, e.dist }, { c.lowCut, e.lowCut }, { c.highCut, e.highCut },
                         { c.level, e.level }, { c.irLevel, e.irLevel }, { c.irMix, e.irMix }, { c.irInvB, e.irInvB } })
        copy (s, d);
    // the files: the capture and both IRs (or none, as the source has)
    const int namFrom = from == 1 ? namAmpB : namAmpA, namTo = to == 1 ? namAmpB : namAmpA;
    if (const auto f = getNamModelFile (namFrom); f.existsAsFile()) loadNamModel (f, namTo);
    else                                                           clearNamModel (namTo);
    for (int k = 0; k < 2; ++k)
    {
        if (const auto f = getCabIRFile (from * 2 + k); f.existsAsFile()) loadCabIR (f, to * 2 + k);
        else                                                             clearCabIR (to * 2 + k);
    }
}

void SwarmnessAudioProcessor::stepCabIR (int direction, int slot)
{
    const auto next = neighbour (getCabIRFile (slot), "*.wav;*.aif;*.aiff;*.flac", direction);
    if (next.existsAsFile())
        loadCabIR (next, slot);
}

void SwarmnessAudioProcessor::updateCabModel (bool force)
{
    const juce::ScopedLock sl (cabModelLock);   // prepareToPlay changes the rate under it too
    for (int rig = 0; rig < 2; ++rig)
    {
        auto& block = rig == 0 ? cab : cabB;
        auto& modelKey = rig == 0 ? cabModelKey : cabModelKeyB;
        auto& modelRate = rig == 0 ? cabModelRate : cabModelRateB;
        const auto& c = p.cab[(size_t) rig];
        // the IR is rebuilt for the modelled type (IR mode keeps the last model for its cross-fade)
        int type = juce::jlimit (0, (int) CabBlock::numTypes - 1, (int) c.type->load());
        if (type == CabBlock::ir)
            type = modelKey >= 0 ? cabModelTypeFromKey (modelKey) : CabBlock::modern4x12;
        const int mic = juce::roundToInt (c.mic->load());
        const int dist = juce::roundToInt (c.dist->load());
        const juce::int64 key = cabModelKeyFor (type, mic, dist);
        const double rate = block.getSampleRate();
        if (! force && key == modelKey && rate == modelRate)
            continue;
        modelKey = key;
        modelRate = rate;
        block.setModelIR (CabBlock::designIR (type, (float) mic * 0.01f, (float) dist * 0.01f, rate), rate);
    }
}

bool SwarmnessAudioProcessor::cabFollowsAmp (const Chain::Plan& plan) noexcept
{
    // the same run of blocks: both in series with CAB later, or both in one lane of a split with CAB later
    int ampStage = -1;
    for (int si = 0; si < plan.numStages; ++si)
    {
        const auto& st = plan.stages[(size_t) si];
        if (! st.parallel)
        {
            if (st.block == Chain::amp) ampStage = si;
            if (st.block == Chain::cab) return ampStage >= 0;
            continue;
        }
        for (int lane = 0; lane < 2; ++lane)
        {
            const auto& blocks = lane == 0 ? st.a : st.b;
            const int n = lane == 0 ? st.numA : st.numB;
            bool ampHere = false;
            for (int i = 0; i < n; ++i)
            {
                if (blocks[(size_t) i] == Chain::amp) ampHere = true;
                if (blocks[(size_t) i] == Chain::cab) return ampHere;
            }
            if (ampHere) return false;   // the pair is split across lanes / stages
        }
        if (ampStage >= 0) return false;  // a split between them
    }
    return false;
}

void SwarmnessAudioProcessor::processRigMixer (float* left, float* right, int numSamples) noexcept
{
    for (int r = 0; r < 2; ++r)
    {
        const float db = p.rigLevel[(size_t) r]->load();
        rigGain[(size_t) r].setTargetValue (db <= -59.9f ? 0.0f : juce::Decibels::decibelsToGain (db));
        rigPanSm[(size_t) r].setTargetValue (juce::jlimit (-1.0f, 1.0f, p.rigPan[(size_t) r]->load() * 0.01f));
    }
    constexpr float quarterPi = juce::MathConstants<float>::pi * 0.25f;
    for (int i = 0; i < numSamples; ++i)
    {
        const float x = dualMixBuf[(size_t) i];
        const float a = left[i], b = right[i];
        const float gA = rigGain[0].getNextValue(), gB = rigGain[1].getNextValue();
        const float thA = (rigPanSm[0].getNextValue() + 1.0f) * quarterPi, thB = (rigPanSm[1].getNextValue() + 1.0f) * quarterPi;
        // equal-power panning: centre = -3 dB on each side
        const float mixL = gA * std::cos (thA) * a + gB * std::cos (thB) * b;
        const float mixR = gA * std::sin (thA) * a + gB * std::sin (thB) * b;
        left[i] = a + x * (mixL - a);
        right[i] = a + x * (mixR - a);
    }
}

//==============================================================================
SwarmnessAudioProcessor::~SwarmnessAudioProcessor()
{
    if (housekeeper != nullptr)
        housekeeper->stopThread (4000);
    apvts.removeParameterListener (ParamIDs::scene, this);
    cancelPendingUpdate();
}

void SwarmnessAudioProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    if (parameterID != ParamIDs::scene || restoringState)
        return;
    pendingScene.store (juce::roundToInt (newValue));
    if (juce::MessageManager::existsAndIsCurrentThread())
        handleAsyncUpdate();
    else
        triggerAsyncUpdate();   // from the audio thread (automation / MIDI): switch on the message thread
}

void SwarmnessAudioProcessor::startInputLearn() noexcept
{
    learnPeak.store (0.0f);
    learnSamplesLeft.store ((int) (5.0 * currentSampleRate));
}

void SwarmnessAudioProcessor::handleAsyncUpdate()
{
    if (presetManager == nullptr)
        return;
    if (const float db = pendingInputDb.exchange (-1000.0f); db > -999.0f)
        if (auto* param = apvts.getParameter (ParamIDs::input))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->convertTo0to1 (db));
            param->endChangeGesture();
        }
    if (const int program = pendingProgram.exchange (-1); program >= 0)
    {
        const auto names = presetManager->getAllPresetNames();
        if (program < names.size() && names[program] != presetManager->getCurrentPresetName())
        {
            presetManager->loadPreset (names[program]);
            return;   // the preset lands on scene A; a scene change queued before it is void
        }
    }
    presetManager->selectScene (pendingScene.load());
}

int SwarmnessAudioProcessor::indexOfParam (const juce::String& paramID) const noexcept
{
    for (int i = 0; i < learnableParams.size(); ++i)
        if (learnableParams.getUnchecked (i)->paramID == paramID)
            return i;
    return -1;
}

void SwarmnessAudioProcessor::startMidiLearn (const juce::String& paramID, int value) noexcept
{
    midiLearnValue.store (value);
    midiLearnParam.store (indexOfParam (paramID));
}

juce::String SwarmnessAudioProcessor::getMidiLearnParam() const
{
    const int i = midiLearnParam.load();
    return juce::isPositiveAndBelow (i, learnableParams.size()) ? learnableParams.getUnchecked (i)->paramID : juce::String();
}

void SwarmnessAudioProcessor::clearMidiBindings (const juce::String& paramID, int value) noexcept
{
    const int index = indexOfParam (paramID);
    for (auto& b : midiBindings)
        if (index >= 0 && b.param.load() == index && b.value.load() == value)
        {
            b.kind.store (0);
            b.param.store (-1);
        }
}

juce::String SwarmnessAudioProcessor::describeMidiBinding (const juce::String& paramID, int value) const
{
    const int index = indexOfParam (paramID);
    juce::StringArray parts;
    for (const auto& b : midiBindings)
    {
        if (index < 0 || b.param.load() != index || b.value.load() != value)
            continue;
        const int n = b.number.load();
        switch ((MidiKind) b.kind.load())
        {
            case MidiKind::cc:   parts.add ("CC " + juce::String (n)); break;
            case MidiKind::note: parts.add ("Note " + juce::MidiMessage::getMidiNoteName (n, true, true, 3)); break;
            case MidiKind::none: break;
        }
    }
    return parts.joinIntoString (", ");
}

void SwarmnessAudioProcessor::handleMidi (const juce::MidiBuffer& midi)
{
    for (const auto meta : midi)
    {
        if (meta.numBytes > 3)
            continue;   // SysEx and the like: not ours (and a MidiMessage of it would allocate)
        const auto msg = meta.getMessage();
        if (msg.isProgramChange())
        {
            // Program Change n = preset n of the list (factory presets first, then the user's), on the message thread
            pendingProgram.store (msg.getProgramChangeNumber());
            triggerAsyncUpdate();
            continue;
        }
        const bool isCC = msg.isController(), isNote = msg.isNoteOnOrOff();
        if (! isCC && ! isNote)
            continue;

        const int number = isCC ? msg.getControllerNumber() : msg.getNoteNumber();
        const int kind   = isCC ? (int) MidiKind::cc : (int) MidiKind::note;
        const int ccValue = isCC ? msg.getControllerValue() : (msg.isNoteOn() ? 127 : 0);
        const bool pressed = isCC ? ccValue >= 64 : msg.isNoteOn();

        // Learn: the first CC / note-on after "MIDI Learn" becomes a binding (added to any others)
        const int learn = midiLearnParam.load();
        if (learn >= 0 && (isCC || msg.isNoteOn()))
        {
            const int learnValue = midiLearnValue.load();
            MidiBinding* slot = nullptr;
            for (auto& b : midiBindings)
                if (b.param.load() == learn && b.kind.load() == kind && b.number.load() == number && b.value.load() == learnValue)
                    slot = &b;                                    // already bound
            for (auto& b : midiBindings)
                if (slot == nullptr && b.param.load() < 0)
                    slot = &b;
            if (slot != nullptr)
            {
                slot->kind.store (kind);
                slot->number.store (number);
                slot->down.store (pressed);                        // the learning press does not also switch
                slot->value.store (learnValue);
                slot->param.store (learn);
            }
            midiLearnParam.store (-1);
            continue;
        }

        for (auto& b : midiBindings)
        {
            const int index = b.param.load();
            if (index < 0 || b.kind.load() != kind || b.number.load() != number)
                continue;
            if (auto* param = learnableParams[index])
            {
                const bool wasDown = b.down.exchange (pressed);
                if (const int fixed = b.value.load(); fixed >= 0)
                {
                    if (pressed && ! wasDown)
                        param->setValueNotifyingHost (param->convertTo0to1 ((float) fixed));   // e.g. "scene C"
                    continue;
                }
                const bool continuous = dynamic_cast<juce::AudioParameterBool*> (param) == nullptr
                                     && dynamic_cast<juce::AudioParameterChoice*> (param) == nullptr;
                if (continuous ? isCC : wasDown != pressed)
                    applyMidi (*param, isCC, ccValue, pressed);
            }
        }
    }
}

void SwarmnessAudioProcessor::applyMidi (juce::RangedAudioParameter& param, bool isCC, int ccValue, bool pressed)
{
    if (dynamic_cast<juce::AudioParameterBool*> (&param) != nullptr)
    {
        const auto& id = param.paramID;
        const bool footswitch = isFootswitchParameter (id);
        const bool momentary = apvts.getRawParameterValue (ParamIDs::switchMode)->load() < 0.5f;
        if ((footswitch && momentary) || id == ParamIDs::outLoop)
            param.setValueNotifyingHost (pressed ? 1.0f : 0.0f);                           // held = on (LOOP: its button, always)
        else if (pressed)
            param.setValueNotifyingHost (param.getValue() >= 0.5f ? 0.0f : 1.0f);          // toggle per press
        return;
    }
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*> (&param))
    {
        if (pressed)
        {
            const int n = choice->choices.size();
            param.setValueNotifyingHost (param.convertTo0to1 ((float) ((choice->getIndex() + 1) % juce::jmax (1, n))));
        }
        return;
    }
    if (isCC)
        param.setValueNotifyingHost ((float) ccValue / 127.0f);
}

//==============================================================================
juce::AudioProcessorEditor* SwarmnessAudioProcessor::createEditor()
{
    return new SwarmnessAudioProcessorEditor (*this);
}

void SwarmnessAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("presetName", presetManager->getCurrentPresetName(), nullptr);
    state.setProperty ("pluginVersion", SWARMNESS_VERSION_LABEL, nullptr);
    state.setProperty ("uiScale", uiScale.load(), nullptr);
    state.setProperty ("uiMini", uiMini.load(), nullptr);
    state.setProperty ("uiCompact", uiCompact.load(), nullptr);
    state.setProperty ("uiValues", uiValues.load(), nullptr);
    state.setProperty ("uiInput", inputSource.load(), nullptr);
    state.setProperty ("reverbIR", fileReference ("reverbIR", getReverbIRFile()), nullptr);
    for (int k = 0; k < numNamSlots; ++k)
        state.setProperty (namKey (k), fileReference (namKey (k), getNamModelFile (k)), nullptr);
    for (int k = 0; k < 4; ++k)
        state.setProperty (cabIrKey (k), fileReference (cabIrKey (k), getCabIRFile (k)), nullptr);
    state.setProperty ("tunerA4", tunerTap.a4.load(), nullptr);
    juce::StringArray bindings;
    for (const auto& b : midiBindings)
        if (const int index = b.param.load(); index >= 0 && b.kind.load() != 0)
            bindings.add (learnableParams[index]->paramID + ":" + juce::String (b.kind.load()) + ":" + juce::String (b.number.load())
                          + (b.value.load() >= 0 ? ":" + juce::String (b.value.load()) : juce::String()));
    state.setProperty ("midiBindings", bindings.joinIntoString (";"), nullptr);
    state.setProperty ("scenes", juce::JSON::toString (presetManager->scenesToVar(), true), nullptr);
    state.setProperty ("sceneNames", juce::JSON::toString (presetManager->sceneNamesToVar(), true), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void SwarmnessAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    // a host restoring a session is not an edit, and what came before it is not this session's to undo
    const UndoHistory::Suppress quiet (undo.get());
    struct ClearAfter { UndoHistory* h; ~ClearAfter() { if (h != nullptr && juce::MessageManager::existsAndIsCurrentThread()) h->clear(); } } clearAfter { undo.get() };
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            restoringState = true;   // the scene parameter comes back with the state; its scenes are restored below
            cancelPendingUpdate();   // a scene switch queued before the restore must not land on top of it
            const auto scenesJson = tree.getProperty ("scenes").toString();
            tree.removeProperty ("scenes", nullptr);
            const auto sceneNamesJson = tree.getProperty ("sceneNames").toString();
            tree.removeProperty ("sceneNames", nullptr);
            uiScale = juce::jlimit (0.7f, 2.0f, (float) tree.getProperty ("uiScale", 1.0f));
            uiMini = (bool) tree.getProperty ("uiMini", false);
            uiCompact = (bool) tree.getProperty ("uiCompact", false);
            uiValues = (bool) tree.getProperty ("uiValues", false);
            inputSource = juce::jlimit (0, 3, (int) tree.getProperty ("uiInput", 0));
            // MIDI bindings ("paramID:kind:number;..."); up to beta.24 only the footswitches ("midi0".."midi3")
            for (auto& b : midiBindings)
            {
                b.param.store (-1);
                b.kind.store (0);
                b.down.store (false);
            }
            size_t next = 0;
            auto addBinding = [&] (const juce::String& paramID, int kind, int number, int value = -1)
            {
                const int index = indexOfParam (paramID);
                if (index < 0 || kind <= 0 || kind > 2 || number < 0 || next >= midiBindings.size())
                    return;
                auto& b = midiBindings[next++];
                b.kind.store (kind);
                b.number.store (number);
                b.value.store (value);
                b.param.store (index);
            };
            for (const auto& entry : juce::StringArray::fromTokens (tree.getProperty ("midiBindings").toString(), ";", ""))
            {
                const auto parts = juce::StringArray::fromTokens (entry, ":", "");
                if (parts.size() >= 3)
                    addBinding (parts[0], parts[1].getIntValue(), parts[2].getIntValue(), parts.size() > 3 ? parts[3].getIntValue() : -1);
            }
            static const char* legacyTargets[] { ParamIDs::oct1, ParamIDs::oct2, ParamIDs::magicHold, ParamIDs::bypass };
            for (int t = 0; t < 4; ++t)
            {
                const auto v = tree.getProperty ("midi" + juce::String (t)).toString();
                if (v.isNotEmpty())
                    addBinding (legacyTargets[t], v.upToFirstOccurrenceOf (":", false, false).getIntValue(),
                                v.fromFirstOccurrenceOf (":", false, false).getIntValue());
            }
            tree.removeProperty ("midiBindings", nullptr);
            for (int t = 0; t < 4; ++t)
                tree.removeProperty ("midi" + juce::String (t), nullptr);

            // Sessions from older betas: STING + HIVE became one HIVE block (DIVE, separate RAW / DETUNE).
            std::map<juce::String, float> legacyValues;
            for (const auto& child : tree)
                if (child.hasType ("PARAM"))
                    legacyValues[child.getProperty ("id").toString()] = (float) child.getProperty ("value", 0.0f);
            const auto beforeMigration = legacyValues;
            PresetManager::migrateLegacyValues (legacyValues);

            // Sessions from before the chain: SMOKE "POST" becomes SMOKE placed after SWARM.
            const auto legacyPost = tree.getChildWithProperty ("id", ParamIDs::fuzzPostLegacy);
            const bool migrateSmoke = legacyPost.isValid() && (float) legacyPost.getProperty ("value", 0.0f) > 0.5f
                                      && ! tree.getChildWithProperty ("id", Chain::slotIds[Chain::smoke]).isValid();

            apvts.replaceState (tree);
            // replaceState skips a parameter whose stored value equals its current (rounded) value, so a
            // switch left at e.g. 0.44 would stay there: put every parameter exactly on the stored value
            for (const auto& child : tree)
                if (child.hasType ("PARAM"))
                    if (auto* param = apvts.getParameter (child.getProperty ("id").toString()))
                    {
                        const float target = param->convertTo0to1 ((float) child.getProperty ("value", 0.0f));
                        if (std::abs (param->getValue() - target) > 1.0e-6f)
                            param->setValueNotifyingHost (target);
                    }

            if (migrateSmoke)
                if (auto* slot = apvts.getParameter (Chain::slotIds[Chain::smoke]))
                    slot->setValueNotifyingHost (slot->convertTo0to1 ((float) Chain::legacyPostSmokeSlot));

            for (const auto& [paramId, value] : legacyValues)
                if (auto it = beforeMigration.find (paramId); it == beforeMigration.end() || std::abs (it->second - value) > 1.0e-6f)
                    if (auto* param = apvts.getParameter (paramId))
                        param->setValueNotifyingHost (param->convertTo0to1 (value));

            restoreFileReference ("reverbIR", tree.getProperty ("reverbIR").toString());
            for (int k = 0; k < numNamSlots; ++k)
                restoreFileReference (namKey (k), tree.getProperty (namKey (k)).toString());
            for (int k = 0; k < 4; ++k)
                restoreFileReference (cabIrKey (k), tree.getProperty (cabIrKey (k)).toString());
            tunerTap.a4.store (juce::jlimit (430.0f, 450.0f, (float) (double) tree.getProperty ("tunerA4", 440.0)));

            presetManager->scenesFromVar (juce::JSON::parse (scenesJson),
                                          juce::roundToInt (apvts.getRawParameterValue (ParamIDs::scene)->load()));
            presetManager->sceneNamesFromVar (juce::JSON::parse (sceneNamesJson));
            presetManager->restoreFromState (tree.getProperty ("presetName").toString());
            pendingScene.store (presetManager->getCurrentScene());
            restoringState = false;
            applySlowSettings();

            // Momentary footswitches must never come back "stuck down" after reloading a session.
            if (apvts.getRawParameterValue (ParamIDs::switchMode)->load() < 0.5f)
                for (auto* id : { ParamIDs::oct1, ParamIDs::oct2, ParamIDs::magicHold, ParamIDs::stingHold })
                    if (auto* param = apvts.getParameter (id))
                        param->setValueNotifyingHost (0.0f);
        }
    }
}

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SwarmnessAudioProcessor();
}
