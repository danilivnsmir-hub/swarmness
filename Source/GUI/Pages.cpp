#include "Pages.h"
#include "ArtCache.h"
#include "GraphGeometry.h"
#include "AmpFaceplate.h"

using namespace Theme;

namespace
{
    constexpr double kMinHz = 20.0, kMaxHz = 20000.0;

    void drawPanelTitle (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title, const juce::String& subtitle, bool active)
    {
        auto row = area.reduced (16.0f, 0.0f).withTrimmedTop (8.0f).withHeight (26.0f);
        drawSectionTitle (g, row, title, active, false);   // the block's PowerButton is the LED
        g.setFont (font (12.5f, true));
        g.setColour (Colours::textFaint);
        g.drawText (subtitle, row.withTrimmedLeft (22.0f + (float) juce::GlyphArrangement::getStringWidthInt (displayFont (23.0f), title) + 12.0f),
                    juce::Justification::centredLeft, false);
    }

    /** The block is sounding right now (its switch, or a stomp / footswitch holding it on). */
    bool engagedNow (SwarmnessAudioProcessor& p, int block)
    {
        return (p.getMeters().engagedBlocks.load (std::memory_order_relaxed) & (1u << block)) != 0;
    }

    juce::String hzLabel (double f)
    {
        return f >= 1000.0 ? juce::String (f / 1000.0, 0) + "k" : juce::String ((int) f);
    }

    /** TONE3000 scopes a pick to one NAM architecture: ask which (the last one is ticked). */
    void tone3000Menu (SwarmnessAudioProcessor& processor, juce::Component& button, Tone3000::Target target, int slot = 0)
    {
        if (! Tone3000::isConfigured())
        {
            processor.browseTone3000 (target, Tone3000::Architecture::a1, slot);
            return;
        }
        const bool a2 = processor.lastTone3000Architecture == Tone3000::Architecture::a2;
        juce::PopupMenu menu;
        menu.addSectionHeader ("TONE3000: which captures?");
        menu.addItem (1, "A2 captures - the new NAM standard (with LITE)", true, a2);
        menu.addItem (2, "A1 captures - the classic ones", true, ! a2);
        juce::Component::SafePointer<juce::Component> safe (&button);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&button),
                            [&processor, safe, target, slot] (int r)
                            {
                                if (r == 0 || safe == nullptr) return;
                                processor.browseTone3000 (target, r == 1 ? Tone3000::Architecture::a2 : Tone3000::Architecture::a1, slot);
                            });
    }
}

//==============================================================================
EqGraph::EqGraph (juce::AudioProcessorValueTreeState& s, float range) : state (s), dbRange (range)
{
}

void EqGraph::setAnalyser (SpectrumTap* t, std::function<double()> sr)
{
    tap = t;
    getSampleRate = std::move (sr);
}

void EqGraph::setSelectedNode (int index)
{
    if (selected != index)
    {
        selected = index;
        repaint();
    }
}

float EqGraph::xForFreq (double f) const noexcept
{
    const auto r = plotArea();
    return r.getX() + r.getWidth() * (float) (std::log (juce::jlimit (kMinHz, kMaxHz, f) / kMinHz) / std::log (kMaxHz / kMinHz));
}

double EqGraph::freqForX (float x) const noexcept
{
    const auto r = plotArea();
    return kMinHz * std::pow (kMaxHz / kMinHz, (double) ((x - r.getX()) / r.getWidth()));
}

float EqGraph::yForDb (float db) const noexcept
{
    const auto r = plotArea();
    return r.getCentreY() - db / dbRange * (r.getHeight() * 0.5f - 8.0f);
}

float EqGraph::dbForY (float y) const noexcept
{
    const auto r = plotArea();
    return (r.getCentreY() - y) / (r.getHeight() * 0.5f - 8.0f) * dbRange;
}

float EqGraph::paramValue (const char* id) const
{
    return state.getRawParameterValue (id)->load();
}

void EqGraph::setParamValue (const char* id, float value)
{
    if (auto* p = state.getParameter (id))
        p->setValueNotifyingHost (p->convertTo0to1 (value));
}

juce::Point<float> EqGraph::nodePosition (int index) const
{
    const auto& n = nodes[(size_t) index];
    const double f = paramValue (n.freqId);
    const auto r = plotArea();
    const float x = juce::jlimit (r.getX() + 11.0f, r.getRight() - 11.0f, xForFreq (f));
    const float db = n.gainId != nullptr ? paramValue (n.gainId) : (response != nullptr ? response (f) : 0.0f);
    return { x, juce::jlimit (plotArea().getY() + 8.0f, plotArea().getBottom() - 8.0f, yForDb (db)) };
}

bool EqGraph::isNodeShown (int index) const
{
    const auto& n = nodes[(size_t) index];
    return n.onId == nullptr || paramValue (n.onId) > 0.5f;
}

int EqGraph::nodeAt (juce::Point<float> p) const
{
    int best = -1;
    float bestDist = 14.0f;
    for (int i = 0; i < (int) nodes.size(); ++i)
    {
        if (! isNodeShown (i))
            continue;
        const float d = nodePosition (i).getDistanceFrom (p);
        if (d < bestDist)
        {
            bestDist = d;
            best = i;
        }
    }
    return best;
}

void EqGraph::tick()
{
    if (! isShowing())
        return;   // the page switches the shared analyser off when neither graph shows (COMB and CARVE share it)

    bool dirty = false;

    // Analyser: pull the output, FFT the latest window
    if (tap != nullptr)
    {
        tap->setActive (true);
        int pulled = 0;
        for (int n; (n = tap->pull (pullBuffer.data(), (int) pullBuffer.size())) > 0;)
        {
            pulled += n;
            for (int i = 0; i < n; ++i)
            {
                ring[(size_t) ringPos] = pullBuffer[(size_t) i];
                ringPos = (ringPos + 1) % fftSize;
            }
        }

        if (pulled > 0)
        {
            for (int i = 0; i < fftSize; ++i)
                fftData[(size_t) i] = ring[(size_t) ((ringPos + i) % fftSize)];
            std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
            window.multiplyWithWindowingTable (fftData.data(), (size_t) fftSize);
            fft.performFrequencyOnlyForwardTransform (fftData.data());
            const float norm = 4.0f / (float) fftSize;   // Hann coherent gain 0.5, one-sided
            for (size_t i = 0; i < spectrum.size(); ++i)
            {
                const float db = juce::Decibels::gainToDecibels (fftData[i] * norm, -120.0f);
                spectrum[i] = juce::jmax (db, spectrum[i] - 1.6f);   // fast attack, slow fall
            }
            haveSpectrum = true;
            dirty = true;
        }
        else if (haveSpectrum)
        {
            for (auto& v : spectrum)
                v -= 1.6f;
            dirty = true;
        }
    }

    // Curve changes (probe the response - cheap and catches every parameter)
    std::vector<float> probe;
    probe.reserve (40);
    for (int i = 0; i < 32; ++i)
        probe.push_back (response != nullptr ? response (kMinHz * std::pow (kMaxHz / kMinHz, i / 31.0)) : 0.0f);
    for (const auto& n : nodes)
    {
        probe.push_back (paramValue (n.freqId));
        if (n.onId != nullptr)
            probe.push_back (paramValue (n.onId));
    }
    if (probe != lastParamValues)
    {
        lastParamValues = std::move (probe);
        dirty = true;
    }

    if (dirty)
        repaint();
}

void EqGraph::paint (juce::Graphics& g)
{
    const auto r = plotArea();

    // Grid (cached)
    const float scale = juce::jmax (0.25f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int gw = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)), gh = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
    if (grid.isNull() || grid.getWidth() != gw || grid.getHeight() != gh)
    {
        grid = juce::Image (juce::Image::ARGB, gw, gh, true);
        juce::Graphics gg (grid);
        gg.addTransform (juce::AffineTransform::scale (scale));
        Ink::graphInset (gg, r);

        gg.setFont (small (11.5f));
        for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        {
            const float x = xForFreq (f);
            juce::Path line;
            line.startNewSubPath (x, r.getY() + 3.0f);
            line.lineTo (x, r.getBottom() - 3.0f);
            Ink::dashed (gg, line, Ink::bone.withAlpha (0.10f), 0.9f, 1.5f, 4.0f);
            gg.setColour (juce::Colour (0xff8a7458));
            gg.drawText (hzLabel (f), juce::Rectangle<float> (x + 3.0f, r.getBottom() - 16.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        }
        const float step = 6.0f;
        const float top = std::floor (dbRange / step) * step;
        for (float db = -top; db <= top + 0.01f; db += step)
        {
            const float y = yForDb (db);
            if (std::abs (db) < 0.01f)
            {
                gg.setColour (Ink::bone.withAlpha (0.25f));
                gg.fillRect (juce::Rectangle<float> (r.getX() + 3.0f, y - 0.75f, r.getWidth() - 6.0f, 1.5f));
            }
            else
            {
                juce::Path line;
                line.startNewSubPath (r.getX() + 3.0f, y);
                line.lineTo (r.getRight() - 3.0f, y);
                Ink::dashed (gg, line, Ink::bone.withAlpha (0.08f), 0.9f, 1.5f, 4.0f);
            }
            if (std::abs (db) > 0.01f)
            {
                gg.setColour (juce::Colour (0xff8a7458));
                gg.drawText ((db > 0 ? "+" : "") + juce::String ((int) db), juce::Rectangle<float> (r.getX() + 4.0f, y - 7.0f, 28.0f, 14.0f),
                             juce::Justification::centredLeft, false);
            }
        }
        dots = juce::Image (juce::Image::ARGB, gw, gh, true);
        juce::Graphics dg (dots);
        dg.addTransform (juce::AffineTransform::scale (scale));
        juce::Path all;
        all.addRectangle (r);
        Ink::halftone (dg, all, r, Ink::ink.withAlpha (0.35f), 3.5f, [] (juce::Point<float>) { return 0.5f; });
    }
    g.drawImage (grid, getLocalBounds().toFloat());

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (r.reduced (1.0f).toNearestInt());

    // Analyser
    if (tap != nullptr && haveSpectrum && getSampleRate != nullptr)
    {
        const double sr = getSampleRate();
        juce::Path spec;
        const float floorY = r.getBottom();
        spec.startNewSubPath (r.getX(), floorY);
        for (float x = r.getX(); x <= r.getRight(); x += 2.0f)
        {
            const double bin = freqForX (x) * fftSize / sr;
            const int b0 = juce::jlimit (1, (int) spectrum.size() - 2, (int) bin);
            const float frac = (float) (bin - b0);
            const float db = spectrum[(size_t) b0] + frac * (spectrum[(size_t) b0 + 1] - spectrum[(size_t) b0]);
            // -90..0 dBFS over the height, a gentle tilt (+3 dB/oct) so guitar reads flat
            const float tilted = db + 3.0f * (float) std::log2 (juce::jmax (1.0, freqForX (x) / 1000.0));
            spec.lineTo (x, juce::jmap (juce::jlimit (-90.0f, 0.0f, tilted), -90.0f, 0.0f, floorY, r.getY() + 6.0f));
        }
        spec.lineTo (r.getRight(), floorY);
        spec.closeSubPath();
        g.setGradientFill (juce::ColourGradient (Colours::accent.withAlpha (0.20f), 0.0f, r.getY(),
                                                 Colours::accentDeep.withAlpha (0.03f), 0.0f, r.getBottom(), false));
        g.fillPath (spec);
        g.setColour (Colours::accent.withAlpha (0.25f));
        g.strokePath (spec, juce::PathStrokeType (1.0f));
    }

    if (response == nullptr)
        return;

    auto curvePath = [&] (auto fn)
    {
        juce::Path p;
        bool first = true;
        for (float x = r.getX(); x <= r.getRight(); x += 1.5f)
        {
            const float y = juce::jlimit (r.getY() - 20.0f, r.getBottom() + 20.0f, yForDb (fn (freqForX (x))));
            if (first) p.startNewSubPath (x, y); else p.lineTo (x, y);
            first = false;
        }
        return p;
    };

    // Selected band on its own
    if (nodeResponse != nullptr && selected >= 0)
    {
        auto band = curvePath ([this] (double f) { return nodeResponse (selected, f); });
        juce::Path fill (band);
        fill.lineTo (r.getRight(), yForDb (0.0f));
        fill.lineTo (r.getX(), yForDb (0.0f));
        fill.closeSubPath();
        g.setColour (Colours::accentBright.withAlpha (0.10f));
        g.fillPath (fill);
        g.setColour (Colours::accentBright.withAlpha (0.35f));
        g.strokePath (band, juce::PathStrokeType (1.0f));
    }

    // The whole curve: boosts filled honey, cuts umber, both in halftone, the curve inked over them
    auto curve = curvePath (response);
    {
        const float zero = yForDb (0.0f);
        juce::Path area (curve);
        area.lineTo (r.getRight(), zero);
        area.lineTo (r.getX(), zero);
        area.closeSubPath();
        {
            juce::Graphics::ScopedSaveState s2 (g);
            g.reduceClipRegion (r.withBottom (zero).toNearestInt());
            g.setGradientFill (Ink::honey (r.withBottom (zero)));
            g.setOpacity (0.85f);
            g.fillPath (area);
        }
        {
            juce::Graphics::ScopedSaveState s2 (g);
            g.reduceClipRegion (r.withTop (zero).toNearestInt());
            g.setColour (juce::Colour (0xff5a2004).withAlpha (0.8f));
            g.fillPath (area);
        }
        juce::Graphics::ScopedSaveState s2 (g);
        g.reduceClipRegion (area);
        g.drawImage (dots, getLocalBounds().toFloat());
    }
    g.setColour (Colours::accent.withAlpha (0.3f));
    g.strokePath (curve, juce::PathStrokeType (9.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    Ink::path (g, curve, Colours::accentBright, 2.2f);

    // COMB's bands: cells on the curve, bone when the band is flat
    for (const double f : markerFreqs)
    {
        const auto c = juce::Point<float> (xForFreq (f), yForDb (response (f)));
        auto hex = hexagon (juce::Rectangle<float> (16.0f, 16.0f).withCentre (c), true);
        g.setColour (std::abs (response (f)) < 0.05f ? Ink::bone : Colours::accentBright);
        g.fillPath (hex);
        g.setColour (Ink::ink);
        g.strokePath (hex, juce::PathStrokeType (2.0f));
    }

    // Nodes: comb cells - cuts (no gain) in bone with their letters, bands dark with their number, the picked one honey
    for (int i = 0; i < (int) nodes.size(); ++i)
    {
        if (! isNodeShown (i))
            continue;
        const auto pos = nodePosition (i);
        const auto cell = juce::Rectangle<float> (24.0f, 24.0f).withCentre (pos);
        if (listening && i == dragging)
            Ink::glow (g, pos, 26.0f, 1.0f);   // LISTEN: this band is all that plays
        const auto hex = hexagon (cell, true);
        const bool sel = i == selected, hov = i == hovered || i == dragging, cut = nodes[(size_t) i].gainId == nullptr;
        if (sel)
            Ink::glow (g, pos, 12.0f, 0.9f);
        g.setColour (sel ? Colours::accentBright : cut ? Ink::bone : juce::Colour (hov ? 0xff4a3624 : 0xff3a2a1c));
        g.fillPath (hex);
        g.setColour (Ink::ink);
        g.strokePath (hex, juce::PathStrokeType (2.0f));
        g.setFont (label (11.0f));
        g.setColour (sel || cut ? Ink::ink : Ink::bone);
        g.drawText (nodes[(size_t) i].label, cell, juce::Justification::centred, false);
        if (sel && nodes[(size_t) i].qId != nullptr)
        {
            // the band's width as a bracket on the floor
            const float q = juce::jmax (0.1f, paramValue (nodes[(size_t) i].qId));
            const float half = juce::jlimit (6.0f, r.getWidth() * 0.4f, r.getWidth() * 0.09f / q);
            juce::Path bracket;
            bracket.startNewSubPath (pos.x - half, r.getBottom() - 22.0f);
            bracket.lineTo (pos.x - half, r.getBottom() - 16.0f);
            bracket.lineTo (pos.x + half, r.getBottom() - 16.0f);
            bracket.lineTo (pos.x + half, r.getBottom() - 22.0f);
            g.setColour (Colours::accentBright.withAlpha (0.75f));
            g.strokePath (bracket, juce::PathStrokeType (1.6f));
        }
    }
}

void EqGraph::mouseMove (const juce::MouseEvent& e)
{
    const int h = nodeAt (e.position);
    if (h != hovered)
    {
        hovered = h;
        setMouseCursor (h >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        repaint();
    }
}

void EqGraph::mouseDown (const juce::MouseEvent& e)
{
    const int at = nodeAt (e.position);
    if (at >= 0 && e.mods.isPopupMenu())
    {
        setSelectedNode (at);
        if (onNodeSelected != nullptr)
            onNodeSelected (at);
        showNodeMenu (at);
        return;
    }
    dragging = at;
    if (dragging < 0)
        return;
    setSelectedNode (dragging);
    if (onNodeSelected != nullptr)
        onNodeSelected (dragging);
    listening = (listenArmed || e.mods.isAltDown()) && onListen != nullptr;
    if (listening)
    {
        onListen (dragging);
        repaint();
    }
    const auto& n = nodes[(size_t) dragging];
    for (auto* id : { n.freqId, n.gainId })
        if (id != nullptr)
            if (auto* p = state.getParameter (id))
                p->beginChangeGesture();
}

void EqGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    const auto& n = nodes[(size_t) dragging];
    const bool fine = e.mods.isShiftDown();
    auto pos = e.position;
    if (fine)
        pos = e.mouseDownPosition + (e.position - e.mouseDownPosition) * 0.2f;
    setParamValue (n.freqId, (float) freqForX (pos.x));
    if (n.gainId != nullptr)
        setParamValue (n.gainId, juce::jlimit (-dbRange, dbRange, dbForY (pos.y)));
    if (listening)
        onListen (dragging);   // follows the node
    repaint();
}

void EqGraph::mouseUp (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    if (listening)
    {
        listening = false;
        onListen (-1);
        repaint();
    }
    const auto& n = nodes[(size_t) dragging];
    for (auto* id : { n.freqId, n.gainId })
        if (id != nullptr)
            if (auto* p = state.getParameter (id))
                p->endChangeGesture();
    const int held = dragging;
    dragging = -1;
    // a finger's long press without moving: the node's menu (a finger has no right button; a mouse held still is listening)
    if ((e.source.isTouch() || e.source.isPen()) && ! e.mouseWasDraggedSinceMouseDown() && e.getLengthOfMousePress() > 600 && n.onId != nullptr)
        showNodeMenu (held);
}

void EqGraph::showNodeMenu (int node)
{
    if (node < 0 || node >= (int) nodes.size() || nodes[(size_t) node].onId == nullptr || onRemove == nullptr)
        return;
    ++menuRequests;
    if (juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() == nullptr)
        return;   // no screen to show it on (a headless test run)
    juce::PopupMenu menu;
    menu.addItem (1, "Remove band " + nodes[(size_t) node].label);
    juce::Component::SafePointer<EqGraph> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(), [safe, node] (int result)
    {
        if (safe != nullptr && result == 1 && safe->onRemove != nullptr)
            safe->onRemove (node);
    });
}

void EqGraph::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int i = nodeAt (e.position);
    if (i < 0)
    {
        if (onAddAt != nullptr && plotArea().contains (e.position))
            onAddAt (freqForX (e.position.x), juce::jlimit (-dbRange, dbRange, dbForY (e.position.y)));
        return;
    }
    const auto& n = nodes[(size_t) i];
    // gain nodes: back to flat; cut nodes: switched off
    const char* id = n.gainId != nullptr ? n.gainId : n.freqId;
    if (auto* p = state.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (n.gainId != nullptr ? p->convertTo0to1 (0.0f) : p->getDefaultValue());
        p->endChangeGesture();
    }
}

void EqGraph::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int i = nodeAt (e.position);
    if (i < 0 || nodes[(size_t) i].qId == nullptr)
        return;
    const auto* id = nodes[(size_t) i].qId;
    if (auto* p = state.getParameter (id))
    {
        const float q = paramValue (id) * std::pow (2.0f, w.deltaY * (w.isReversed ? -1.0f : 1.0f) * 1.5f);
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (q));
        p->endChangeGesture();
    }
}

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

