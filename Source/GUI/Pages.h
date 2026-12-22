#pragma once

#include "GraphGeometry.h"

#include "Controls.h"
#include "PageLayout.h"
#include "RigBar.h"
#include "../PluginProcessor.h"

//==============================================================================
/**
 * Frequency response display (20 Hz .. 20 kHz, log). Optionally with a live spectrum
 * analyser behind the curve and draggable band nodes bound to parameters.
 */
class EqGraph : public juce::Component,
                public juce::SettableTooltipClient
{
public:
    struct Node
    {
        juce::String label;
        const char* freqId = nullptr;
        const char* gainId = nullptr;   // nullptr: the node only moves sideways (cuts)
        const char* qId = nullptr;      // mouse wheel
        const char* onId = nullptr;     // a band that can be added and removed: hidden while off
    };

    EqGraph (juce::AudioProcessorValueTreeState&, float dbRange);

    std::function<float (double freq)> response;                 // whole curve (dB)
    std::function<float (int node, double freq)> nodeResponse;   // one band (dB), optional
    std::vector<Node> nodes;
    /** Bands drawn as comb cells on the curve without being draggable (COMB: its faders do the editing). */
    std::vector<double> markerFreqs;

    void setAnalyser (SpectrumTap* tap, std::function<double()> sampleRate);
    void setSelectedNode (int index);
    int getSelectedNode() const noexcept { return selected; }
    std::function<void (int)> onNodeSelected;
    /** A double-click on the curve away from the nodes: add a band there. */
    std::function<void (double freq, float db)> onAddAt;
    /** The node's menu (right-click or a long press) asks to remove its band. */
    std::function<void (int node)> onRemove;
    /** LISTEN: the node being dragged (-1 = none), when listening is armed or Alt is held. */
    std::function<void (int node)> onListen;
    void setListenArmed (bool armed) noexcept { listenArmed = armed; }
    bool isNodeShown (int index) const;

    /** From the editor timer: analyser frames and parameter changes. */
    void tick();

    void paint (juce::Graphics&) override;
    void resized() override { invalidateGrid(); }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    float xForFreq (double f) const noexcept;
    double freqForX (float x) const noexcept;
    float yForDb (float db) const noexcept;
    float dbForY (float y) const noexcept;
    /** 1: a response of db is filled as a boost (honey), -1 as a cut (umber), 0 not at all. */
    static int fillSplitForTests (float db) noexcept { return std::abs (db) < 0.05f ? 0 : (db > 0.0f ? 1 : -1); }
    float xForFreqForTests (double f) const noexcept { return xForFreq (f); }
    float yForDbForTests (float db) const noexcept { return yForDb (db); }
    bool isNodeShownForTests (int index) const { return isNodeShown (index); }
    juce::Point<float> nodePositionForTests (int index) const { return nodePosition (index); }
    int menuRequestsForTests() const noexcept { return menuRequests; }

private:
    juce::Point<float> nodePosition (int index) const;
    int nodeAt (juce::Point<float>) const;
    float paramValue (const char* id) const;
    void setParamValue (const char* id, float value);
    void invalidateGrid() { grid = {}; dots = {}; }
    juce::Image dots;          // the halftone over the filled areas, made once per size
    juce::Rectangle<float> plotArea() const { return getLocalBounds().toFloat().reduced (1.0f); }

    juce::AudioProcessorValueTreeState& state;
    float dbRange;
    int selected = -1, hovered = -1, dragging = -1;
    bool listenArmed = false, listening = false;
    int menuRequests = 0;
    juce::Image grid;
    void showNodeMenu (int node);

    // analyser
    SpectrumTap* tap = nullptr;
    std::function<double()> getSampleRate;
    static constexpr int fftOrder = 12, fftSize = 1 << fftOrder;
    juce::dsp::FFT fft { fftOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann };
    std::vector<float> ring = std::vector<float> ((size_t) fftSize, 0.0f), fftData = std::vector<float> ((size_t) fftSize * 2, 0.0f);
    std::vector<float> spectrum = std::vector<float> ((size_t) fftSize / 2, -120.0f), pullBuffer = std::vector<float> (8192, 0.0f);
    int ringPos = 0;
    bool haveSpectrum = false;

    std::vector<float> lastParamValues;
};

