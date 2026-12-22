#include "Pages.h"
#include "PageHelpers.h"
#include "GraphGeometry.h"

using namespace Theme;
using namespace PageHelpers;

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
