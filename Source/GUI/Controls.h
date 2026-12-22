#pragma once

#include "../DSP/DSPUtils.h"
#include <functional>
#include <map>

#include "Theme.h"
#include "../Preset/PresetManager.h"
#include <array>
#include <vector>

//==============================================================================
/** MIDI learn: controls carry the ID of their parameter; right-clicking one opens the MIDI menu. */
namespace MidiLearnable
{
    inline const juce::Identifier property { "midiParam" };
    inline void tag (juce::Component& c, const juce::String& paramID) { c.getProperties().set (property, paramID); }
    inline juce::String paramOf (const juce::Component& c) { return c.getProperties()[property].toString(); }
}

/** A slider that leaves the right mouse button to the MIDI menu. */
struct RightClickSafeSlider : public juce::Slider
{
    // (the press decides: Ctrl pressed or let go halfway must not leave the slider held)
    void mouseDown (const juce::MouseEvent& e) override  { held = ! e.mods.isPopupMenu(); if (held) juce::Slider::mouseDown (e); }
    void mouseDrag (const juce::MouseEvent& e) override  { if (held) juce::Slider::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override    { if (std::exchange (held, false)) juce::Slider::mouseUp (e); }
private:
    bool held = false;
};

/** Toggle buttons: the right mouse button opens the MIDI menu instead of switching. */
#define SWARM_RIGHT_CLICK_SAFE_BUTTON \
    void mouseDown (const juce::MouseEvent& e) override { rightClickSafeHeld = ! e.mods.isPopupMenu(); if (rightClickSafeHeld) juce::ToggleButton::mouseDown (e); } \
    void mouseUp (const juce::MouseEvent& e) override   { if (std::exchange (rightClickSafeHeld, false)) juce::ToggleButton::mouseUp (e); } \
    bool rightClickSafeHeld = false;

//==============================================================================
/** Rotary knob with caption above and live value readout below. */
class Knob : public juce::Component,
             public juce::TooltipClient
{
public:
    /** The knob's help is its slider's tooltip (help mode finds it from the caption too). */
    juce::String getTooltip() override { return slider.getTooltip(); }
    Knob (const juce::String& caption, bool bipolar = false);

    juce::Slider& getSlider() noexcept { return slider; }
    /** Changes the caption (a knob that does something else in another mode). */
    void setCaption (const juce::String& c) { if (c != caption) { caption = c; repaint(); } }
    void attach (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& tooltip);

    /** Optional value snapping while dragging (e.g. PITCH to whole semitones when SNAP is on). */
    void setSnap (std::function<double (double)> fn) { slider.snapper = std::move (fn); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;     // click the value to type an exact number
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }

    /** The value readout is shown while the mouse is over the knob (or always, a user setting). */
    static inline bool alwaysShowValues = false;
    /** This knob always shows its value (an EQ frequency you need to read while you turn it). */
    void setAlwaysShowValue (bool b) { alwaysShowValue = b; repaint(); }
    /** On a light plate (the AMP's cream / gold panels) the caption, value and scale are lettered in ink. */
    void setOnLight (bool b);
    bool isOnLight() const noexcept { return onLight; }

private:
    struct SnappingSlider : public RightClickSafeSlider
    {
        std::function<double (double)> snapper;
        double snapValue (double v, DragMode) override { return snapper != nullptr ? snapper (v) : v; }
    };

    void showValueEditor();
    void closeValueEditor();

    juce::String caption;
    bool alwaysShowValue = false, onLight = false;
    SnappingSlider slider;
    std::unique_ptr<juce::TextEditor> valueEditor;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Knob)
};

//==============================================================================
/** Vertical studio-style fader with caption and value readout. */
class Fader : public juce::Component,
              public juce::TooltipClient
{
public:
    juce::String getTooltip() override { return slider.getTooltip(); }
    Fader (const juce::String& caption, bool bipolar = false);

    juce::Slider& getSlider() noexcept { return slider; }
    /** Narrow faders: smaller lettering, value without the unit. */
    void setCompact (bool shouldBeCompact) { compact = shouldBeCompact; repaint(); }
    void attach (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& tooltip);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::String caption;
    RightClickSafeSlider slider;
    bool compact = false;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Fader)
};

//==============================================================================
/** A block's on / off: the hex LED in front of its title - lit = on, glowing faintly = off but engaged
    right now (a stomp or a footswitch has it), dark = off. */
