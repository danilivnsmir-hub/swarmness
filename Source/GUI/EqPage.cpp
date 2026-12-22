#include "Pages.h"
#include "PageHelpers.h"

using namespace Theme;
using namespace PageHelpers;

//==============================================================================
EqPage::EqPage (SwarmnessAudioProcessor& p)
    : processor (p), state (p.getAPVTS()),
      combTitle ("COMB", "graphic EQ", "COMB - a 10-band graphic EQ (+/-12 dB) with LEVEL: drag the faders, or the curve. "
                                       "Behind the curve: the plug-in's output spectrum"),
      carveTitle ("CARVE", "parametric EQ", "CARVE - a parametric EQ: 24 dB/oct LOW / HIGH CUT, two shelves and three bells. Drag a point on "
                                            "the curve (the wheel = Q, double-click = reset) or pick a band for its knobs"),
      combGraph (p.getAPVTS(), 13.0f), carveGraph (p.getAPVTS(), 19.0f)
{
    addAndMakeVisible (combTitle);
    addAndMakeVisible (carveTitle);
    // an EQ is read by its numbers: these knobs always show their values
    for (auto* k : { &lowCutKnob, &highCutKnob, &lowFreqKnob, &lowGainKnob, &highFreqKnob, &highGainKnob })
        k->setAlwaysShowValue (true);
    for (auto* arr : { &bellFreqKnobs, &bellGainKnobs, &bellQKnobs })
        for (auto& k : *arr)
            k.setAlwaysShowValue (true);
    using namespace ParamIDs;
    setBufferedToImage (true);

    auto attachPower = [this] (PowerButton& b, const char* id, const juce::String& tip)
    {
        addAndMakeVisible (b);
        b.setTooltip (tip);
        buttonAttachments.push_back (std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, id, b));
        MidiLearnable::tag (b, id);
    };
    attachPower (combPower, geqOn, "COMB graphic EQ on / off");
    attachPower (carvePower, peqOn, "CARVE parametric EQ on / off");

    // COMB
    combGraph.response = [this] (double f)
    {
        std::array<float, swarm::GraphicEq::numBands> gains {};
        for (size_t b = 0; b < gains.size(); ++b)
            gains[b] = state.getRawParameterValue (geqBands[b])->load();
        return swarm::GraphicEq::responseDb (gains, state.getRawParameterValue (geqLevel)->load(), 48000.0, f);
    };
    combGraph.markerFreqs = { 31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0 };
    combGraph.setAnalyser (&p.getSpectrumTap(), [&p] { return p.getCurrentSampleRate(); });
    combGraph.setInterceptsMouseClicks (false, false);
    combGraph.setTooltip ("COMB's curve: what the ten faders and LEVEL do together");
    addAndMakeVisible (combGraph);

    static const char* combCaptions[] { "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k" };
    for (int b = 0; b <= swarm::GraphicEq::numBands; ++b)
    {
        const bool level = b == swarm::GraphicEq::numBands;
        auto f = std::make_unique<Fader> (level ? juce::String ("LEVEL") : juce::String (combCaptions[b]), true);
        f->setCompact (true);
        f->attach (state, level ? geqLevel : geqBands[b],
                   level ? juce::String ("LEVEL: output of the COMB EQ, +/-12 dB")
                         : "COMB " + juce::String (combCaptions[b]) + " Hz band, +/-12 dB (double-click = 0)");
        f->getSlider().setDoubleClickReturnValue (true, 0.0);
        addAndMakeVisible (*f);
        combFaders.push_back (std::move (f));
    }

    // CARVE
    carveGraph.nodes = { { "LC", peqHpFreq, nullptr, nullptr }, { "L", peqLowFreq, peqLowGain, nullptr } };
    for (int i = 0; i < peqMaxBells; ++i)
        carveGraph.nodes.push_back ({ juce::String (i + 1), peqBell (i).freq, peqBell (i).gain, peqBell (i).q, peqBell (i).on });
    carveGraph.nodes.push_back ({ "H", peqHighFreq, peqHighGain, nullptr });
    carveGraph.nodes.push_back ({ "HC", peqLpFreq, nullptr, nullptr });
    auto settingsNow = [this]
    {
        auto v = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
        swarm::ParametricEq::Settings s;
        s.hpHz = v (peqHpFreq);   s.lpHz = v (peqLpFreq);
        s.lowHz = v (peqLowFreq); s.lowDb = v (peqLowGain);
        s.highHz = v (peqHighFreq); s.highDb = v (peqHighGain);
        for (size_t i = 0; i < (size_t) peqMaxBells; ++i)
        {
            const auto& bell = peqBell ((int) i);
            s.bellOn[i] = v (bell.on) > 0.5f;
            s.bellHz[i] = v (bell.freq);
            s.bellDb[i] = v (bell.gain);
            s.bellQ[i] = v (bell.q);
        }
        return s;
    };
    carveGraph.response = [settingsNow] (double f) { return swarm::ParametricEq::responseDb (settingsNow(), 48000.0, f); };
    carveGraph.nodeResponse = [settingsNow] (int node, double f) { return swarm::ParametricEq::bandResponseDb (settingsNow(), node, 48000.0, f); };
    carveGraph.setAnalyser (&p.getSpectrumTap(), [&p] { return p.getCurrentSampleRate(); });
    carveGraph.onNodeSelected = [this] (int node)
    {
        if (node >= 1 && node <= peqMaxBells + 2)
            selectBand (node - 1);
    };
    carveGraph.onAddAt = [this] (double f, float db) { addBandAt (f, db); };
    carveGraph.onRemove = [this] (int node) { removeBand (node - 2); };
    carveGraph.onListen = [this] (int node) { listenTo (node); };
    carveGraph.setTooltip ("Drag the nodes (hold Shift = fine), mouse wheel on a bell = Q, double-click a node = reset. "
                           "Double-click the curve = a new band there (up to 8), right-click or hold a band = remove it. "
                           "Alt + drag = hear only that band. LC / HC = 24 dB/oct low / high cut. Behind the curve: the plug-in's output spectrum");
    addAndMakeVisible (carveGraph);

    bandSelector.onSelect = [this] (int i)
    {
        // a faint bell is not on the curve yet: a click puts it back where it was
        if (i >= 1 && i <= peqMaxBells && state.getRawParameterValue (peqBell (i - 1).on)->load() < 0.5f)
        {
            const auto& bell = peqBell (i - 1);
            addBand (i - 1, state.getRawParameterValue (bell.freq)->load(), state.getRawParameterValue (bell.gain)->load(),
                     state.getRawParameterValue (bell.q)->load());
        }
        selectBand (i);
    };
    bandSelector.setTooltip ("Which band the knobs edit (or click a node in the graph). Faint numbers are bands not in use: a click adds one");
    addAndMakeVisible (bandSelector);

    listenToggle.setTooltip ("LISTEN: while you drag a node, hear only its band - sweep it to find the frequency that rings or honks, "
                             "then cut it. Let go and the whole sound is back. Alt + drag does the same without this switch");
    listenToggle.onClick = [this] { setListen (listenToggle.getToggleState()); };
    addAndMakeVisible (listenToggle);

    lowCutKnob .attach (state, peqHpFreq, "LOW CUT: 24 dB/oct high-pass - tighten the low end before (or after) the fuzz. Fully left = off");
    highCutKnob.attach (state, peqLpFreq, "HIGH CUT: 24 dB/oct low-pass - tame fizz. Fully right = off");
    lowFreqKnob .attach (state, peqLowFreq,  "FREQ: the low shelf's frequency");
    lowGainKnob .attach (state, peqLowGain,  "GAIN: the low shelf's boost / cut");
    highFreqKnob.attach (state, peqHighFreq, "FREQ: the high shelf's frequency");
    highGainKnob.attach (state, peqHighGain, "GAIN: the high shelf's boost / cut");
    for (size_t i = 0; i < (size_t) peqMaxBells; ++i)
    {
        const auto n = juce::String ((int) i + 1);
        const auto& bell = peqBell ((int) i);
        bellFreqKnobs[i].attach (state, bell.freq, "FREQ: bell " + n + "'s frequency");
        bellGainKnobs[i].attach (state, bell.gain, "GAIN: bell " + n + "'s boost / cut");
        bellQKnobs[i]   .attach (state, bell.q,    "Q: bell " + n + "'s width - low = broad, high = a narrow notch / peak");
    }
    for (auto* k : { &lowCutKnob, &highCutKnob })
        addAndMakeVisible (k);
    for (auto* k : { &lowFreqKnob, &lowGainKnob, &highFreqKnob, &highGainKnob })
        addChildComponent (k);
    for (size_t i = 0; i < (size_t) peqMaxBells; ++i)
        for (auto* k : { &bellFreqKnobs[i], &bellGainKnobs[i], &bellQKnobs[i] })
            addChildComponent (k);

    selectBand (1);
}

