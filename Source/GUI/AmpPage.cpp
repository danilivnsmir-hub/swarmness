#include "Pages.h"
#include "PageHelpers.h"
#include "AmpFaceplate.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
AmpCabSection::AmpCabSection (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::amp, ParamIDs::ampOn, "AMP", "rig A",
                  "AMP - the amp of the rig picked in the bar: VELVET, BRIT, STEEL or your NAM capture. The plate runs as the signal does: "
                  "the input GATE, the PREAMP's GAIN, the TONE stack, the POWER AMP, the output LEVEL. DUAL in the bar adds rig B",
                  "AMP on / off (both rigs)"),
      rigBar (p)
{
    setBufferedToImage (true);
    addAndMakeVisible (rigBar);
    rigBar.onRigChanged = [this] (int r) { setRig (r); };
    addAndMakeVisible (channelCards);

    for (auto* k : { &gainKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &depthKnob, &masterKnob, &gateKnob, &levelKnob })
        addAndMakeVisible (k);
    for (auto* k : { &namInputKnob, &namBassKnob, &namMidKnob, &namTrebleKnob, &namPresenceKnob, &namDepthKnob, &namOutputKnob })
        addChildComponent (k);

    loadNamButton.setTooltip ("Load a Neural Amp Modeler capture (.nam) into this rig. Or drop one on the AMP page");
    loadNamButton.onClick = [this] { choose(); };
    toneButton.setTooltip (Tone3000::isConfigured()
                               ? "TONE3000: browse NAM captures in your browser - pick one and it downloads and loads into this rig "
                                 "(all models of the tone; step through them with < >)"
                               : "Open TONE3000 in the browser - the free library of NAM captures and cabinet IRs. Download a .nam, then load or drop it here");
    toneButton.onClick = [this] { tone3000Menu (processor, toneButton, Tone3000::Target::amp, namSlot()); };
    namPrev.setTooltip ("Previous capture in the same folder (e.g. the other models of a TONE3000 tone)");
    namNext.setTooltip ("Next capture in the same folder");
    namLiteToggle.setTooltip ("A2 captures hold two sizes of the same model: Full (best) and Lite (a fraction of the CPU, close in sound). "
                              "Older captures have one size and ignore this");
    addChildComponent (namLiteToggle);
    namPrev.onClick = [this] { processor.stepNamModel (-1, namSlot()); };
    namNext.onClick = [this] { processor.stepNamModel (1, namSlot()); };
    clearNamButton.setTooltip ("Forget this rig's NAM capture");
    clearNamButton.onClick = [this] { processor.clearNamModel (namSlot()); message.clear(); };
    for (auto* b : { &namPrev, &namNext, &loadNamButton, &toneButton, &clearNamButton })
        addChildComponent (b);

    setRig (processor.getUiRig());
}

void AmpCabSection::setRig (int r)
{
    rig = r == 1 ? 1 : 0;
    processor.setUiRig (rig);
    rigBar.tick();
    title.setKind (rig == 1 ? "rig B" : "rig A");
    title.placeIn (titleRow());
    const auto& id = ParamIDs::ampIdsFor (rig);
    channelCards.bind (*state.getParameter (id.channel));
    channelCards.setRigColour (rigColour());
    knobsChannel = -1;   // tick() attaches the picked channel's own knobs
    gateKnob    .attach (state, id.gate,     "GATE: noise gate keyed from the guitar (0 = off, then -75 .. -20 dBFS): opens on the pick a moment early, shuts fast after a mute and gently on a decay");
    levelKnob   .attach (state, id.level,    "LEVEL: this amp's output level");
    namInputKnob   .attach (state, id.namInput,    "INPUT: level into the capture, 5 = its own level (+/-18 dB) - lower cleans it up, higher drives it harder");
    namBassKnob    .attach (state, id.namBass,     "BASS: post EQ low shelf, 5 = flat (+/-12 dB)");
    namMidKnob     .attach (state, id.namMid,      "MID: post EQ at 650 Hz, 5 = flat (+/-12 dB)");
    namTrebleKnob  .attach (state, id.namTreble,   "TREBLE: post EQ high shelf, 5 = flat (+/-12 dB)");
    namPresenceKnob.attach (state, id.namPresence, "PRESENCE: post EQ air above 5 kHz, 5 = flat (+/-7 dB)");
    namDepthKnob   .attach (state, id.namDepth,    "DEPTH: post EQ low thump at 85 Hz, 5 = flat (+/-7 dB)");
    namOutputKnob  .attach (state, id.namOutput,   "OUTPUT: level after the capture, 5 = unity (+/-18 dB)");
    liteAttachment.reset();
    MidiLearnable::tag (namLiteToggle, id.namLite);
    liteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id.namLite, namLiteToggle);
    channel = -1;   // tick() redraws for the new rig
    namDescription = "-";
    tick();
    repaint();
}