//==============================================================================
TailView::TailView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The reverb's tail: the gap of PRE-DELAY, the build-up and the decay (or the IR loaded), glowing with what rings now");
}

juce::String TailView::settingsKey() const
{
    auto& s = processor.getAPVTS();
    juce::String k;
    for (auto* id : { ParamIDs::revType, ParamIDs::revFreeze, ParamIDs::revPreDelay, ParamIDs::revDecay, ParamIDs::revSize, ParamIDs::revEarly,
                      ParamIDs::revDiffusion, ParamIDs::revShimmer, ParamIDs::revMix, ParamIDs::revTone, ParamIDs::revBass, ParamIDs::revMod,
                      ParamIDs::revWidth, ParamIDs::revOn })
        k << juce::String (s.getRawParameterValue (id)->load(), 3) << "|";
    return k + juce::String (processor.getReverbIRSeconds(), 3) + processor.getReverbIRDescription();
}

void TailView::tick (float wetLevel, bool on)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    clock.feed (on ? processor.getUiInputPeak() : 0.0f, now);   // the block off: no tail, no cursor
    const float before = glow, beforeT = cursorT;
    glow = juce::jmax (wetLevel, glow * 0.9f);
    cursorT = clock.secondsSince (now);
    const auto key = settingsKey();
    const bool settingsMoved = key != tickKey;
    tickKey = key;
    if (settingsMoved || std::abs (glow - before) > 0.004f || cursorT < spanS + 0.4f || beforeT < spanS + 0.4f)
    {
        ++repaints;
        repaint();
    }
}

void TailView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    auto& s = processor.getAPVTS();
    auto v = [&s] (const char* id) { return s.getRawParameterValue (id)->load(); };
    const int type = (int) v (ParamIDs::revType);
    const bool irMode = type == ReverbStage::impulse;
    const bool frozen = v (ParamIDs::revFreeze) > 0.5f;
    const float pd = v (ParamIDs::revPreDelay) * 0.001f;
    const float decay = v (ParamIDs::revDecay);
    const float size = v (ParamIDs::revSize) * 0.01f, early = v (ParamIDs::revEarly) * 0.01f;
    const float diffusion = v (ParamIDs::revDiffusion) * 0.01f, shimmer = v (ParamIDs::revShimmer) * 0.01f;
    const double irSeconds = processor.getReverbIRSeconds();
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();

    const juce::String key = juce::String (getWidth()) + "x" + juce::String (getHeight()) + "@" + juce::String (scale, 2) + "|" + settingsKey();
    const float mix = v (ParamIDs::revMix) * 0.01f, tone = v (ParamIDs::revTone) * 0.01f, lowDecay = v (ParamIDs::revBass);
    const float mod = v (ParamIDs::revMod) * 0.01f, width = v (ParamIDs::revWidth) / 150.0f;
    if (key != pictureKey || picture.isNull())
    {
        pictureKey = key;
        picture = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (r.getWidth() * scale)),
                               juce::jmax (1, juce::roundToInt (r.getHeight() * scale)), true);
        juce::Graphics pg (picture);
        pg.addTransform (juce::AffineTransform::scale (scale));
        Ink::graphInset (pg, r);

        const auto envelope = irMode ? processor.getReverbIREnvelope() : std::vector<float>();
        const bool nonlin = type == ReverbStage::reverse || type == ReverbStage::gated;
        const float nlLen = ReverbStage::nonlinSeconds (decay);
        const float total = irMode ? (float) juce::jmax (0.3, irSeconds + pd)
                                   : (nonlin ? juce::jmax (0.6f, pd + nlLen * 1.3f) : juce::jmax (0.6f, pd + decay * 1.05f));
        const auto plot = r.reduced (14.0f, 14.0f).withTrimmedBottom (20.0f);
        const float mid = plot.getCentreY(), half = plot.getHeight() * 0.5f - 3.0f;
        pxPerS = plot.getWidth() / total;
        plotX = plot.getX();
        plotArea = plot;
        spanS = total;
        tailTop.clear();
        auto xOf = [&] (float t) { return plot.getX() + t * pxPerS; };

        // the seconds: dotted lines and labels on the floor
        pg.setFont (small (11.0f));
        const float stepS = total > 8.0f ? 2.0f : (total > 3.0f ? 1.0f : (total > 1.2f ? 0.5f : 0.1f));
        for (float t = 0.0f; t <= total + 1.0e-3f; t += stepS)
        {
            juce::Path line;
            line.startNewSubPath (xOf (t), plot.getY());
            line.lineTo (xOf (t), plot.getBottom() + 2.0f);
            Ink::dashed (pg, line, Ink::bone.withAlpha (0.10f), 0.8f, 1.5f, 4.0f);
            pg.setColour (juce::Colour (0xff8a7458));
            pg.drawText (juce::String (t, stepS < 1.0f ? 1 : 0) + " s", juce::Rectangle<float> (xOf (t) + 4.0f, plot.getBottom() + 4.0f, 40.0f, 13.0f),
                         juce::Justification::centredLeft, false);
        }
        pg.setColour (Ink::bone.withAlpha (0.22f));
        pg.fillRect (juce::Rectangle<float> (plot.getX() - 6.0f, mid - 0.75f, plot.getWidth() + 6.0f, 1.5f));

        if (irMode && envelope.empty())
        {
            pg.setFont (heading (22.0f));
            pg.setColour (Colours::textDim);
            pg.drawText (headingText ("load an impulse response"), plot, juce::Justification::centred, false);
        }
        else
        {
            // the level at time t on a dB scale (-60 .. 0 dB): the decay reads as a straight slope
            auto toDisplay = [] (float gain) { return juce::jlimit (0.0f, 1.0f, (juce::Decibels::gainToDecibels (gain, -100.0f) + 60.0f) / 60.0f); };
            const float rise = type == ReverbStage::bloom ? 0.3f + 0.3f * size : 0.012f + 0.05f * size;
            auto env = [&] (float t) -> float
            {
                if (t < pd)
                    return 0.0f;
                const float tt = t - pd;
                if (irMode)
                {
                    const float pos = (float) (tt / irSeconds) * (float) (envelope.size() - 1);
                    const int i = (int) pos;
                    if (i >= (int) envelope.size() - 1)
                        return 0.0f;
                    return toDisplay (envelope[(size_t) i] + (pos - (float) i) * (envelope[(size_t) i + 1] - envelope[(size_t) i]));
                }
                if (frozen)
                    return juce::jmin (1.0f, tt / rise) * 0.8f;
                if (nonlin)
                {
                    if (tt >= nlLen)
                        return 0.0f;
                    const float u = tt / nlLen;
                    const float e = type == ReverbStage::reverse ? (0.08f + 0.92f * u * std::sqrt (u)) * juce::jmin (1.0f, (1.0f - u) / 0.06f)
                                                                 : (u < 0.78f ? 1.0f - 0.2f * u : (1.0f - u) / 0.22f * 0.84f);
                    return juce::jmin (1.0f, tt / 0.01f) * e;   // their shape, not a decay: drawn as it is, so the swell / the cut shows
                }
                return juce::jmin (1.0f, tt / rise) * toDisplay (std::pow (10.0f, -3.0f * tt / decay));
            };

            // the tail: one band, mirrored round the centre line - its height = MIX, its colour = TONE (dark amber to
            // pale honey), its edge grainy with less DIFFUSION and wavering with MOD, the halves pushed apart by WIDTH
            juce::Random rng (1234 + type);
            const float grain = 0.08f + 0.35f * (1.0f - diffusion);
            const float level = 0.6f + 0.4f * mix, split = 1.0f + 6.0f * width;
            juce::Path band;
            std::vector<juce::Point<float>> top;
            const float x0 = xOf (pd);
            for (float x = x0; x <= plot.getRight() + 0.01f; x += 2.0f)
            {
                const float wobble = 1.0f + 0.16f * mod * std::sin ((x - x0) * 0.07f) * std::sin ((x - x0) * 0.013f + 1.0f);
                const float e = env ((x - plot.getX()) / pxPerS) * level * wobble * (1.0f - grain + grain * rng.nextFloat());
                top.push_back ({ x, mid - split - juce::jmin (1.0f, e) * (half - split) });
            }
            if (top.size() > 1)
            {
                band.startNewSubPath (x0, mid - split);
                for (auto& p : top) band.lineTo (p);
                band.lineTo (top.back().x, mid - split);
                band.closeSubPath();
                band.startNewSubPath (x0, mid + split);
                for (auto& p : top) band.lineTo (p.x, 2.0f * mid - p.y);
                band.lineTo (top.back().x, mid + split);
                band.closeSubPath();
                const auto b = band.getBounds();
                const auto light = juce::Colour (0xff6a2a06).interpolatedWith (juce::Colour (0xfffff0b0), tone);
                const auto deep = juce::Colour (0xff3a1204).interpolatedWith (juce::Colour (0xffd9600a), tone);
                {
                    juce::Graphics::ScopedSaveState save (pg);
                    pg.reduceClipRegion (b.withBottom (mid).toNearestInt());
                    pg.setGradientFill (juce::ColourGradient (light, 0.0f, b.getY(), deep, 0.0f, mid, false));
                    pg.fillPath (band);
                }
                {
                    juce::Graphics::ScopedSaveState save (pg);
                    pg.reduceClipRegion (b.withTop (mid).toNearestInt());
                    pg.setGradientFill (juce::ColourGradient (light, 0.0f, b.getBottom(), deep, 0.0f, mid, false));
                    pg.fillPath (band);
                }
                // LOW DECAY: the lows as a darker core, ringing longer (or shorter) than the tail
                if (! irMode && ! nonlin && ! frozen)
                {
                    juce::Path core;
                    std::vector<juce::Point<float>> coreTop;
                    for (float x = x0; x <= plot.getRight() + 0.01f; x += 3.0f)
                    {
                        const float t = (x - plot.getX()) / pxPerS - pd;
                        const float e = juce::jmin (1.0f, t / rise) * juce::jlimit (0.0f, 1.0f,
                                            (juce::Decibels::gainToDecibels (std::pow (10.0f, -3.0f * t / (decay * lowDecay)), -100.0f) + 60.0f) / 60.0f);
                        coreTop.push_back ({ x, mid - split - e * level * (half - split) * 0.3f });
                    }
                    core.startNewSubPath (x0, mid - split);
                    for (auto& p : coreTop) core.lineTo (p);
                    core.lineTo (coreTop.back().x, mid - split);
                    core.closeSubPath();
                    core.startNewSubPath (x0, mid + split);
                    for (auto& p : coreTop) core.lineTo (p.x, 2.0f * mid - p.y);
                    core.lineTo (coreTop.back().x, mid + split);
                    core.closeSubPath();
                    pg.setColour (juce::Colour (0xff4a1804).withAlpha (0.5f));
                    pg.fillPath (core);
                    pg.setColour (Ink::ink.withAlpha (0.45f));
                    pg.strokePath (core, juce::PathStrokeType (1.0f));
                }
                Ink::halftone (pg, band, b, Ink::ink.withAlpha (0.42f), 3.6f, [mid, half] (juce::Point<float> p)
                {
                    return 0.25f + 0.5f * std::abs (p.y - mid) / half;   // darker towards the edge, like a rounded mass
                });
                pg.setColour (Ink::ink);
                pg.strokePath (band, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
                tailTop = top;
            }

            // the dry pluck at 0, the pre-delay's gap
            const auto dry = HauntGraph::shape (0, 0, xOf (0.0f), pxPerS, mid, half, -1, 1.0f);
            pg.setColour (Ink::bone);
            pg.fillPath (dry);
            pg.setColour (Ink::ink);
            pg.strokePath (dry, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
            // the early reflections: thin ghosts of the pluck between the pre-delay and the tail (EARLY sets how many and how loud)
            if (! irMode && ! nonlin && ! frozen)
            {
                const int count = 2 + juce::roundToInt (early * 6.0f);
                for (int k = 0; k < count; ++k)
                {
                    const float t = pd + 0.006f + 0.012f * (float) k * (0.6f + size);
                    const float h = half * (0.75f - 0.07f * (float) k) * (0.4f + 0.6f * early);
                    juce::Path spike;
                    spike.addTriangle (xOf (t) - 1.6f, mid, xOf (t) + 1.6f, mid, xOf (t), mid - h);
                    spike.addTriangle (xOf (t) - 1.6f, mid, xOf (t) + 1.6f, mid, xOf (t), mid + h);
                    pg.setColour (Colours::accentBright);
                    pg.fillPath (spike);
                    pg.setColour (Ink::ink);
                    pg.strokePath (spike, juce::PathStrokeType (0.8f));
                }
            }

            if (pd > 0.004f)
            {
                juce::Path gap;
                gap.startNewSubPath (xOf (0.0f) + 2.0f, plot.getY() + 6.0f);
                gap.lineTo (xOf (pd), plot.getY() + 6.0f);
                Ink::dashed (pg, gap, Colours::accentBright.withAlpha (0.8f), 1.2f, 4.0f, 3.0f);
                pg.setFont (label (10.5f));
                pg.setColour (Colours::accentBright.withAlpha (0.85f));
                pg.drawText ("PRE", juce::Rectangle<float> (xOf (pd) + 4.0f, plot.getY(), 30.0f, 12.0f), juce::Justification::centredLeft, false);
            }

            // where the decay ends (-60 dB), or the freeze
            if (frozen)
            {
                const auto c = juce::Point<float> (plot.getRight() - 26.0f, plot.getY() + 12.0f);
                juce::Path inf;
                inf.addEllipse (c.x - 13.0f, c.y - 6.0f, 13.0f, 12.0f);
                inf.addEllipse (c.x, c.y - 6.0f, 13.0f, 12.0f);
                Ink::path (pg, inf, Colours::accentBright, 2.2f);
            }
            else if (! irMode && ! nonlin && pd + decay < total)
            {
                juce::Path end;
                end.startNewSubPath (xOf (pd + decay), plot.getY() + 4.0f);
                end.lineTo (xOf (pd + decay), plot.getBottom());
                Ink::dashed (pg, end, Colours::accentBright.withAlpha (0.75f), 1.2f, 5.0f, 4.0f);
                pg.setFont (label (10.5f));
                pg.setColour (Colours::accentBright.withAlpha (0.85f));
                pg.drawText ("DECAY " + juce::String (decay, 1) + " S", juce::Rectangle<float> (xOf (pd + decay) - 84.0f, plot.getY(), 80.0f, 12.0f),
                             juce::Justification::centredRight, false);
            }

            // SHIMMER: sparks rising off the tail
            if (shimmer > 0.02f && top.size() > 8)
            {
                juce::Random sparks (77);
                const int count = 3 + juce::roundToInt (shimmer * 12.0f);
                for (int k = 0; k < count; ++k)
                {
                    const auto& p = top[(size_t) (sparks.nextInt ((int) top.size() / 2) + (int) top.size() / 8)];
                    const float rad = 2.5f + 3.0f * sparks.nextFloat();
                    const juce::Point<float> c (p.x + sparks.nextFloat() * 10.0f, p.y - 6.0f - sparks.nextFloat() * 18.0f);
                    if (c.y < plot.getY())
                        continue;
                    juce::Path star;
                    star.startNewSubPath (c.x, c.y - rad);
                    star.quadraticTo (c.x, c.y, c.x + rad, c.y);
                    star.quadraticTo (c.x, c.y, c.x, c.y + rad);
                    star.quadraticTo (c.x, c.y, c.x - rad, c.y);
                    star.quadraticTo (c.x, c.y, c.x, c.y - rad);
                    pg.setColour (juce::Colour (0xfffff1bd));
                    pg.fillPath (star);
                    pg.setColour (Ink::ink);
                    pg.strokePath (star, juce::PathStrokeType (0.8f));
                }
            }
        }
    }

    // live: the tail glows with what CRYPT plays now; from a pluck a cursor runs along it, lighting where the room is
    const float level = juce::jmin (1.0f, glow * 6.0f);
    g.drawImage (picture, r);   // the glows go over the picture (its inset is opaque)
    if (level > 0.02f)
        for (size_t i = 12; i < tailTop.size(); i += 40)
            if (plotArea.getCentreY() - tailTop[i].y > plotArea.getHeight() * 0.15f)
                Ink::glow (g, tailTop[i], 8.0f, 0.1f + 0.3f * level);
    if (cursorT < spanS + 0.4f && ! tailTop.empty())
    {
        const float x = plotX + cursorT * pxPerS, fade = juce::jlimit (0.0f, 1.0f, (spanS + 0.4f - cursorT) / 0.4f);
        const float mid = plotArea.getCentreY();
        // the stretch just behind the cursor, lit
        juce::Path glowBand;
        bool started = false;
        for (const auto& p : tailTop)
        {
            if (p.x < x - 40.0f || p.x > x)
                continue;
            if (! started) { glowBand.startNewSubPath (p.x, mid); started = true; }
            glowBand.lineTo (p);
        }
        if (started)
        {
            for (auto it = tailTop.rbegin(); it != tailTop.rend(); ++it)
                if (it->x >= x - 40.0f && it->x <= x)
                    glowBand.lineTo (it->x, 2.0f * mid - it->y);
            glowBand.closeSubPath();
            const auto b = glowBand.getBounds();
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xfffff1bd).withAlpha (0.0f), b.getX(), 0.0f,
                                                     juce::Colour (0xfffff1bd).withAlpha (0.55f * fade), b.getRight(), 0.0f, false));
            g.fillPath (glowBand);
        }
        auto nearest = std::min_element (tailTop.begin(), tailTop.end(), [x] (const auto& a, const auto& b) { return std::abs (a.x - x) < std::abs (b.x - x); });
        if (nearest != tailTop.end() && std::abs (nearest->x - x) < 3.0f && mid - nearest->y > 1.0f)
        {
            Ink::glow (g, *nearest, 14.0f, fade);
            Ink::glow (g, { nearest->x, 2.0f * mid - nearest->y }, 14.0f, fade);
        }
        if (x <= plotArea.getRight())
        {
            juce::Path line;
            line.startNewSubPath (x, plotArea.getY());
            line.lineTo (x, plotArea.getBottom());
            g.setColour (Colours::accent.withAlpha (0.3f * fade));
            g.strokePath (line, juce::PathStrokeType (6.0f));
            g.setColour (Colours::accentBright.withAlpha (0.85f * fade));
            g.strokePath (line, juce::PathStrokeType (1.4f));
        }
    }
}