//==============================================================================
/** COMB (graphic EQ) and CARVE (parametric EQ). */
class EqPage : public juce::Component
{
public:
    explicit EqPage (SwarmnessAudioProcessor&);
    ~EqPage() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void tick();
    /** 0 = COMB, 1 = CARVE: each has the whole page. */
    void setView (int view);

    /** CARVE: the first free bell, put at freq / db and picked for the knobs (one undo step); false = all eight in use. */
    bool addBandAt (double freq, float db);
    /** CARVE: bell (0..7) taken off the curve (its settings are kept for when it comes back). */
    void removeBand (int bell);
    /** CARVE's LISTEN switch: dragging a node plays only its band. */
    void setListen (bool on);
    EqGraph& getCarveGraph() noexcept { return carveGraph; }
    int getSelectedBandForTests() const noexcept { return selectedBand; }

private:
    void selectBand (int band);   // 0 = LOW shelf, 1..8 = bells, 9 = HIGH shelf
    void listenTo (int node);     // a graph node (-1 = stop)
    void addBand (int bell, double freq, float db, float q);

    SwarmnessAudioProcessor& processor;
    juce::AudioProcessorValueTreeState& state;
    juce::Rectangle<float> combArea, carveArea;
    bool combOn = false, carveOn = false;
    PageLayout::StripDecor carveDecor;

    PowerButton combPower, carvePower;
    BlockTitle combTitle, carveTitle;
    EqGraph combGraph, carveGraph;
    std::vector<std::unique_ptr<Fader>> combFaders;

    SegmentedChoice bandSelector { { "LOW", "1", "2", "3", "4", "5", "6", "7", "8", "HIGH" } };
    PillToggle listenToggle { "LISTEN" };
    Knob lowCutKnob { "LOW CUT" }, highCutKnob { "HIGH CUT" };
    Knob lowFreqKnob { "FREQ" }, lowGainKnob { "GAIN", true }, highFreqKnob { "FREQ" }, highGainKnob { "GAIN", true };
    std::array<Knob, 8> bellFreqKnobs { Knob { "FREQ" }, Knob { "FREQ" }, Knob { "FREQ" }, Knob { "FREQ" },
                                        Knob { "FREQ" }, Knob { "FREQ" }, Knob { "FREQ" }, Knob { "FREQ" } };
    std::array<Knob, 8> bellGainKnobs { Knob { "GAIN", true }, Knob { "GAIN", true }, Knob { "GAIN", true }, Knob { "GAIN", true },
                                        Knob { "GAIN", true }, Knob { "GAIN", true }, Knob { "GAIN", true }, Knob { "GAIN", true } };
    std::array<Knob, 8> bellQKnobs { Knob { "Q" }, Knob { "Q" }, Knob { "Q" }, Knob { "Q" }, Knob { "Q" }, Knob { "Q" }, Knob { "Q" }, Knob { "Q" } };
    int selectedBand = 2, view = -1;

    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>> buttonAttachments;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EqPage)
};

//==============================================================================
/** Picture of the reverb: pre-delay gap, build-up and decay (or the loaded IR), glowing with the live tail. */
class TailView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    explicit TailView (SwarmnessAudioProcessor&);
    void tick (float wetLevel, bool on);
    void paint (juce::Graphics&) override;
    int repaintsForTests() const noexcept { return repaints; }

private:
    SwarmnessAudioProcessor& processor;
    float glow = 0.0f;
    juce::Image picture;      // everything but the live layer, drawn when the settings, the size or the scale change
    juce::String pictureKey, tickKey;
    int repaints = 0;
    juce::String settingsKey() const;   // every setting the picture shows
    PluckClock clock;         // the cursor runs along the tail from the last pluck
    float cursorT = 1.0e9f, plotX = 0.0f, pxPerS = 1.0f, spanS = 1.0f;
    juce::Rectangle<float> plotArea;
    std::vector<juce::Point<float>> tailTop;   // the tail's upper edge, left to right
};