void AmpCabSection::layoutPage()
{
    const auto row = titleRow();
    rigBar.setBounds (row.getRight() - RigBar::preferredWidth, row.getCentreY() - RigBar::preferredHeight / 2, RigBar::preferredWidth, RigBar::preferredHeight);
    channelCards.setBounds (16, 50, getWidth() - 32, 100);
    {
        auto buttons = channelCards.namButtonArea();
        loadNamButton.setBounds (buttons.removeFromLeft (96));
        buttons.removeFromLeft (6);
        toneButton.setBounds (buttons.removeFromLeft (90));
        buttons.removeFromLeft (6);
        clearNamButton.setBounds (buttons.removeFromLeft (62));
        namNext.setBounds (buttons.removeFromRight (24));
        buttons.removeFromRight (4);
        namPrev.setBounds (buttons.removeFromRight (24));
        buttons.removeFromRight (8);
        namLiteToggle.setBounds (buttons.removeFromRight (56));
    }

    // the plate, as the signal runs: IN (GATE) | PREAMP (GAIN) | TONE (BASS MID TREBLE) | POWER AMP (PRESENCE DEPTH MASTER) | OUT (LEVEL)
    plateArea = { 16.0f, 162.0f, (float) getWidth() - 32.0f, (float) getHeight() - 162.0f - 10.0f };
    const float weights[] { 1.0f, 1.3f, 3.3f, 3.3f, 1.0f };
    const float x0 = plateArea.getX() + 8.0f, x1 = plateArea.getRight() - 8.0f;
    const float unit = (x1 - x0) / (1.0f + 1.3f + 3.3f + 3.3f + 1.0f);
    sectionX[0] = x0;
    for (int k = 0; k < 5; ++k)
        sectionX[(size_t) k + 1] = sectionX[(size_t) k] + unit * weights[k];
    const int cy = juce::roundToInt (plateArea.getY() + 10.0f + (plateArea.getHeight() - 10.0f) * 0.5f);
    auto place = [cy] (Knob& k, float cx, int kw, int kh) { k.setBounds (juce::roundToInt (cx) - kw / 2, cy - kh / 2, kw, kh); };
    auto spread = [&] (std::initializer_list<Knob*> knobs, int section)
    {
        const float w = (sectionX[(size_t) section + 1] - sectionX[(size_t) section]) / (float) knobs.size();
        int i = 0;
        for (auto* k : knobs)
            place (*k, sectionX[(size_t) section] + w * ((float) i++ + 0.5f), 84, 112);
    };
    place (gateKnob, (sectionX[0] + sectionX[1]) * 0.5f, 70, 100);
    place (gainKnob, (sectionX[1] + sectionX[2]) * 0.5f, 92, 122);
    place (namInputKnob, (sectionX[1] + sectionX[2]) * 0.5f, 92, 122);
    spread ({ &bassKnob, &midKnob, &trebleKnob }, 2);
    spread ({ &namBassKnob, &namMidKnob, &namTrebleKnob }, 2);
    spread ({ &presenceKnob, &depthKnob, &masterKnob }, 3);
    spread ({ &namPresenceKnob, &namDepthKnob, &namOutputKnob }, 3);
    place (levelKnob, (sectionX[4] + sectionX[5]) * 0.5f, 70, 100);
}