class PowerButton : public juce::ToggleButton
{
public:
    PowerButton();
    void paintButton (juce::Graphics&, bool isMouseOver, bool isDown) override;
    /** Engaged by something else (VENOM / STING, a SHIFT footswitch) while its own switch may be off. */
    void setEngaged (bool e) { if (e != engaged) { engaged = e; repaint(); } }
    SWARM_RIGHT_CLICK_SAFE_BUTTON
private:
    bool engaged = false;
};

//==============================================================================
/** Small labelled pill toggle with an LED dot (e.g. DEEP, HARD, SYNC). */
class PillToggle : public juce::ToggleButton
{
public:
    explicit PillToggle (const juce::String& label);
    void paintButton (juce::Graphics&, bool isMouseOver, bool isDown) override;
    SWARM_RIGHT_CLICK_SAFE_BUTTON
};

//==============================================================================
/** LOOP's button: pressed = the parameter on (the looper times taps, double taps and holds), and what the looper is
    doing - REC (red, the seconds), PLAY, DUB, STOP - with where the loop is along its bottom. */
class LoopButton : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    explicit LoopButton (juce::RangedAudioParameter& param);
    /** From the editor's timer: OutputLooper::State (0 empty, 1 rec, 2 play, 3 overdub, 4 stopped), 0..1, seconds. */
    void show (int state, float position, float seconds);
    int shownState() const noexcept { return state; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::RangedAudioParameter& param;
    int state = 0;
    float position = 0.0f, seconds = 0.0f;
    bool down = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoopButton)
};

//==============================================================================
/** A pill showing a choice parameter as CAPTION  VALUE v; a click opens a menu of the choices (HIVE: SCALE, QUEEN). */
class ChoicePill : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    ChoicePill (juce::RangedAudioParameter& param, juce::String caption, juce::StringArray labels);

    int getSelectedIndex() const noexcept { return selected; }
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { hover = false; repaint(); }

private:
    juce::String caption;
    juce::StringArray labels;
    int selected = 0;
    bool hover = false;
    std::unique_ptr<juce::ParameterAttachment> attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ChoicePill)
};

//==============================================================================
/** Segmented selector bound to a choice parameter (octave, quality...). */
class SegmentedChoice : public juce::Component,
                        public juce::SettableTooltipClient
{
public:
    SegmentedChoice (juce::RangedAudioParameter& param, juce::StringArray labels);
    /** Free-standing variant (no parameter): onSelect is called when the user clicks a segment. */
    explicit SegmentedChoice (juce::StringArray labels);

    void setSelectedIndex (int index);
    int getSelectedIndex() const noexcept { return selected; }
    /** Segments drawn faint (CARVE: bands not added yet); they can still be clicked. */
    void setDimmed (std::vector<bool> faint);
    std::function<void (int)> onSelect;
    /** The parameter value each segment stands for (labels in the same order), when the selector shows
        the choices in another order than the parameter lists them. */
    void setValueOrder (std::vector<int> valuesPerSegment);
    /** Follows another choice parameter from now on (the same choices: rig A's channel / rig B's). */
    void bind (juce::RangedAudioParameter& param);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

protected:
    int indexAt (juce::Point<float>) const;

    int valueForSegment (int seg) const noexcept { return seg >= 0 && seg < (int) segmentValues.size() ? segmentValues[(size_t) seg] : seg; }
    int segmentForValue (int value) const noexcept
    {
        for (size_t k = 0; k < segmentValues.size(); ++k)
            if (segmentValues[k] == value)
                return (int) k;
        return value;
    }

    juce::StringArray labels;
    std::vector<int> segmentValues;
    int selected = 0, hovered = -1;
    std::unique_ptr<juce::ParameterAttachment> attachment;
    std::vector<bool> dimmed;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SegmentedChoice)
};

//==============================================================================
/**
 * TRAILS step pattern editor - a pattern tremolo for the repeats.
 *  - drag up / down over the bars: LEVEL of each repeat (paint across steps), double-click = on / off
 *  - click the symbol under a bar: its MOVE (hold, up, down, random, reverse); right-click = menu
 *  - header: STEPS - / + (pattern length) and FILL (ready-made patterns)
 */
