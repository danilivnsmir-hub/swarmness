#include "Controls.h"
#include "GraphGeometry.h"
#include "Ink.h"
#include "../Parameters.h"
#include "../DSP/HiveBlock.h"   // the ready-made STEPS fills
#include "../DSP/FlowGate.h"

using namespace Theme;

//==============================================================================
StepGrid::Spec StepGrid::trails()
{
    Spec s;
    s.stepsId = ParamIDs::trSteps;
    s.levelIds = ParamIDs::trLevels;
    s.moveIds = ParamIDs::trMoves;
    s.noteIds = ParamIDs::trNotes;
    s.slideIds = ParamIDs::trSlides;
    s.fillNames = &ParamChoices::trailFills;
    s.makeFill = [] (int f) { return HiveBlock::makeFill (f); };
    s.writeFill = [] (std::map<juce::String, float>& v, int f) { PresetManager::writeTrailFill (v, f); };
    s.tooltip = "STEPS - a pattern for the repeats (like a pattern tremolo): every bar is one repeat after the note "
                "(the pattern restarts on each picked note, or follows the song with SYNC). "
                "Drag the bars = LEVEL of each repeat (0 = silent, the tail keeps running), double-click = on / off. "
                "Click the symbol below = MOVE: = hold, up / down by PITCH, ? random chord tone, < backwards, ||| stutter (a slice re-triggered); "
                "right-click = a NOTE: the repeat lands exactly there (+7, -12 ...), counted from the note - the repeats play a melody; "
                "and SLIDE (the little curve): the repeat glides into its pitch from the one before. "
                "STEPS -/+ = pattern length, FILL = ready-made patterns.";
    return s;
}

StepGrid::Spec StepGrid::wings()
{
    Spec s;
    s.stepsId = ParamIDs::wgSteps;
    s.hardId = ParamIDs::flowHard;
    s.drawsModulation = true;
    s.levelIds = ParamIDs::wgLevels;
    s.fillNames = &ParamChoices::wingFills;
    s.makeFill = [] (int f) { return FlowGate::makeFill (f); };
    s.writeFill = [] (std::map<juce::String, float>& v, int f) { PresetManager::writeWingFill (v, f); };
    s.moveIds = ParamIDs::wgActions;
    s.moveNames = &ParamChoices::wingActions;
    s.movesShown = [] (juce::AudioProcessorValueTreeState& st) { return juce::roundToInt (st.getRawParameterValue (ParamIDs::wgMode)->load()) == FlowGate::stutter; };
    s.drawMove = [] (juce::Graphics& g, int action, juce::Rectangle<float> sym)
    {
        juce::Path p;
        const float cx = sym.getCentreX(), cy = sym.getCentreY(), r = juce::jmin (sym.getWidth(), sym.getHeight()) * 0.5f;
        switch (action)
        {
            case FlowGate::actRepeat:
                for (int b = -1; b <= 1; ++b)
                    g.fillRect (juce::Rectangle<float> (cx + (float) b * r * 0.7f - 1.0f, cy - r, 2.0f, 2.0f * r));
                break;
            case FlowGate::actReverse: p.addTriangle (cx + r * 0.8f, cy - r, cx + r * 0.8f, cy + r, cx - r, cy); g.fillPath (p); break;
            case FlowGate::actHalf:    p.addTriangle (cx - r, cy - r * 0.8f, cx + r, cy - r * 0.8f, cx, cy + r); g.fillPath (p); break;
            case FlowGate::actStop:
                p.startNewSubPath (cx - r, cy - r);
                p.quadraticTo (cx + r * 0.2f, cy - r, cx + r, cy + r);
                g.strokePath (p, juce::PathStrokeType (2.0f));
                break;
            case FlowGate::actScatter:
                g.setFont (Theme::font (13.0f, true));
                g.drawText ("?", sym.expanded (3.0f), juce::Justification::centred, false);
                break;
            default: g.fillRect (juce::Rectangle<float> (cx - r, cy - 1.0f, 2.0f * r, 2.0f)); break;   // play
        }
    };
    s.tooltip = "STEPS - WINGS' pattern: one cycle (SPEED, or DIV of the tempo with SYNC) cut into steps, each with its own "
                "level. Drag the bars = level of each step, double-click = on / off. HARD holds every step (a gate), "
                "off = glides from step to step. STEPS -/+ = pattern length, FILL = ready-made patterns (Pulse = the plain on / off gate). "
                "STUTTER: click the symbol under a step = its ACTION: - play, ||| repeat the first SLICE, < the step before backwards, "
                "v an octave down at half speed, a tape stop, ? one of them at random.";
    return s;
}

