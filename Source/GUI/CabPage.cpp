#include "Pages.h"
#include "PageHelpers.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
CabPage::CabPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::cab, ParamIDs::cabOn, "CAB", "cabinet",
                  "CAB - the speaker cabinet of the rig picked in the bar: one of four modelled cabinets (drag the mic across the speaker, "
                  "set its distance on the rail) or your own IRs (two, blended with the crossfader). The curve is the rig's response; "
                  "with DUAL the other rig's shows faint",
                  "CAB on / off (both rigs)"),
      rigBar (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (rigBar);
    rigBar.onRigChanged = [this] (int r) { setRig (r); };
    for (auto* c : std::initializer_list<juce::Component*> { &picker, &face, &rail })
        addAndMakeVisible (c);
    addChildComponent (crossfader);
    invToggle.setTooltip ("Invert IR 2's polarity - try it when a blend sounds thin (two mics out of phase)");
    addChildComponent (invToggle);
    for (auto* k : { &lowCutKnob, &highCutKnob, &levelKnob, &irLevelKnob })
        addChildComponent (k);

    for (int k = 0; k < 2; ++k)
    {
        auto& ui = cards[(size_t) k];
        const juce::String name (k == 0 ? "IR 1" : "IR 2");
        ui.load.setTooltip ("Load an impulse response (WAV / AIFF / FLAC / OGG) as " + name + " - or drop one on it");
        ui.load.onClick = [this, k] { choose (k); };
        ui.tone.setTooltip (Tone3000::isConfigured() ? "TONE3000: pick a cabinet IR in your browser - it downloads as " + name
                                                     : juce::String ("Open TONE3000 in the browser to browse cabinet IRs"));
        ui.tone.onClick = [this, k] { processor.browseTone3000 (Tone3000::Target::cab, Tone3000::Architecture::a1, slotFor (k)); };
        ui.clear.setTooltip ("Empty " + name);
        ui.clear.onClick = [this, k] { processor.clearCabIR (slotFor (k)); messages[(size_t) k].clear(); };
        ui.prev.setTooltip ("The previous IR in the same folder");
        ui.next.setTooltip ("The next IR in the same folder");
        ui.prev.onClick = [this, k] { processor.stepCabIR (-1, slotFor (k)); };
        ui.next.onClick = [this, k] { processor.stepCabIR (1, slotFor (k)); };
        for (auto* b : { &ui.load, &ui.tone, &ui.clear, &ui.prev, &ui.next })
            addChildComponent (b);
    }
    setRig (processor.getUiRig());
}

void CabPage::setRig (int r)
{
    rig = r == 1 ? 1 : 0;
    processor.setUiRig (rig);
    rigBar.tick();
    const auto& id = ParamIDs::cabIdsFor (rig);
    const auto& other = ParamIDs::cabIdsFor (1 - rig);
    const auto mine = rigColour(), theirs = rig == 1 ? Colours::accent : Colours::venom;
    picker.bind (*state.getParameter (id.type));
    picker.setColour (mine);
    face.bind (*state.getParameter (id.mic), state.getParameter (other.mic), mine, theirs);
    rail.bind (*state.getParameter (id.dist), state.getParameter (other.dist), mine, theirs);
    crossfader.bind (*state.getParameter (id.irMix));
    crossfader.setColour (mine);
    invAttachment.reset();
    MidiLearnable::tag (invToggle, id.irInvB);
    invAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id.irInvB, invToggle);
    lowCutKnob .attach (state, id.lowCut,  "LOW CUT: 12 dB/oct high-pass after the cabinet (all the way down = off)");
    highCutKnob.attach (state, id.highCut, "HIGH CUT: 12 dB/oct low-pass after the cabinet (all the way up = off)");
    levelKnob  .attach (state, id.level,   "LEVEL of the modelled cabinet");
    irLevelKnob.attach (state, id.irLevel, "IR LEVEL: the IRs' own level (every IR is matched to the modelled cabinets' loudness when it loads; this is on top)");
    type = -2;   // tick() lays the page out again
    tick();
    repaint();
}