EqPage::~EqPage()
{
    processor.setCarveListen (0.0f, 0.0f);   // never left listening to one band
}

void EqPage::addBand (int bell, double freq, float db, float q)
{
    using namespace ParamIDs;
    const UndoHistory::Transaction step (&processor.getUndo(), "ADD BAND " + juce::String (bell + 1));
    const auto& ids = peqBell (bell);
    for (auto [id, value] : { std::pair { ids.freq, (float) freq }, { ids.gain, db }, { ids.q, q }, { ids.on, 1.0f } })
        if (auto* prm = state.getParameter (id))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 (value));
            prm->endChangeGesture();
        }
}

bool EqPage::addBandAt (double freq, float db)
{
    for (int i = 0; i < ParamIDs::peqMaxBells; ++i)
        if (state.getRawParameterValue (ParamIDs::peqBell (i).on)->load() < 0.5f)
        {
            addBand (i, freq, db, 1.0f);
            selectBand (i + 1);
            return true;
        }
    return false;
}

void EqPage::removeBand (int bell)
{
    if (bell < 0 || bell >= ParamIDs::peqMaxBells)
        return;
    {
        const UndoHistory::Transaction step (&processor.getUndo(), "REMOVE BAND " + juce::String (bell + 1));
        if (auto* prm = state.getParameter (ParamIDs::peqBell (bell).on))
        {
            prm->beginChangeGesture();
            prm->setValueNotifyingHost (0.0f);
            prm->endChangeGesture();
        }
    }
    if (selectedBand == bell + 1)
        selectBand (0);
}