//==============================================================================
ReverbPage::ReverbPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::crypt, ParamIDs::revOn, "CRYPT", "reverb",
                  "CRYPT - reverb: ten rooms and tanks or your own impulse response. FREEZE holds the tail as a pad, DUCK dips it while "
                  "you play, LOW CUT keeps it out of the low end. SPACE shapes the room. Switched off, the tail rings out "
                  "(TRAILS) or fades over RELEASE",
                  "CRYPT reverb on / off. Switching it off lets the tail ring out (TRAILS on) or fade over RELEASE (TRAILS off)"),
      typeSelector (*p.getAPVTS().getParameter (ParamIDs::revType),
                    { "SPRING", "ROOM", "CHAMBER", "PLATE", "HALL", "ABYSS", "BLOOM", "REVERSE", "GATED", "IR" }),
      shimmerInterval (*p.getAPVTS().getParameter (ParamIDs::revShimmerPitch), { "+OCT", "+5TH", "+OCT+5", "+2 OCT", "-OCT" }),
      tail (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (tail);

    typeSelector.setValueOrder ({ ReverbStage::spring, ReverbStage::room, ReverbStage::chamber, ReverbStage::plate, ReverbStage::hall,
                                  ReverbStage::abyss, ReverbStage::bloom, ReverbStage::reverse, ReverbStage::gated, ReverbStage::impulse });
    typeSelector.setTooltip ("SPRING = an amp's spring tank (drip and boing), ROOM = tight and close, CHAMBER = dense, mid-forward, "
                             "PLATE = smooth and bright, HALL = big, ABYSS = huge, dark, moving, BLOOM = the tail swells up slowly, "
                             "REVERSE = rises and stops, GATED = full, then cut off. IR = your impulse response");
    addAndMakeVisible (typeSelector);
    toggle (freezeToggle, revFreeze, "FREEZE: hold the tail - what is ringing stays as a pad while you play over it (the dry signal and the early "
                                     "reflections still pass). Let go, it goes back to DECAY over RELEASE. Right-click = MIDI learn a pedal");
    toggle (trailsToggle, revTrails, "TRAILS: switching CRYPT off - or bypassing the whole plug-in, or letting go of a footswitch - "
                                     "lets the tail ring out. Off: the tail fades over RELEASE");

    mixKnob     .attach (state, revMix,      "MIX: dry / reverb. 50% = both at full level, 100% = reverb only");
    decayKnob   .attach (state, revDecay,    "DECAY: reverb time (RT60) - how long the tail takes to fall by 60 dB. REVERSE / GATED: their length");
    sizeKnob    .attach (state, revSize,     "SIZE: the room - small and dense to vast and sparse (SPRING: the length of the springs)");
    preDelayKnob.attach (state, revPreDelay, "PRE-DELAY: gap before the reverb starts - keeps the attack clear");
    toneKnob    .attach (state, revTone,     "TONE: dark <-> bright (the highs also die faster when dark)");
    lowCutKnob  .attach (state, revLowCut,   "LOW CUT: removes lows from the reverb only - keeps heavy riffs from turning to mud");
    modKnob     .attach (state, revMod,      "MOD: slow movement in the tail - lush, and no metallic ringing");
    duckKnob    .attach (state, revDuck,     "DUCK: the reverb dips while you play and blooms in the gaps - big space without the mud");
    widthKnob   .attach (state, revWidth,    "WIDTH: the stereo spread of the tail - 0 = mono, 100% = as built, 150% = wider than the room");
    earlyKnob   .attach (state, revEarly,    "EARLY: the first reflections, before the dense tail - 50% = the type's own, 0 = none (a pure tail), "
                                             "100% = up front (the walls close by)");
    diffusionKnob.attach (state, revDiffusion, "DIFFUSION: 50% = the type's own. Less = grainy, you hear single echoes; more = a smooth, dense wash");
    bassKnob    .attach (state, revBass,     "LOW DECAY: how long the lows ring against the mids - x1 = the type's own, less = tighter, more = a boomy, dark tail");
    shimmerKnob .attach (state, revShimmer,  "SHIMMER: the tail goes back in through a pitch shifter (the interval on the right), so it climbs - "
                                             "angelic pads at +1 OCT, an organ at +5TH. FDN types only (not SPRING, REVERSE, GATED, IR)");
    releaseKnob .attach (state, revRelease,  "RELEASE: let go of FREEZE and the pad goes back to DECAY over this time. "
                                             "TRAILS off: how long the tail takes to fade when CRYPT is switched off");
    shimmerInterval.setTooltip ("SHIMMER interval: what every pass through the tail is shifted by");
    for (auto* k : { &mixKnob, &decayKnob, &sizeKnob, &preDelayKnob, &toneKnob, &lowCutKnob, &modKnob, &duckKnob, &widthKnob,
                     &earlyKnob, &diffusionKnob, &bassKnob, &shimmerKnob, &releaseKnob })
        addAndMakeVisible (k);
    addAndMakeVisible (shimmerInterval);

    loadButton.setTooltip ("Load an impulse response (WAV / AIFF / FLAC, up to 12 s). Or drop a file on this page");
    loadButton.onClick = [this] { chooseFile(); };
    clearButton.setTooltip ("Forget the impulse response");
    clearButton.onClick = [this] { processor.clearReverbIR(); message.clear(); };
    addAndMakeVisible (loadButton);
    addAndMakeVisible (clearButton);
}

void ReverbPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &typeSelector, 720 }, { &freezeToggle, 76 }, { &trailsToggle, 76 } });
    auto hero = heroArea();
    irArea = hero.removeFromRight (380).toFloat();
    hero.removeFromRight (10);
    tail.setBounds (hero);
    loadButton .setBounds ((int) irArea.getX() + 16, (int) irArea.getBottom() - 40, 150, 30);
    clearButton.setBounds (loadButton.getRight() + 10, loadButton.getY(), 90, 30);

    // the SPACE box (the IR box in IR mode): EARLY, DIFFUSION, LOW DECAY, SHIMMER + its interval
    shimmerInterval.setBounds ((int) irArea.getRight() - 12 - 250, (int) irArea.getY() + 10, 250, 20);
    {
        const std::vector<Knob*> space { &earlyKnob, &diffusionKnob, &bassKnob, &shimmerKnob };
        const float sw = juce::jmin (90.0f, (irArea.getWidth() - 24.0f) / (float) space.size());
        const float sx = irArea.getX() + (irArea.getWidth() - sw * (float) space.size()) * 0.5f;
        int k = 0;
        for (auto* kn : space)
        {
            const int cx = (int) (sx + sw * ((float) k++ + 0.5f));
            kn->setBounds (cx - 35, (int) irArea.getBottom() - 92, 70, 86);
        }
    }

    setStrip ({ { {}, { { &mixKnob, true }, { &decayKnob, true }, { &toneKnob, true } } },
                { {}, { { &sizeKnob, false }, { &preDelayKnob, false }, { &lowCutKnob, false }, { &modKnob, false },
                        { &duckKnob, false }, { &widthKnob, false }, { &releaseKnob, false } } } });
}


void ReverbPage::paintPage (juce::Graphics& g)
{
    const auto box = irArea;
    drawInset (g, box, 6.0f);
    g.setColour (dragHover ? Colours::accentBright : (irMode ? Colours::accent.withAlpha (0.6f) : Colours::panelBorder));
    g.drawRoundedRectangle (box, 6.0f, dragHover ? 2.0f : 1.0f);

    if (! irMode)
    {
        // SPACE: the controls that shape the room
        auto t = box.reduced (16.0f, 8.0f);
        g.setFont (displayFont (19.0f));
        g.setGradientFill (honeyGradient (t.withHeight (24.0f)));
        g.drawText ("SPACE", t.removeFromTop (24.0f), juce::Justification::centredLeft, false);
        if (dragHover)
        {
            g.setFont (font (13.0f));
            g.setColour (Colours::accentBright);
            g.drawText ("drop to load as IR", box.reduced (16.0f, 8.0f).withTrimmedLeft (90.0f).withHeight (24.0f),
                        juce::Justification::centredLeft, false);
        }
        return;
    }

    // IR box
    auto t = box.reduced (16.0f, 10.0f).withBottom ((float) loadButton.getY() - 6.0f);   // the text stays above the buttons
    g.setFont (displayFont (19.0f));
    g.setGradientFill (honeyGradient (t.withHeight (24.0f)));
    g.drawText ("IMPULSE RESPONSE", t.removeFromTop (24.0f), juce::Justification::centredLeft, false);
    t.removeFromTop (8.0f);

    g.setFont (font (15.0f, true));
    g.setColour (irDescription.isNotEmpty() ? Colours::text : Colours::textDim);
    g.drawFittedText (irDescription.isNotEmpty() ? irDescription : juce::String ("none loaded"), t.removeFromTop (22.0f).toNearestInt(),
                      juce::Justification::topLeft, 1, 0.8f);
    if (t.getHeight() < 14.0f)
        return;   // no room for the hint above the buttons

    g.setFont (font (13.0f));
    if (message.isNotEmpty())
    {
        g.setColour (Colours::ledRed);
        g.drawFittedText (message, t.toNearestInt(), juce::Justification::topLeft, juce::jmax (1, (int) (t.getHeight() / 16.0f)), 1.0f);
    }
    else
    {
        g.setColour (Colours::textFaint);
        juce::String hint = irDescription.isEmpty() ? "Load a WAV / AIFF / FLAC (halls, plates, cathedrals, spring captures...) or drop it here."
                                                    : "Playing through this IR. PRE-DELAY, TONE, LOW CUT, DUCK, WIDTH and MIX still work.";
        g.drawFittedText (hint, t.toNearestInt(), juce::Justification::topLeft, juce::jmax (1, (int) (t.getHeight() / 16.0f)), 1.0f);
    }
}

void ReverbPage::tick()
{
    EffectPage::tick();
    const int type = (int) state.getRawParameterValue (ParamIDs::revType)->load();
    const bool nowIr = type == ReverbStage::impulse;
    const auto desc = processor.getReverbIRDescription();
    if (messageTicks > 0 && --messageTicks == 0)
    {
        message.clear();
        repaint();
    }
    if (nowIr != irMode || desc != irDescription || type != shownType)
    {
        irMode = nowIr;
        irDescription = desc;
        shownType = type;
        repaint();
    }

    // what each type listens to: the rest is dimmed
    const bool fdn = ReverbStage::isFdnType (type), springType = type == ReverbStage::spring;
    const bool nonlin = type == ReverbStage::reverse || type == ReverbStage::gated;
    const float dim = 0.35f, live = on ? 1.0f : 0.6f;
    decayKnob.setAlpha (nowIr ? dim : live);
    sizeKnob.setAlpha (nowIr || nonlin ? dim : live);
    modKnob.setAlpha (fdn ? live : dim);
    freezeToggle.setAlpha (fdn || springType ? (on ? 1.0f : 0.6f) : dim);
    for (auto* k : { &mixKnob, &preDelayKnob, &toneKnob, &lowCutKnob, &duckKnob, &widthKnob, &releaseKnob })
        k->setAlpha (live);
    earlyKnob.setAlpha (fdn ? live : dim);
    diffusionKnob.setAlpha (fdn || nonlin ? live : dim);
    bassKnob.setAlpha (fdn ? live : dim);
    shimmerKnob.setAlpha (fdn ? live : dim);
    shimmerInterval.setAlpha (fdn && state.getRawParameterValue (ParamIDs::revShimmer)->load() > 0.5f ? live : dim);
    for (auto* c : std::initializer_list<juce::Component*> { &earlyKnob, &diffusionKnob, &bassKnob, &shimmerKnob, &shimmerInterval })
        c->setVisible (! nowIr);
    loadButton.setVisible (nowIr);
    clearButton.setVisible (nowIr);
    clearButton.setEnabled (irDescription.isNotEmpty());

    if (isVisible())   // the page shown (isShowing would also need a window on screen)
        tail.tick (processor.getMeters().reverbLevel.exchange (0.0f), on);
}

