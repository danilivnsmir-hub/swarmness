#include "AutoPanel.h"
#include "PageLayout.h"
#include "../PluginProcessor.h"

using namespace Theme;

namespace
{
    constexpr const char* rowNames[] { "SHIFT A", "SHIFT B", "VENOM", "STING" };
    constexpr float labelWidth = 84.0f, gridTop = 50.0f, gridHeight = 132.0f, side = 20.0f;
}

const std::vector<AutoPanel::Fill>& AutoPanel::fills()
{
    static const std::vector<Fill> all {
        { "Pulse",        { 1, 0, 1, 0, 1, 0, 1, 0 } },
        { "Offbeat",      { 0, 1, 0, 1, 0, 1, 0, 1 } },
        { "Gallop",       { 1, 0, 1, 1, 1, 0, 1, 1 } },
        { "A / B",        { 1, 0, 2, 0, 1, 0, 2, 0 } },
        { "Siren",        { 1, 2, 1, 2, 1, 2, 1, 2 } },
        { "Climb",        { 0, 0, 1, 1, 2, 2, 3, 3 } },
        { "Tumble",       { 1, 1, 2, 0, 1, 2, 0, 2 } },
        { "Last beat",    { 0, 0, 0, 0, 0, 0, 1, 2 } },
        { "Venom pulse",  { 4, 0, 4, 0, 4, 0, 4, 0 } },
        { "Venom drop",   { 0, 0, 0, 0, 0, 0, 4, 4 } },
        { "All four",     { 1, 0, 2, 0, 4, 0, 8, 0 } } };
    return all;
}

AutoPanel::AutoPanel (SwarmnessAudioProcessor& p)
    : processor (p), state (p.getAPVTS()),
      runSelector (*state.getParameter (ParamIDs::atRun), { "ALWAYS", "PICK", "HOLD" }),
      lengthSelector (*state.getParameter (ParamIDs::atDiv), "STEP", ParamChoices::divisions)
{
    setTooltip ("AUTO presses the footswitches for you: a row per switch, a column per step. Click or drag over the cells; steps next to "
                "each other are one long press. VENOM and STING do what they are wired to (their right-click menus)");
    PageLayout::attachToggle (state, power, ParamIDs::atOn, "AUTO on / off. Right-click: MIDI learn", *this, attachments);
    runSelector.setTooltip ("ALWAYS: the pattern runs all the time (with the host playing, along the bar). PICK: every pick starts it, and it plays once. "
                            "HOLD: it runs while you hold any footswitch, in place of that switch");
    addAndMakeVisible (runSelector);
    lengthSelector.setTooltip ("STEP: how long one step is");
    addAndMakeVisible (lengthSelector);
    PageLayout::attachToggle (state, syncToggle, ParamIDs::atSync, "SYNC: the host's tempo. Off, or where there is no host tempo (the app): TEMPO", *this, attachments);
    tempoKnob.attach (state, ParamIDs::atTempo, "TEMPO: the pattern's own tempo, with SYNC off or in the app");
    tempoKnob.setAlwaysShowValue (true);
    addAndMakeVisible (tempoKnob);
    fewerButton.setTooltip ("STEPS: a shorter pattern");
    moreButton.setTooltip ("STEPS: a longer pattern, up to 16");
    fillButton.setTooltip ("FILL: ready-made patterns");
    fewerButton.onClick = [this] { setNumSteps (numSteps() - 1); };
    moreButton.onClick = [this] { setNumSteps (numSteps() + 1); };
    fillButton.onClick = [this] { showFillMenu(); };
    closeButton.onClick = [this] { close(); };
    for (auto* b : { &closeButton, &fewerButton, &moreButton, &fillButton })
        addAndMakeVisible (b);
    setVisible (false);
}

AutoPanel::~AutoPanel()
{
    endPainting();
    attachments.clear();
}

void AutoPanel::open()
{
    setVisible (true);
    tick();
    toFront (false);
}

void AutoPanel::close()
{
    endPainting();
    setVisible (false);
}