void EqPage::setListen (bool on)
{
    listenToggle.setToggleState (on, juce::dontSendNotification);
    carveGraph.setListenArmed (on);
}

void EqPage::listenTo (int node)
{
    using namespace ParamIDs;
    auto v = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
    const int bell = node - 2;
    if (node < 0)
        processor.setCarveListen (0.0f, 0.0f);
    else if (bell >= 0 && bell < peqMaxBells)
        processor.setCarveListen (v (peqBell (bell).freq), juce::jmax (1.0f, v (peqBell (bell).q)));
    else
    {
        // shelves and cuts: the band around their corner
        const float hz = node == 0 ? v (peqHpFreq) : node == 1 ? v (peqLowFreq) : node == peqMaxBells + 2 ? v (peqHighFreq) : v (peqLpFreq);
        processor.setCarveListen (juce::jlimit (30.0f, 16000.0f, hz), 1.4f);
    }
}

void EqPage::selectBand (int band)
{
    constexpr int high = ParamIDs::peqMaxBells + 1;
    selectedBand = juce::jlimit (0, high, band);
    bandSelector.setSelectedIndex (selectedBand);
    carveGraph.setSelectedNode (selectedBand + 1);

    lowFreqKnob.setVisible (selectedBand == 0);
    lowGainKnob.setVisible (selectedBand == 0);
    highFreqKnob.setVisible (selectedBand == high);
    highGainKnob.setVisible (selectedBand == high);
    for (int i = 0; i < ParamIDs::peqMaxBells; ++i)
    {
        const bool v = selectedBand == i + 1;
        bellFreqKnobs[(size_t) i].setVisible (v);
        bellGainKnobs[(size_t) i].setVisible (v);
        bellQKnobs[(size_t) i].setVisible (v);
    }
}

void EqPage::setView (int v)
{
    v = juce::jlimit (0, 1, v);
    if (v == view)
        return;
    view = v;
    const bool comb = view == 0;
    combPower.setVisible (comb);
    combTitle.setVisible (comb);
    carveTitle.setVisible (! comb);
    combGraph.setVisible (comb);
    for (auto& f : combFaders)
        f->setVisible (comb);
    for (auto* c : std::initializer_list<juce::Component*> { &carvePower, &carveGraph, &bandSelector, &listenToggle, &lowCutKnob, &highCutKnob })
        c->setVisible (! comb);
    if (comb)
    {
        for (auto* k : { &lowFreqKnob, &lowGainKnob, &highFreqKnob, &highGainKnob })
            k->setVisible (false);
        for (auto* arr : { &bellFreqKnobs, &bellGainKnobs, &bellQKnobs })
            for (auto& k : *arr)
                k.setVisible (false);
    }
    else
    {
        selectBand (selectedBand);
    }
    resized();
    repaint();
}