//==============================================================================
EchoView::EchoView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The repeats on a time line: each one is your note again, shaped by the mode (TAPE and ANALOG soften it, "
                "REVERSE swells it), left above / right below for PING-PONG and DUAL, under the dashed FEEDBACK line; they glow with what HAUNT plays");
}

juce::String EchoView::settingsKey() const
{
    auto& s = processor.getAPVTS();
    juce::String k;
    for (auto* id : { ParamIDs::dlMode, ParamIDs::dlStereo, ParamIDs::dlHold, ParamIDs::dlFeedback, ParamIDs::dlOn })
        k << juce::String (s.getRawParameterValue (id)->load(), 3) << "|";
    return k + juce::String (processor.getMeters().delayMs.load(), 1);
}

void EchoView::tick (float wetLevel, bool on)
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    clock.feed (on ? processor.getUiInputPeak() : 0.0f, now);   // the block off: no repeats, no cursor
    const float before = glow, beforeT = cursorT;
    glow = juce::jmax (wetLevel, glow * 0.9f);
    cursorT = clock.secondsSince (now);
    const auto key = settingsKey();
    const bool settingsMoved = key != tickKey;
    tickKey = key;
    if (settingsMoved || std::abs (glow - before) > 0.004f || (cursorT < spanS + 0.4f) || (beforeT < spanS + 0.4f))
    {
        ++repaints;
        repaint();
    }
}

void EchoView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    auto& s = processor.getAPVTS();
    auto v = [&s] (const char* id) { return s.getRawParameterValue (id)->load(); };
    HauntGraph::Settings set;
    set.mode = (int) v (ParamIDs::dlMode);
    set.stereo = (int) v (ParamIDs::dlStereo);
    set.hold = v (ParamIDs::dlHold) > 0.5f;
    set.feedback = juce::jmin (1.0f, v (ParamIDs::dlFeedback) * 0.01f);
    set.timeS = juce::jmax (0.01f, processor.getMeters().delayMs.load() * 0.001f);
    const float total = HauntGraph::span (set.timeS);
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();

    const juce::String key = juce::String (getWidth()) + "x" + juce::String (getHeight()) + "@" + juce::String (scale, 2) + "|"
                             + juce::String (set.mode) + juce::String (set.stereo) + (set.hold ? "h" : "") + "|"
                             + juce::String (set.feedback, 3) + "|" + juce::String (set.timeS, 4);
    if (key != pictureKey || picture.isNull())
    {
        pictureKey = key;
        picture = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (r.getWidth() * scale)),
                               juce::jmax (1, juce::roundToInt (r.getHeight() * scale)), true);
        juce::Graphics pg (picture);
        pg.addTransform (juce::AffineTransform::scale (scale));
        Ink::graphInset (pg, r);

        const auto plot = r.reduced (14.0f, 14.0f).withTrimmedBottom (20.0f);
        const float mid = plot.getCentreY(), amp = plot.getHeight() * 0.5f - 3.0f;
        pxPerS = plot.getWidth() / total;
        plotX = plot.getX();
        plotArea = plot;
        spanS = total;
        auto xOf = [&] (float t) { return plot.getX() + t * pxPerS; };

        // the beats: faint dotted lines and small triangles on the floor (the first in honey); the seconds
        for (int k = 0; k <= 64; ++k)
        {
            const float t = set.timeS * (float) k;
            if (t > total)
                break;
            const float x = xOf (t);
            juce::Path line;
            line.startNewSubPath (x, plot.getY());
            line.lineTo (x, plot.getBottom() + 2.0f);
            Ink::dashed (pg, line, Ink::bone.withAlpha (0.10f), 0.8f, 1.5f, 4.0f);
            juce::Path tri;
            tri.addTriangle (x, plot.getBottom() + 4.0f, x - 4.0f, plot.getBottom() + 10.0f, x + 4.0f, plot.getBottom() + 10.0f);
            pg.setColour (k == 0 ? Colours::accentBright : juce::Colour (0xff6b4a2a));
            pg.fillPath (tri);
            pg.setColour (Ink::ink);
            pg.strokePath (tri, juce::PathStrokeType (1.0f));
        }
        pg.setFont (small (11.0f));
        pg.setColour (juce::Colour (0xff8a7458));
        const float stepS = total > 4.0f ? 1.0f : (total > 1.6f ? 0.5f : 0.25f);
        for (float t = 0.0f; t <= total + 1.0e-3f; t += stepS)
            pg.drawText (juce::String (t, stepS < 0.5f ? 2 : 1) + " s", juce::Rectangle<float> (xOf (t) + 6.0f, plot.getBottom() + 4.0f, 44.0f, 13.0f),
                         juce::Justification::centredLeft, false);

        // the centre line; L and R when the sides differ
        pg.setColour (Ink::bone.withAlpha (0.22f));
        pg.fillRect (juce::Rectangle<float> (plot.getX() - 6.0f, mid - 0.75f, plot.getWidth() + 6.0f, 1.5f));
        if (set.stereo != HauntBlock::mono)
        {
            pg.setFont (label (12.0f));
            pg.setColour (juce::Colour (0xffbfa883));
            pg.drawText ("L", juce::Rectangle<float> (r.getRight() - 16.0f, plot.getY() - 2.0f, 12.0f, 14.0f), juce::Justification::centred, false);
            pg.drawText ("R", juce::Rectangle<float> (r.getRight() - 16.0f, plot.getBottom() - 12.0f, 12.0f, 14.0f), juce::Justification::centred, false);
        }

        // the feedback line on each side, dashed, with orange halftone under it
        for (float sign : { -1.0f, 1.0f })
        {
            juce::Path curve, area;
            area.startNewSubPath (xOf (0.0f), mid);
            for (int i = 0; i <= 60; ++i)
            {
                const float t = total * (float) i / 60.0f;
                const float y = mid + sign * (amp - 2.0f) * HauntGraph::height (0.95f * std::pow (set.hold ? 1.0f : set.feedback, t / set.timeS));
                if (i == 0) curve.startNewSubPath (xOf (t), y); else curve.lineTo (xOf (t), y);
                area.lineTo (xOf (t), y);
            }
            area.lineTo (xOf (total), mid);
            area.closeSubPath();
            Ink::halftone (pg, area, area.getBounds(), Colours::accent.withAlpha (0.22f), 4.5f, [] (juce::Point<float>) { return 1.0f; });
            Ink::dashed (pg, curve, Colours::accentBright.withAlpha (0.75f), 1.2f, 5.0f, 4.0f);
        }
        if (set.hold)
        {
            // infinity: two loops in honey at the right end
            const auto c = juce::Point<float> (plot.getRight() - 26.0f, plot.getY() + 12.0f);
            juce::Path inf;
            inf.addEllipse (c.x - 13.0f, c.y - 6.0f, 13.0f, 12.0f);
            inf.addEllipse (c.x, c.y - 6.0f, 13.0f, 12.0f);
            Ink::path (pg, inf, Colours::accentBright, 2.2f);
        }

        // the repeats: the pluck again, shaped by the mode, on its side, numbered
        const auto reps = HauntGraph::repeats (set);
        lit.clear();
        juce::Path trail;
        trail.startNewSubPath (xOf (0.0f) + 8.0f, mid);
        for (const auto& rep : reps)
        {
            const float side = rep.lane == 1 ? 1.0f : rep.lane == 0 ? -1.0f : (rep.n % 2 == 0 ? 1.0f : -1.0f);
            const juce::Point<float> peak (xOf (rep.t) + 10.0f, mid + side * 0.45f * amp * HauntGraph::height (rep.gain));
            const auto last = trail.getCurrentPosition();
            trail.cubicTo ((last.x + peak.x) * 0.5f, last.y, (last.x + peak.x) * 0.5f, peak.y, peak.x, peak.y);
        }
        pg.setColour (Ink::bone.withAlpha (0.06f));
        pg.strokePath (trail, juce::PathStrokeType (16.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const auto dry = HauntGraph::shape (set.mode, 0, xOf (0.0f), pxPerS, mid, amp, -1, 1.0f, plot.getX(), plot.getRight());
        pg.setColour (Ink::bone);
        pg.fillPath (dry);
        pg.setColour (Ink::ink);
        pg.strokePath (dry, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));

        pg.setFont (small (11.0f));
        for (const auto& rep : reps)
        {
            const auto shape = HauntGraph::shape (set.mode, rep.n, xOf (rep.t), pxPerS, mid, amp, rep.lane, rep.gain, plot.getX(), plot.getRight());
            const auto b = shape.getBounds();
            if (b.isEmpty())
                continue;
            if (set.mode == HauntBlock::analog)
            {
                juce::ColourGradient dark (juce::Colour (0xffe2962a), 0.0f, plot.getY(), juce::Colour (0xff7a2c05), 0.0f, mid, false);
                if (rep.lane == 1)
                    dark = juce::ColourGradient (juce::Colour (0xffe2962a), 0.0f, plot.getBottom(), juce::Colour (0xff7a2c05), 0.0f, mid, false);
                pg.setGradientFill (dark);
            }
            else
                pg.setGradientFill (Ink::honey (rep.lane == 1 ? b.withY (mid) : b, rep.lane != 1));
            pg.fillPath (shape);
            Ink::halftone (pg, shape, b, Ink::ink.withAlpha (0.45f), 3.5f, [] (juce::Point<float>) { return 0.55f; });
            pg.setColour (Ink::ink);
            pg.strokePath (shape, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));
            const bool below = rep.lane == 1;
            pg.setColour (juce::Colour (0xffbfa883));
            pg.drawText (juce::String (rep.n), juce::Rectangle<float> (xOf (rep.t) + 2.0f, below ? mid - 14.0f : mid + 2.0f, 16.0f, 12.0f),
                         juce::Justification::centredLeft, false);
            lit.push_back ({ rep.t, shape, { set.mode == HauntBlock::reverse ? b.getRight() - 2.0f : b.getX() + 4.0f, below ? b.getBottom() - 4.0f : b.getY() + 4.0f } });
        }
    }

    // live: every repeat glows with what HAUNT plays now; from a pluck a cursor runs along the time line and each
    // repeat flashes as it passes
    const float level = juce::jmin (1.0f, glow * 6.0f);
    g.drawImage (picture, r);   // the glows go over the picture (its inset is opaque)
    if (level > 0.02f)
        for (const auto& l : lit)
            Ink::glow (g, l.peak, 9.0f, 0.2f + 0.5f * level);
    if (cursorT < spanS + 0.4f)
    {
        for (const auto& l : lit)
        {
            const float since = cursorT - l.t;
            if (since < 0.0f || since > 0.35f)
                continue;
            const float flash = 1.0f - since / 0.35f;
            Ink::glow (g, l.peak, 16.0f, flash);
            g.setColour (juce::Colour (0xfffff1bd).withAlpha (0.45f * flash));
            g.fillPath (l.shape);
            g.setColour (Colours::accentBright.withAlpha (flash));
            g.strokePath (l.shape, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved));
        }
        const float x = plotX + cursorT * pxPerS, fade = juce::jlimit (0.0f, 1.0f, (spanS + 0.4f - cursorT) / 0.4f);
        if (x <= plotArea.getRight())
        {
            juce::Path line;
            line.startNewSubPath (x, plotArea.getY());
            line.lineTo (x, plotArea.getBottom());
            g.setColour (Colours::accent.withAlpha (0.3f * fade));
            g.strokePath (line, juce::PathStrokeType (6.0f));
            g.setColour (Colours::accentBright.withAlpha (0.85f * fade));
            g.strokePath (line, juce::PathStrokeType (1.4f));
        }
    }
}

//==============================================================================
DelayPage::DelayPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::haunt, ParamIDs::dlOn, "HAUNT", "delay",
                  "HAUNT - a delay: DIGITAL, TAPE, ANALOG or REVERSE repeats, MONO, PING-PONG or DUAL. HOLD repeats forever, "
                  "TAP sets the time. The picture: the repeats as they fall away",
                  "HAUNT delay on / off. Switching it off lets the repeats ring out (TRAILS on) or fade over RELEASE (TRAILS off)"),
      modeSelector (*p.getAPVTS().getParameter (ParamIDs::dlMode), { "DIGITAL", "TAPE", "ANALOG", "REVERSE" }),
      stereoSelector (*p.getAPVTS().getParameter (ParamIDs::dlStereo), { "MONO", "PING-PONG", "DUAL" }),
      echoes (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (echoes);

    modeSelector.setValueOrder ({ HauntBlock::digital, HauntBlock::tape, HauntBlock::analog, HauntBlock::reverse });   // (3 was LO-FI)
    modeSelector.setTooltip ("DIGITAL = clean repeats. TAPE = wow and flutter, saturation, every repeat darker; a new TIME bends the pitch. "
                             "ANALOG = bucket-brigade: the longer, the darker, a soft wobble. "
                             "REVERSE = every slice of TIME comes back backwards");
    addAndMakeVisible (modeSelector);
    stereoSelector.setTooltip ("MONO = one line. PING-PONG = the repeats bounce left / right. DUAL = the right side repeats at 3/4 of the time "
                               "(a dotted rhythm against the beat)");
    addAndMakeVisible (stereoSelector);
    toggle (holdToggle, dlHold, "HOLD: the repeats loop forever and stop taking input - play over them; let go, they fall back to "
                                "FEEDBACK over RELEASE. Right-click = MIDI learn a pedal; the VENOM / STING menus can switch it too");
    toggle (trailsToggle, dlTrails, "TRAILS: switching HAUNT off - or bypassing the whole plug-in, or letting go of a footswitch - "
                                    "lets the repeats ring out (past 100% FEEDBACK they keep going until you turn it down). "
                                    "Off: they fade over RELEASE");
    toggle (syncToggle, dlSync, "SYNC: TIME as a note value of the host tempo (dotted and triplet values too)");
    tapButton.setTooltip ("TAP: click the beat (two or more taps) - TIME follows, SYNC goes off");
    tapButton.onClick = [this] { tap(); };
    addAndMakeVisible (tapButton);

    timeKnob    .attach (state, dlTime,     "TIME between the repeats (ms). Or TAP it, or SYNC it to the tempo");
    divKnob     .attach (state, dlDiv,      "TIME as a note value of the host tempo: 1/4, 1/8, dotted (D), triplets (T)");
    feedbackKnob.attach (state, dlFeedback, "FEEDBACK: how many repeats. Past 100% they grow into self-oscillation (the saturation keeps it in check)");
    mixKnob     .attach (state, dlMix,      "MIX: dry / repeats. 50% = both at full level, 100% = repeats only");
    lowCutKnob  .attach (state, dlLowCut,   "LOW CUT in the feedback: every repeat thinner - keeps a heavy rhythm tight (all the way down = off)");
    highCutKnob .attach (state, dlHighCut,  "HIGH CUT in the feedback: every repeat darker - the repeats sit behind the playing (all the way up = off: "
                                            "DIGITAL repeats are then exact copies)");
    modKnob     .attach (state, dlMod,      "MOD: the repeats wobble - chorus-like, or tape wow and flutter in TAPE");
    rateKnob    .attach (state, dlModRate,  "RATE of the MOD wobble");
    driveKnob   .attach (state, dlDrive,    "DRIVE: saturation in the feedback - the repeats get thicker and compress (TAPE / ANALOG have some already)");
    diffuseKnob .attach (state, dlDiffuse,  "DIFFUSE: smears every repeat - from clear echoes to a cloud between delay and reverb");
    duckKnob    .attach (state, dlDuck,     "DUCK: the repeats dip while you play and come up in the gaps - a big delay without the mud");
    releaseKnob .attach (state, dlRelease,  "RELEASE: let go of HOLD and the loop goes back to FEEDBACK over this time. "
                                            "TRAILS off: how long the repeats take to fade when HAUNT is switched off");
    for (auto* k : { &timeKnob, &feedbackKnob, &mixKnob, &lowCutKnob, &highCutKnob, &modKnob, &rateKnob, &driveKnob, &diffuseKnob, &duckKnob,
                     &releaseKnob })
        addAndMakeVisible (k);
    addChildComponent (divKnob);
}

void DelayPage::setParam (const char* id, float value)
{
    if (auto* prm = state.getParameter (id))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (value));
        prm->endChangeGesture();
    }
}