class StepGrid : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    /** Which parameters the grid edits: TRAILS (levels + moves) or WINGS (levels only). */
    struct Spec
    {
        const char* stepsId = nullptr;
        const char* const* levelIds = nullptr;
        const char* const* moveIds = nullptr;                       // nullptr = no MOVE row
        const char* const* noteIds = nullptr;                       // HIVE: a NOTE per step (nullptr = none)
        const char* const* slideIds = nullptr;                      // HIVE: a SLIDE per step (nullptr = none)
        const juce::StringArray* moveNames = nullptr;               // the MOVE choices (nullptr: HIVE's moves)
        std::function<void (juce::Graphics&, int, juce::Rectangle<float>)> drawMove;   // a MOVE's symbol (nullptr: HIVE's)
        std::function<bool (juce::AudioProcessorValueTreeState&)> movesShown;   // the MOVE row only sometimes (nullptr: always)
        const juce::StringArray* fillNames = nullptr;
        std::function<swarm::StepPattern (int)> makeFill;
        std::function<void (std::map<juce::String, float>&, int)> writeFill;
        juce::String tooltip;
        const char* hardId = nullptr;    // WINGS: HARD edges (off = the steps ease into each other)
        bool drawsModulation = false;    // WINGS: the line the steps make, over them
    };
    static Spec trails();
    static Spec wings();

    StepGrid (juce::AudioProcessorValueTreeState&, Spec);

    /** From the editor timer: repaints when a step value or the playing step changed. */
    void refresh (int playingStep);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    static constexpr int kSteps = 16;
    juce::Rectangle<float> headerArea() const;
    juce::Rectangle<float> barsArea() const;
    juce::Rectangle<float> movesArea() const;
    juce::Rectangle<float> minusArea() const;
    juce::Rectangle<float> plusArea() const;
    juce::Rectangle<float> fillArea() const;
    int stepAt (float x) const;
    float levelAt (float y) const;

    float level (int step) const;
    int move (int step) const;
    int note (int step) const;        // the step's NOTE (swarm::StepPattern::noNote = none)
    bool slide (int step) const;      // the step glides into its repeat
    int numSteps() const;
    void setParam (const char* id, float value, bool gesture = true);
    /** Many steps in one edit (one undo step). */
    void setParams (const std::map<juce::String, float>& values);
    void paintLevel (int step, float value);
    void endPainting();
    void showMoveMenu (int step);
    void showFillMenu();
    void applyFill (int fill);

    juce::AudioProcessorValueTreeState& state;
    const Spec spec;
    bool hasMoves;
    bool movesNow() const { return spec.moveIds != nullptr && (spec.movesShown == nullptr || spec.movesShown (state)); }
    const juce::StringArray& moveNames() const;
    std::array<float, kSteps> shownLevel {};
    std::array<int, kSteps> shownMove {}, shownNote {};
    std::array<bool, kSteps> shownSlide {};
    int shownSteps = -1, shownPlaying = -2;
    bool shownHard = true;
public:
    juce::Rectangle<float> barsAreaForTests() const { return barsArea(); }
private:
    std::vector<juce::RangedAudioParameter*> painting;   // params inside a gesture while dragging
    int lastPaintStep = -1;
    float lastPaintLevel = 0.0f;
    int clickedStep = -1;            // the first click of a double one paints the step: what it was before that
    float levelBeforeClick = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StepGrid)
};

//==============================================================================
/** Scene buttons A..D of the current preset (left-click = select, right-click = menu). */
class SceneBar : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    SceneBar();
    std::function<int()> getCurrent;
    std::function<bool (int)> isUsed;
    std::function<void (int)> onSelect, onRightClick;
    std::function<juce::String (int)> describeMidi;   // e.g. "CC 30" (shown under the letter)
    std::function<juce::String (int)> nameFor;        // the scene's name ("VERSE"), empty = just its letter
    std::function<void (int)> onRename;               // double-click

    void refresh();   // from the editor timer
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { if (hovered != -1) { hovered = -1; repaint(); } }
    juce::Rectangle<float> buttonArea (int scene) const;

private:
    static constexpr int kScenes = 4;
    int shownCurrent = -1, hovered = -1;
    std::array<bool, kScenes> shownUsed {};
    std::array<juce::String, kScenes> shownNames;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SceneBar)
};

//==============================================================================
/**
 * Metal stomp switch bound to a boolean parameter: LED on top, caption below.
 * Momentary switches are "on" only while held (mouse down .. mouse up); latching ones toggle.
 */
