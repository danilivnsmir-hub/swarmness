#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "GUI/SwarmLookAndFeel.h"
#include "GUI/Controls.h"
#include "GUI/ChainStrip.h"
#include "GUI/Pages.h"
#include "GUI/EffectPages.h"
#include "GUI/TunerOverlay.h"
#include "GUI/AutoPanel.h"
#include "GUI/HelpOverlay.h"
#include "GUI/MascotBrain.h"

/** All controls laid out at a fixed base resolution; the editor scales it as a whole. */
class MainPanel : public juce::Component
{
public:
    static constexpr int baseWidth  = 1100;
    static constexpr int baseHeight = 636;   // full view: the chain, ONE block's page, scenes, footswitches
    static constexpr int miniHeight = 312;   // PLAY: the chain and the deck (scenes + footswitches) for playing live
    /** Where a block's page goes (full view): between the chain and the deck. */
    static juce::Rectangle<int> pageBounds() noexcept { return { 16, 154, baseWidth - 32, 322 }; }

    /** The compact window (phones, small screens): one row on top, then PLAY (scenes, stomps) or EDIT (the chain and a page). */
    static constexpr int compactWidth = 844, compactHeight = 390;

    int getBaseWidth() const noexcept  { return compact ? compactWidth : baseWidth; }
    int getBaseHeight() const noexcept { return compact ? compactHeight : (mini ? miniHeight : baseHeight); }
    bool isMini() const noexcept { return mini; }
    /** PLAY (no page) or the full view; in the compact window: the PLAY or the EDIT tab. */
    void setMini (bool shouldBeMini);
    bool isCompact() const noexcept { return compact; }
    void setCompact (bool shouldBeCompact);
    std::function<void()> onModeChanged;   // the editor resizes

    explicit MainPanel (SwarmnessAudioProcessor&);

    ~MainPanel() override;

    void resized() override;
    void tick();   // called by the editor's timer

    /** One page per block, in the default chain order; AMP and CAB share the RIG page (they are tuned together).
        A click on a chain tile opens its page. */
    enum Page { honeyPage = 0, smokePage, shiftPage, hivePage, waspPage, rigPage, swarmPage, wingsPage, combPage, carvePage, cryptPage, hauntPage, cabPage, numPages };
    void showPage (int page);
    void renameScene (int scene);
    static int pageForBlock (int block);
    static bool pageShowsBlock (int page, int block) { return pageForBlock (block) == page; }

private:
    /** Static artwork, cached as an image so animated controls repaint cheaply. */
    struct Backdrop : juce::Component
    {
        std::function<void (juce::Graphics&)> painter;
        void paint (juce::Graphics& g) override { if (painter) painter (g); }
    };

    void paintBackdrop (juce::Graphics&);

    using APVTS = juce::AudioProcessorValueTreeState;

    void attachButton (juce::Component& parent, juce::Button&, const juce::String& id, const juce::String& tooltip);
    bool paramOn (const char* id) const;
    bool footswitchesMomentary() const;

    // MIDI learn: right-click any control (or a chain tile) for its menu
    void mouseDown (const juce::MouseEvent&) override;
    void showMidiMenu (const juce::String& paramID, juce::Component* target, int value = -1, int block = -1);
    /** The right-click menu of a control (MIDI learn, block settings, the FREEZE / STOP times). */
    juce::PopupMenu midiMenu (const juce::String& paramID, int value = -1, int block = -1);
    void addStompWiring (juce::PopupMenu&, bool venom);
    juce::Component* findLearnable (const juce::String& paramID);
    juce::Rectangle<float> logoArea() const;
public:
    /** Tests: the control MIDI learn would point at for a parameter (nullptr = none showing). */
    juce::Component* findLearnableForTests (const juce::String& paramID) { return findLearnable (paramID); }
    /** Tests: a control's right-click menu. */
    juce::PopupMenu midiMenuForTests (const juce::String& paramID) { return midiMenu (paramID); }
    /** Tests: the size / scale / mode the cached wall was drawn for. */
    juce::String backdropCacheKeyForTests() const { return backdropKey; }
    /** Tests: where the mascot is (empty when hidden) and what it shows. */
    juce::Rectangle<float> mascotBoundsForTests() const { return mascot.isVisible() ? mascot.getBounds().toFloat() : juce::Rectangle<float>(); }
    /** Tests: where the logo is drawn (empty in the compact window). */
    juce::Rectangle<float> logoBoundsForTests() const { return compact ? juce::Rectangle<float>() : logoArea(); }
    MascotBrain::Look mascotLookForTests() const { return mascot.look; }
private:
    struct LearnMarker : juce::Component
    {
        float phase = 0.0f;
        void paint (juce::Graphics&) override;
    };
    LearnMarker learnMarker;