StepGrid::StepGrid (juce::AudioProcessorValueTreeState& s, Spec sp) : state (s), spec (std::move (sp)), hasMoves (movesNow())
{
    setTooltip (spec.tooltip);
    setRepaintsOnMouseActivity (false);
}

float StepGrid::level (int step) const { return state.getRawParameterValue (spec.levelIds[step])->load() * 0.01f; }
int StepGrid::move (int step) const    { return hasMoves ? juce::roundToInt (state.getRawParameterValue (spec.moveIds[step])->load()) : 0; }
int StepGrid::note (int step) const
{
    return spec.noteIds != nullptr ? juce::roundToInt (state.getRawParameterValue (spec.noteIds[step])->load()) : swarm::StepPattern::noNote;
}

bool StepGrid::slide (int step) const
{
    return spec.slideIds != nullptr && state.getRawParameterValue (spec.slideIds[step])->load() > 0.5f;
}
const juce::StringArray& StepGrid::moveNames() const { return spec.moveNames != nullptr ? *spec.moveNames : ParamChoices::stepMoves; }
int StepGrid::numSteps() const         { return juce::jlimit (1, kSteps, juce::roundToInt (state.getRawParameterValue (spec.stepsId)->load())); }

void StepGrid::refresh (int playingStep)
{
    const bool hard = spec.hardId == nullptr || state.getRawParameterValue (spec.hardId)->load() > 0.5f;
    bool changed = numSteps() != shownSteps || playingStep != shownPlaying || movesNow() != hasMoves || hard != shownHard;
    shownHard = hard;
    hasMoves = movesNow();
    for (int k = 0; k < kSteps && ! changed; ++k)
        changed = std::abs (level (k) - shownLevel[(size_t) k]) > 1.0e-4f || move (k) != shownMove[(size_t) k] || note (k) != shownNote[(size_t) k]
               || slide (k) != shownSlide[(size_t) k];
    if (! changed)
        return;
    shownSteps = numSteps();
    shownPlaying = playingStep;
    for (int k = 0; k < kSteps; ++k)
    {
        shownLevel[(size_t) k] = level (k);
        shownMove[(size_t) k] = move (k);
        shownNote[(size_t) k] = note (k);
        shownSlide[(size_t) k] = slide (k);
    }
    repaint();
}

juce::Rectangle<float> StepGrid::headerArea() const { return getLocalBounds().toFloat().withHeight (20.0f); }
juce::Rectangle<float> StepGrid::movesArea() const  { return hasMoves ? getLocalBounds().toFloat().removeFromBottom (18.0f) : juce::Rectangle<float>(); }
juce::Rectangle<float> StepGrid::barsArea() const
{
    auto r = getLocalBounds().toFloat();
    r.removeFromTop (23.0f);
    r.removeFromBottom (hasMoves ? 19.0f : 1.0f);
    return r;
}
juce::Rectangle<float> StepGrid::minusArea() const { return { 50.0f, 1.0f, 18.0f, 18.0f }; }
juce::Rectangle<float> StepGrid::plusArea() const  { return { 92.0f, 1.0f, 18.0f, 18.0f }; }
juce::Rectangle<float> StepGrid::fillArea() const  { return headerArea().removeFromRight (74.0f).reduced (0.0f, 1.0f); }

int StepGrid::stepAt (float x) const
{
    return StepGraph::stepAt (barsArea(), numSteps(), x);
}

float StepGrid::levelAt (float y) const
{
    const auto b = barsArea();
    const float v = juce::jlimit (0.0f, 1.0f, (b.getBottom() - y) / b.getHeight());
    return v < 0.04f ? 0.0f : (v > 0.96f ? 1.0f : v);
}