/** CRYPT reverb page: the tail across the page, SPACE (or the IR) in the box beside it. */
class ReverbPage : public EffectPage,
                   public juce::FileDragAndDropTarget
{
public:
    explicit ReverbPage (SwarmnessAudioProcessor&);
    ~ReverbPage() override { releaseAttachments(); }
    void tick() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragHover = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void layoutPage() override;
    void paintPage (juce::Graphics&) override;
    void load (const juce::File&);
    void chooseFile();

    juce::Rectangle<float> irArea;
    bool irMode = false, dragHover = false;
    juce::String irDescription, message;
    int messageTicks = 0;

    SegmentedChoice typeSelector, shimmerInterval;
    PillToggle freezeToggle { "FREEZE" }, trailsToggle { "TRAILS" };
    TailView tail;
    juce::TextButton loadButton { "LOAD IR" }, clearButton { "CLEAR" };
    Knob mixKnob { "MIX" }, decayKnob { "DECAY" }, sizeKnob { "SIZE" }, preDelayKnob { "PRE-DELAY" };
    Knob toneKnob { "TONE" }, lowCutKnob { "LOW CUT" }, modKnob { "MOD" }, duckKnob { "DUCK" };
    Knob widthKnob { "WIDTH" }, earlyKnob { "EARLY" }, diffusionKnob { "DIFFUSION" }, bassKnob { "LOW DECAY" }, shimmerKnob { "SHIMMER" };
    Knob releaseKnob { "RELEASE" };
    int shownType = -1;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ReverbPage)
};

//==============================================================================
/** HAUNT: the repeats on a time line (left / right lanes for PING-PONG and DUAL), with the live level. */
class EchoView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    explicit EchoView (SwarmnessAudioProcessor&);
    void tick (float wetLevel, bool on);
    void paint (juce::Graphics&) override;
    int repaintsForTests() const noexcept { return repaints; }

private:
    SwarmnessAudioProcessor& processor;
    float glow = 0.0f;
    juce::Image picture;      // everything but the live layer, drawn when the settings, the size or the scale change
    juce::String pictureKey, tickKey;
    int repaints = 0;
    juce::String settingsKey() const;   // every setting the picture shows
    PluckClock clock;         // the cursor runs along the repeats from the last pluck; each flashes as it passes
    float cursorT = 1.0e9f, plotX = 0.0f, pxPerS = 1.0f, spanS = 1.0f;
    juce::Rectangle<float> plotArea;
    struct Lit { float t; juce::Path shape; juce::Point<float> peak; };
    std::vector<Lit> lit;
};

/** HAUNT delay page: the repeats across the page, the TIME readout (SYNC, TAP) in the box beside them. */
class DelayPage : public EffectPage
{
public:
    explicit DelayPage (SwarmnessAudioProcessor&);
    ~DelayPage() override { releaseAttachments(); }
    void tick() override;

private:
    void layoutPage() override;
    void paintPage (juce::Graphics&) override;
    void tap();
    void setParam (const char* id, float value);

    juce::Rectangle<float> timeBox;
    SegmentedChoice modeSelector, stereoSelector;
    PillToggle holdToggle { "HOLD" }, syncToggle { "SYNC" }, trailsToggle { "TRAILS" };
    juce::TextButton tapButton { "TAP" };
    EchoView echoes;
    Knob timeKnob { "TIME" }, divKnob { "TIME" };
    Knob feedbackKnob { "FEEDBACK" }, mixKnob { "MIX" }, lowCutKnob { "LOW CUT" }, highCutKnob { "HIGH CUT" };
    Knob modKnob { "MOD" }, rateKnob { "RATE" }, driveKnob { "DRIVE" }, diffuseKnob { "DIFFUSE" }, duckKnob { "DUCK" };
    Knob releaseKnob { "RELEASE" };
    std::vector<double> tapTimes;
    float shownMs = -1.0f;
    bool shownSync = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DelayPage)
};

//==============================================================================
/** SWARM: the LFO drawn for both sides with a dot running on it; ROTARY shows the horn turning. */
class LfoView : public juce::Component,
                public juce::SettableTooltipClient
{
public:
    explicit LfoView (SwarmnessAudioProcessor&);
    void tick (bool active);
    void paint (juce::Graphics&) override;

private:
    SwarmnessAudioProcessor& processor;
    float phase = 0.0f, hornAngle = 0.0f;
    double lastTime = 0.0;
    bool on = false;
};

/** SWARM modulation page: the LFO across the page, its WAVE and SYNC in the box beside it. */
class ModPage : public EffectPage
{
public:
    explicit ModPage (SwarmnessAudioProcessor&);
    ~ModPage() override { releaseAttachments(); }
    void tick() override;

private:
    void layoutPage() override;
    void paintPage (juce::Graphics&) override;