int AutoPanel::numSteps() const { return juce::jlimit (1, kSteps, juce::roundToInt (state.getRawParameterValue (ParamIDs::atSteps)->load())); }
int AutoPanel::stepBits (int k) const { return juce::roundToInt (state.getRawParameterValue (ParamIDs::atStep[k])->load()); }

void AutoPanel::setNumSteps (int n)
{
    auto* p = state.getParameter (ParamIDs::atSteps);
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->convertTo0to1 ((float) juce::jlimit (1, kSteps, n)));
    p->endChangeGesture();
}

void AutoPanel::applySteps (const std::vector<int>& steps)
{
    // overlapping gestures: the undo history sees one edit
    std::vector<std::pair<juce::RangedAudioParameter*, float>> edits { { state.getParameter (ParamIDs::atSteps), (float) steps.size() } };
    for (int k = 0; k < kSteps; ++k)
        edits.push_back ({ state.getParameter (ParamIDs::atStep[k]), k < (int) steps.size() ? (float) steps[(size_t) k] : 0.0f });
    for (auto& [p, v] : edits) p->beginChangeGesture();
    for (auto& [p, v] : edits) p->setValueNotifyingHost (p->convertTo0to1 (v));
    for (auto& [p, v] : edits) p->endChangeGesture();
}

void AutoPanel::showFillMenu()
{
    juce::PopupMenu m;
    int id = 1;
    for (const auto& f : fills())
        m.addItem (id++, f.name);
    m.addSeparator();
    m.addItem (100, "Random");
    m.addItem (101, "Clear");
    juce::Component::SafePointer<AutoPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&fillButton), [safe] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r <= (int) fills().size())
        {
            safe->applySteps (fills()[(size_t) r - 1].steps);
            return;
        }
        std::vector<int> steps ((size_t) safe->numSteps(), 0);
        if (r == 100)
        {
            auto& rnd = juce::Random::getSystemRandom();
            for (auto& s : steps)   // about half the steps rest; mostly one switch at a time
                s = rnd.nextBool() ? 0 : (1 << rnd.nextInt (kRows)) | (rnd.nextInt (5) == 0 ? 1 << rnd.nextInt (kRows) : 0);
        }
        safe->applySteps (steps);
    });
}

void AutoPanel::tick()
{
    if (! isVisible() && shownSteps >= 0)
        return;
    const bool on = state.getRawParameterValue (ParamIDs::atOn)->load() > 0.5f;
    const int playing = on ? processor.getMeters().autoStep.load (std::memory_order_relaxed) : -1;
    bool changed = numSteps() != shownSteps || playing != shownPlaying;
    for (int k = 0; k < kSteps; ++k)
    {
        changed = changed || stepBits (k) != shownBits[(size_t) k];
        shownBits[(size_t) k] = stepBits (k);
    }
    shownSteps = numSteps();
    shownPlaying = playing;
    const float tempo = processor.getMeters().autoHostTempo.load (std::memory_order_relaxed) ? 0.35f : 1.0f;   // (the host's is used)
    if (tempoKnob.getAlpha() != tempo)
        tempoKnob.setAlpha (tempo);
    if (changed)
        repaint();
}

juce::Rectangle<float> AutoPanel::cellArea (int row, int step) const
{
    const float w = ((float) getWidth() - 2.0f * side - labelWidth) / (float) numSteps(), h = gridHeight / (float) kRows;
    return { side + labelWidth + w * (float) step, gridTop + h * (float) row, w, h };
}

bool AutoPanel::paintCell (juce::Point<float> at)
{
    const auto grid = cellArea (0, 0).getUnion (cellArea (kRows - 1, numSteps() - 1));
    if (! grid.contains (at))
        return false;
    const int step = juce::jlimit (0, numSteps() - 1, (int) ((at.x - grid.getX()) / grid.getWidth() * (float) numSteps()));
    const int row  = juce::jlimit (0, kRows - 1, (int) ((at.y - grid.getY()) / grid.getHeight() * (float) kRows));
    const int bits = stepBits (step);
    if (paintRow < 0)   // the first cell says whether this stroke presses or lets go; it stays in its row
    {
        paintRow = row;
        paintOn = (bits & (1 << row)) == 0;
    }
    const int bit = 1 << paintRow, wanted = paintOn ? bits | bit : bits & ~bit;
    if (wanted != bits)
    {
        auto* p = state.getParameter (ParamIDs::atStep[step]);
        if (std::find (painting.begin(), painting.end(), p) == painting.end())
        {
            p->beginChangeGesture();
            painting.push_back (p);
        }
        p->setValueNotifyingHost (p->convertTo0to1 ((float) wanted));
        tick();
    }
    return true;
}