    /** The bee on the chain (on the deck in PLAY). Its pose follows the playing. */
    /** The bee on the chain (MascotBrain decides what it does; it flies past now and then). */
    struct Mascot : juce::Component
    {
        MascotBrain::Look look;
        void paint (juce::Graphics&) override;
    };
    Mascot mascot;
    MascotBrain mascotBrain { (int) juce::Time::getMillisecondCounter() };
    double mascotLastTick = 0.0;
    void updateMascot (float inputPeak, float limiterGr);

    SwarmnessAudioProcessor& processor;
    APVTS& state;

    juce::Image backdropCache;   // the wall at the scale it was last drawn at
    juce::String backdropKey;
    Backdrop backdrop;

    // Chain + pages: the blocks drawn by the panel itself live in a holder per page (full-panel coordinates);
    // WASP, AMP + CAB, COMB / CARVE, CRYPT and HAUNT are components of their own
    ChainStrip chainStrip;
    EqPage eqPage;          // COMB or CARVE, one at a time
    ReverbPage reverbPage;
    DelayPage delayPage;
    ModPage modPage;
    CabPage cabSection;
    WaspSection wasp;
    AmpCabSection ampCab;
    int currentPage = rigPage;
    juce::Rectangle<int> pageArea;

    // Header
    PresetBar presetBar;
    SegmentedChoice switchModeSelector;
    juce::TextButton infoButton { "?" }, miniButton { "PLAY" }, tunerButton { "TUNE" };
    ArrowButton undoButton { false }, redoButton { true };
    juce::String shownUndo, shownRedo;
public:
    /** Cmd/Ctrl+Z, Shift+Cmd/Ctrl+Z (and Cmd/Ctrl+Y): undo / redo. True when the key was one of them. */
    bool handleUndoKey (const juce::KeyPress&);
private:
    SceneBar sceneBar;
    SegmentedChoice playEditTabs { { "PLAY", "EDIT" } };
    bool mini = false, compact = false;
    void layoutCompact();
    void updateModeVisibility();

    HoneyPage honeyView;
    SmokePage smokeView;
    ShiftPage shiftView;
    HivePage hiveView;
    WingsPage wingsView;

    // Levels (footer, next to the meters)
    Knob inputKnob { "INPUT", true }, volumeKnob { "VOLUME", true }, inGateKnob { "GATE" };

    // Footswitches
    Footswitch oct1Switch, oct2Switch, magicSwitch, stingSwitch, bypassSwitch;
    bool blockEngaged (int block) const;
    MiniSwitch link1Switch { "LINK" }, link2Switch { "LINK" };
    LevelMeter inMeter { "IN" }, outMeter { "OUT" };
    juce::TextButton learnButton { "LEARN" };
    PillToggle outFreezeToggle { "FREEZE" }, outStopToggle { "STOP" };
    LoopButton loopButton;

    HelpOverlay helpOverlay { *this };

    /** The licence: ACTIVATE / DEACTIVATE with a key, the trial countdown, the store link. */
    struct LicencePanel : public juce::Component
    {
        explicit LicencePanel (SwarmnessAudioProcessor&);
        void paint (juce::Graphics&) override;
        void resized() override;
        void mouseDown (const juce::MouseEvent& e) override { if (! card.contains (e.position)) setVisible (false); }
        void refresh();
        SwarmnessAudioProcessor& processor;
        juce::Rectangle<float> card;
        juce::TextEditor keyEditor;
        juce::TextButton activateButton { "ACTIVATE" }, deactivateButton { "DEACTIVATE" }, buyButton { "BUY A LICENCE" }, closeButton { "CLOSE" };
        juce::String status;
    };
    LicencePanel licencePanel;
    juce::TextButton licenceButton;   // bottom-left: TRIAL - n DAYS / TRIAL OVER - ACTIVATE
    void refreshLicence();
    TunerOverlay tunerOverlay;
    AutoPanel autoPanel;
    PillToggle autoButton { "AUTO" };   // lit = AUTO is on; a click opens its panel
    void placeAutoPanel();

    std::vector<std::unique_ptr<APVTS::ButtonAttachment>> buttonAttachments;

    // Section rectangles (base coordinates)
    juce::Rectangle<float> footswitchArea;
    int lastShiftA = 999, lastShiftB = 999;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainPanel)
};

//==============================================================================
class SwarmnessAudioProcessorEditor : public juce::AudioProcessorEditor,
                                      private juce::Timer
{
public:
    explicit SwarmnessAudioProcessorEditor (SwarmnessAudioProcessor&);
    ~SwarmnessAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override { return panel.handleUndoKey (key); }

    /** Pulls meter / preset / state updates from the processor (normally driven by the timer). */
    void refresh() { panel.tick(); }

private:
    void timerCallback() override { refresh(); }
    void applyMode (float scale);

    SwarmnessAudioProcessor& swarmProcessor;
    SwarmLookAndFeel lookAndFeel;
    MainPanel panel;
    juce::TooltipWindow tooltips { this, 700 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SwarmnessAudioProcessorEditor)
};