void DelayPage::tap()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! tapTimes.empty() && now - tapTimes.back() > 2500.0)
        tapTimes.clear();   // a new run of taps
    tapTimes.push_back (now);
    if (tapTimes.size() > 5)
        tapTimes.erase (tapTimes.begin());
    if (tapTimes.size() < 2)
        return;
    const double ms = (tapTimes.back() - tapTimes.front()) / (double) (tapTimes.size() - 1);
    setParam (ParamIDs::dlSync, 0.0f);
    setParam (ParamIDs::dlTime, (float) juce::jlimit (10.0, 2000.0, ms));
}

void DelayPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &modeSelector, 420 }, { &stereoSelector, 260 }, { &holdToggle, 76 }, { &trailsToggle, 76 } });
    auto hero = heroArea();
    timeBox = hero.removeFromRight (300).toFloat();
    hero.removeFromRight (10);
    echoes.setBounds (hero);
    const auto box = timeBox.toNearestInt().reduced (14, 10);
    syncToggle.setBounds (box.getX(), box.getBottom() - 28, 110, 28);
    tapButton.setBounds (box.getRight() - 110, box.getBottom() - 28, 110, 28);
    setStrip ({ { {}, { { &timeKnob, true }, { &feedbackKnob, true }, { &mixKnob, true } } },
                { {}, { { &lowCutKnob, false }, { &highCutKnob, false }, { &modKnob, false }, { &rateKnob, false },
                        { &driveKnob, false }, { &diffuseKnob, false }, { &duckKnob, false }, { &releaseKnob, false } } } });
    divKnob.setBounds (timeKnob.getBounds());
}

void DelayPage::paintPage (juce::Graphics& g)
{
    PageLayout::drawHeroFrame (g, timeBox);

    // the readout: the time as it runs, and the note value when synced
    const float ms = shownMs < 0.0f ? 0.0f : shownMs;
    auto t = timeBox.reduced (16.0f, 10.0f);
    g.setFont (font (11.5f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("TIME", t.removeFromTop (14.0f), juce::Justification::centredLeft, false);
    g.setFont (displayFont (34.0f));
    g.setGradientFill (honeyGradient (t.withHeight (44.0f)));
    const auto big = ms >= 1000.0f ? juce::String (ms / 1000.0f, 2) + " s" : juce::String (juce::roundToInt (ms)) + " ms";
    g.drawText (headingText (big), t.removeFromTop (44.0f), juce::Justification::centredLeft, false);
    g.setFont (font (14.0f, true));
    g.setColour (Colours::textDim);
    if (shownSync)
    {
        const int div = juce::jlimit (0, ParamChoices::divisions.size() - 1, (int) state.getRawParameterValue (ParamIDs::dlDiv)->load());
        g.drawText (ParamChoices::divisions[div] + " of the host tempo", t.removeFromTop (20.0f), juce::Justification::centredLeft, false);
    }
    else
    {
        g.drawText (juce::String (60000.0f / juce::jmax (1.0f, ms), 1) + " BPM in quarters", t.removeFromTop (20.0f), juce::Justification::centredLeft, false);
    }
}

void DelayPage::tick()
{
    EffectPage::tick();
    const bool sync = state.getRawParameterValue (ParamIDs::dlSync)->load() > 0.5f;
    const float ms = sync ? processor.getMeters().delayMs.load() : state.getRawParameterValue (ParamIDs::dlTime)->load();
    if (sync != shownSync || std::abs (ms - shownMs) > 0.05f)
    {
        shownSync = sync;
        shownMs = ms;
        timeKnob.setVisible (! sync);
        divKnob.setVisible (sync);
        repaint (timeBox.toNearestInt());
    }
    const int mode = (int) state.getRawParameterValue (ParamIDs::dlMode)->load();
    const float live = on ? 1.0f : 0.6f;
    for (auto* k : { &timeKnob, &divKnob, &feedbackKnob, &mixKnob, &lowCutKnob, &highCutKnob, &driveKnob, &diffuseKnob, &duckKnob, &releaseKnob })
        k->setAlpha (live);
    modKnob.setAlpha (mode == HauntBlock::reverse ? 0.35f : live);
    rateKnob.setAlpha (mode == HauntBlock::reverse || state.getRawParameterValue (ParamIDs::dlMod)->load() < 0.5f ? 0.35f : live);

    if (isVisible())   // the page shown (isShowing would also need a window on screen)
        echoes.tick (processor.getMeters().delayLevel.exchange (0.0f), on);
}

//==============================================================================
namespace
{
    struct ModeText { const char* deep; const char* manual; const char* blurb; };
    const ModeText& modeText (int mode)
    {
        static const ModeText texts[ModEngine::numModes] {
            { "DEEP",    "DELAY",  "chorus  -  DEEP = eight voices with feedback" },
            { "THRU-0",  "MANUAL", "flanger  -  MANUAL = where the sweep starts, FEEDBACK below 0 for the hollow one" },
            { "8 STAGE", "MANUAL", "phaser  -  MANUAL = the centre of the sweep, FEEDBACK for the whistle" },
            { "DEEP",    "MANUAL", "vibe  -  a lamp and four photocells: the lopsided, throbbing sweep" },
            { "TAPE",    "DELAY",  "vibrato  -  MIX 100 for the pure pitch wobble; TAPE adds a slow wow" },
            { "FAST",    "HORN",   "rotary speaker  -  FAST spins the horn and the drum up, WIDTH = the mics apart" },
        };
        return texts[juce::jlimit (0, ModEngine::numModes - 1, mode)];
    }
}

LfoView::LfoView (SwarmnessAudioProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTooltip ("The LFO: two cycles of its WAVE, the left side bright and the right WIDTH behind; the dot runs at RATE (ROTARY: the horn seen from above)");
}

void LfoView::tick (bool active)
{
    on = active;
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float dt = lastTime > 0.0 ? (float) juce::jlimit (0.0, 0.2, now - lastTime) : 0.0f;
    lastTime = now;
    const float p = processor.getMeters().swarmPhase.load();
    // the dot runs across the two cycles drawn
    float whole = std::floor (phase);
    if (p < phase - whole - 0.5f)
        whole += 1.0f;
    phase = std::fmod (whole + p, 2.0f);
    hornAngle = std::fmod (hornAngle + dt * processor.getMeters().swarmRotor.load(), 1.0f);
    repaint();
}

void LfoView::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawInset (g, r, 6.0f);

    auto& s = processor.getAPVTS();
    auto v = [&s] (const char* id) { return s.getRawParameterValue (id)->load(); };
    const int mode = (int) v (ParamIDs::swarmMode), wave = (int) v (ParamIDs::swarmWave);
    const float width = v (ParamIDs::swarmWidth) * 0.01f;
    const bool sync = v (ParamIDs::swarmSync) > 0.5f;
    const float alpha = on ? 1.0f : 0.45f;
    auto plot = r.reduced (14.0f, 12.0f).withTrimmedBottom (20.0f);

    g.setFont (font (12.0f, true));
    g.setColour (Colours::textDim.withAlpha (alpha));
    const auto footer = r.reduced (14.0f, 6.0f).removeFromBottom (16.0f);

    if (mode == ModEngine::rotary)
    {
        // seen from above: the drum, the horn turning, the two mics
        const auto c = plot.getCentre();
        const float rad = plot.getHeight() * 0.46f;
        g.setColour (Colours::panelBorder.withAlpha (alpha));
        g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (c), 1.5f);
        const float a = juce::MathConstants<float>::twoPi * hornAngle;
        for (int k = 0; k < 2; ++k)
        {
            const float ang = a + (float) k * juce::MathConstants<float>::pi;
            const juce::Point<float> tip (c.x + std::sin (ang) * rad * 0.9f, c.y - std::cos (ang) * rad * 0.9f);
            g.setColour ((k == 0 ? Colours::accent : Colours::textFaint).withAlpha (alpha));
            g.drawLine ({ c, tip }, k == 0 ? 4.0f : 2.0f);
            if (k == 0)
                g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (tip));
        }
        for (int side = 0; side < 2; ++side)
        {
            const float ang = (side == 0 ? -1.0f : 1.0f) * width * juce::MathConstants<float>::halfPi;
            const juce::Point<float> mic (c.x + std::sin (ang) * (rad + 14.0f), c.y + std::cos (ang) * (rad + 14.0f));
            g.setColour (Colours::text.withAlpha (0.7f * alpha));
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (mic));
            g.drawText (side == 0 ? "L" : "R", juce::Rectangle<float> (16.0f, 14.0f).withCentre (mic.translated (side == 0 ? -14.0f : 14.0f, 0.0f)),
                        juce::Justification::centred, false);
        }
        g.setColour (Colours::textDim.withAlpha (alpha));
        const float hz = processor.getMeters().swarmRotor.load();
        g.drawText ((v (ParamIDs::swarmDeep) > 0.5f ? "FAST  " : "SLOW  ") + juce::String (hz * 60.0f, 0) + " rpm", footer, juce::Justification::centredLeft, false);
        return;
    }

    // two cycles of the wave: the left side bright, the right WIDTH x half a cycle behind
    auto valueAt = [wave] (float ph, int side)
    {
        if (wave != modwave::random)
            return modwave::shape (wave, ph - std::floor (ph));
        // a fixed, smooth stand-in for RANDOM
        const float x = ph * 2.0f + (float) side * 0.37f;
        return 0.6f * std::sin (x * 2.3f) * std::cos (x * 0.7f + 1.0f) + 0.35f * std::sin (x * 5.1f + 2.0f);
    };
    g.setColour (Colours::text.withAlpha (0.08f));
    g.drawHorizontalLine ((int) plot.getCentreY(), plot.getX(), plot.getRight());
    g.drawVerticalLine ((int) plot.getCentreX(), plot.getY(), plot.getBottom());
    for (int side = 1; side >= 0; --side)
    {
        juce::Path path;
        const int n = 240;
        for (int i = 0; i <= n; ++i)
        {
            const float t = (float) i / (float) n * 2.0f;
            const float y = valueAt (t - (side == 1 ? 0.5f * width : 0.0f), side);
            const juce::Point<float> pt (plot.getX() + plot.getWidth() * t * 0.5f, plot.getCentreY() - y * plot.getHeight() * 0.45f);
            if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
        }
        if (side == 0)
        {
            Ink::path (g, path, Colours::accentBright.withMultipliedAlpha (alpha), 2.2f);
        }
        else
        {
            g.setColour (Colours::textDim.withAlpha (0.45f * alpha));
            g.strokePath (path, juce::PathStrokeType (1.4f));
        }
    }
    if (on)
    {
        const float x = plot.getX() + plot.getWidth() * phase * 0.5f;
        const float y = plot.getCentreY() - valueAt (phase, 0) * plot.getHeight() * 0.45f;
        g.setColour (Colours::accentBright.withAlpha (0.25f));
        g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ x, y }));
        g.setColour (Colours::accentBright);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ x, y }));
    }

    g.setColour (Colours::textDim.withAlpha (alpha));
    g.setFont (font (12.0f, true));
    juce::String rate;
    if (sync)
        rate = ParamChoices::swarmDivisions[juce::jlimit (0, ParamChoices::swarmDivisions.size() - 1, (int) v (ParamIDs::swarmDiv))] + " of the host tempo";
    else
        rate = juce::String (v (ParamIDs::swarmRate), 2) + " Hz";
    g.drawText (rate, footer, juce::Justification::centredLeft, false);
    g.setColour (Colours::textFaint.withAlpha (alpha));
    g.drawText ("L  -  R", footer, juce::Justification::centredRight, false);
}

ModPage::ModPage (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::swarm, ParamIDs::swarmOn, "SWARM", "modulation",
                  "SWARM - modulation: CHORUS, FLANGER, PHASER, VIBE, VIBRATO or a ROTARY speaker, one at a time. The picture is the LFO "
                  "(both sides: WIDTH sets how far apart), with its WAVE and SYNC beside it",
                  "SWARM modulation on / off"),
      modeSelector (*p.getAPVTS().getParameter (ParamIDs::swarmMode), { "CHORUS", "FLANGER", "PHASER", "VIBE", "VIBRATO", "ROTARY" }),
      waveSelector (*p.getAPVTS().getParameter (ParamIDs::swarmWave), { "SINE", "TRI", "SQR", "UP", "DOWN", "RND" }),
      lfo (p)
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    addAndMakeVisible (lfo);

    modeSelector.setTooltip ("CHORUS = the swarm of detuned voices. FLANGER = a swept comb with feedback, the jet. PHASER = all-pass stages, "
                             "the swirl. VIBE = a lamp and photocells: the lopsided, throbbing sweep. VIBRATO = the pitch wobble alone (MIX 100). "
                             "ROTARY = a spinning horn and drum, SLOW / FAST");
    addAndMakeVisible (modeSelector);
    waveSelector.setTooltip ("WAVE of the LFO: sine, triangle, square (rounded), ramp up, ramp down, random (a new level every cycle, glided to)");
    addAndMakeVisible (waveSelector);
    toggle (deepToggle, swarmDeep, "CHORUS: eight voices with feedback. FLANGER: through-zero - the sweep passes the dry for a full cancellation. "
                                   "PHASER: eight stages instead of four. VIBE: a wider sweep. VIBRATO: tape - a slow random wow and a darker wet. "
                                   "ROTARY: FAST - the rotors spin up (and slow down) with their weight");
    toggle (syncToggle, swarmSync, "SYNC: RATE as a note value of the host tempo, from four bars to 1/16 (dotted and triplets too); "
                                   "with the transport running the LFO follows the bar");

    rateKnob    .attach (state, swarmRate,     "RATE of the LFO (Hz)");
    divKnob     .attach (state, swarmDiv,      "RATE as a note value of the host tempo: 4 bars .. 1/16, dotted (D), triplets (T)");
    depthKnob   .attach (state, swarmDepth,    "DEPTH: how far the LFO sweeps (ROTARY: how strong the Doppler and the swing)");
    manualKnob  .attach (state, swarmManual,   "MANUAL: where the sweep sits - CHORUS / VIBRATO: the delay, FLANGER: the shortest delay, "
                                               "PHASER / VIBE: the centre frequency, ROTARY: horn against drum");
    feedbackKnob.attach (state, swarmFeedback, "FEEDBACK: the wet back into itself - FLANGER and PHASER ring and whistle with it, below 0 the "
                                               "flanger goes hollow (not used by VIBRATO, ROTARY and the through-zero flanger)");
    widthKnob   .attach (state, swarmWidth,    "WIDTH: how far apart the two sides move - 0 = mono, 100 = opposite (the chorus' voices spread, "
                                               "the rotary's mics apart)");
    mixKnob     .attach (state, swarmMix,      "MIX: 50% = dry and wet both at full level (the deepest flanger / phaser notches), 100% = wet only");
    ringKnob    .attach (state, swarmRing,     "RING: the wet through a ring modulator - a slow tremble at the bottom, metallic bells and clangs "
                                               "up top (40 Hz .. 1.3 kHz); the dry stays clean");
    for (auto* k : { &rateKnob, &depthKnob, &manualKnob, &feedbackKnob, &widthKnob, &mixKnob, &ringKnob })
        addAndMakeVisible (k);
    addChildComponent (divKnob);
}

void ModPage::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &modeSelector, 470 }, { &deepToggle, 84 } });
    auto hero = heroArea();
    lfoBox = hero.removeFromRight (360).toFloat();
    hero.removeFromRight (10);
    lfo.setBounds (hero);
    const auto box = lfoBox.toNearestInt().reduced (14, 10);
    waveSelector.setBounds (box.getX(), box.getY() + 18, box.getWidth(), 24);
    syncToggle.setBounds (box.getRight() - 90, box.getBottom() - 26, 90, 24);
    setStrip ({ { {}, { { &rateKnob, true }, { &depthKnob, true }, { &mixKnob, true } } },
                { {}, { { &manualKnob, false }, { &feedbackKnob, false }, { &widthKnob, false }, { &ringKnob, false } } } });
    divKnob.setBounds (rateKnob.getBounds());
}