void StepGrid::setParam (const char* id, float value, bool gesture)
{
    if (auto* p = state.getParameter (id))
    {
        if (gesture) p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        if (gesture) p->endChangeGesture();
    }
}

void StepGrid::setParams (const std::map<juce::String, float>& values)
{
    // overlapping gestures: the undo history sees one edit
    std::vector<std::pair<juce::RangedAudioParameter*, float>> edits;
    for (const auto& [id, v] : values)
        if (auto* p = state.getParameter (id))
            edits.push_back ({ p, v });
    for (auto& [p, v] : edits) p->beginChangeGesture();
    for (auto& [p, v] : edits) p->setValueNotifyingHost (p->convertTo0to1 (v));
    for (auto& [p, v] : edits) p->endChangeGesture();
}

void StepGrid::paintLevel (int step, float value)
{
    auto* p = state.getParameter (spec.levelIds[step]);
    if (p == nullptr)
        return;
    if (std::find (painting.begin(), painting.end(), p) == painting.end())
    {
        p->beginChangeGesture();
        painting.push_back (p);
    }
    p->setValueNotifyingHost (p->convertTo0to1 (value * 100.0f));
}

void StepGrid::endPainting()
{
    for (auto* p : painting)
        p->endChangeGesture();
    painting.clear();
    lastPaintStep = -1;
}

void StepGrid::mouseDown (const juce::MouseEvent& e)
{
    const auto pos = e.position;
    if (minusArea().contains (pos) || plusArea().contains (pos))
    {
        setParam (spec.stepsId, (float) juce::jlimit (1, kSteps, numSteps() + (plusArea().contains (pos) ? 1 : -1)));
        return;
    }
    if (fillArea().contains (pos))
    {
        showFillMenu();
        return;
    }
    const int step = stepAt (pos.x);
    if (hasMoves && movesArea().contains (pos))
    {
        if (e.mods.isPopupMenu())
            showMoveMenu (step);
        else
            setParam (spec.moveIds[step], (float) ((move (step) + 1) % moveNames().size()));
        return;
    }
    if (barsArea().expanded (0.0f, 3.0f).contains (pos))
    {
        if (e.mods.isPopupMenu())
        {
            if (hasMoves)
                showMoveMenu (step);
            return;
        }
        if (e.getNumberOfClicks() == 1)
        {
            clickedStep = step;
            levelBeforeClick = level (step);
        }
        lastPaintStep = step;
        lastPaintLevel = levelAt (pos.y);
        paintLevel (step, lastPaintLevel);
    }
}

void StepGrid::mouseDrag (const juce::MouseEvent& e)
{
    if (lastPaintStep < 0)
        return;
    // paint every step between the last one and here, so fast drags leave no gaps
    const int step = stepAt (e.position.x);
    const float value = levelAt (e.position.y);
    const int from = lastPaintStep, dir = step >= from ? 1 : -1;
    for (int k = from; ; k += dir)
    {
        const float t = step == from ? 1.0f : (float) (k - from) / (float) (step - from);
        paintLevel (k, lastPaintLevel + t * (value - lastPaintLevel));
        if (k == step) break;
    }
    lastPaintStep = step;
    lastPaintLevel = value;
}

void StepGrid::mouseUp (const juce::MouseEvent&) { endPainting(); }

void StepGrid::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! barsArea().contains (e.position) || e.mods.isPopupMenu())
        return;
    const int step = stepAt (e.position.x);
    endPainting();
    const float before = step == clickedStep ? levelBeforeClick : level (step);
    setParam (spec.levelIds[step], before > 0.01f ? 0.0f : 100.0f);
}