void CabPage::layoutPage()
{
    const auto row = titleRow();
    rigBar.setBounds (row.getRight() - RigBar::preferredWidth, row.getCentreY() - RigBar::preferredHeight / 2, RigBar::preferredWidth, RigBar::preferredHeight);

    const int top = 48, bottom = getHeight() - 10, h = bottom - top;
    // the cabinets as a column of pictures on the left
    picker.setBounds (14, top, 84, h);
    const int x0 = 108;
    // MODEL: the speaker, the distance rail, the response, the knobs.  IR: the two cards and the crossfader instead
    face.setBounds (x0, top, 236, h);
    rail.setBounds (x0 + 242, top, 90, h);
    const float cardW = 340.0f, cardH = ((float) h - 46.0f) * 0.5f;
    for (int k = 0; k < 2; ++k)
    {
        cardArea[(size_t) k] = { (float) x0, (float) top + (float) k * (cardH + 6.0f), cardW, cardH };
        auto& ui = cards[(size_t) k];
        auto inner = cardArea[(size_t) k].reduced (10.0f, 7.0f).withTrimmedLeft (34.0f).toNearestInt();
        auto topRow = inner.removeFromTop (inner.getHeight() / 2);
        ui.next.setBounds (topRow.removeFromRight (24).withSizeKeepingCentre (24, 19));
        topRow.removeFromRight (4);
        ui.prev.setBounds (topRow.removeFromRight (24).withSizeKeepingCentre (24, 19));
        auto r = inner;
        ui.clear.setBounds (r.removeFromRight (54).withSizeKeepingCentre (54, 19));
        r.removeFromRight (5);
        ui.tone.setBounds (r.removeFromRight (78).withSizeKeepingCentre (78, 19));
        r.removeFromRight (5);
        ui.load.setBounds (r.removeFromRight (54).withSizeKeepingCentre (54, 19));
    }
    crossfader.setBounds (x0, bottom - 34, (int) cardW - 84, 32);
    invToggle.setBounds (x0 + (int) cardW - 76, bottom - 30, 76, 24);

    columnArea = { (float) getWidth() - 112.0f, (float) top, 98.0f, (float) h };
    const int cx = (int) columnArea.getCentreX();
    lowCutKnob .setBounds (cx - 35, top + 2, 70, 84);
    highCutKnob.setBounds (cx - 35, top + 90, 70, 84);
    levelKnob  .setBounds (cx - 37, top + 178, 74, 88);
    irLevelKnob.setBounds (levelKnob.getBounds());
    const float gx = (float) x0 + 344.0f;
    graphArea = { gx, (float) top, columnArea.getX() - 10.0f - gx, (float) h };
}