void ModPage::paintPage (juce::Graphics& g)
{
    PageLayout::drawHeroFrame (g, lfoBox);
    const auto box = lfoBox.reduced (14.0f, 10.0f);
    g.setFont (font (11.5f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("WAVE", box.withHeight (14.0f), juce::Justification::centredLeft, false);

    g.setFont (font (13.0f, true));
    g.setColour (Colours::textDim);
    const auto blurb = juce::Rectangle<float> (box.getX(), box.getY() + 50.0f, box.getWidth(), box.getHeight() - 50.0f - 30.0f);
    g.drawFittedText (juce::String (modeText (shownMode).blurb).fromFirstOccurrenceOf ("  -  ", false, false), blurb.toNearestInt(),
                      juce::Justification::topLeft, 3, 0.9f);
}

void ModPage::tick()
{
    EffectPage::tick();
    const int mode = (int) state.getRawParameterValue (ParamIDs::swarmMode)->load();
    const bool sync = state.getRawParameterValue (ParamIDs::swarmSync)->load() > 0.5f;
    const bool rotary = mode == ModEngine::rotary;
    if (mode != shownMode)
    {
        shownMode = mode;
        deepToggle.setButtonText (modeText (mode).deep);
        manualKnob.setCaption (modeText (mode).manual);
        repaint();
    }
    rateKnob.setVisible (! sync);
    divKnob.setVisible (sync);

    const float live = on ? 1.0f : 0.45f, unused = 0.3f;
    const bool deep = state.getRawParameterValue (ParamIDs::swarmDeep)->load() > 0.5f;
    const bool noFeedback = mode == ModEngine::vibrato || rotary || (mode == ModEngine::flanger && deep);
    for (auto* c : std::initializer_list<juce::Component*> { &depthKnob, &manualKnob, &widthKnob, &mixKnob, &ringKnob, &modeSelector, &deepToggle })
        c->setAlpha (live);
    for (auto* c : std::initializer_list<juce::Component*> { &rateKnob, &divKnob, &waveSelector, &syncToggle })
        c->setAlpha (rotary ? unused : live);
    feedbackKnob.setAlpha (noFeedback ? unused : live);

    if (isShowing())
        lfo.tick (on);
}

bool ReverbPage::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
            return true;
    return false;
}

void ReverbPage::filesDropped (const juce::StringArray& files, int, int)
{
    dragHover = false;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg"))
        {
            load (juce::File (f));
            break;
        }
    repaint();
}

void ReverbPage::load (const juce::File& file)
{
    message = processor.loadReverbIR (file);
    messageTicks = message.isNotEmpty() ? 150 : 0;
    if (message.isEmpty())
        if (auto* type = state.getParameter (ParamIDs::revType))
        {
            // loading an IR means you want to hear it
            type->beginChangeGesture();
            type->setValueNotifyingHost (type->convertTo0to1 ((float) ReverbStage::impulse));
            type->endChangeGesture();
        }
    repaint();
}

void ReverbPage::chooseFile()
{
    const auto current = processor.getReverbIRFile();
    chooser = std::make_unique<juce::FileChooser> ("Load an impulse response",
                                                   current.existsAsFile() ? current.getParentDirectory()
                                                                          : juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg");
    juce::Component::SafePointer<ReverbPage> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe != nullptr && fc.getResult().existsAsFile())
                                  safe->load (fc.getResult());
                          });
}

//==============================================================================
//==============================================================================
//==============================================================================
namespace
{
    /** A cabinet drawn small: a box and its speakers (count 1, 2 or 4; slanted = the BRIT's angled top). */
    void drawCabIcon (juce::Graphics& g, juce::Rectangle<float> box, int speakers, bool slanted, juce::Colour line)
    {
        juce::Path outline;
        if (slanted)
        {
            outline.startNewSubPath (box.getX(), box.getY() + box.getHeight() * 0.18f);
            outline.lineTo (box.getRight(), box.getY());
            outline.lineTo (box.getRight(), box.getBottom());
            outline.lineTo (box.getX(), box.getBottom());
            outline.closeSubPath();
        }
        else
            outline.addRoundedRectangle (box, 2.5f);
        g.setColour (line);
        g.strokePath (outline, juce::PathStrokeType (1.3f));
        const int cols = speakers == 1 ? 1 : 2, rows = speakers == 4 ? 2 : 1;
        const float cw = box.getWidth() / (float) cols, ch = (box.getHeight() - (slanted ? box.getHeight() * 0.1f : 0.0f)) / (float) rows;
        const float rad = juce::jmin (cw, ch) * 0.34f;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c)
            {
                const juce::Point<float> p (box.getX() + cw * ((float) c + 0.5f), box.getBottom() - ch * ((float) (rows - r) - 0.5f));
                g.drawEllipse (juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre (p), 1.1f);
                g.fillEllipse (juce::Rectangle<float> (rad * 0.6f, rad * 0.6f).withCentre (p));
            }
    }
}

CabPicker::CabPicker()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("The cabinet: 1x12 and 2x12 open-back combos, 4x12 BRIT (warm, mid-forward), 4x12 MOD (tight, aggressive upper mids), "
                "or IR - your own impulse responses");
}

void CabPicker::bind (juce::RangedAudioParameter& p)
{
    attachment.reset();
    attachment = std::make_unique<juce::ParameterAttachment> (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, p.paramID);
}

juce::Rectangle<float> CabPicker::cell (int i) const
{
    if (getHeight() > getWidth())   // a column
    {
        const float h = (float) getHeight() / (float) CabBlock::numTypes;
        return { 0.0f, h * (float) i, (float) getWidth(), h };
    }
    const float w = (float) getWidth() / (float) CabBlock::numTypes;
    return { w * (float) i, 0.0f, w, (float) getHeight() };
}

void CabPicker::paint (juce::Graphics& g)
{
    static const char* names[] { "1x12", "2x12", "4x12 BRIT", "4x12 MOD", "IR" };
    for (int i = 0; i < CabBlock::numTypes; ++i)
    {
        const auto c = cell (i).reduced (4.0f, 2.0f);
        const bool on = i == selected;
        // an inked plate per cabinet: the picked one in the rig's colour with dark lines on it
        juce::Path plate;
        plate.addRoundedRectangle (c, 5.0f);
        g.setColour (Ink::ink);
        g.fillPath (plate, juce::AffineTransform::translation (2.0f, 3.0f));
        g.setColour (on ? colour : juce::Colour (i == hovered ? 0xff33251a : 0xff241812));
        g.fillPath (plate);
        g.setColour (Ink::ink);
        g.strokePath (plate, juce::PathStrokeType (on ? 2.4f : 2.0f));
        const auto line = on ? Ink::ink : (i == hovered ? Ink::bone : Colours::textDim);
        auto art = c.reduced (6.0f, 4.0f).withTrimmedBottom (13.0f);
        if (i == CabBlock::ir)
        {
            // an impulse: a spike and its decay
            juce::Path p;
            const float x0 = art.getX() + 4.0f, mid = art.getCentreY() + 3.0f;
            p.startNewSubPath (x0, mid);
            for (int k = 0; k <= 24; ++k)
            {
                const float x = x0 + (art.getWidth() - 8.0f) * (float) k / 24.0f;
                const float a = (k == 1 ? -1.0f : std::sin ((float) k * 1.7f) * std::exp (-(float) k / 6.0f)) * art.getHeight() * 0.45f;
                p.lineTo (x, mid + a);
            }
            g.setColour (line);
            g.strokePath (p, juce::PathStrokeType (1.3f));
        }
        else
        {
            const auto box = art.withSizeKeepingCentre (i <= CabBlock::open2x12 ? art.getHeight() * (i == 0 ? 1.0f : 1.6f) : art.getHeight() * 1.05f, art.getHeight());
            drawCabIcon (g, box, i == 0 ? 1 : (i == 1 ? 2 : 4), i == CabBlock::brit4x12, line);
        }
        g.setFont (label (10.5f));
        g.setColour (on ? Ink::ink : Colours::textDim);
        g.drawText (names[i], c.withTop (c.getBottom() - 14.0f), juce::Justification::centred, false);
    }
}

void CabPicker::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu())
        return;
    for (int i = 0; i < CabBlock::numTypes; ++i)
        if (cell (i).contains (e.position))
            attachment->setValueAsCompleteGesture ((float) i);
}

void CabPicker::mouseMove (const juce::MouseEvent& e)
{
    int h = -1;
    for (int i = 0; i < CabBlock::numTypes; ++i)
        if (cell (i).contains (e.position))
            h = i;
    if (h != hovered)
    {
        hovered = h;
        repaint();
    }
}

//==============================================================================
SpeakerFace::SpeakerFace()
{
    setTooltip ("MIC: drag the mic from the dust cap (the centre: bright, aggressive) to the edge of the cone (darker, smoother). "
                "Double-click = the default. With DUAL the other rig's mic shows faint");
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
}

void SpeakerFace::bind (juce::RangedAudioParameter& mine, juce::RangedAudioParameter* other, juce::Colour mineColour, juce::Colour otherColourIn)
{
    attachment.reset();
    otherAttachment.reset();
    param = &mine;
    colour = mineColour;
    otherColour = otherColourIn;
    attachment = std::make_unique<juce::ParameterAttachment> (mine, [this] (float v) { mic = v * 0.01f; repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    if (other != nullptr)
    {
        otherAttachment = std::make_unique<juce::ParameterAttachment> (*other, [this] (float v) { otherMic = v * 0.01f; repaint(); }, nullptr);
        otherAttachment->sendInitialUpdate();
    }
    MidiLearnable::tag (*this, mine.paramID);
}

juce::Point<float> SpeakerFace::centre() const { return getLocalBounds().toFloat().withTrimmedBottom (18.0f).getCentre(); }
float SpeakerFace::radius() const               { return juce::jmin ((float) getWidth(), (float) getHeight() - 18.0f) * 0.44f; }

float SpeakerFace::micFrom (juce::Point<float> p) const
{
    const float capR = radius() * 0.2f;
    return juce::jlimit (0.0f, 1.0f, (p.getDistanceFrom (centre()) - capR * 0.5f) / (radius() * 0.92f - capR * 0.5f));
}

void SpeakerFace::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawInset (g, r, 6.0f);
    // the grille cloth behind
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (r.reduced (2.0f).toNearestInt());
        g.setColour (Colours::text.withAlpha (0.035f));
        for (float x = r.getX() - r.getHeight(); x < r.getRight(); x += 6.0f)
            g.drawLine (x, r.getBottom(), x + r.getHeight(), r.getY(), 1.0f);
    }
    const auto c = centre();
    const float R = radius(), capR = R * 0.2f;
    const auto disc = juce::Rectangle<float> (R * 2.0f, R * 2.0f).withCentre (c);
    // the speaker drawn once per size: an inked surround with bolts, a dark cone with rings and halftone, a honey dust cap
    Ink::cached (g, "speaker", disc.expanded (8.0f), [c, R, capR, disc] (juce::Graphics& ig)
    {
        ig.setColour (Ink::ink);
        ig.fillEllipse (disc.expanded (6.0f).translated (3.0f, 4.0f));
        ig.setColour (juce::Colour (0xff241a12));
        ig.fillEllipse (disc.expanded (6.0f));
        ig.setColour (Ink::ink);
        ig.drawEllipse (disc.expanded (6.0f), 2.4f);
        for (int k = 0; k < 8; ++k)
        {
            const float a = juce::MathConstants<float>::twoPi * ((float) k + 0.5f) / 8.0f;
            const auto bolt = juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ c.x + std::cos (a) * (R + 3.0f), c.y + std::sin (a) * (R + 3.0f) });
            ig.setColour (Ink::bone.withAlpha (0.55f));
            ig.fillEllipse (bolt);
            ig.setColour (Ink::ink);
            ig.drawEllipse (bolt, 1.0f);
        }
        ig.setGradientFill (juce::ColourGradient (juce::Colour (0xff3a2a1e), c.x - R * 0.4f, c.y - R * 0.5f, juce::Colour (0xff0b0806), c.x + R, c.y + R, true));
        ig.fillEllipse (disc);
        juce::Path cone;
        cone.addEllipse (disc);
        Ink::halftone (ig, cone, disc, Ink::ink.withAlpha (0.6f), 4.0f, [c, R] (juce::Point<float> p)
        {
            return ((p.x - c.x) + (p.y - c.y)) / (2.0f * R) + 0.15f;
        });
        for (float k : { 0.86f, 0.66f, 0.46f })
        {
            ig.setColour (Ink::ink.withAlpha (0.8f));
            ig.drawEllipse (juce::Rectangle<float> (R * 2.0f * k, R * 2.0f * k).withCentre (c), 1.6f);
            ig.setColour (Ink::bone.withAlpha (0.08f));
            ig.drawEllipse (juce::Rectangle<float> (R * 2.0f * k, R * 2.0f * k).withCentre (c.translated (-1.0f, -1.0f)), 0.8f);
        }
        ig.setColour (Ink::ink);
        ig.drawEllipse (disc, 2.4f);
        const auto capBox = juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (c);
        ig.setGradientFill (Ink::honey (capBox));
        ig.fillEllipse (capBox);
        juce::Path capShine;
        capShine.addCentredArc (c.x, c.y, capR * 0.62f, capR * 0.62f, 0.0f, juce::degreesToRadians (-80.0f), juce::degreesToRadians (-15.0f), true);
        ig.setColour (juce::Colour (0xfffff1bd));
        ig.strokePath (capShine, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        ig.setColour (Ink::ink);
        ig.drawEllipse (capBox, 2.0f);
    });

    // live: the cap glows with the amp's output, a ring runs out over the cone
    if (shownPulse > 0.02f)
    {
        Ink::glow (g, c, capR * 1.4f, shownPulse);
        const float ringR = capR + (R - capR) * (1.0f - shownPulse);
        g.setColour (Colours::accentBright.withAlpha (0.55f * shownPulse));
        g.drawEllipse (juce::Rectangle<float> (ringR * 2.0f, ringR * 2.0f).withCentre (c), 2.0f);
    }

    // the mics: a ray each (this rig up-right, the other down-left), a dot where it points
    auto pointFor = [&] (float m, float angle)
    {
        const float d = capR * 0.5f + m * (R * 0.92f - capR * 0.5f);
        return juce::Point<float> (c.x + std::cos (angle) * d, c.y - std::sin (angle) * d);
    };
    const float mine = juce::MathConstants<float>::pi * 0.25f, theirs = mine + juce::MathConstants<float>::pi;
    if (showOther)
    {
        const auto p = pointFor (otherMic, theirs);
        g.setColour (otherColour.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (p));
    }
    const auto edge = pointFor (1.0f, mine), cap = pointFor (0.0f, mine);
    juce::Path ray;
    ray.startNewSubPath (cap);
    ray.lineTo (edge);
    Ink::dashed (g, ray, colour.withAlpha (0.6f), 1.2f, 4.0f, 3.0f);
    const auto p = pointFor (mic, mine);
    Ink::glow (g, p, 11.0f, 0.9f);
    g.setColour (Ink::ink);
    g.fillEllipse (juce::Rectangle<float> (18.0f, 18.0f).withCentre (p.translated (1.5f, 2.0f)));
    g.setColour (colour);
    g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p));
    g.setColour (Ink::ink);
    g.drawEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p), 2.0f);
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (p.translated (-2.5f, -2.5f)));

    g.setFont (label (11.0f));
    g.setColour (juce::Colour (0xff8a7458));
    g.drawText ("CAP", juce::Rectangle<float> (60.0f, 12.0f).withCentre (c.translated (0.0f, capR + 9.0f)), juce::Justification::centred, false);
    const auto foot = r.withTop (r.getBottom() - 18.0f);
    g.setColour (Colours::textDim);
    g.drawText ("MIC  " + juce::String (juce::roundToInt (mic * 100.0f)) + (mic < 0.15f ? "  -  on the cap" : mic > 0.85f ? "  -  at the edge" : ""),
                foot, juce::Justification::centred, false);
}

void SpeakerFace::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu()) return;
    held = true;
    attachment->beginGesture();
    attachment->setValueAsPartOfGesture (micFrom (e.position) * 100.0f);
}

void SpeakerFace::mouseDrag (const juce::MouseEvent& e)
{
    if (attachment != nullptr && held)
        attachment->setValueAsPartOfGesture (micFrom (e.position) * 100.0f);
}

void SpeakerFace::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (held, false) && attachment != nullptr)
        attachment->endGesture();
}

void SpeakerFace::mouseDoubleClick (const juce::MouseEvent&)
{
    if (attachment != nullptr && param != nullptr)
        attachment->setValueAsCompleteGesture (param->convertFrom0to1 (param->getDefaultValue()));
}

//==============================================================================
DistanceRail::DistanceRail()
{
    setTooltip ("DISTANCE: drag the mic from right on the grille (proximity bass) back into the room (a floor reflection, lighter bass)");
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
}