void AmpCabSection::paintPage (juce::Graphics& g)
{
    // the plate, framed in the rig's colour, its sections engraved
    const int style = namMode ? (int) AmpFaceplate::nam : juce::jlimit (0, 2, channel);
    // a hard ink shadow under the plate, the plate, then a black ink frame with the rig's colour inside it
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (plateArea.expanded (3.0f).translated (3.0f, 4.0f), 9.0f);
    AmpFaceplate::drawPlate (g, plateArea, style, on);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (plateArea.expanded (2.5f), 9.0f, 3.2f);
    g.setColour (rigColour().withAlpha (on ? 0.85f : 0.35f));
    g.drawRoundedRectangle (plateArea.reduced (0.5f), 7.0f, 1.6f);
    static const char* sections[] { "IN", "PREAMP", "TONE", "POWER AMP", "OUT" };
    for (int k = 0; k < 5; ++k)
    {
        const auto tag = juce::Rectangle<float> (sectionX[(size_t) k], plateArea.getY() - 7.0f, sectionX[(size_t) k + 1] - sectionX[(size_t) k], 14.0f);
        const float tw = (float) juce::GlyphArrangement::getStringWidthInt (font (10.5f, true), sections[k]) + 14.0f;
        const auto pill = tag.withSizeKeepingCentre (tw, 14.0f);
        // a caption tag: an inked label in the rig's colour
        g.setColour (Ink::ink);
        g.fillRoundedRectangle (pill.translated (1.5f, 2.0f), 3.0f);
        g.setColour (on ? rigColour() : juce::Colour (0xff3a2c21));
        g.fillRoundedRectangle (pill, 3.0f);
        g.setColour (Ink::ink);
        g.drawRoundedRectangle (pill, 3.0f, 1.6f);
        g.setFont (font (10.5f, true));
        g.setColour (on ? Ink::ink : Colours::textDim);
        g.drawText (sections[k], pill, juce::Justification::centred, false);
        if (k == 0)
            continue;
        const float x = sectionX[(size_t) k];
        g.setColour (AmpFaceplate::lineColour (style));
        g.drawVerticalLine ((int) x, plateArea.getY() + 14.0f, plateArea.getBottom() - 10.0f);
        if (k >= 2 && k <= 3)
        {
            // the signal goes this way
            juce::Path arrow;
            arrow.addTriangle (x - 4.0f, plateArea.getCentreY() - 6.0f, x - 4.0f, plateArea.getCentreY() + 6.0f, x + 5.0f, plateArea.getCentreY());
            g.setColour (AmpFaceplate::isLight (style) ? Ink::ink.withAlpha (0.55f) : rigColour().withAlpha (0.5f));
            g.fillPath (arrow);
        }
    }
}

void AmpCabSection::attachChannelKnobs (int ch)
{
    // each circuit channel keeps its own knobs: they follow the channel picked (NAM shows its own namX knobs)
    knobsChannel = ch;
    const auto& k = ParamIDs::ampKnobsFor (rig, ch);
    gainKnob    .attach (state, k.gain,     "GAIN: preamp drive (this channel's own)");
    bassKnob    .attach (state, k.bass,     "BASS: the amp's passive tone stack");
    midKnob     .attach (state, k.mid,      "MID: the tone stack's mid control - the scoop lives here");
    trebleKnob  .attach (state, k.treble,   "TREBLE: the tone stack's treble control");
    presenceKnob.attach (state, k.presence, "PRESENCE: power-amp feedback - more bite and air up top");
    depthKnob   .attach (state, k.depth,    "DEPTH: power-amp resonance - the low-end thump of a closed cabinet");
    masterKnob  .attach (state, k.master,   "MASTER: how hard the power amp is pushed - sag, compression and power-tube grind as it goes up");
}