void StepGrid::showMoveMenu (int step)
{
    juce::PopupMenu m;
    m.addSectionHeader ("Step " + juce::String (step + 1));
    for (int i = 0; i < moveNames().size(); ++i)
        m.addItem (i + 1, moveNames()[i], true, move (step) == i);
    m.addSeparator();
    m.addItem (100, "Set all steps to this move");
    if (spec.noteIds != nullptr)
    {
        // NOTE: where the repeat lands, counted from the note the repeats start from
        const int now = note (step);
        juce::PopupMenu notes, more;
        notes.addItem (300, juce::String::fromUTF8 ("\xe2\x80\x94  none (the MOVE decides)"), true, now <= swarm::StepPattern::noNote);
        for (int v : { 24, 19, 12, 7, 5, 4, 3, 0, -5, -7, -12, -24 })
            notes.addItem (400 + v + 24, ParamChoices::intervalName (v), true, now == v);
        for (int v = 24; v >= -24; --v)
            more.addItem (400 + v + 24, ParamChoices::intervalName (v), true, now == v);
        notes.addSubMenu ("Any interval", more);
        notes.addSeparator();
        notes.addItem (301, "No NOTE on any step");
        m.addSubMenu ("NOTE: where this repeat lands" + juce::String (now > swarm::StepPattern::noNote ? "  (" + ParamChoices::intervalName (now) + ")" : ""), notes);
    }
    if (spec.slideIds != nullptr)
    {
        // SLIDE: the repeat glides into its pitch from the one before
        m.addItem (500, "SLIDE: glide into this repeat", true, slide (step));
        m.addItem (501, "No SLIDE on any step");
    }
    juce::Component::SafePointer<StepGrid> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe, step] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r == 100)
        {
            const int mv = safe->move (step);
            std::map<juce::String, float> all;
            for (int k = 0; k < kSteps; ++k)
                all[safe->spec.moveIds[k]] = (float) mv;
            safe->setParams (all);
            return;
        }
        if (r == 500)
        {
            safe->setParam (safe->spec.slideIds[step], safe->slide (step) ? 0.0f : 1.0f);
            return;
        }
        if (r == 501)
        {
            std::map<juce::String, float> all;
            for (int k = 0; k < kSteps; ++k)
                all[safe->spec.slideIds[k]] = 0.0f;
            safe->setParams (all);
            return;
        }
        if (r == 300 || r == 301)
        {
            std::map<juce::String, float> cleared;
            for (int k = 0; k < kSteps; ++k)
                if (r == 301 || k == step)
                    cleared[safe->spec.noteIds[k]] = (float) swarm::StepPattern::noNote;
            safe->setParams (cleared);
            return;
        }
        if (r >= 400)
        {
            safe->setParam (safe->spec.noteIds[step], (float) (r - 400 - 24));
            return;
        }
        safe->setParam (safe->spec.moveIds[step], (float) (r - 1));
    });
}

void StepGrid::showFillMenu()
{
    juce::PopupMenu m;
    m.addSectionHeader ("Ready-made patterns");
    for (int i = 0; i < spec.fillNames->size(); ++i)
        m.addItem (i + 1, (*spec.fillNames)[i]);
    m.addSeparator();
    m.addItem (200, "All steps on");
    m.addItem (201, "Every second step");
    m.addItem (202, "Random levels");
    juce::Component::SafePointer<StepGrid> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this), [safe] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        if (r <= safe->spec.fillNames->size())
        {
            safe->applyFill (r - 1);
            return;
        }
        juce::Random rnd;
        std::map<juce::String, float> levels;
        for (int k = 0; k < kSteps; ++k)
        {
            float v = 100.0f;
            if (r == 201) v = k % 2 == 0 ? 100.0f : 0.0f;
            if (r == 202) v = rnd.nextFloat() < 0.25f ? 0.0f : 30.0f + 70.0f * rnd.nextFloat();
            levels[safe->spec.levelIds[k]] = v;
        }
        safe->setParams (levels);
    });
}

void StepGrid::applyFill (int fill)
{
    PresetManager::ValueMap values;
    spec.writeFill (values, fill);
    setParams (values);
}