void DistanceRail::bind (juce::RangedAudioParameter& mine, juce::RangedAudioParameter* other, juce::Colour mineColour, juce::Colour otherColourIn)
{
    attachment.reset();
    otherAttachment.reset();
    colour = mineColour;
    otherColour = otherColourIn;
    attachment = std::make_unique<juce::ParameterAttachment> (mine, [this] (float v) { dist = v * 0.01f; repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    if (other != nullptr)
    {
        otherAttachment = std::make_unique<juce::ParameterAttachment> (*other, [this] (float v) { otherDist = v * 0.01f; repaint(); }, nullptr);
        otherAttachment->sendInitialUpdate();
    }
    MidiLearnable::tag (*this, mine.paramID);
}

float DistanceRail::yFor (float v) const   { return (float) getHeight() - 30.0f - v * ((float) getHeight() - 58.0f); }
float DistanceRail::valueAt (float y) const { return juce::jlimit (0.0f, 1.0f, ((float) getHeight() - 30.0f - y) / ((float) getHeight() - 58.0f)); }

void DistanceRail::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    drawInset (g, r, 6.0f);
    const float x = r.getX() + 26.0f;
    g.setFont (font (11.0f, true));
    g.setColour (Colours::textFaint);
    g.drawText ("ROOM", juce::Rectangle<float> (r.getX(), r.getY() + 4.0f, r.getWidth(), 14.0f), juce::Justification::centred, false);
    g.drawText ("GRILLE", juce::Rectangle<float> (r.getX(), r.getBottom() - 18.0f, r.getWidth(), 14.0f), juce::Justification::centred, false);
    const auto slot = juce::Rectangle<float> (x - 3.5f, yFor (1.0f), 7.0f, yFor (0.0f) - yFor (1.0f));
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (slot.expanded (1.5f), 4.0f);
    g.setColour (juce::Colour (0xff2a1d14));
    g.fillRoundedRectangle (slot.reduced (1.5f), 2.5f);
    g.setColour (Ink::bone.withAlpha (0.35f));
    for (int k = 0; k <= 6; ++k)
        g.fillRect (juce::Rectangle<float> (x + 7.0f, yFor ((float) k / 6.0f) - 0.75f, k % 3 == 0 ? 8.0f : 5.0f, 1.5f));
    auto cm = [] (float v) { return juce::String (juce::jmax (1, juce::roundToInt (v * 30.0f))) + " cm"; };
    if (showOther)
    {
        g.setColour (otherColour.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ x, yFor (otherDist) }));
    }
    const juce::Point<float> p (x, yFor (dist));
    Ink::glow (g, p, 9.0f, 0.9f);
    g.setColour (Ink::ink);
    g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p.translated (1.5f, 2.0f)));
    g.setColour (colour);
    g.fillEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (p));
    g.setColour (Ink::ink);
    g.drawEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (p), 2.0f);
    g.setFont (label (13.0f));
    g.setColour (Ink::bone);
    g.drawText (cm (dist), juce::Rectangle<float> (x + 16.0f, p.y - 8.0f, r.getRight() - x - 18.0f, 16.0f), juce::Justification::centredLeft, false);
}

void DistanceRail::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu()) return;
    held = true;
    attachment->beginGesture();
    attachment->setValueAsPartOfGesture (valueAt (e.position.y) * 100.0f);
}

void DistanceRail::mouseDrag (const juce::MouseEvent& e)
{
    if (attachment != nullptr && held)
        attachment->setValueAsPartOfGesture (valueAt (e.position.y) * 100.0f);
}

void DistanceRail::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (held, false) && attachment != nullptr)
        attachment->endGesture();
}

//==============================================================================
Crossfader::Crossfader()
{
    setTooltip ("IR 1 <-> IR 2: the blend of the two IRs (IR 2 is time-aligned to IR 1, so the blend does not comb-filter). Double-click = half and half");
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

void Crossfader::bind (juce::RangedAudioParameter& p)
{
    attachment.reset();
    param = &p;
    attachment = std::make_unique<juce::ParameterAttachment> (p, [this] (float v) { value = v; repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, p.paramID);
}

juce::Rectangle<float> Crossfader::track() const { return getLocalBounds().toFloat().reduced (24.0f, 0.0f).withSizeKeepingCentre ((float) getWidth() - 48.0f, 6.0f); }
float Crossfader::valueAt (float x) const        { const auto t = track(); return juce::jlimit (0.0f, 100.0f, (x - t.getX()) / t.getWidth() * 100.0f); }

void Crossfader::paint (juce::Graphics& g)
{
    const auto t = track();
    g.setFont (displayFont (18.0f));
    g.setColour (Colours::textDim);
    g.drawText ("1", juce::Rectangle<float> (0.0f, 0.0f, 20.0f, (float) getHeight()), juce::Justification::centred, false);
    g.drawText ("2", juce::Rectangle<float> ((float) getWidth() - 20.0f, 0.0f, 20.0f, (float) getHeight()), juce::Justification::centred, false);
    // an inked slot, honey from IR 1 to the cap, an inked cap with the rig's colour across it
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (t.expanded (2.0f), 5.0f);
    g.setColour (juce::Colour (0xff2a1d14));
    g.fillRoundedRectangle (t, 3.0f);
    g.setColour (Ink::bone.withAlpha (0.4f));
    g.fillRect (juce::Rectangle<float> (t.getCentreX() - 0.75f, t.getY() - 6.0f, 1.5f, t.getHeight() + 12.0f));
    const float x = t.getX() + t.getWidth() * value * 0.01f;
    g.setGradientFill (Ink::honey (t));
    g.fillRoundedRectangle (t.withRight (x), 3.0f);
    const auto cap = juce::Rectangle<float> (14.0f, (float) getHeight() - 6.0f).withCentre ({ x, t.getCentreY() });
    g.setColour (Ink::ink);
    g.fillRoundedRectangle (cap.translated (2.0f, 2.5f), 3.0f);
    g.setColour (juce::Colour (0xff46362a));
    g.fillRoundedRectangle (cap, 3.0f);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (cap, 3.0f, 1.8f);
    g.setColour (colour);
    g.fillRect (cap.withSizeKeepingCentre (2.0f, cap.getHeight() - 8.0f));
}

void Crossfader::mouseDown (const juce::MouseEvent& e)
{
    if (attachment == nullptr || e.mods.isPopupMenu()) return;
    held = true;
    attachment->beginGesture();
    attachment->setValueAsPartOfGesture (valueAt (e.position.x));
}

void Crossfader::mouseDrag (const juce::MouseEvent& e)
{
    if (attachment != nullptr && held)
        attachment->setValueAsPartOfGesture (valueAt (e.position.x));
}

void Crossfader::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (held, false) && attachment != nullptr)
        attachment->endGesture();
}

void Crossfader::mouseDoubleClick (const juce::MouseEvent&)
{
    if (attachment != nullptr)
        attachment->setValueAsCompleteGesture (50.0f);
}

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

ChannelCards::ChannelCards()
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("The amp: VELVET (a tube clean - warm, a little sag, breaks up from GAIN 5), BRIT (a cranked British crunch), "
                "STEEL (tight high gain), or NAM (a Neural Amp Modeler capture of any amp). The curve on a card is that amp's tone stack "
                "at this rig's BASS / MID / TREBLE");
}

void ChannelCards::bind (juce::RangedAudioParameter& p)
{
    attachment.reset();
    attachment = std::make_unique<juce::ParameterAttachment> (p, [this] (float v) { selected = juce::roundToInt (v); repaint(); }, nullptr);
    attachment->sendInitialUpdate();
    MidiLearnable::tag (*this, p.paramID);
}

void ChannelCards::setRigColour (juce::Colour c)  { if (c != colour) { colour = c; repaint(); } }
void ChannelCards::setActive (bool a)             { if (a != active) { active = a; repaint(); } }

void ChannelCards::setTone (int channel, float b, float m, float t)
{
    auto& tone = tones[(size_t) juce::jlimit (0, 2, channel)];
    if (tone != std::array<float, 3> { b, m, t })
    {
        tone = { b, m, t };
        repaint();
    }
}

void ChannelCards::setGlow (float level)
{
    if (std::abs (level - glow) > 0.01f)
    {
        glow = level;
        repaint (cardBounds (selected).expanded (6.0f).toNearestInt());
    }
}

void ChannelCards::setNamText (const juce::String& name, const juce::String& line, juce::Colour lineColour, bool dragHover)
{
    if (name != namName || line != namLine || lineColour != namLineColour || dragHover != namDrag)
    {
        namName = name; namLine = line; namLineColour = lineColour; namDrag = dragHover;
        repaint (cardBounds (AmpBlock::nam).toNearestInt());
    }
}

juce::Rectangle<float> ChannelCards::cardBounds (int i) const
{
    // the picked NAM card takes two shares: its capture's controls live on it
    const bool wideNam = selected == AmpBlock::nam;
    const float gap = 10.0f, shares = wideNam ? 5.0f : 4.0f;
    const float unit = ((float) getWidth() - 3.0f * gap) / shares;
    float x = 0.0f;
    for (int k = 0; k < i; ++k)
        x += unit * (k == AmpBlock::nam && wideNam ? 2.0f : 1.0f) + gap;
    return { x, 0.0f, unit * (i == AmpBlock::nam && wideNam ? 2.0f : 1.0f), (float) getHeight() };
}

int ChannelCards::cardAt (juce::Point<float> p) const
{
    for (int i = 0; i <= AmpBlock::nam; ++i)
        if (cardBounds (i).contains (p))
            return i;
    return -1;
}

juce::Rectangle<int> ChannelCards::namButtonArea() const
{
    return cardBounds (AmpBlock::nam).reduced (12.0f, 8.0f).removeFromBottom (26.0f).toNearestInt() + getPosition();
}

void ChannelCards::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || attachment == nullptr)
        return;
    const int i = cardAt (e.position);
    if (i >= 0 && i != selected)
        attachment->setValueAsCompleteGesture ((float) i);
}

void ChannelCards::mouseMove (const juce::MouseEvent& e)
{
    const int h = cardAt (e.position);
    if (h != hovered)
    {
        hovered = h;
        repaint();
    }
}

void ChannelCards::updateCover (int i, juce::Rectangle<int> size, float scale)
{
    const juce::String key = juce::String (size.getWidth()) + "x" + juce::String (size.getHeight()) + "@" + juce::String (scale, 2);
    if (key == coverKey[(size_t) i])
        return;
    coverKey[(size_t) i] = key;
    const int w = juce::roundToInt ((float) size.getWidth() * scale), h = juce::roundToInt ((float) size.getHeight() * scale);
    const auto area = juce::Rectangle<float> ((float) w, (float) h);
    {
        auto& lit = coverLit[(size_t) i];
        lit = juce::Image (juce::Image::ARGB, w, h, true);
        {
            juce::Graphics g (lit);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.drawImage (ArtCache::get().covers[(size_t) i], area, juce::RectanglePlacement::fillDestination);
            // scrims: dark under the lettering on the left and along the bottom (the tone curve)
            juce::ColourGradient across (juce::Colours::black.withAlpha (0.82f), 0.0f, 0.0f, juce::Colours::black.withAlpha (0.05f), (float) w, 0.0f, false);
            across.addColour (0.45, juce::Colours::black.withAlpha (0.35f));
            g.setGradientFill (across);
            g.fillRect (area);
            juce::ColourGradient down (juce::Colours::black.withAlpha (0.0f), 0.0f, (float) h * 0.55f, juce::Colours::black.withAlpha (0.7f), 0.0f, (float) h, false);
            g.setGradientFill (down);
            g.fillRect (area);
            juce::Path all;
            all.addRectangle (area);
            Ink::halftone (g, all, area, Ink::ink.withAlpha (0.35f), 4.4f * scale, [h] (juce::Point<float> p)
            {
                return juce::jmax (0.0f, (p.y - (float) h * 0.4f) / ((float) h * 0.6f));
            });
        }
        // muted: less colour, darker (the cards not picked)
        auto& muted = coverMuted[(size_t) i];
        muted = lit.createCopy();
        juce::Image::BitmapData px (muted, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
            {
                const auto c = px.getPixelColour (x, y);
                const float luma = 0.299f * c.getFloatRed() + 0.587f * c.getFloatGreen() + 0.114f * c.getFloatBlue();
                auto mix = [luma] (float v) { return 0.72f * (0.7f * v + 0.3f * luma); };
                px.setPixelColour (x, y, juce::Colour::fromFloatRGBA (mix (c.getFloatRed()), mix (c.getFloatGreen()), mix (c.getFloatBlue()), c.getFloatAlpha()));
            }
    }
}

void ChannelCards::paint (juce::Graphics& g)
{
    static const char* names[] { "VELVET", "BRIT", "STEEL", "NAM" };
    static const char* kinds[] { "CLEAN", "CRUNCH", "HIGH GAIN", "YOUR CAPTURE" };
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    for (int i = 0; i <= AmpBlock::nam; ++i)
        updateCover (i, cardBounds (i).reduced (1.0f).toNearestInt(), scale);
    if (! active)
        g.beginTransparencyLayer (0.5f);
    for (int i = 0; i <= AmpBlock::nam; ++i)
    {
        const auto r = cardBounds (i).reduced (1.0f);
        const bool picked = i == selected, hov = i == hovered;
        juce::Path card;
        card.addRoundedRectangle (r, 6.0f);

        // the card: a hard shadow, its cover (muted unless picked), an inked edge
        g.setColour (Ink::ink);
        g.fillPath (card, juce::AffineTransform::translation (3.0f, 4.0f));
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (card);
            g.drawImage (picked || hov ? coverLit[(size_t) i] : coverMuted[(size_t) i], r);
            if (i == AmpBlock::nam && picked)
            {
                // the capture's card carries text and buttons: the circuit sinks back behind them
                g.setColour (Ink::ink.withAlpha (0.6f));
                g.fillRect (r);
            }
        }
        if (picked)
        {
            const float lit = active ? glow : 0.0f;
            g.setColour (colour.withAlpha (0.25f + 0.3f * lit));
            g.strokePath (card, juce::PathStrokeType (7.0f));
        }
        g.setColour (Ink::ink);
        g.strokePath (card, juce::PathStrokeType (picked ? 3.6f : 2.6f));
        if (picked)
        {
            juce::Path rim;
            rim.addRoundedRectangle (r.reduced (3.0f), 4.0f);
            g.setColour (colour);
            g.strokePath (rim, juce::PathStrokeType (2.0f));
            // honey running off its lower edge
            for (float fx : { 0.14f, 0.6f, 0.86f })
            {
                const float x = r.getX() + r.getWidth() * fx, y = r.getBottom() - 1.0f, len = 6.0f + 4.0f * fx;
                juce::Path drip;
                drip.startNewSubPath (x - 3.0f, y);
                drip.quadraticTo (x - 2.5f, y + len * 0.6f, x, y + len);
                drip.quadraticTo (x + 2.5f, y + len * 0.6f, x + 3.0f, y);
                drip.closeSubPath();
                drip.addEllipse (x - 2.6f, y + len - 0.5f, 5.2f, 5.2f);
                g.setColour (colour);
                g.fillPath (drip);
                g.setColour (Ink::ink);
                g.strokePath (drip, juce::PathStrokeType (1.4f));
            }
        }

        auto t = r.reduced (12.0f, 8.0f);
        auto head = t.removeFromTop (28.0f);
        const float nameW = drawInkedHeading (g, names[i], head.getX(), head.getY() + 24.0f, 27.0f, picked, Ink::bone) + 6.0f;
        head.removeFromLeft (nameW);
        if (i == AmpBlock::nam && picked)
        {
            // the capture's card: its name beside the title, a line under it, the buttons at the bottom
            head.removeFromLeft (6.0f);
            g.setFont (font (15.0f, true));
            g.setColour (namName.isNotEmpty() ? Ink::bone : Colours::textDim);
            g.drawFittedText (namName.isNotEmpty() ? namName : juce::String ("no capture loaded"), head.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
            g.setFont (font (12.0f));
            g.setColour (namLineColour);
            g.drawFittedText (namLine, t.removeFromTop (32.0f).toNearestInt(), juce::Justification::topLeft, 2, 0.85f);
            if (namDrag)
            {
                g.setColour (Colours::accentBright);
                g.drawRoundedRectangle (r.reduced (3.0f), 6.0f, 1.5f);
            }
            continue;
        }
        g.setFont (label (13.0f));
        g.setColour (picked ? Colours::accentBright : juce::Colour (0xffbfa883));
        g.drawText (kinds[i], t.removeFromTop (16.0f), juce::Justification::centredLeft, false);
        if (i == AmpBlock::nam)
        {
            g.setFont (font (11.5f, true));
            g.setColour (juce::Colour (0xffd8c39c));
            g.drawFittedText ("any amp as a .nam capture - pick it, then load one or browse TONE3000", t.toNearestInt(),
                              juce::Justification::bottomLeft, 2, 0.85f);
            continue;
        }

        // the tone stack at this channel's own knobs, 60 Hz .. 8 kHz, its own top at the top
        const auto& [bass, mid, treble] = tones[(size_t) juce::jlimit (0, 2, i)];
        const auto plot = t.withTrimmedTop (4.0f);
        constexpr int n = 48;
        std::array<float, n + 1> db {};
        float top = -100.0f;
        for (int k = 0; k <= n; ++k)
        {
            db[(size_t) k] = AmpBlock::toneStackDb (i, bass, mid, treble, 60.0f * std::pow (8000.0f / 60.0f, (float) k / (float) n));
            top = juce::jmax (top, db[(size_t) k]);
        }
        juce::Path curve;
        for (int k = 0; k <= n; ++k)
        {
            const float x = plot.getX() + plot.getWidth() * (float) k / (float) n;
            const float y = plot.getY() + plot.getHeight() * juce::jlimit (0.0f, 1.0f, (top - db[(size_t) k]) / 24.0f);
            if (k == 0) curve.startNewSubPath (x, y); else curve.lineTo (x, y);
        }
        Ink::path (g, curve, picked ? Colours::accentBright : juce::Colour (0xffd8c39c), picked ? 2.4f : 1.8f);
    }
    if (! active)
        g.endTransparencyLayer();
}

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

//==============================================================================
WaspSection::WaspSection (SwarmnessAudioProcessor& p)
    : EffectPage (p, Chain::drive, ParamIDs::drvOn, "WASP", "overdrive",
                  "WASP - an overdrive in front of the AMP: TIGHT (the precision metal drive), BOOST (clean), SMOOTH (the classic mid hump) "
                  "or RASP (a distortion). Or NAM: any pedal as a capture. The pictures: its response and how it clips",
                  "WASP on / off"),
      modeSelector (*p.getAPVTS().getParameter (ParamIDs::drvNam), { "WASP", "NAM" }),
      characterSelector (*p.getAPVTS().getParameter (ParamIDs::drvCharacter), { "TIGHT", "BOOST", "SMOOTH", "RASP" })
{
    using namespace ParamIDs;
    setBufferedToImage (true);
    modeSelector.setTooltip ("WASP: the built-in tight overdrive.  NAM: a pedal capture (.nam) - any overdrive, boost or fuzz from TONE3000");
    addAndMakeVisible (modeSelector);
    characterSelector.setTooltip ("Character - the same circuit, four sets of parts.  TIGHT: the modern precision metal drive, asymmetric hard clipping.  "
                                  "BOOST: a transparent clean boost, flat to the lows, no clipper.  SMOOTH: the classic mid-focused overdrive, soft symmetric clipping.  "
                                  "RASP: a hard-clipping distortion - grainy, saturated, fuzz-like at the top of DRIVE");
    addAndMakeVisible (characterSelector);

    volumeKnob.attach (state, drvVolume, "VOLUME: output level - 5 is about unity at a medium DRIVE; crank it to slam the amp's input");
    driveKnob .attach (state, drvDrive,  "DRIVE: from a tight boost to a hard, square overdrive - the op-amp's gain into diodes to ground that clip one side first (asymmetric hard clipping)");
    brightKnob.attach (state, drvBright, "BRIGHT: output voicing - darker and smoother down, more bite and pick attack up");
    attackKnob.attach (state, drvAttack, "ATTACK: tightens the low end in front of the clipping - up for chugs that stay tight on a high-gain amp, down for a full-range boost");
    gateKnob  .attach (state, drvGate,   "GATE: noise gate keyed from your guitar (0 = off, then -75 .. -20 dBFS): opens on the pick a moment early, shuts fast after a mute and gently on a decay - silences the hiss of the drive and the amp behind it");
    namInputKnob .attach (state, drvNamInput,  "INPUT: level into the pedal capture, 5 = as captured (+/-18 dB) - more = the pedal's DRIVE");
    namOutputKnob.attach (state, drvNamOutput, "OUTPUT: level after the capture, 5 = as captured (+/-18 dB) - the pedal's LEVEL");
    for (auto* k : { &volumeKnob, &driveKnob, &brightKnob, &attackKnob, &gateKnob })
        addAndMakeVisible (k);
    for (auto* k : { &namInputKnob, &namOutputKnob })
        addChildComponent (k);

    loadButton.setTooltip ("Load a pedal capture (.nam). Or drop one on the WASP panel");
    loadButton.onClick = [this]
    {
        const auto cur = processor.getNamModelFile (true);
        chooser = std::make_unique<juce::FileChooser> ("Load a pedal capture", cur.existsAsFile() ? cur.getParentDirectory()
                                                                                              : juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.nam");
        juce::Component::SafePointer<WaspSection> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe != nullptr && fc.getResult().existsAsFile())
                                      safe->loadNam (fc.getResult());
                              });
    };
    toneButton.setTooltip ("TONE3000: pick a pedal capture in your browser - it downloads and loads here");
    toneButton.onClick = [this] { tone3000Menu (processor, toneButton, Tone3000::Target::pedal); };
    clearButton.setTooltip ("Forget the pedal capture");
    clearButton.onClick = [this] { processor.clearNamModel (true); message.clear(); };
    prevButton.setTooltip ("Previous pedal capture in the same folder");
    nextButton.setTooltip ("Next pedal capture in the same folder");
    prevButton.onClick = [this] { processor.stepNamModel (-1, true); };
    nextButton.onClick = [this] { processor.stepNamModel (1, true); };
    toggle (liteToggle, drvNamLite, "A2 captures hold two sizes of the same model: Full (best) and Lite (a fraction of the CPU)");
    for (juce::Component* c : { (juce::Component*) &loadButton, (juce::Component*) &toneButton, (juce::Component*) &clearButton,
                                (juce::Component*) &prevButton, (juce::Component*) &nextButton, (juce::Component*) &liteToggle })
        addChildComponent (c);
}