    juce::Rectangle<float> lfoBox;
    int shownMode = -1;
    SegmentedChoice modeSelector, waveSelector;
    PillToggle deepToggle { "DEEP" }, syncToggle { "SYNC" };
    LfoView lfo;
    Knob rateKnob { "RATE" }, divKnob { "RATE" };
    Knob depthKnob { "DEPTH" }, manualKnob { "MANUAL" }, feedbackKnob { "FEEDBACK" }, widthKnob { "WIDTH" }, mixKnob { "MIX" }, ringKnob { "RING" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ModPage)
};

//==============================================================================
/** CAB: the cabinet types as small drawings (1x12, 2x12, 4x12 BRIT, 4x12 MOD) and IR; the chosen one framed in the rig's colour. */
class CabPicker : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    CabPicker();
    void bind (juce::RangedAudioParameter&);
    void setColour (juce::Colour c) { if (c != colour) { colour = c; repaint(); } }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hovered = -1; repaint(); }

private:
    juce::Rectangle<float> cell (int i) const;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    int selected = 0, hovered = -1;
    juce::Colour colour { 0xffff8a0a };
};

/** CAB: the speaker seen from the front - drag the mic from the dust cap (the centre) to the edge of the cone: MIC.
    The other rig's mic (DUAL) shows faint. */
class SpeakerFace : public juce::Component,
                    public juce::SettableTooltipClient
{
public:
    SpeakerFace();
    void bind (juce::RangedAudioParameter& mine, juce::RangedAudioParameter* other, juce::Colour mineColour, juce::Colour otherColour);
    float getMic() const noexcept { return mic; }
    void setOtherShown (bool b) { if (b != showOther) { showOther = b; repaint(); } }
    /** The rig's amp output now: the dust cap glows and a ring runs out over the cone. */
    void setPulse (float level)
    {
        const float l = std::isfinite (level) ? juce::jlimit (0.0f, 1.0f, level) : 0.0f;
        pulse = juce::jmax (l, pulse * 0.82f);
        if (std::abs (pulse - shownPulse) > 0.01f)
        {
            shownPulse = pulse;
            repaint();
        }
    }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    bool held = false;
    juce::Point<float> centre() const;
    float radius() const;
    float micFrom (juce::Point<float>) const;
    std::unique_ptr<juce::ParameterAttachment> attachment, otherAttachment;
    juce::RangedAudioParameter* param = nullptr;
    float mic = 0.0f, otherMic = 0.0f;
    float pulse = 0.0f, shownPulse = 0.0f;
    bool showOther = false;
    juce::Colour colour { 0xffff8a0a }, otherColour { 0xffb05cff };
};

/** CAB: how far the mic stands - a rail from the grille (bottom) back into the room (top), in cm. */
class DistanceRail : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    DistanceRail();
    void bind (juce::RangedAudioParameter& mine, juce::RangedAudioParameter* other, juce::Colour mineColour, juce::Colour otherColour);
    void setOtherShown (bool b) { if (b != showOther) { showOther = b; repaint(); } }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    bool held = false;
    float yFor (float v) const;
    float valueAt (float y) const;
    std::unique_ptr<juce::ParameterAttachment> attachment, otherAttachment;
    float dist = 0.0f, otherDist = 0.0f;
    bool showOther = false;
    juce::Colour colour { 0xffff8a0a }, otherColour { 0xffb05cff };
};

/** CAB IR: the blend of IR 1 and IR 2 as a crossfader (the IR MIX parameter; double-click = the middle). */
class Crossfader : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    Crossfader();
    void bind (juce::RangedAudioParameter&);
    void setColour (juce::Colour c) { if (c != colour) { colour = c; repaint(); } }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    bool held = false;
    juce::Rectangle<float> track() const;
    float valueAt (float x) const;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    juce::RangedAudioParameter* param = nullptr;
    float value = 50.0f;
    juce::Colour colour { 0xffff8a0a };
};