class Footswitch : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    Footswitch (juce::RangedAudioParameter& param, const juce::String& caption, juce::Colour ledColour,
                bool ledShowsInverse, std::function<bool()> isMomentary);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    /** Changes the printed caption (e.g. the SHIFT interval). */
    void setCaption (const juce::String& c) { if (c != caption) { caption = c; repaint(); } }

    /** Lights the LED although the parameter is off (e.g. engaged through a LINK switch). */
    void setLitExternally (bool shouldBeLit);

    /** Pulsing ring while waiting for a MIDI message to learn. */
    void setLearning (bool isLearning);

private:
    juce::String caption;
    juce::Colour ledColour;
    bool inverse = false, value = false, pressed = false, holding = false, externallyLit = false, learning = false;
    std::function<bool()> momentary;
    juce::ParameterAttachment attachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Footswitch)
};

//==============================================================================
/** Miniature toggle switch (bat lever) with a tiny caption, e.g. the LINK switches. */
/** UNDO / REDO: an inked cap with a curved arrow (left = undo, right = redo). */
class ArrowButton : public juce::Button
{
public:
    explicit ArrowButton (bool redoArrow) : juce::Button (redoArrow ? "REDO" : "UNDO"), redo (redoArrow)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }
    void paintButton (juce::Graphics&, bool isMouseOver, bool isDown) override;
private:
    bool redo;
};

//==============================================================================
class MiniSwitch : public juce::ToggleButton
{
public:
    explicit MiniSwitch (const juce::String& caption);
    void paintButton (juce::Graphics&, bool isMouseOver, bool isDown) override;
    SWARM_RIGHT_CLICK_SAFE_BUTTON
};

//==============================================================================
//==============================================================================
/** Stereo horizontal peak meter with hold. */
class LevelMeter : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    explicit LevelMeter (const juce::String& caption);

    /** Linear peak levels since the last update. */
    void update (float left, float right);
    void paint (juce::Graphics&) override;

    /** Highlights a recommended level range (e.g. where the input should peak). */
    void setTargetZone (float minDb, float maxDb) { zoneMin = minDb; zoneMax = maxDb; repaint(); }
    /** The output limiter's gain reduction (dB): a LIM lamp while it works. */
    void setLimiting (float gainReductionDb);
    /** The caption over the bars, lettered like a knob's (the deck): the bars sit on the centre line of a knob's
        dial beside it (caption 18 px, then a 64 px body). Otherwise the caption is at the left of the bars. */
    void setCaptionAbove (bool b) { if (b != captionAbove) { captionAbove = b; repaint(); } }

private:
    juce::String caption;
    bool captionAbove = false;
    float zoneMin = 0.0f, zoneMax = 0.0f, limiting = 0.0f;
    std::array<float, 2> level {}, hold {};
    std::array<int, 2> holdTicks {};
};

//==============================================================================
/** Scrolling display of the live transposition in semitones. */
class PitchScope : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    PitchScope();

    /** One frame: the main voice, and the STACK voice while it sounds. */
    void push (float semitones, bool active, bool stackOn = false, float stackSemitones = 0.0f);
    void paint (juce::Graphics&) override;

private:
    std::vector<float> history, stackHistory;   // stack: NaN = silent
    int writeIndex = 0;
    bool active = true, primed = false, stackNow = false;
    float current = 0.0f, currentStack = 0.0f;
};

//==============================================================================
/**
 * Header preset bar: < [name] > SAVE ...  (the name opens the browser).
 * The arrows browse the bank of the current preset: factory or user (saving switches to USER).
 */
class PresetBar : public juce::Component
{
public:
    explicit PresetBar (PresetManager&);

    void refresh();
    void resized() override;
    void paint (juce::Graphics&) override;

    /** Extra items for the "..." menu (view settings), added by the editor. */
    std::function<void (juce::PopupMenu&)> extraMenuItems;

private:
    void showActionsMenu();
    void saveAs();
    void confirmDelete();
    void importPreset();
    void exportPreset();

    void showBrowser();

    PresetManager& presets;
    bool userBank = false;
    juce::TextButton prevButton { "<" }, nextButton { ">" }, nameButton, saveButton { "SAVE" }, menuButton { "..." };
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String shownName;
    bool shownDirty = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBar)
};