void StepGrid::paint (juce::Graphics& g)
{
    using namespace Theme;
    const int n = numSteps();

    // header: STEPS - n +      FILL
    g.setFont (font (13.0f, true));
    g.setColour (Colours::textDim);
    g.drawText ("STEPS", juce::Rectangle<float> (0.0f, 0.0f, 48.0f, 20.0f), juce::Justification::centredLeft, false);
    for (auto r : { minusArea(), plusArea() })
    {
        g.setColour (Colours::inset);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Colours::panelBorder);
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
    }
    g.setColour (Colours::text);
    g.drawText ("-", minusArea(), juce::Justification::centred, false);
    g.drawText ("+", plusArea(), juce::Justification::centred, false);
    g.setColour (Colours::accentBright);
    g.drawText (juce::String (n), juce::Rectangle<float> (68.0f, 0.0f, 24.0f, 20.0f), juce::Justification::centred, false);
    // the pattern's name when it is one of the ready-made fills, "Custom" once it has been edited
    juce::String fillName ("Custom");
    for (int f = 0; f < spec.fillNames->size(); ++f)
    {
        const auto pat = spec.makeFill (f);
        bool same = pat.numSteps == n;
        for (int k = 0; same && k < n; ++k)
            same = std::abs (pat.level[(size_t) k] - level (k)) < 0.005f && (! hasMoves || pat.move[(size_t) k] == move (k));
        if (same) { fillName = (*spec.fillNames)[f]; break; }
    }
    const auto fr = fillArea();
    g.setColour (Colours::inset);
    g.fillRoundedRectangle (fr, 3.0f);
    g.setColour (Colours::panelBorder);
    g.drawRoundedRectangle (fr, 3.0f, 1.0f);
    g.setColour (fillName == "Custom" ? Colours::textDim : Colours::text);
    g.setFont (font (12.0f, true));
    g.drawFittedText (fillName + "  v", fr.toNearestInt().reduced (3, 0), juce::Justification::centred, 1, 0.8f);
    g.setFont (font (13.0f, true));

    // the steps share the width: inked slots, a honey slab for each level, the playing one lit
    const auto bars = barsArea();
    for (int k = 0; k < n; ++k)
    {
        const auto cell = StepGraph::slot (bars, k, n).reduced (juce::jmin (3.0f, bars.getWidth() / (float) n * 0.12f), 0.0f);
        const float v = level (k);
        const bool playing = k == shownPlaying;
        g.setColour (juce::Colour (0xff140b06));
        g.fillRoundedRectangle (cell, 4.0f);
        if (v > 0.0f)
        {
            const auto slab = cell.withTop (cell.getBottom() - juce::jmax (3.0f, v * cell.getHeight()));
            if (playing)
                Ink::glow (g, slab.getCentre(), juce::jmin (slab.getWidth(), 30.0f) * 0.6f, 0.8f);
            juce::Path p;
            p.addRoundedRectangle (slab, 3.0f);
            g.setGradientFill (Ink::honey (slab));
            g.fillPath (p);
            if (! playing)
            {
                g.setColour (Ink::ink.withAlpha (0.28f));   // the steps not playing a shade darker
                g.fillPath (p);
            }
            if (slab.getHeight() > 8.0f)
            {
                g.setColour (Ink::bone.withAlpha (0.75f));
                g.fillRect (juce::Rectangle<float> (slab.getX() + 4.0f, slab.getY() + 3.0f, slab.getWidth() * 0.3f, 1.5f));
            }
        }
        g.setColour (Ink::ink);
        g.drawRoundedRectangle (cell, 4.0f, 1.6f);
        if (playing)
        {
            g.setColour (Colours::accentBright);
            g.drawRoundedRectangle (cell.expanded (1.5f), 5.0f, 1.6f);
        }
        if (n <= 12)
        {
            g.setFont (small (10.0f));
            g.setColour (playing ? Colours::accentBright : juce::Colour (0xff8a7458));
            g.drawText (juce::String (k + 1), cell.withHeight (13.0f), juce::Justification::centred, false);
        }
    }
    if (spec.drawsModulation)
    {
        // the line the steps make (HARD off: the steps ease into each other), and where it is playing
        std::vector<float> levels;
        for (int k = 0; k < n; ++k)
            levels.push_back (level (k));
        const auto pts = StepGraph::modulation (levels, shownHard ? 0.0f : 0.35f, bars.reduced (0.0f, 4.0f));
        juce::Path line;
        for (size_t i = 0; i < pts.size(); ++i)
            if (i == 0) line.startNewSubPath (pts[i]); else line.lineTo (pts[i]);
        Ink::path (g, line, Ink::bone, 1.8f);
        if (shownPlaying >= 0 && shownPlaying < n)
        {
            const float px = StepGraph::slot (bars, shownPlaying, n).getCentreX();
            juce::Path head;
            head.startNewSubPath (px, bars.getY());
            head.lineTo (px, bars.getBottom());
            Ink::path (g, head, Colours::accentBright, 1.4f);
            juce::Path tri;
            tri.addTriangle (px - 5.0f, bars.getY() - 1.0f, px + 5.0f, bars.getY() - 1.0f, px, bars.getY() + 7.0f);
            g.setColour (Colours::accentBright);
            g.fillPath (tri);
            g.setColour (Ink::ink);
            g.strokePath (tri, juce::PathStrokeType (1.2f));
        }
    }

    for (int k = 0; k < n && hasMoves; ++k)
    {
        const bool active = true;
        const auto slotK = StepGraph::slot (bars, k, n);
        // MOVE symbol (and the step's NOTE beside it, when it has one)
        auto row = juce::Rectangle<float> (slotK.getX(), movesArea().getY(), slotK.getWidth(), movesArea().getHeight());
        if (const int v = note (k); v > swarm::StepPattern::noNote)
        {
            const auto label = row.withTrimmedLeft (row.getWidth() * 0.5f + 2.0f);
            g.setFont (font (12.0f, true));
            g.setColour (Colours::accentBright);
            g.drawText ((v > 0 ? "+" : "") + juce::String (v), label, juce::Justification::centredLeft, false);
            row = row.withWidth (row.getWidth() * 0.5f + 8.0f).withTrimmedLeft (row.getWidth() * 0.5f - 18.0f);
        }
        const auto sym = row.reduced (3.0f, 4.0f).withSizeKeepingCentre (juce::jmin (row.getWidth() - 6.0f, row.getHeight() - 8.0f), row.getHeight() - 8.0f);
        if (slide (k))
        {
            // SLIDE: a little rising curve in front of the symbol
            const float x1 = sym.getCentreX() - sym.getHeight() * 0.5f - 4.0f, x0 = x1 - 11.0f, cy = sym.getCentreY();
            juce::Path curve;
            curve.startNewSubPath (x0, cy + 4.0f);
            curve.quadraticTo (x0 + 2.0f, cy - 4.0f, x1, cy - 4.0f);
            g.setColour (Colours::accentBright);
            g.strokePath (curve, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (active ? Colours::text : Colours::textFaint);
        if (spec.drawMove != nullptr)
        {
            spec.drawMove (g, move (k), sym);
            continue;
        }
        juce::Path p;
        const float cx = sym.getCentreX(), cy = sym.getCentreY(), r = juce::jmin (sym.getWidth(), sym.getHeight()) * 0.5f;
        switch (move (k))
        {
            case 0: g.fillRect (juce::Rectangle<float> (cx - r, cy - 1.0f, 2.0f * r, 2.0f)); break;                          // hold
            case 1: p.addTriangle (cx - r, cy + r * 0.8f, cx + r, cy + r * 0.8f, cx, cy - r); g.fillPath (p); break;           // up
            case 2: p.addTriangle (cx - r, cy - r * 0.8f, cx + r, cy - r * 0.8f, cx, cy + r); g.fillPath (p); break;           // down
            case 3: g.setFont (font (13.0f, true)); g.drawText ("?", sym.expanded (3.0f), juce::Justification::centred, false); break;
            case 4: p.addTriangle (cx + r * 0.8f, cy - r, cx + r * 0.8f, cy + r, cx - r, cy); g.fillPath (p); break;           // reverse
            default:                                                                                                          // stutter
                for (int b = -1; b <= 1; ++b)
                    g.fillRect (juce::Rectangle<float> (cx + (float) b * r * 0.7f - 1.0f, cy - r, 2.0f, 2.0f * r));
                break;
        }
    }
}