void AmpCabSection::tick()
{
    if (processor.getUiRig() != rig)   // picked on the CAB page
    {
        setRig (processor.getUiRig());
        return;
    }
    EffectPage::tick();
    rigBar.tick();
    const auto& id = ParamIDs::ampIdsFor (rig);
    const int nowChannel = juce::roundToInt (state.getRawParameterValue (id.channel)->load());
    channelCards.setSelected (nowChannel);   // (its attachment hears a change from the audio thread only later)
    // (not under a hand: a knob held while a scene or MIDI switches the channel finishes its gesture where it began)
    bool held = false;
    for (auto* k : { &gainKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &depthKnob, &masterKnob })
        held = held || k->getSlider().isMouseButtonDown();
    if (const int knobSet = nowChannel == AmpBlock::nam ? 0 : nowChannel; knobSet != knobsChannel && ! held)
        attachChannelKnobs (knobSet);
    const auto nowNam = processor.getNamModelDescription (namSlot());
    bool dirty = false;
    if (const auto st = processor.getTone3000Status (Tone3000::Target::amp); st != toneStatus)
    {
        toneStatus = st;
        dirty = true;
    }
    if (messageTicks > 0 && --messageTicks == 0)
    {
        message.clear();
        dirty = true;
    }
    // the picked card glows with the playing (a fast rise, a slow fall)
    {
        const float peak = juce::jlimit (0.0f, 1.0f, processor.getMeters().ampPeak[(size_t) rig].load() * 1.6f);
        glow = peak > glow ? peak : glow * 0.9f;
        channelCards.setGlow (glow);
    }
    auto norm = [this] (const char* pid) { auto* prm = state.getParameter (pid); return prm->convertTo0to1 (prm->convertFrom0to1 (prm->getValue())); };
    for (int ch = 0; ch < 3; ++ch)   // every card at its own channel's knobs
    {
        const auto& k = ParamIDs::ampKnobsFor (rig, ch);
        channelCards.setTone (ch, norm (k.bass), norm (k.mid), norm (k.treble));
    }
    channelCards.setActive (on);
    if (nowChannel != channel || nowNam != namDescription || dirty)
    {
        const bool relayout = (nowChannel == AmpBlock::nam) != namMode || channel < 0;
        channel = nowChannel;
        namDescription = nowNam;
        namMode = channel == AmpBlock::nam;
        for (auto* b : { &loadNamButton, &toneButton, &clearNamButton })
            b->setVisible (namMode);
        clearNamButton.setEnabled (namDescription.isNotEmpty());
        namPrev.setVisible (namMode && namDescription.isNotEmpty());
        namLiteToggle.setVisible (namMode && namDescription.contains (" A2,"));
        namNext.setVisible (namMode && namDescription.isNotEmpty());
        for (auto* k : { &gainKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &depthKnob, &masterKnob })
            k->setVisible (! namMode);
        for (auto* k : { &namInputKnob, &namBassKnob, &namMidKnob, &namTrebleKnob, &namPresenceKnob, &namDepthKnob, &namOutputKnob })
            k->setVisible (namMode);
        // each channel's plate: on VELVET's cream and BRIT's gold the knobs letter in ink
        const bool light = AmpFaceplate::isLight (namMode ? (int) AmpFaceplate::nam : juce::jlimit (0, 2, channel));
        for (auto* k : { &gainKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &depthKnob, &masterKnob, &gateKnob, &levelKnob,
                         &namInputKnob, &namBassKnob, &namMidKnob, &namTrebleKnob, &namPresenceKnob, &namDepthKnob, &namOutputKnob })
            k->setOnLight (light);
        const auto line = message.isNotEmpty() ? message : toneStatus.isNotEmpty() ? toneStatus
                        : namDescription.isNotEmpty() ? namDescription.fromFirstOccurrenceOf ("  -  ", false, false)
                                                      : juce::String ("Drop a .nam on this page or find one on TONE3000. All knobs at 5 = the capture as it is.");
        channelCards.setNamText (namDescription.upToFirstOccurrenceOf ("  -  ", false, false), line,
                                 message.isNotEmpty() ? Colours::ledRed : (toneStatus.isNotEmpty() ? Colours::accent : Colours::textFaint), dragOver);
        if (relayout)
            layoutPage();
        repaint();
    }
    for (auto* k : { &gainKnob, &bassKnob, &midKnob, &trebleKnob, &presenceKnob, &depthKnob, &masterKnob, &gateKnob, &levelKnob,
                     &namInputKnob, &namBassKnob, &namMidKnob, &namTrebleKnob, &namPresenceKnob, &namDepthKnob, &namOutputKnob })
        k->setAlpha (on ? 1.0f : 0.45f);
}

bool AmpCabSection::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("nam"))
            return true;
    return false;
}

void AmpCabSection::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    channel = -2;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("nam"))
        {
            loadNam (juce::File (f));
            break;
        }
    repaint();
}

void AmpCabSection::setChoice (const char* id, int index)
{
    if (auto* param = state.getParameter (id))
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost (param->convertTo0to1 ((float) index));
        param->endChangeGesture();
    }
}

void AmpCabSection::loadNam (const juce::File& file)
{
    message = processor.loadNamModel (file, namSlot());
    messageTicks = message.isNotEmpty() ? 150 : 0;
    if (message.isEmpty())
        setChoice (ParamIDs::ampIdsFor (rig).channel, AmpBlock::nam);   // loading a capture means you want to hear it
    repaint();
}

void AmpCabSection::choose()
{
    const auto current = processor.getNamModelFile (namSlot());
    chooser = std::make_unique<juce::FileChooser> (juce::String ("Load a NAM capture into rig ") + (rig == 0 ? "A" : "B"),
                                                   current.existsAsFile() ? current.getParentDirectory()
                                                                          : juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   "*.nam");
    juce::Component::SafePointer<AmpCabSection> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr && fc.getResult().existsAsFile())
                                  safe->loadNam (fc.getResult());
                          });
}