DriveBlock::Settings WaspSection::current() const
{
    auto get = [this] (const char* id) { return state.getRawParameterValue (id)->load(); };
    DriveBlock::Settings s;
    s.on = get (ParamIDs::drvOn) > 0.5f;
    s.volume = get (ParamIDs::drvVolume) * 0.1f;
    s.drive = get (ParamIDs::drvDrive) * 0.1f;
    s.bright = get (ParamIDs::drvBright) * 0.1f;
    s.attack = get (ParamIDs::drvAttack) * 0.1f;
    s.gate = get (ParamIDs::drvGate) * 0.01f;
    s.character = (int) get (ParamIDs::drvCharacter);
    s.nam = get (ParamIDs::drvNam) > 0.5f;
    s.namInput = get (ParamIDs::drvNamInput) * 0.1f;
    s.namOutput = get (ParamIDs::drvNamOutput) * 0.1f;
    return s;
}

void WaspSection::layoutPage()
{
    PageLayout::placeRight (titleRow(), { { &modeSelector, 150 }, { &characterSelector, 290 } });
    auto hero = heroArea().toFloat();
    cardArea = hero;
    clipArea = hero.removeFromRight (juce::jmin (300.0f, hero.getWidth() * 0.32f));
    hero.removeFromRight (10.0f);
    responseArea = hero;

    // DRIVE and VOLUME large, the voicing small; NAM: INPUT / OUTPUT large, GATE
    if (namMode)
        setStrip ({ { {}, { { &namInputKnob, true }, { &namOutputKnob, true } } }, { {}, { { &gateKnob, false } } } });
    else
        setStrip ({ { {}, { { &driveKnob, true }, { &volumeKnob, true } } }, { {}, { { &brightKnob, false }, { &attackKnob, false }, { &gateKnob, false } } } });

    auto buttons = cardArea.reduced (14.0f, 0.0f).removeFromBottom (44.0f).withTrimmedBottom (10.0f).toNearestInt();
    loadButton.setBounds (buttons.removeFromLeft (130));
    buttons.removeFromLeft (8);
    toneButton.setBounds (buttons.removeFromLeft (120));
    buttons.removeFromLeft (8);
    clearButton.setBounds (buttons.removeFromLeft (80));
    nextButton.setBounds ((int) cardArea.getRight() - 14 - 26, (int) cardArea.getY() + 10, 22, 20);
    prevButton.setBounds (nextButton.getX() - 24, (int) cardArea.getY() + 10, 22, 20);
    liteToggle.setBounds (prevButton.getX() - 8 - 56, (int) cardArea.getY() + 9, 56, 22);
}

void WaspSection::updateVisibility()
{
    for (auto* k : { &volumeKnob, &driveKnob, &brightKnob, &attackKnob })
        k->setVisible (! namMode);
    characterSelector.setVisible (! namMode);
    for (auto* k : { &namInputKnob, &namOutputKnob })
        k->setVisible (namMode);
    for (auto* b : { &loadButton, &toneButton, &clearButton })
        b->setVisible (namMode);
    clearButton.setEnabled (description.isNotEmpty());
    prevButton.setVisible (namMode && description.isNotEmpty());
    nextButton.setVisible (namMode && description.isNotEmpty());
    liteToggle.setVisible (namMode && description.contains (" A2,"));
}

bool WaspSection::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("nam"))
            return true;
    return false;
}

void WaspSection::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("nam"))
        {
            loadNam (juce::File (f));
            break;
        }
    repaint();
}

void WaspSection::loadNam (const juce::File& file)
{
    message = processor.loadNamModel (file, true);
    messageTicks = message.isNotEmpty() ? 150 : 0;
    if (message.isEmpty())
        for (auto id : { ParamIDs::drvNam, ParamIDs::drvOn })   // loading a capture means you want to hear it
            if (auto* param = state.getParameter (id))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost (1.0f);
                param->endChangeGesture();
            }
    repaint();
}

void WaspSection::paintPage (juce::Graphics& g)
{
    const auto s = current();
    if (s.nam)
    {
        drawInset (g, cardArea, 6.0f);
        g.setColour (dragOver ? Colours::accentBright : Colours::panelBorder);
        g.drawRoundedRectangle (cardArea, 6.0f, dragOver ? 2.0f : 1.0f);
        auto t = cardArea.reduced (14.0f, 10.0f);
        g.setFont (font (15.0f, true));
        g.setColour (description.isNotEmpty() ? Colours::text : Colours::textDim);
        g.drawFittedText (description.isNotEmpty() ? description : juce::String ("no pedal capture loaded"),
                          t.removeFromTop (22.0f).withTrimmedRight (126.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
        g.setFont (font (12.5f));
        g.setColour (message.isNotEmpty() ? Colours::ledRed : (toneStatus.isNotEmpty() ? Colours::accent : Colours::textFaint));
        g.drawFittedText (message.isNotEmpty() ? message : toneStatus.isNotEmpty() ? toneStatus
                              : juce::String ("Drop a pedal .nam here or find one on TONE3000. INPUT and OUTPUT at 5 = the pedal as captured."),
                          t.removeFromTop (36.0f).toNearestInt(), juce::Justification::topLeft, 2, 0.85f);
        return;
    }
    const auto curveColour = Colours::accent.withAlpha (s.on ? 0.95f : 0.4f);
    for (auto a : { responseArea, clipArea })
    {
        drawInset (g, a, 5.0f);
        g.setColour (Colours::panelBorder);
        g.drawRoundedRectangle (a, 5.0f, 1.0f);
    }
    g.setFont (font (11.5f, true));
    g.setColour (Colours::textFaint);

    // frequency response (small signal), 30 Hz .. 12 kHz, -30 .. +30 dB
    {
        const auto a = responseArea.reduced (6.0f, 8.0f);
        auto xFor = [a] (double hz) { return a.getX() + a.getWidth() * (float) (std::log (hz / 30.0) / std::log (12000.0 / 30.0)); };
        auto yFor = [a] (float db) { return a.getY() + a.getHeight() * (30.0f - juce::jlimit (-30.0f, 30.0f, db)) / 60.0f; };
        g.setColour (Colours::panelBorder.withAlpha (0.6f));
        for (double hz : { 100.0, 1000.0, 10000.0 })
            g.fillRect (juce::Rectangle<float> (xFor (hz), a.getY(), 1.0f, a.getHeight()));
        g.fillRect (juce::Rectangle<float> (a.getX(), yFor (0.0f), a.getWidth(), 1.0f));
        juce::Path p;
        for (int i = 0; i <= 90; ++i)
        {
            const double hz = 30.0 * std::pow (12000.0 / 30.0, i / 90.0);
            const float x = xFor (hz), y = yFor (DriveBlock::responseDb (s, hz) + DriveBlock::volumeDb (s.volume));
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (Ink::ink);
        g.strokePath (p, juce::PathStrokeType (5.0f));
        g.setColour (curveColour);
        g.strokePath (p, juce::PathStrokeType (1.8f));
        g.setColour (Colours::textFaint);
        g.drawText ("100", juce::Rectangle<float> (xFor (100.0) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("1k", juce::Rectangle<float> (xFor (1000.0) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("10k", juce::Rectangle<float> (xFor (10000.0) + 3.0f, a.getBottom() - 14.0f, 30.0f, 14.0f), juce::Justification::centredLeft, false);
        g.drawText ("RESPONSE", a.withHeight (14.0f), juce::Justification::topLeft, false);
    }

    // clipping curve: output vs input over a hot guitar's range (peaks up to -6 dBFS), scaled to fit;
    // the straight line is a clean boost for reference
    {
        const auto a = clipArea.reduced (8.0f, 8.0f);
        const float range = 0.5f;
        const float volts = DriveBlock::kVolts * juce::Decibels::decibelsToGain (DriveBlock::tuneFor (s.character).inDb);
        std::array<float, 81> ys {};
        float peak = 1.0e-6f;
        for (int i = 0; i <= 80; ++i)
        {
            ys[(size_t) i] = DriveBlock::transferVolts (s.drive, (-range + 2.0f * range * (float) i / 80.0f) * volts, s.character);
            peak = juce::jmax (peak, std::abs (ys[(size_t) i]));
        }
        auto xFor = [a, range] (float v) { return a.getCentreX() + a.getWidth() * 0.5f * v / range; };
        auto yFor = [a, peak] (float v) { return a.getCentreY() - a.getHeight() * 0.46f * v / peak; };
        g.setColour (Colours::panelBorder.withAlpha (0.6f));
        g.fillRect (juce::Rectangle<float> (a.getCentreX(), a.getY(), 1.0f, a.getHeight()));
        g.fillRect (juce::Rectangle<float> (a.getX(), a.getCentreY(), a.getWidth(), 1.0f));
        juce::Path dry, p;
        dry.startNewSubPath (xFor (-range), a.getCentreY() + a.getHeight() * 0.46f);
        dry.lineTo (xFor (range), a.getCentreY() - a.getHeight() * 0.46f);
        g.strokePath (dry, juce::PathStrokeType (1.0f));
        for (int i = 0; i <= 80; ++i)
        {
            const float x = xFor (-range + 2.0f * range * (float) i / 80.0f), y = yFor (ys[(size_t) i]);
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (Ink::ink);
        g.strokePath (p, juce::PathStrokeType (5.0f));
        g.setColour (curveColour);
        g.strokePath (p, juce::PathStrokeType (1.8f));
        // live: where the playing sits on the curve now (both swings of the wave)
        if (liveLevel > 0.01f && s.on)
            for (float sign : { 1.0f, -1.0f })
            {
                const float lx = sign * juce::jmin (range, liveLevel * 1.0f);
                const juce::Point<float> d (xFor (lx), yFor (DriveBlock::transferVolts (s.drive, lx * volts, s.character)));
                Ink::glow (g, d, 9.0f, 0.9f);
                g.setColour (Ink::ink);
                g.fillEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre (d.translated (1.0f, 1.5f)));
                g.setColour (Colours::accentBright);
                g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (d));
                g.setColour (Ink::ink);
                g.drawEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (d), 1.6f);
            }
        g.setColour (Colours::textFaint);
        g.drawText ("CLIPPING", a.withHeight (14.0f), juce::Justification::topLeft, false);
    }
}

void WaspSection::tick()
{
    EffectPage::tick();
    const auto s = current();
    if (const float l = s.on && ! s.nam ? juce::jlimit (0.0f, 2.0f, processor.getUiInputPeak()) : 0.0f; std::abs (l - liveLevel) > 0.004f)
    {
        liveLevel = l;
        repaint (clipArea.toNearestInt().expanded (6));
    }
    bool changed = false;
    if (const auto st = processor.getTone3000Status (Tone3000::Target::pedal); st != toneStatus)
    {
        toneStatus = st;
        changed = true;
    }
    if (messageTicks > 0 && --messageTicks == 0)
    {
        message.clear();
        changed = true;
    }
    if (const auto d = processor.getNamModelDescription (true); d != description)
    {
        description = d;
        changed = true;
    }
    if (changed || ! shownValid || s.on != shown.on || s.volume != shown.volume || s.drive != shown.drive || s.bright != shown.bright
        || s.attack != shown.attack || s.character != shown.character || s.nam != shown.nam)
    {
        shown = s;
        shownValid = true;
        const bool relayout = namMode != s.nam;
        namMode = s.nam;
        for (auto* k : { &volumeKnob, &driveKnob, &brightKnob, &attackKnob, &gateKnob, &namInputKnob, &namOutputKnob })
            k->setAlpha (s.on ? 1.0f : 0.38f);
        updateVisibility();
        if (relayout)
            resized();
        repaint();
    }
}