void EqPage::resized()
{
    const auto page = getLocalBounds();
    combArea = carveArea = page.toFloat();
    combPower.setBounds (titleLedBounds (combArea));
    carvePower.setBounds (titleLedBounds (carveArea));
    combTitle.placeIn (PageLayout::titleRow (page));
    carveTitle.placeIn (PageLayout::titleRow (page));

    // COMB: the curve across the top, the eleven faders under it
    {
        const int top = PageLayout::heroTop, graphH = 110;
        combGraph.setBounds (PageLayout::margin, top, page.getWidth() - 2 * PageLayout::margin, graphH);
        const int fw = 64, n = (int) combFaders.size(), fx = (page.getWidth() - fw * n) / 2, fy = top + graphH + 6;
        for (int i = 0; i < n; ++i)
            combFaders[(size_t) i]->setBounds (fx + fw * i, fy, fw, page.getHeight() - 8 - fy);
    }

    // CARVE: the curve across the top; the cuts, and the band picked (its selector over its knobs) in the strip
    carveGraph.setBounds (PageLayout::heroArea (page));
    carveDecor = PageLayout::layoutStrip (PageLayout::stripArea (page),
                                          { { "CUTS  24 dB/OCT", { { &lowCutKnob, false }, { &highCutKnob, false } } },
                                            { " ", { { &bellFreqKnobs[0], false }, { &bellGainKnobs[0], false }, { &bellQKnobs[0], false } } } });
    PageLayout::placeRight (PageLayout::titleRow (page), { { &listenToggle, 80 } });
    const auto f = bellFreqKnobs[0].getBounds(), gn = bellGainKnobs[0].getBounds(), q = bellQKnobs[0].getBounds();
    for (size_t i = 1; i < (size_t) ParamIDs::peqMaxBells; ++i)
    {
        bellFreqKnobs[i].setBounds (f);
        bellGainKnobs[i].setBounds (gn);
        bellQKnobs[i].setBounds (q);
    }
    lowFreqKnob.setBounds (f.translated ((gn.getX() - f.getX()) / 2, 0));
    lowGainKnob.setBounds (gn.translated ((q.getX() - gn.getX()) / 2, 0));
    highFreqKnob.setBounds (lowFreqKnob.getBounds());
    highGainKnob.setBounds (lowGainKnob.getBounds());
    if (carveDecor.tags.size() == 2)
    {
        const auto tag = carveDecor.tags[1].first.toNearestInt();
        bandSelector.setBounds (juce::Rectangle<int> (tag.getCentreX() - 190, PageLayout::stripArea (page).getY() - 4, 380, 22)
                                    .constrainedWithin (page.reduced (PageLayout::margin, 0)));
        carveDecor.tags.pop_back();
    }
}

void EqPage::paint (juce::Graphics& g)
{
    drawPanel (g, getLocalBounds().toFloat());
    if (view == 1)
        PageLayout::paintStripDecor (g, carveDecor, carveOn);
}

void EqPage::tick()
{
    combPower.setEngaged (engagedNow (processor, Chain::comb));
    carvePower.setEngaged (engagedNow (processor, Chain::carve));
    const bool c = combPower.getToggleState() || engagedNow (processor, Chain::comb);
    const bool v = carvePower.getToggleState() || engagedNow (processor, Chain::carve);
    if (c != combOn || v != carveOn)
    {
        combOn = c;
        carveOn = v;
        combTitle.setActive (c);
        carveTitle.setActive (v);
        repaint();
    }
    for (auto& f : combFaders)
        f->setAlpha (combOn ? 1.0f : 0.45f);
    combGraph.setAlpha (combOn ? 1.0f : 0.5f);
    combGraph.tick();
    carveGraph.tick();
    // the bands in use: faint numbers for the rest; the knobs leave a band that was removed (undo, a preset...)
    std::vector<bool> faint ((size_t) ParamIDs::peqMaxBells + 2, false);
    for (int i = 0; i < ParamIDs::peqMaxBells; ++i)
        faint[(size_t) i + 1] = state.getRawParameterValue (ParamIDs::peqBell (i).on)->load() < 0.5f;
    bandSelector.setDimmed (faint);
    if (selectedBand >= 1 && selectedBand <= ParamIDs::peqMaxBells && faint[(size_t) selectedBand] && view == 1)
        selectBand (0);
    listenToggle.setAlpha (carveOn ? 1.0f : 0.45f);
    if (! combGraph.isShowing() && ! carveGraph.isShowing())
        processor.getSpectrumTap().setActive (false);
}