/** CAB page: the rig's cabinet - a modelled one (the speaker, the mic, the distance, the response) or its two IRs. */
class CabPage : public EffectPage,
                public juce::FileDragAndDropTarget
{
public:
    explicit CabPage (SwarmnessAudioProcessor&);
    void tick() override;
    /** The rig the page edits (0 = A, 1 = B). */
    void setRig (int rig);
    SpeakerFace& getSpeakerFace() noexcept { return face; }

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override { dropCard = -1; repaint(); }
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    struct CardUi
    {
        juce::TextButton load { "LOAD" }, tone { "TONE3000" }, clear { "CLEAR" }, prev { "<" }, next { ">" };
    };
    void layoutPage() override;
    void paintPage (juce::Graphics&) override;
    int slotFor (int card) const noexcept { return rig * 2 + card; }
    juce::Colour rigColour() const noexcept { return rig == 1 ? Theme::Colours::venom : Theme::Colours::accent; }
    void loadIr (const juce::File&, int card);
    void choose (int card);
    void drawResponse (juce::Graphics&, juce::Rectangle<float>) const;
    void drawCard (juce::Graphics&, int card) const;

    juce::Rectangle<float> graphArea, columnArea;
    std::array<juce::Rectangle<float>, 2> cardArea;
    int rig = 0;

    RigBar rigBar;
    CabPicker picker;
    SpeakerFace face;
    DistanceRail rail;
    Crossfader crossfader;
    PillToggle invToggle { "INV 2" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> invAttachment;
    std::array<CardUi, 2> cards;
    Knob lowCutKnob { "LOW CUT" }, highCutKnob { "HIGH CUT" }, levelKnob { "LEVEL" }, irLevelKnob { "IR LEVEL" };
    std::unique_ptr<juce::FileChooser> chooser;

    bool irMode = false, dual = false, shownOn = false;
    int type = -1, otherType = -1, dropCard = -1;
    std::array<float, 6> shownValues {};
    std::array<juce::String, 4> descriptions;
    std::array<std::vector<float>, 4> responses;
    std::array<juce::String, 2> messages;
    juce::String toneStatus;
    int messageTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CabPage)
};

//==============================================================================
/** AMP: the channels as cards - VELVET, BRIT, STEEL (each with its tone stack's curve at the rig's BASS / MID / TREBLE) and NAM
    (picked: the capture's card). The picked one is framed in the rig's colour and glows with what the amp plays. */
class ChannelCards : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    ChannelCards();
    void bind (juce::RangedAudioParameter& channel);
    void setRigColour (juce::Colour);
    /** A channel's BASS / MID / TREBLE (0..1): its card draws its tone stack there. */
    void setTone (int channel, float bass, float mid, float treble);
    std::array<float, 3> toneOf (int channel) const { return tones[(size_t) juce::jlimit (0, 2, channel)]; }
    void setGlow (float level);
    void setActive (bool);
    /** The channel shown as picked (from the page's tick: the parameter's value as the audio thread left it). */
    void setSelected (int channel) { if (channel != selected) { selected = channel; repaint(); } }
    /** The capture's name and its second line (a message, the download status...) on the NAM card. */
    void setNamText (const juce::String& name, const juce::String& line, juce::Colour lineColour, bool dragHover);
    /** The NAM card's lower part, where the page puts LOAD / TONE3000 / CLEAR / < > / LITE (when NAM is picked). */
    juce::Rectangle<int> namButtonArea() const;
    int getSelected() const noexcept { return selected; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { if (hovered != -1) { hovered = -1; repaint(); } }

private:
    juce::Rectangle<float> cardBounds (int i) const;
    int cardAt (juce::Point<float>) const;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    int selected = 1, hovered = -1;
    juce::Colour colour { 0xffff8a0a };
    std::array<std::array<float, 3>, 3> tones { { { 0.5f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f } } };
    float glow = 0.0f;
    bool active = true, namDrag = false;
    juce::String namName, namLine;
    juce::Colour namLineColour;

    /** The covers with their scrims and halftone, lit and muted, at the size and scale last drawn. */
    void updateCover (int card, juce::Rectangle<int> size, float scale);
    std::array<juce::Image, 4> coverLit, coverMuted;
    std::array<juce::String, 4> coverKey;   // each card's size (the picked NAM card is wider) and scale
public:
    bool coverCacheValidForTests() const { return coverKey[0].isNotEmpty() && coverLit[0].isValid() && coverMuted[3].isValid(); }
};