void AutoPanel::endPainting()
{
    for (auto* p : painting)
        p->endChangeGesture();
    painting.clear();
    paintRow = -1;
}

void AutoPanel::mouseDown (const juce::MouseEvent& e)
{
    endPainting();
    if (! e.mods.isPopupMenu())
        paintCell (e.position);
}

void AutoPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (paintRow >= 0)
        paintCell (e.position.withY (cellArea (paintRow, 0).getCentreY()));
}

void AutoPanel::mouseUp (const juce::MouseEvent&) { endPainting(); }

void AutoPanel::resized()
{
    power.setBounds (16, 12, 24, 26);
    closeButton.setBounds (getWidth() - 20 - 76, 12, 76, 26);
    runSelector.setBounds (closeButton.getX() - 14 - 240, 12, 240, 26);
    const int y = 218;
    fewerButton.setBounds (76, y, 28, 28);
    moreButton.setBounds (138, y, 28, 28);
    fillButton.setBounds (186, y, 90, 28);
    lengthSelector.setBounds (296, y, 130, 28);
    syncToggle.setBounds (446, y + 2, 72, 24);
    tempoKnob.setBounds (536, 188, 84, 100);
}

void AutoPanel::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawPanel (g, r, 12.0f);
    const bool on = state.getRawParameterValue (ParamIDs::atOn)->load() > 0.5f;
    drawSectionTitle (g, { 44.0f, 12.0f, 120.0f, 26.0f }, "AUTO", on, false);
    g.setFont (font (12.5f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("presses the footswitches", juce::Rectangle<float> (122.0f, 12.0f, 240.0f, 26.0f), juce::Justification::centredLeft, false);

    const int n = numSteps();
    for (int row = 0; row < kRows; ++row)
    {
        const auto first = cellArea (row, 0);
        g.setFont (font (14.0f, true));
        g.setColour (Colours::textDim);
        g.drawText (rowNames[row], first.withX (side).withWidth (labelWidth - 8.0f), juce::Justification::centredLeft, false);
        const auto lit = row < 2 ? Colours::accent : row == 2 ? Colours::ledRed : Colours::accentBright;
        for (int k = 0; k < n; ++k)
        {
            const auto cell = cellArea (row, k).reduced (2.5f);
            const bool down = (stepBits (k) & (1 << row)) != 0, playing = k == shownPlaying;
            g.setColour (Colours::inset);
            g.fillRoundedRectangle (cell, 4.0f);
            if (down)
            {
                g.setColour (lit.withAlpha (playing ? 1.0f : 0.62f));
                g.fillRoundedRectangle (cell.reduced (2.0f), 3.0f);
                if (k > 0 && (stepBits (k - 1) & (1 << row)) != 0)   // one long press: joined to the step before
                    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (cell.getX() - 7.0f, cell.getY() + 6.0f, cell.getX() + 2.0f, cell.getBottom() - 6.0f));
            }
            else if (k % 4 == 0)
            {
                g.setColour (Colours::text.withAlpha (0.05f));
                g.fillRoundedRectangle (cell, 4.0f);
            }
            g.setColour (playing ? Colours::text.withAlpha (0.8f) : Colours::panelBorder);
            g.drawRoundedRectangle (cell, 4.0f, playing ? 1.6f : 1.0f);
        }
    }

    g.setFont (font (13.0f, true));
    g.setColour (Colours::textDim);
    g.drawText ("STEPS", juce::Rectangle<float> (side, 218.0f, 54.0f, 28.0f), juce::Justification::centredLeft, false);
    g.setColour (Colours::accentBright);
    g.drawText (juce::String (n), juce::Rectangle<float> (104.0f, 218.0f, 34.0f, 28.0f), juce::Justification::centred, false);
}