void CabPage::drawCard (juce::Graphics& g, int k) const
{
    const auto a = cardArea[(size_t) k];
    const bool drop = dropCard == k;
    // an inked card, the rig's colour down its left edge when an IR is in it
    Ink::panel (g, a, 5.0f, juce::Colour (0xff15100c), drop ? 3.2f : 2.4f);
    if (drop)
    {
        g.setColour (Colours::accentBright);
        g.drawRoundedRectangle (a.reduced (3.0f), 4.0f, 2.0f);
    }
    const int slot = slotFor (k);
    const auto& d = descriptions[(size_t) slot];
    auto t = a.reduced (10.0f, 7.0f);
    auto label = t.removeFromLeft (30.0f);
    if (d.isNotEmpty())
    {
        g.setColour (rigColour());
        g.fillRect (juce::Rectangle<float> (a.getX() + 2.0f, a.getY() + 6.0f, 4.0f, a.getHeight() - 12.0f));
    }
    g.setFont (heading (22.0f));
    g.setColour (rigColour().withAlpha (d.isNotEmpty() ? 1.0f : 0.4f));
    g.drawText (k == 0 ? "1" : "2", label.removeFromTop (label.getHeight() * 0.5f), juce::Justification::centred, false);
    // a sparkline of the IR's response under the number
    if (const auto& resp = responses[(size_t) slot]; ! resp.empty())
    {
        float lo = 1.0e9f, hi = -1.0e9f;
        for (auto v : resp) { lo = juce::jmin (lo, v); hi = juce::jmax (hi, v); }
        juce::Path p;
        const auto box = label.reduced (1.0f, 4.0f);
        for (size_t i = 0; i < resp.size(); ++i)
        {
            const float x = box.getX() + box.getWidth() * (float) i / (float) (resp.size() - 1);
            const float y = box.getBottom() - box.getHeight() * (resp[i] - lo) / juce::jmax (1.0f, hi - lo);
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (rigColour().withAlpha (0.7f));
        g.strokePath (p, juce::PathStrokeType (1.0f));
    }
    t.removeFromLeft (4.0f);
    const float rowH = t.getHeight() * 0.5f;
    auto nameRow = t.removeFromTop (rowH).withTrimmedRight (58.0f);
    auto detailRow = t.withTrimmedRight (200.0f);
    const auto msg = messages[(size_t) k].isNotEmpty() ? messages[(size_t) k] : (k == 0 ? toneStatus : juce::String());
    if (msg.isNotEmpty())
    {
        g.setFont (font (12.5f));
        g.setColour (messages[(size_t) k].isNotEmpty() ? Colours::ledRed : Colours::accent);
        g.drawFittedText (msg, nameRow.getUnion (detailRow).toNearestInt(), juce::Justification::centredLeft, 2, 0.85f);
        return;
    }
    if (d.isEmpty())
    {
        g.setFont (font (12.5f));
        g.setColour (Colours::textFaint);
        g.drawFittedText (k == 0 ? "Empty - load an IR or drop one here" : "Empty - a second IR to blend with IR 1",
                          nameRow.getUnion (detailRow).toNearestInt(), juce::Justification::centredLeft, 2, 0.85f);
        return;
    }
    g.setFont (font (14.5f, true));
    g.setColour (Colours::text);
    g.drawFittedText (d.upToFirstOccurrenceOf ("  -  ", false, false), nameRow.toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
    g.setFont (font (11.5f));
    g.setColour (Colours::textDim);
    g.drawFittedText (d.fromFirstOccurrenceOf ("  -  ", false, false), detailRow.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}

void CabPage::drawResponse (juce::Graphics& g, juce::Rectangle<float> area) const
{
    drawInset (g, area, 6.0f);
    const auto plot = area.reduced (12.0f, 12.0f).withTrimmedBottom (12.0f);
    constexpr float topDb = 12.0f, bottomDb = -36.0f;
    auto xOf = [&] (double hz) { return plot.getX() + plot.getWidth() * (float) (std::log (hz / 40.0) / std::log (16000.0 / 40.0)); };
    auto yOf = [&] (float db) { return plot.getY() + plot.getHeight() * (topDb - juce::jlimit (bottomDb, topDb, db)) / (topDb - bottomDb); };
    g.setFont (font (10.5f, true));
    for (double hz : { 100.0, 1000.0, 10000.0 })
    {
        juce::Path line;
        line.startNewSubPath (xOf (hz), plot.getY());
        line.lineTo (xOf (hz), plot.getBottom());
        Ink::dashed (g, line, Ink::bone.withAlpha (0.10f), 0.9f, 1.5f, 4.0f);
        g.setColour (juce::Colour (0xff8a7458));
        g.drawText (hz >= 1000.0 ? juce::String ((int) (hz / 1000.0)) + "k" : juce::String ((int) hz), juce::Rectangle<float> (xOf (hz) + 3.0f, plot.getBottom() + 1.0f, 30.0f, 12.0f),
                    juce::Justification::centredLeft, false);
    }
    for (float db : { 0.0f, -12.0f, -24.0f })
    {
        juce::Path line;
        line.startNewSubPath (plot.getX(), yOf (db));
        line.lineTo (plot.getRight(), yOf (db));
        Ink::dashed (g, line, Ink::bone.withAlpha (db == 0.0f ? 0.2f : 0.08f), 0.9f, 1.5f, 4.0f);
    }
    auto stroke = [&] (const std::function<float (double)>& dbAt, juce::Colour c, float width, bool fillUnder = false)
    {
        juce::Path path;
        for (int i = 0; i < 96; ++i)
        {
            const double hz = CabBlock::responseHz (i);
            const juce::Point<float> pt (xOf (hz), yOf (dbAt (hz)));
            if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
        }
        if (fillUnder)
        {
            // the speaker's voice as a honey mass with halftone, the curve inked over it
            juce::Path mass (path);
            mass.lineTo (path.getCurrentPosition().x, plot.getBottom());
            mass.lineTo (xOf (CabBlock::responseHz (0)), plot.getBottom());
            mass.closeSubPath();
            g.setGradientFill (juce::ColourGradient (c.withMultipliedAlpha (0.55f), 0.0f, plot.getY(), c.withMultipliedAlpha (0.08f), 0.0f, plot.getBottom(), false));
            g.fillPath (mass);
            Ink::cached (g, "cabDots", plot, [plot] (juce::Graphics& ig)
            {
                juce::Path all;
                all.addRectangle (plot);
                Ink::halftone (ig, all, plot, Ink::ink.withAlpha (0.35f), 3.6f, [plot] (juce::Point<float> p) { return 0.3f + 0.5f * (p.y - plot.getY()) / plot.getHeight(); });
            });
            Ink::path (g, path, c, width);
            return;
        }
        g.setColour (c);
        g.strokePath (path, juce::PathStrokeType (width));
    };
    // a rig's curve: its model, or its IRs blended (normalised at 1 kHz)
    auto rigCurve = [&] (int r) -> std::function<float (double)>
    {
        const auto& id = ParamIDs::cabIdsFor (r);
        const int t = juce::roundToInt (state.getRawParameterValue (id.type)->load());
        if (t != CabBlock::ir)
        {
            const float m = state.getRawParameterValue (id.mic)->load() * 0.01f, d = state.getRawParameterValue (id.dist)->load() * 0.01f;
            return [t, m, d] (double hz) { return CabBlock::responseDb (t, m, d, (float) hz); };
        }
        const float mix = state.getRawParameterValue (id.irMix)->load() * 0.01f;
        const auto& a = responses[(size_t) (r * 2)];
        const auto& b = responses[(size_t) (r * 2 + 1)];
        if (a.empty() && b.empty())
            return {};
        auto at = [] (const std::vector<float>& v, double hz)
        {
            const int i = juce::jlimit (0, (int) v.size() - 1, juce::roundToInt (std::log (hz / 40.0) / std::log (16000.0 / 40.0) * (double) (v.size() - 1)));
            return v[(size_t) i];
        };
        auto power = [&a, &b, mix, at] (double hz)
        {
            const double pa = a.empty() ? 0.0 : std::pow (10.0, at (a, hz) / 10.0) * (b.empty() ? 1.0 : 1.0 - mix);
            const double pb = b.empty() ? 0.0 : std::pow (10.0, at (b, hz) / 10.0) * (a.empty() ? 1.0 : mix);
            return 10.0 * std::log10 (pa + pb + 1.0e-12);
        };
        const double ref = power (1000.0);
        return [power, ref] (double hz) { return (float) (power (hz) - ref); };
    };
    const float alpha = on ? 1.0f : 0.45f;
    if (dual)
        if (auto other = rigCurve (1 - rig))
            stroke (other, (rig == 1 ? Colours::accent : Colours::venom).withAlpha (0.35f * alpha), 1.4f);
    if (auto mine = rigCurve (rig))
        stroke (mine, rigColour().withAlpha (alpha), 2.2f, true);
    else
    {
        g.setFont (font (13.0f));
        g.setColour (Colours::textFaint);
        g.drawText ("the IRs' response shows here", plot, juce::Justification::centred, false);
    }
    g.setFont (font (11.0f, true));
    g.setColour (Colours::textDim);
    g.drawText (dual ? (rig == 0 ? "RIG A  (rig B faint)" : "RIG B  (rig A faint)") : "RESPONSE", area.reduced (12.0f, 6.0f).removeFromTop (14.0f),
                juce::Justification::centredLeft, false);
}

void CabPage::paintPage (juce::Graphics& g)
{
    drawResponse (g, graphArea);
    if (irMode)
        for (int k = 0; k < 2; ++k)
            drawCard (g, k);
}

void CabPage::tick()
{
    if (processor.getUiRig() != rig)   // picked on the AMP page
    {
        setRig (processor.getUiRig());
        return;
    }
    EffectPage::tick();
    rigBar.tick();
    face.setPulse (on && face.isVisible() ? processor.getMeters().ampPeak[(size_t) rig].load() * 1.6f : 0.0f);
    const bool nowOn = on;
    const auto& id = ParamIDs::cabIdsFor (rig);
    const auto& other = ParamIDs::cabIdsFor (1 - rig);
    auto v = [this] (const char* pid) { return state.getRawParameterValue (pid)->load(); };
    const int nowType = juce::roundToInt (v (id.type)), nowOther = juce::roundToInt (v (other.type));
    const bool nowDual = v (ParamIDs::rigDual) > 0.5f;
    const std::array<float, 6> values { v (id.mic), v (id.dist), v (id.irMix), v (other.mic), v (other.dist), v (other.irMix) };
    std::array<juce::String, 4> nowDesc;
    for (int k = 0; k < 4; ++k)
        nowDesc[(size_t) k] = processor.getCabIRDescription (k);
    const auto status = processor.getTone3000Status (Tone3000::Target::cab);
    if (messageTicks > 0 && --messageTicks == 0)
        messages = {};

    const bool layoutChanged = nowType != type;
    if (layoutChanged || nowOther != otherType || nowOn != shownOn || nowDual != dual || values != shownValues || nowDesc != descriptions
        || status != toneStatus || messageTicks > 0)
    {
        if (nowDesc != descriptions || layoutChanged)
            for (int k = 0; k < 4; ++k)
                responses[(size_t) k] = processor.getCabIRResponse (k);
        shownOn = nowOn; type = nowType; otherType = nowOther; dual = nowDual; shownValues = values; descriptions = nowDesc; toneStatus = status;
        irMode = type == CabBlock::ir;
        static const char* models[] { "1x12 open back", "2x12 open back", "4x12 brit", "4x12 modern", "impulse responses" };
        title.setKind ((rig == 1 ? "rig B  -  " : "rig A  -  ") + (type >= 0 ? juce::String (models[juce::jlimit (0, 4, type)]) : juce::String ("cabinet")));
        title.placeIn (titleRow());
        face.setVisible (! irMode);
        rail.setVisible (! irMode);
        face.setOtherShown (dual && nowOther != CabBlock::ir);
        rail.setOtherShown (dual && nowOther != CabBlock::ir);
        levelKnob.setVisible (! irMode);
        irLevelKnob.setVisible (irMode);
        lowCutKnob.setVisible (true);
        highCutKnob.setVisible (true);
        crossfader.setVisible (irMode);
        invToggle.setVisible (irMode);
        for (int k = 0; k < 2; ++k)
        {
            auto& ui = cards[(size_t) k];
            const bool has = descriptions[(size_t) slotFor (k)].isNotEmpty();
            for (auto* b : { &ui.load, &ui.tone })
                b->setVisible (irMode);
            ui.clear.setVisible (irMode && has);
            ui.prev.setVisible (irMode && has);
            ui.next.setVisible (irMode && has);
        }
        const float live = on ? 1.0f : 0.45f;
        for (auto* c : std::initializer_list<juce::Component*> { &lowCutKnob, &highCutKnob, &levelKnob, &irLevelKnob, &face, &rail, &crossfader })
            c->setAlpha (live);
        repaint();
    }
}

bool CabPage::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
            return true;
    return false;
}

void CabPage::fileDragMove (const juce::StringArray&, int x, int y)
{
    // onto a card: that one; anywhere else: IR 1 (or IR 2 when IR 1 is taken and IR 2 is empty)
    const juce::Point<float> at ((float) x, (float) y);
    int card = irMode && cardArea[1].contains (at) ? 1 : 0;
    if (! irMode || ! (cardArea[0].contains (at) || cardArea[1].contains (at)))
        card = descriptions[(size_t) slotFor (0)].isNotEmpty() && descriptions[(size_t) slotFor (1)].isEmpty() ? 1 : 0;
    if (card != dropCard)
    {
        dropCard = card;
        repaint();
    }
}

void CabPage::filesDropped (const juce::StringArray& files, int x, int y)
{
    fileDragMove (files, x, y);
    const int card = juce::jmax (0, dropCard);
    dropCard = -1;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
        {
            loadIr (juce::File (f), card);
            break;
        }
    repaint();
}

void CabPage::loadIr (const juce::File& file, int card)
{
    auto& msg = messages[(size_t) card];
    msg = processor.loadCabIR (file, slotFor (card));
    messageTicks = msg.isNotEmpty() ? 150 : 0;
    if (msg.isEmpty())
        if (auto* prm = state.getParameter (ParamIDs::cabIdsFor (rig).type))
        {
            // loading an IR means you want to hear it
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 ((float) CabBlock::ir));
            prm->endChangeGesture();
        }
    repaint();
}

void CabPage::choose (int card)
{
    const auto current = processor.getCabIRFile (slotFor (card));
    chooser = std::make_unique<juce::FileChooser> ("Load a cabinet impulse response as IR " + juce::String (card + 1),
                                                   current.existsAsFile() ? current.getParentDirectory()
                                                                          : juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg");
    juce::Component::SafePointer<CabPage> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe, card] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr && fc.getResult().existsAsFile())
                                  safe->loadIr (fc.getResult(), card);
                          });
}