/** AMP page: the rig bar, the channel cards and the plate (IN GATE | PREAMP | TONE | POWER AMP | OUT LEVEL). */
class AmpCabSection : public EffectPage,
                      public juce::FileDragAndDropTarget
{
public:
    explicit AmpCabSection (SwarmnessAudioProcessor&);
    void tick() override;
    /** The rig the knobs edit (0 = A, 1 = B): every control is re-attached to that rig's parameters. */
    void setRig (int rig);
    Knob& getGainKnob() noexcept { return gainKnob; }
    const ChannelCards& getChannelCards() const noexcept { return channelCards; }

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; channel = -2; }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; channel = -2; }
    void filesDropped (const juce::StringArray&, int x, int y) override;

private:
    void layoutPage() override;
    void paintPage (juce::Graphics&) override;
    void loadNam (const juce::File&);
    void choose();
    void setChoice (const char* id, int index);
    void attachChannelKnobs (int channel);
    int namSlot() const noexcept { return rig == 1 ? SwarmnessAudioProcessor::namAmpB : SwarmnessAudioProcessor::namAmpA; }
    juce::Colour rigColour() const noexcept { return rig == 1 ? Theme::Colours::venom : Theme::Colours::accent; }

    juce::Rectangle<float> plateArea;
    std::array<float, 6> sectionX {};   // the plate's section edges: IN | PREAMP | TONE | POWER AMP | OUT
    int rig = 0;

    RigBar rigBar;
    ChannelCards channelCards;
    Knob gainKnob { "GAIN" }, bassKnob { "BASS" }, midKnob { "MID" }, trebleKnob { "TREBLE" };
    Knob presenceKnob { "PRESENCE" }, depthKnob { "DEPTH" }, masterKnob { "MASTER" }, gateKnob { "GATE" }, levelKnob { "LEVEL", true };
    Knob namInputKnob { "INPUT" }, namBassKnob { "BASS" }, namMidKnob { "MID" }, namTrebleKnob { "TREBLE" };
    Knob namPresenceKnob { "PRESENCE" }, namDepthKnob { "DEPTH" }, namOutputKnob { "OUTPUT" };
    juce::TextButton loadNamButton { "LOAD .NAM" }, toneButton { "TONE3000" }, clearNamButton { "CLEAR" };
    juce::TextButton namPrev { "<" }, namNext { ">" };
    PillToggle namLiteToggle { "LITE" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> liteAttachment;
    juce::String toneStatus;   // TONE3000 progress for the AMP

    std::unique_ptr<juce::FileChooser> chooser;

    bool namMode = false, dragOver = false;
    int channel = -1, knobsChannel = -1;
    float glow = 0.0f;
    juce::String namDescription, message;
    int messageTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AmpCabSection)
};

//==============================================================================
/**
 * WASP (overdrive): VOLUME / DRIVE / BRIGHT / ATTACK / GATE, with the pedal's frequency response
 * and its clipping curve drawn live. NAM mode runs a pedal capture (.nam) instead: INPUT / OUTPUT /
 * GATE and the capture card (load, TONE3000, < >, LITE for A2).
 */
class WaspSection : public EffectPage,
                    public juce::FileDragAndDropTarget
{
public:
    explicit WaspSection (SwarmnessAudioProcessor&);
    ~WaspSection() override { releaseAttachments(); }
    void tick() override;
    const DriveBlock::Settings& shownForTests() const noexcept { return shown; }   // what the pictures were last drawn for

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { dragOver = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { dragOver = false; repaint(); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    void layoutPage() override;
    void paintPage (juce::Graphics&) override;
    DriveBlock::Settings current() const;
    void loadNam (const juce::File&);
    void updateVisibility();

    juce::Rectangle<float> responseArea, clipArea, cardArea;
    SegmentedChoice modeSelector, characterSelector;
    Knob volumeKnob { "VOLUME" }, driveKnob { "DRIVE" }, brightKnob { "BRIGHT" }, attackKnob { "ATTACK" }, gateKnob { "GATE" };
    Knob namInputKnob { "INPUT" }, namOutputKnob { "OUTPUT" };
    juce::TextButton loadButton { "LOAD .NAM" }, toneButton { "TONE3000" }, clearButton { "CLEAR" }, prevButton { "<" }, nextButton { ">" };
    PillToggle liteToggle { "LITE" };
    std::unique_ptr<juce::FileChooser> chooser;
    DriveBlock::Settings shown;
    bool shownValid = false, namMode = false, dragOver = false;
    float liveLevel = 0.0f;   // the input now: a dot on the clipping curve
    juce::String description, message, toneStatus;
    int messageTicks = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WaspSection)
};
