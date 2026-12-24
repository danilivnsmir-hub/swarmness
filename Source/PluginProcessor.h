#pragma once

#include <JuceHeader.h>
#include "Parameters.h"
#include "DSP/FootswitchPattern.h"
#include "DSP/InputLearn.h"
#include "DSP/OutputLimiter.h"
#include "DSP/DoubleTracker.h"
#include "DSP/HiveBlock.h"
#include "DSP/ShiftBlock.h"
#include "DSP/FuzzStage.h"
#include "DSP/ModEngine.h"
#include "DSP/FlowGate.h"
#include "Licence.h"
#include "DSP/OutputHold.h"
#include "DSP/OutputLooper.h"
#include "DSP/HoneyBlock.h"
#include "DSP/Equalisers.h"
#include "DSP/ReverbStage.h"
#include "DSP/HauntBlock.h"
#include "DSP/AmpBlock.h"
#include "DSP/CabBlock.h"
#include "DSP/DriveBlock.h"
#include "DSP/Tuner.h"
#include "DSP/SpectrumTap.h"
#include "Preset/PresetManager.h"
#include "UndoHistory.h"
#include "Amp/Tone3000.h"

#include <array>
#include <atomic>
#include <optional>

class SwarmnessAudioProcessor : public juce::AudioProcessor,
                                private juce::AudioProcessorValueTreeState::Listener,
                                private juce::AsyncUpdater
{
public:
    SwarmnessAudioProcessor();
    ~SwarmnessAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return true; }   // footswitch MIDI learn
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 20.0; }   // CRYPT decay up to 20 s, TRAILS up to ~10 s

    int getNumPrograms() override    { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorParameter* getBypassParameter() const override { return bypassParam; }
    /** The host calls this while ON is off: the plug-in does its own bypass (latency-aligned dry, and
        the footswitches / MIDI pedals keep working), so it takes the normal path. */
    void processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override { processBlock (buffer, midi); }

    //==============================================================================
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    PresetManager& getPresetManager() noexcept { return *presetManager; }

    /** Metering / visualisation data for the editor (lock-free). */
    struct Meters
    {
        std::array<std::atomic<float>, 2> input  {};
        std::array<std::atomic<float>, 2> output {};
        std::atomic<float> pitchSemitones { 0.0f };   // current SHIFT transposition
        std::atomic<bool>  noiseEngaged { false };
        std::atomic<unsigned> engagedBlocks { 0 };     // bit per Chain::Block: effectively on (power or a stomp)
        std::atomic<float> limiterGr { 0.0f };         // the output limiter's gain reduction, dB (0 = idle)
        std::atomic<float> stackSemitones { 0.0f };   // SHIFT STACK voice
        std::atomic<bool>  stackOn { false };
        std::atomic<int>   trailStep { -1 };             // TRAILS step now playing (-1 = none)
        std::atomic<int>   loopState { 0 };              // LOOP: OutputLooper::State
        std::atomic<float> loopPosition { 0.0f };        // LOOP: where it is, 0..1
        std::atomic<float> loopSeconds { 0.0f };         // LOOP: recorded so far / its length
        std::atomic<int>   autoStep { -1 };              // AUTO's step now playing (-1 = not running)
        std::atomic<int>   autoPressed { 0 };            // ...and the switches it holds (FootswitchPattern::Switch bits)
        std::atomic<bool>  autoHostTempo { false };      // AUTO runs at the host's tempo (its own TEMPO rests)
        std::atomic<int>   wingStep { -1 };              // WINGS step now playing (-1 = none)
        std::atomic<float> reverbLevel { 0.0f };       // CRYPT wet peak
        std::atomic<float> delayLevel { 0.0f };        // HAUNT wet peak
        std::atomic<float> delayMs { 380.0f };         // HAUNT time as it runs (synced or free)
        std::atomic<float> honeyGr { 0.0f };           // HONEY gain reduction, dB
        std::atomic<float> honeyIn { 0.0f };           // HONEY's input peak, linear (0 while it is off; the editor takes it with exchange)
        std::atomic<float> swarmPhase { 0.0f };        // SWARM LFO phase 0..1 (left side)
        std::atomic<float> swarmRotor { 0.0f };        // SWARM ROTARY horn speed, Hz
        std::array<std::atomic<float>, 2> ampPeak {};  // each rig's amp output peak (the AMP page's tubes)
    };

    Meters& getMeters() noexcept { return meters; }

    /** Output tap for the EQ analyser (the editor switches it on while it is visible). */
    SpectrumTap& getSpectrumTap() noexcept { return spectrumTap; }
    double getCurrentSampleRate() const noexcept { return currentSampleRate; }

    /** The chain order / routing the parameters ask for (message or audio thread). */
    Chain::Layout getRequestedLayout() const noexcept;
    Chain::Order getRequestedChainOrder() const noexcept { return getRequestedLayout().order; }
    /** Writes the slot and lane parameters for a new layout (message thread). */
    void setChainLayout (const Chain::Layout&);
    /** New order, lanes unchanged. */
    void setChainOrder (const Chain::Order&);

    /** CRYPT impulse response (message thread). Returns an error message, empty on success. */
    juce::String loadReverbIR (const juce::File&);
    void clearReverbIR();
    juce::File getReverbIRFile() const;
    juce::String getReverbIRDescription() const;   // "name - 2.4 s, stereo" (empty = none)
    std::vector<float> getReverbIREnvelope() const; // peak envelope (0..1) for the editor, empty = none
    double getReverbIRSeconds() const;

    /** AMP: a Neural Amp Modeler capture (.nam), message thread. Returns an error message, empty on success. */
    // NAM captures: the AMP's (pedal = false) and WASP's pedal capture (pedal = true)
    // the slots: rig A's amp, WASP's pedal, rig B's amp
    enum NamSlot : int { namAmpA = 0, namPedal = 1, namAmpB = 2, numNamSlots };
    juce::String loadNamModel (const juce::File&, int slot);
    void clearNamModel (int slot);
    juce::File getNamModelFile (int slot) const;
    juce::String getNamModelDescription (int slot) const;   // "name - WaveNet, 48 kHz" (empty = none)
    juce::String loadNamModel (const juce::File& f, bool pedal = false) { return loadNamModel (f, pedal ? (int) namPedal : (int) namAmpA); }
    void clearNamModel (bool pedal = false)                             { clearNamModel (pedal ? (int) namPedal : (int) namAmpA); }
    juce::File getNamModelFile (bool pedal = false) const               { return getNamModelFile (pedal ? (int) namPedal : (int) namAmpA); }
    juce::String getNamModelDescription (bool pedal = false) const      { return getNamModelDescription (pedal ? (int) namPedal : (int) namAmpA); }
    /** DUAL RIG: rig `to`'s amp and cabinet become rig `from`'s - every knob, the capture and the IRs (message thread). */
    void copyRig (int from, int to);
    /** The rig the AMP / CAB pages edit (0 = A, 1 = B), kept while the plug-in is loaded. */
    int getUiRig() const noexcept      { return uiRig.load(); }
    void setUiRig (int rig) noexcept   { uiRig = rig == 1 ? 1 : 0; }

    /** CAB: a loaded cabinet impulse response (message thread). */
    // CAB IRs: rig A's IR 1 / IR 2 (slots 0 / 1, mixed with its IR MIX) and rig B's (slots 2 / 3)
    juce::String loadCabIR (const juce::File&, int slot = 0);
    void clearCabIR (int slot = 0);
    juce::File getCabIRFile (int slot = 0) const;
    juce::String getCabIRDescription (int slot = 0) const;
    /** The slot's IR response for the CAB page (dB at CabBlock::responseHz; empty = no IR). */
    std::vector<float> getCabIRResponse (int slot) { return slot >= 2 ? cabB.getUserResponseDb (slot - 2) : cab.getUserResponseDb (slot); }
    /** TONE3000: pick a NAM capture (AMP) or a cabinet IR (CAB) on tone3000.com; it downloads and loads. */
    void browseTone3000 (Tone3000::Target, Tone3000::Architecture = Tone3000::Architecture::a1, int slot = 0);
    /** TONE3000 takes one NAM architecture per flow: the one picked last (the menu ticks it). */
    Tone3000::Architecture lastTone3000Architecture = Tone3000::Architecture::a2;

    /** TUNER: the editor opens it (active) and reads the guitar from it; MUTE silences the output while it is open. */
    TunerTap& getTuner() noexcept { return tunerTap; }
    int tone3000CabSlot = 0;   // the IR slot a TONE3000 cabinet goes to (0..3)
    int tone3000AmpSlot = 0;   // the NAM slot a TONE3000 amp capture goes to (namAmpA / namAmpB)
    /** The TONE3000 status line, only for the block that asked (the others stay quiet). */
    juce::String getTone3000Status (Tone3000::Target t) const { return tone3000.getTarget() == t ? tone3000.getStatus() : juce::String(); }
    /** The previous / next capture (or IR) in the folder of the loaded one - e.g. the other models of a TONE3000 tone. */
    void stepNamModel (int direction, int slot);
    void stepNamModel (int direction, bool pedal = false) { stepNamModel (direction, pedal ? (int) namPedal : (int) namAmpA); }
    void stepCabIR (int direction, int slot = 0);

    /** Rebuilds the modelled cabinet IR when its settings changed (message thread; also run by a timer). */
    void updateCabModel (bool force = false);
    /** Tests: the housekeeping thread's slow settings (IR MIX / STEREO, A2 size) right now. */
    void applySlowSettingsForTesting() { applySlowSettings(); }
    /** Tests: the DUAL fade now (0 = one rig) and whether rig B's cabinet plays what it should (its IR, once loaded). */
    float getDualMixForTesting() const noexcept     { return dualMix.getCurrentValue(); }
    bool isRigBCabReadyForTesting() const noexcept  { return cabB.isReadyToPlay(); }
    /** The modelled cabinet's rebuild key (type, MIC 0..100, DISTANCE 0..100) and the type back from it. */
    static juce::int64 cabModelKeyFor (int type, int mic, int dist) noexcept { return (juce::int64) type * 1000000 + mic * 1000 + dist; }
    static int cabModelTypeFromKey (juce::int64 key) noexcept                { return (int) (key / 1000000); }

    /** Editor scale factor, persisted with the plug-in state. */
    float getUiScale() const noexcept     { return uiScale.load(); }
    void setUiScale (float scale) noexcept { uiScale = scale; }
    /** The input's peak as the editor's meter last took it (message thread: the live graphs start on a pluck). */
    float getUiInputPeak() const noexcept { return uiInputPeak.load (std::memory_order_relaxed); }
    void setUiInputPeak (float p) noexcept { uiInputPeak.store (p, std::memory_order_relaxed); }
    Licence& getLicence() noexcept { return licence; }
    /** Undo / redo of every edit of the sound (message thread). */
    UndoHistory& getUndo() noexcept { return *undo; }
    /** CARVE's LISTEN (the editor, while a node is dragged): only a band around hz is heard; hz <= 0 = off. Not saved. */
    void setCarveListen (float hz, float q) noexcept { carveListenQ.store (q, std::memory_order_relaxed); carveListenHz.store (hz, std::memory_order_relaxed); }
    float getCarveListenHz() const noexcept { return carveListenHz.load (std::memory_order_relaxed); }
    /** Tests: the amp settings a rig plays now. */
    AmpBlock::Settings ampSettingsForTests (int rig) const noexcept { return ampSettingsFor (rig, true); }
    /** Tests (no message loop): applies a queued scene / program change now. */
    void flushPendingChanges() { handleAsyncUpdate(); }

    /** Standalone: which device channel is the guitar. AUTO follows the signal (a channel that is silent
        while the other plays is ignored and the live one goes to both sides), the rest is explicit. */
    enum class InputSource : int { automatic = 0, left, right, stereo };
    InputSource getInputSource() const noexcept { return (InputSource) inputSource.load(); }
    void setInputSource (InputSource s) noexcept { inputSource = (int) s; }
    void setStandaloneInputHandling (bool on) noexcept { standaloneInput = on; }   // tests: as if running standalone

    /** INPUT LEARN: listens for ~5 s and sets INPUT so hard picking lands where the factory presets expect it. */
    void startInputLearn() noexcept;
    bool isInputLearning() const noexcept { return learnSamplesLeft.load() > 0; }
    bool getUiMini() const noexcept       { return uiMini.load(); }
    void setUiMini (bool m) noexcept      { uiMini = m; }
    /** The compact (phone-sized, 844 x 390) window: PLAY and EDIT tabs (uiMini = the PLAY tab). */
    bool getUiCompact() const noexcept    { return uiCompact.load(); }
    void setUiCompact (bool c) noexcept   { uiCompact = c; }
    /** Whether knob values are always shown (otherwise on hover). */
    bool getUiValues() const noexcept     { return uiValues.load(); }
    void setUiValues (bool v) noexcept    { uiValues = v; }
    /** Last block page shown in the editor (MainPanel::Page; -1 = RIG), kept while the plug-in is loaded. */
    int getUiPage() const noexcept         { return uiPage.load(); }
    void setUiPage (int page) noexcept     { uiPage = page; }

private:
    juce::AudioProcessorValueTreeState apvts;
    std::unique_ptr<PresetManager> presetManager;

public:
    //==============================================================================
    /**
     * MIDI learn for any parameter (right-click a control). One CC / note can drive several
     * parameters, and a parameter can have several bindings.
     *  - on / off switches toggle on every press (CC >= 64 or note-on); the SHIFT A / B and VENOM
     *    footswitches follow MOMENTARY / LATCH (held = on)
     *  - choices step to the next option on every press
     *  - knobs follow the CC value
     */
    static constexpr int kMaxMidiBindings = 64;
    enum class MidiKind : int { none = 0, cc = 1, note = 2 };

    /** value >= 0: the binding sets that value on every press (e.g. one scene button). */
    void startMidiLearn (const juce::String& paramID, int value = -1) noexcept;
    void cancelMidiLearn() noexcept               { midiLearnParam.store (-1); }
    void clearMidiBindings (const juce::String& paramID, int value = -1) noexcept;
    /** The parameter waiting for a MIDI message, empty when not learning. */
    juce::String getMidiLearnParam() const;
    int getMidiLearnValue() const noexcept        { return midiLearnValue.load(); }
    /** "CC 64, Note C1" - empty when not assigned. */
    juce::String describeMidiBinding (const juce::String& paramID, int value = -1) const;

private:
    struct MidiBinding { std::atomic<int> param { -1 }, kind { 0 }, number { -1 }, value { -1 }; std::atomic<bool> down { false }; };
    std::array<MidiBinding, kMaxMidiBindings> midiBindings;
    std::atomic<int> midiLearnParam { -1 }, midiLearnValue { -1 };

    // Scenes: the scene parameter (host automation, MIDI, the scene buttons) switches the preset's
    // scene on the message thread
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    void handleAsyncUpdate() override;
    /** Background upkeep (not a juce::Timer: the host may destroy the plug-in on another thread, and
        a Timer callback still running on the message thread would then touch a dying processor).
        The destructor stops and joins it before anything else goes. */
    struct Housekeeper : juce::Thread
    {
        explicit Housekeeper (SwarmnessAudioProcessor& p) : juce::Thread ("Swarmness housekeeping"), owner (p) {}
        void run() override
        {
            while (! threadShouldExit())
            {
                owner.updateCabModel();   // modelled cabinet IR rebuilds
                owner.amp.releaseRetired();   // frees NAM captures the audio thread swapped out
                owner.ampR.releaseRetired();
                owner.wasp.releaseRetired();
                owner.applySlowSettings();
                wait (100);
            }
        }
        SwarmnessAudioProcessor& owner;
    };
    std::unique_ptr<Housekeeper> housekeeper;
    /** Settings that rebuild something (IR MIX / INV B, A2 Full / Lite): off the audio thread. */
    void applySlowSettings()
    {
        amp.setNamSize (p.namLite->load() > 0.5f ? 0.0 : 1.0);
        ampR.setNamSize (p.amp[1].namLite->load() > 0.5f ? 0.0 : 1.0);
        wasp.setNamSize (p.drvNamLite->load() > 0.5f ? 0.0 : 1.0);
        cab.setUserMix (p.cabIrMix->load() * 0.01f, p.cabIrInvB->load() > 0.5f);
        cabB.setUserMix (p.cab[1].irMix->load() * 0.01f, p.cab[1].irInvB->load() > 0.5f);
    }
    Tone3000 tone3000;
    Licence licence;
    OutputHold outputHold;
    OutputLooper looper;
    bool loopMagicWas = false, loopStingWas = false;
    NoiseGate inputGate;   // the GATE of the whole chain, right after INPUT (1 ms lookahead)
    juce::SmoothedValue<float> licenceGate;   // 1 = the trial is over and no key: the dry signal passes
    OutputLimiter limiter;
    TunerTap tunerTap;
    juce::SmoothedValue<float> tunerGain;
    std::atomic<int> pendingScene { 0 };
    std::atomic<int> pendingProgram { -1 };   // MIDI Program Change: a preset to load on the message thread (-1 = none)
    std::atomic<int> learnSamplesLeft { 0 };
    std::atomic<int> inputSource { 0 };
    bool standaloneInput = false;
    float inputEnv[2] { 0.0f, 0.0f };
    InputLearn inputLearn;
    std::atomic<bool> learnRestart { false };
    std::atomic<float> pendingInputDb { -1000.0f };
    std::atomic<bool> restoringState { false };
    juce::Array<juce::RangedAudioParameter*> learnableParams;   // index = binding param
    int indexOfParam (const juce::String& paramID) const noexcept;
    void handleMidi (const juce::MidiBuffer&);
    void applyMidi (juce::RangedAudioParameter&, bool isCC, int ccValue, bool pressed);


    // Parameters (cached raw pointers - lock-free reads on the audio thread)
    struct Params
    {
        std::atomic<float>* oct1 {};       std::atomic<float>* oct2 {};        std::atomic<float>* shiftA {};    std::atomic<float>* shiftB {};
        std::atomic<float>* trSteps {};    std::atomic<float>* trChop {};     std::atomic<float>* trDry {};      std::atomic<float>* shOn {};
        std::array<std::atomic<float>*, 16> trLevels {}, trMoves {};
        std::atomic<float>* rise {};       std::atomic<float>* panic {};       std::atomic<float>* chaos {};
        std::atomic<float>* speed {};      std::atomic<float>* fall {};        std::atomic<float>* stingMix {};    std::atomic<float>* rbDetune {};    std::atomic<float>* rbRaw {};
        std::atomic<float>* shStack {};    std::atomic<float>* shSnap {};      std::atomic<float>* shRaw {};       std::atomic<float>* shDetune {};
        std::atomic<float>* hvMangle {};
        std::atomic<float>* rbOn {};       std::atomic<float>* rbPitch {};     std::atomic<float>* rbSnap {};
        std::atomic<float>* rbPrimary {};  std::atomic<float>* rbSecondary {}; std::atomic<float>* rbTone {};
        std::atomic<float>* rbTracking {}; std::atomic<float>* rbMagic {};     std::atomic<float>* magicHold {};
        std::atomic<float>* linkOct1 {};   std::atomic<float>* linkOct2 {};
        std::atomic<float>* rbMix {};      std::atomic<float>* rbTime {};     std::atomic<float>* rbSync {};      std::atomic<float>* rbDiv {};
        std::atomic<float>* swarmOn {};    std::atomic<float>* swarmDeep {};   std::atomic<float>* swarmRate {};
        std::atomic<float>* swarmDepth {}; std::atomic<float>* swarmMix {};
        std::atomic<float>* swarmMode {};  std::atomic<float>* swarmWave {};   std::atomic<float>* swarmSync {};
        std::atomic<float>* swarmDiv {};   std::atomic<float>* swarmFeedback {}; std::atomic<float>* swarmWidth {};
        std::atomic<float>* swarmManual {};
        std::atomic<float>* wgMode {};     std::array<std::atomic<float>*, 16> wgActions {};
        std::atomic<float>* wgSlice {};    std::atomic<float>* wgHold {};
        std::atomic<float>* venomWgHold {}; std::atomic<float>* stingWgHold {};
        std::atomic<float>* venomSwDeep {}; std::atomic<float>* stingSwDeep {};
        std::atomic<float>* fuzzOn {};     std::atomic<float>* fuzz {};
        std::atomic<float>* fuzzTone {};   std::atomic<float>* fuzzGate {};    std::atomic<float>* fuzzVoice {};
        std::atomic<float>* fuzzScoop {};  std::atomic<float>* fuzzGlare {};   std::atomic<float>* fuzzBlend {};   std::atomic<float>* fuzzSag {};
        std::atomic<float>* fuzzCircuit {}; std::atomic<float>* fuzzHowl {};
        std::atomic<float>* flowOn {};     std::atomic<float>* flowHard {};    std::atomic<float>* flowSync {};
        std::atomic<float>* flowAmount {}; std::atomic<float>* flowSpeed {};   std::atomic<float>* flowDiv {};
        std::atomic<float>* wgSteps {};    std::array<std::atomic<float>*, 16> wgLevels {};
        std::atomic<float>* hnOn {};       std::atomic<float>* hnSustain {};   std::atomic<float>* hnAttack {};
        std::atomic<float>* hnBlend {};    std::atomic<float>* hnLevel {};     std::atomic<float>* hnLimit {};
        std::atomic<float>* output {};      std::atomic<float>* input {};      std::atomic<float>* bypass {};

        std::atomic<float>* geqOn {};      std::atomic<float>* geqLevel {};
        std::array<std::atomic<float>*, swarm::GraphicEq::numBands> geqBands {};
        std::atomic<float>* peqOn {};      std::atomic<float>* peqHpFreq {};   std::atomic<float>* peqLpFreq {};
        std::atomic<float>* peqLowFreq {}; std::atomic<float>* peqLowGain {};  std::atomic<float>* peqHighFreq {}; std::atomic<float>* peqHighGain {};
        std::array<std::atomic<float>*, ParamIDs::peqMaxBells> peqBellOn {}, peqBellFreq {}, peqBellGain {}, peqBellQ {};
        std::atomic<float>* revOn {};      std::atomic<float>* revType {};     std::atomic<float>* revMix {};
        std::atomic<float>* revDecay {};   std::atomic<float>* revSize {};     std::atomic<float>* revPreDelay {};
        std::atomic<float>* revTone {};    std::atomic<float>* revLowCut {};   std::atomic<float>* revMod {};     std::atomic<float>* revDuck {};
        std::atomic<float>* revFreeze {};
        std::atomic<float>* revRelease {}; std::atomic<float>* revTrails {}; std::atomic<float>* dlRelease {}; std::atomic<float>* dlTrails {};
        std::atomic<float>* outFreezeRelease {};
        std::atomic<float>* shSync {}; std::atomic<float>* shRiseDiv {}; std::atomic<float>* shFallDiv {};
        std::atomic<float>* shGrit {}; std::atomic<float>* shCrush {};
        std::array<std::atomic<float>*, 16> trNotes {};
        std::atomic<float>* hvScale {}; std::atomic<float>* hvGrit {}; std::atomic<float>* hvCrush {};
        std::array<std::atomic<float>*, 16> trSlides {};
        std::atomic<float>* hvQueen {}; std::atomic<float>* hvSpiral {};
        std::atomic<float> *atOn {}, *atRun {}, *atSteps {}, *atDiv {}, *atSync {}, *atTempo {};
        std::array<std::atomic<float>*, 16> atStep {};
        std::atomic<float>* outLoop {}; std::atomic<float>* venomLoop {}; std::atomic<float>* stingLoop {};
        std::atomic<float>* revEarly {};   std::atomic<float>* revDiffusion {}; std::atomic<float>* revBass {};
        std::atomic<float>* revWidth {};   std::atomic<float>* revShimmer {};   std::atomic<float>* revShimmerPitch {};
        std::atomic<float>* dlOn {};       std::atomic<float>* dlMode {};       std::atomic<float>* dlTime {};      std::atomic<float>* dlSync {};
        std::atomic<float>* dlDiv {};      std::atomic<float>* dlFeedback {};   std::atomic<float>* dlMix {};       std::atomic<float>* dlLowCut {};
        std::atomic<float>* dlHighCut {};  std::atomic<float>* dlMod {};        std::atomic<float>* dlModRate {};   std::atomic<float>* dlStereo {};
        std::atomic<float>* dlDrive {};    std::atomic<float>* dlDiffuse {};    std::atomic<float>* dlDuck {};      std::atomic<float>* dlHold {};
        std::atomic<float>* venomDlHold {}; std::atomic<float>* stingDlHold {};
        // stomps: STING and the targets of VENOM / STING
        std::atomic<float>* stingHold {};  std::atomic<float>* stingShiftA {};  std::atomic<float>* stingShiftB {};
        std::array<std::atomic<float>*, Chain::numBlocks> venomBlock {}, stingBlock {};
        std::atomic<float>* venomFreeze {}; std::atomic<float>* stingFreeze {};
        std::atomic<float>* fuzzCrush {}; std::atomic<float>* swarmRing {};
        std::atomic<float>* inGate {}; std::atomic<float>* outStopRise {};
        std::atomic<float>* outFreeze {}; std::atomic<float>* outStop {}; std::atomic<float>* outStopTime {};
        std::atomic<float>* venomOutFreeze {}; std::atomic<float>* stingOutFreeze {}; std::atomic<float>* venomOutStop {}; std::atomic<float>* stingOutStop {};
        std::atomic<float>* ampOn {};      std::atomic<float>* ampChannel {};  std::atomic<float>* ampGain {};
        std::atomic<float>* ampBass {};    std::atomic<float>* ampMid {};      std::atomic<float>* ampTreble {};   std::atomic<float>* ampPresence {};
        std::atomic<float>* ampDepth {};   std::atomic<float>* ampMaster {};   std::atomic<float>* ampGate {};     std::atomic<float>* ampLevel {};
        std::atomic<float>* namInput {};   std::atomic<float>* namBass {};     std::atomic<float>* namMid {};      std::atomic<float>* namTreble {};
        std::atomic<float>* namPresence {}; std::atomic<float>* namDepth {};   std::atomic<float>* namOutput {};
        std::atomic<float>* namLite {};
        std::atomic<float>* drvOn {};      std::atomic<float>* drvVolume {};   std::atomic<float>* drvDrive {};    std::atomic<float>* drvBright {};
        std::atomic<float>* drvAttack {};  std::atomic<float>* drvGate {};
        std::atomic<float>* drvNam {};     std::atomic<float>* drvNamInput {}; std::atomic<float>* drvNamOutput {}; std::atomic<float>* drvNamLite {};
        std::atomic<float>* drvCharacter {};
        std::atomic<float>* cabOn {};      std::atomic<float>* cabType {};     std::atomic<float>* cabMic {};      std::atomic<float>* cabDist {};
        std::atomic<float>* cabLowCut {};  std::atomic<float>* cabHighCut {};  std::atomic<float>* cabLevel {};
        std::atomic<float>* cabIrMix {};   std::atomic<float>* cabIrInvB {};
        std::atomic<float>* cabIrLevel {};
        // DUAL RIG: each rig's amp and cabinet (ParamIDs::ampIdsFor / cabIdsFor), the mixer
        struct AmpPtrs { std::atomic<float> *channel {}, *gain {}, *bass {}, *mid {}, *treble {}, *presence {}, *depth {}, *master {}, *gate {}, *level {},
                         *namInput {}, *namBass {}, *namMid {}, *namTreble {}, *namPresence {}, *namDepth {}, *namOutput {}, *namLite {}; };
        struct CabPtrs { std::atomic<float> *type {}, *mic {}, *dist {}, *lowCut {}, *highCut {}, *level {}, *irLevel {}, *irMix {}, *irInvB {}; };
        std::array<AmpPtrs, 2> amp;
        /** [rig][channel 0..2][gain, bass, mid, treble, presence, depth, master] */
        std::array<std::array<std::array<std::atomic<float>*, 7>, 3>, 2> ampKnobs {};
        std::array<CabPtrs, 2> cab;
        std::atomic<float>* rigDual {};  std::array<std::atomic<float>*, 2> rigLevel {}, rigPan {};  std::atomic<float>* rigBDouble {};
        std::array<std::atomic<float>*, Chain::numBlocks> chainSlots {}, chainLanes {};
        std::array<std::atomic<float>*, Chain::maxSplits> parMix {};
    } p;

    /** Per-block state shared by the chain blocks. */
    struct BlockContext
    {
        double bpm = 120.0;
        std::optional<double> ppq;
        bool magicHeld = false, stingHeld = false, oct1Held = false, oct2Held = false;
        bool venom = false;                                 // HIVE's self-oscillation (a stomp with HIVE = On)
        bool bypassed = false;                              // the plug-in is bypassed: the chain gets silence, its tails ring on
        std::array<int, Chain::numBlocks> force {};         // per block: +1 engaged / -1 disengaged by a stomp, 0 = its own power
        int freezeForce = 0, outFreezeForce = 0, outStopForce = 0, hauntHoldForce = 0, wingsHoldForce = 0, swarmDeepForce = 0;
        bool engaged (int block, bool power) const noexcept { return force[(size_t) block] > 0 || (force[(size_t) block] == 0 && power); }
    };

    void processChainBlock (int block, const BlockContext&, float* const* audio, int numChannels, int numSamples) noexcept;
    void processShift (const BlockContext&, float* const* audio, int numChannels, int numSamples) noexcept;
    void processHive (const BlockContext&, float* const* audio, int numChannels, int numSamples) noexcept;
    void processSmoke (const BlockContext&, float* const* audio, int numChannels, int numSamples) noexcept;
    void processWings (const BlockContext&, float* const* audio, int numChannels, int numSamples) noexcept;

    juce::AudioParameterBool* bypassParam = nullptr;

    // The blocks (each once; the order comes from the chain slot parameters)
    FuzzStage          fuzzStage;
    ShiftBlock         shift;         // footswitch shifter
    HiveBlock          hive;          // VOICES + TRAILS
    ModEngine          swarmEngine;
    FlowGate           flow;
    HoneyBlock         honey;         // sustainer / compressor
    swarm::GraphicEq    comb;
    swarm::ParametricEq carve;
    ReverbStage        crypt;
    HauntBlock         haunt;         // delay
    AmpBlock           amp;
    AmpBlock           ampR;          // STEREO: the right channel's amp (the same capture / circuit)
    juce::AudioBuffer<float> ampRBuffer;
    CabBlock cabB;                       // rig B's cabinet
    std::vector<float> dualMixBuf;       // the DUAL fade per sample of the block (AMP writes it, the mixer reads it)
    juce::AudioBuffer<float> rigScratch; // rig A's second channel while DUAL runs
    std::array<juce::SmoothedValue<float>, 2> rigGain, rigPanSm;
    bool rigCabFollows = false, rigPairPending = false;
    /** DUAL: rig A (left) and rig B (right) into the stereo mix - LEVEL and PAN per rig, faded in with dualMix. */
    void processRigMixer (float* left, float* right, int numSamples) noexcept;
    /** Whether an AMP's DUAL pair is finished by a CAB later in the same run of blocks (same lane). */
    static bool cabFollowsAmp (const Chain::Plan&) noexcept;
    DoubleTracker doubler;   // DUAL: rig B's side as a second take
    juce::SmoothedValue<float> dualMix;   // DUAL RIG: 0 = one rig, 1 = rig A and rig B
    /** The amp / cabinet settings of a rig from its parameters (rig 0 = A, 1 = B). */
    AmpBlock::Settings ampSettingsFor (int rig, bool on) const noexcept;
    CabBlock::Settings cabSettingsFor (int rig, bool on) const noexcept;
    int ampRWarmUp = 0;
    bool ampRWarming = false;
    CabBlock           cab;
    DriveBlock         wasp;

    Chain::Layout activeLayout { Chain::defaultOrder(), {} };
    juce::SmoothedValue<float> chainFade;   // dips the chain output while the order / routing changes
    std::array<juce::SmoothedValue<float>, Chain::maxSplits> parMixSmoothed;
    juce::AudioBuffer<float> pathBBuffer;   // parallel path B
    // Parallel paths are latency-aligned: the path without SMOKE is delayed by SMOKE's latency.
    // per split: path A delayed by the latency of path B's blocks and vice versa, so every path takes as
    // long as the blocks in series would, and the plug-in's latency never depends on the layout
    std::array<std::array<juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None>, 2>, Chain::maxSplits> pathAlign;
    std::array<std::array<int, 2>, Chain::maxSplits> pathAlignSamples {};
    int blockLatency (int block) const noexcept;
    void applyPathAlignment() noexcept;

    SpectrumTap spectrumTap;
    juce::File reverbIRFile;
    juce::String reverbIRDescription;
    std::vector<float> reverbIREnvelope;
    double reverbIRSeconds = 0.0;
    juce::CriticalSection irInfoLock;
    std::array<juce::File, numNamSlots> namFile;
    std::array<juce::File, 4> cabIRFile;
    std::array<juce::String, numNamSlots> namDescription;
    std::array<juce::String, 4> cabIRDescription;
    std::atomic<int> uiRig { 0 };
    static const char* namKey (int slot) noexcept   { static const char* k[] { "namModel", "pedalNam", "namModelB" }; return k[juce::jlimit (0, 2, slot)]; }
    static const char* cabIrKey (int slot) noexcept { static const char* k[] { "cabIR", "cabIR2", "cabBIR", "cabBIR2" }; return k[juce::jlimit (0, 3, slot)]; }
    // Files a restored session refers to that could not be loaded (another machine, an unplugged drive...):
    // kept, so the next save still refers to them. Keys: reverbIR, namModel, pedalNam, cabIR, cabIR2 (irInfoLock).
    std::map<juce::String, juce::String> missingFiles;
    void restoreFileReference (const juce::String& key, const juce::String& path);
    /** The path a session / preset / undo step refers to: the loaded file, or the missing one it keeps. */
    juce::String fileReference (const juce::String& key) const;
    static const juce::StringArray& fileKeys();   // reverbIR, the NAM slots, the CAB IRs - in this order
    juce::int64 cabModelKey = -1;   // type / mic / distance (and the second mic) the modelled cabinet IR was built for
    double cabModelRate = 0.0;
    juce::int64 cabModelKeyB = -1;
    double cabModelRateB = 0.0;
    juce::CriticalSection cabModelLock;

    juce::dsp::DelayLine<float, juce::dsp::DelayLineInterpolationTypes::None> dryDelay { 1 };
    juce::AudioBuffer<float> dryBuffer;
    std::vector<float> inputGainTrack;     // per-sample INPUT gain of the current block
    std::vector<float> bypassTrack;        // per-sample bypass amount of the current block (1 = bypassed)
    juce::SmoothedValue<float> inputGainSmoothed, outputGainSmoothed, bypassSmoothed;
    juce::SmoothedValue<float> trailsGain; // bypassed: 1 while CRYPT / HAUNT still ring (the chain carries their tails), then 0

    double currentSampleRate = 44100.0;
    int maxBlockSize = 512;
    FootswitchPattern autoPattern;   // AUTO

    /** The host's tempo and song position. */
    struct Transport
    {
        double bpm = 120.0;
        bool hasTempo = false;
        std::optional<double> ppq;     // while it plays
    };
    /** ...`offset` samples into the present block. */
    Transport readTransport (int offset) const;
    FootswitchPattern::Settings readPattern (const Transport&) const;
    void processSlice (juce::AudioBuffer<float>&, const Transport&);

    Meters meters;
    std::atomic<float> uiScale { 1.0f };
    std::atomic<float> uiInputPeak { 0.0f };
    std::atomic<float> carveListenHz { 0.0f }, carveListenQ { 1.0f };
    std::unique_ptr<UndoHistory> undo;   // after the preset manager: it captures and restores through it
    std::atomic<bool> uiMini { false }, uiCompact { false };
    std::atomic<bool> uiValues { false };
    std::atomic<int> uiPage { -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwarmnessAudioProcessor)
};
