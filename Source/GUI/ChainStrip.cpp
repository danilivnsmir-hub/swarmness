#include "ChainStrip.h"

using namespace Theme;

namespace
{
    constexpr float kInW = 30.0f, kOutW = 38.0f, kGap = 7.0f, kSplitGap = 20.0f, kMergeGap = 42.0f;
    constexpr float kCorner = 7.0f;   // the cards' corners
}

ChainStrip::ChainStrip (juce::AudioProcessorValueTreeState& s) : state (s)
{
    setRepaintsOnMouseActivity (false);

    for (int sp = 0; sp < Chain::maxSplits; ++sp)
    {
        auto& k = mixKnobs[(size_t) sp];
        k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k.getProperties().set ("bipolar", true);
        k.setTooltip ("Split " + juce::String (sp + 1) + " MIX: balance of path A (upper) and path B (lower) at the merge. "
                      "Centre = both at half level (identical paths = unity). An empty path is the dry signal. Double-click = centre");
        k.setDoubleClickReturnValue (true, 50.0);
        mixAttachments[(size_t) sp] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, Chain::parallelMixIds[sp], k);
        addChildComponent (k);
    }
}

ChainStrip::~ChainStrip() = default;

const char* ChainStrip::powerParamFor (int block)
{
    switch (block)
    {
        case Chain::pitch: return ParamIDs::rbOn;
        case Chain::smoke: return ParamIDs::fuzzOn;
        case Chain::swarm: return ParamIDs::swarmOn;
        case Chain::wings: return ParamIDs::flowOn;
        case Chain::comb:  return ParamIDs::geqOn;
        case Chain::carve: return ParamIDs::peqOn;
        case Chain::crypt: return ParamIDs::revOn;
        case Chain::shift: return ParamIDs::shOn;
        case Chain::amp:   return ParamIDs::ampOn;
        case Chain::cab:   return ParamIDs::cabOn;
        case Chain::drive: return ParamIDs::drvOn;
        case Chain::honey: return ParamIDs::hnOn;
        case Chain::haunt: return ParamIDs::dlOn;
        default:           return nullptr;
    }
}

bool ChainStrip::blockOn (int block) const
{
    if (auto* id = powerParamFor (block))
        return state.getRawParameterValue (id)->load() > 0.5f;
    return false;
}

void ChainStrip::setHighlighted (const std::array<bool, Chain::numBlocks>& h)
{
    if (h != highlighted)
    {
        highlighted = h;
        repaint();
    }
}

//==============================================================================
ChainStrip::Geometry ChainStrip::computeGeometry (const Chain::Layout& l) const
{
    Geometry g;
    const float h = tileAreaHeight();
    g.cableY = h * 0.5f;
    g.laneAY = h * 0.25f + 0.5f;
    g.laneBY = h * 0.75f - 0.5f;

    const auto plan = Chain::planFor (l);

    // columns: one per series stage, max (A, B, 1) per split; wider gaps around each split
    int cols = 0;
    std::vector<int> stageCol ((size_t) plan.numStages + 1, 0);
    for (int si = 0; si < plan.numStages; ++si)
    {
        stageCol[(size_t) si] = cols;
        const auto& st = plan.stages[(size_t) si];
        cols += st.parallel ? juce::jmax (1, st.numA, st.numB) : 1;
    }
    stageCol[(size_t) plan.numStages] = cols;
    cols = juce::jmax (1, cols);

    std::vector<float> gaps ((size_t) cols + 1, kGap);
    for (int si = 0; si < plan.numStages; ++si)
        if (plan.stages[(size_t) si].parallel)
        {
            auto& before = gaps[(size_t) stageCol[(size_t) si]];
            before = juce::jmax (before, kSplitGap);
            gaps[(size_t) stageCol[(size_t) si + 1]] = kMergeGap;
        }
    float gapSum = 0.0f;
    for (auto v : gaps)
        gapSum += v;
    const float tileW = ((float) getWidth() - kInW - kOutW - gapSum) / (float) cols;

    auto colX = [&] (int col)
    {
        float x = kInW;
        for (int c = 0; c < col; ++c)
            x += gaps[(size_t) c] + tileW;
        return x + gaps[(size_t) col];
    };

    const auto full = [&] (float x) { return juce::Rectangle<float> (x, 2.0f, tileW, h - 4.0f); };
    const auto upper = [&] (float x) { return juce::Rectangle<float> (x, 1.0f, tileW, h * 0.5f - 2.5f); };
    const auto lower = [&] (float x) { return juce::Rectangle<float> (x, h * 0.5f + 1.5f, tileW, h * 0.5f - 2.5f); };

    for (int si = 0; si < plan.numStages; ++si)
    {
        const auto& st = plan.stages[(size_t) si];
        const int c0 = stageCol[(size_t) si];
        if (! st.parallel)
        {
            g.rects[(size_t) st.block] = full (colX (c0));
            continue;
        }
        for (int i = 0; i < st.numA; ++i)
            g.rects[(size_t) st.a[(size_t) i]] = upper (colX (c0 + i));
        for (int i = 0; i < st.numB; ++i)
            g.rects[(size_t) st.b[(size_t) i]] = lower (colX (c0 + i));

        Split sp;
        sp.splitX = colX (c0) - gaps[(size_t) c0] * 0.5f;
        sp.mergeX = colX (stageCol[(size_t) si + 1]) - kMergeGap * 0.5f;
        sp.emptyA = st.numA == 0;
        sp.emptyB = st.numB == 0;
        sp.index = st.split;
        g.splits.push_back (sp);
    }
    return g;
}

void ChainStrip::resized()
{
    geometry = computeGeometry (displayLayout());
    current = geometry.rects;
}

juce::Rectangle<float> ChainStrip::ledRect (juce::Rectangle<float> tile) const noexcept
{
    // the power LED: a dot in the card's top-right corner (half-height cards: on the right, centred)
    if (isHalf (tile, tileAreaHeight()))
        return juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ tile.getRight() - 10.0f, tile.getCentreY() });
    return juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ tile.getRight() - 10.0f, tile.getY() + 10.0f });
}

Chain::Layout ChainStrip::displayLayout() const
{
    if (! dragging || pressed < 0 || dragInsert < 0)
        return layout;
    Chain::Layout l = layout;
    int n = 0;
    for (int b : layout.order)
        if (b != pressed)
            l.order[(size_t) n++] = b;
    for (int i = Chain::numBlocks - 1; i > dragInsert; --i)
        l.order[(size_t) i] = l.order[(size_t) (i - 1)];
    l.order[(size_t) dragInsert] = pressed;
    l.lanes[(size_t) pressed] = dragLane;
    return l;
}

void ChainStrip::refresh()
{
    if (getLayout != nullptr && ! dragging)
        layout = getLayout();

    std::array<bool, Chain::numBlocks> now {};
    for (int b = 0; b < Chain::numBlocks; ++b)
        now[(size_t) b] = blockOn (b) || (isBlockActive != nullptr && isBlockActive (b));
    bool changed = now != lit;
    lit = now;

    for (int b = 0; b < Chain::numBlocks; ++b)
    {
        auto sub = subtitleFor != nullptr ? subtitleFor (b) : juce::String();
        if (sub.isEmpty())
            sub = Chain::subtitles[b];
        const int marks = stompMarksFor != nullptr ? stompMarksFor (b) : 0;
        if (sub != subtitles[(size_t) b] || marks != stompMarks[(size_t) b])
        {
            subtitles[(size_t) b] = sub;
            stompMarks[(size_t) b] = marks;
            changed = true;
        }
    }

    geometry = computeGeometry (displayLayout());
    if (! initialised)
    {
        current = geometry.rects;
        initialised = true;
    }

    // ease the tiles towards their places
    for (int b = 0; b < Chain::numBlocks; ++b)
    {
        if (dragging && b == pressed)
            continue;
        auto& c = current[(size_t) b];
        const auto t = geometry.rects[(size_t) b];
        const float d = std::abs (c.getX() - t.getX()) + std::abs (c.getY() - t.getY())
                      + std::abs (c.getWidth() - t.getWidth()) + std::abs (c.getHeight() - t.getHeight());
        if (d > 0.8f)
        {
            c = juce::Rectangle<float> (c.getX() + 0.35f * (t.getX() - c.getX()), c.getY() + 0.35f * (t.getY() - c.getY()),
                                        c.getWidth() + 0.35f * (t.getWidth() - c.getWidth()), c.getHeight() + 0.35f * (t.getHeight() - c.getHeight()));
            changed = true;
        }
        else
        {
            c = t;
        }
    }

    for (int k = 0; k < Chain::maxSplits; ++k)
    {
        bool show = false;
        for (const auto& sp : geometry.splits)
            if (sp.index == k && ! dragging)
            {
                show = true;
                mixKnobs[(size_t) k].setBounds (juce::Rectangle<int> (34, 34).withCentre ({ juce::roundToInt (sp.mergeX), juce::roundToInt (tileAreaHeight() * 0.5f) }));
            }
        if (mixKnobs[(size_t) k].isVisible() != show)
        {
            mixKnobs[(size_t) k].setVisible (show);
            changed = true;
        }
    }

    if (changed)
        repaint();
}

int ChainStrip::blockAt (juce::Point<float> p) const
{
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (current[(size_t) b].contains (p))
            return b;
    return -1;
}

//==============================================================================
void ChainStrip::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat().withHeight (tileAreaHeight());
    const auto& geo = geometry;
    const float cy = geo.cableY;
    const auto cable = Colours::accentDeep.withAlpha (0.45f);

    // IN / OUT: a jack and the word
    auto jack = [&g] (juce::Point<float> c, const char* word, bool left)
    {
        // an inked jack: a square plate with a dark socket
        const auto plate = juce::Rectangle<float> (14.0f, 14.0f).withCentre (c);
        g.setColour (Ink::ink);
        g.fillRoundedRectangle (plate.translated (1.5f, 2.0f), 3.0f);
        g.setColour (juce::Colour (0xff3a2c21));
        g.fillRoundedRectangle (plate, 3.0f);
        g.setColour (Ink::ink);
        g.drawRoundedRectangle (plate, 3.0f, 1.8f);
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (c));
        g.setFont (font (11.0f, true));
        g.setColour (Colours::textDim);
        g.drawText (word, juce::Rectangle<float> (40.0f, 12.0f).withCentre ({ c.x + (left ? 4.0f : -4.0f), c.y + 15.0f }),
                    juce::Justification::centred, false);
    };
    const float left = 14.0f, right = bounds.getRight() - 16.0f;
    jack ({ left, cy }, "IN", true);
    jack ({ right, cy }, "OUT", false);

    // Cables: the main line with a detour through each split
    auto hcable = [&] (float x0, float x1, float y)
    {
        if (x1 > x0)
        {
            // a cable: black, with a dull warm light along it
            g.setColour (Ink::ink);
            g.fillRect (juce::Rectangle<float> (x0, y - 2.5f, x1 - x0, 5.0f));
            g.setColour (cable);
            g.fillRect (juce::Rectangle<float> (x0, y - 1.2f, x1 - x0, 1.2f));
        }
    };
    float x = left + 5.0f;
    for (const auto& sp : geo.splits)
    {
        hcable (x, sp.splitX, cy);
        for (float y : { geo.laneAY, geo.laneBY })
            hcable (sp.splitX, sp.mergeX, y);
        g.setColour (cable);
        g.fillRect (juce::Rectangle<float> (sp.splitX - 0.75f, geo.laneAY, 1.5f, geo.laneBY - geo.laneAY));
        g.fillRect (juce::Rectangle<float> (sp.mergeX - 0.75f, geo.laneAY, 1.5f, geo.laneBY - geo.laneAY));

        g.setFont (font (10.5f, true));
        g.setColour (Colours::textFaint);
        g.drawText ("A", juce::Rectangle<float> (sp.splitX + 3.0f, geo.laneAY - 13.0f, 10.0f, 11.0f), juce::Justification::centredLeft, false);
        g.drawText ("B", juce::Rectangle<float> (sp.splitX + 3.0f, geo.laneBY + 2.0f, 10.0f, 11.0f), juce::Justification::centredLeft, false);

        // an empty path carries the dry signal
        auto dryLabel = [&] (float y)
        {
            const auto r = juce::Rectangle<float> (40.0f, 14.0f).withCentre ({ (sp.splitX + sp.mergeX) * 0.5f, y });
            g.setColour (Colours::background);
            g.fillRoundedRectangle (r, 7.0f);
            g.setColour (Colours::textFaint);
            g.drawRoundedRectangle (r, 7.0f, 1.0f);
            g.setFont (font (10.5f, true));
            g.setColour (Colours::textDim);
            g.drawText ("DRY", r, juce::Justification::centred, false);
        };
        if (sp.emptyA) dryLabel (geo.laneAY);
        if (sp.emptyB) dryLabel (geo.laneBY);
        x = sp.mergeX;
    }
    hcable (x, right - 5.0f, cy);

    auto drawTile = [&] (int b, juce::Rectangle<float> r, bool floating)
    {
        const bool half = isHalf (r, bounds.getHeight());
        const bool on = lit[(size_t) b];
        const bool open = highlighted[(size_t) b];
        const bool hov = hover == b && ! dragging;
        juce::Path card;
        card.addRoundedRectangle (r, half ? 6.0f : kCorner);

        // an inked card: a hard shadow (deeper when lifted), dark when off, warm when on
        g.setColour (Ink::ink);
        g.fillPath (card, juce::AffineTransform::translation (floating ? 5.0f : 2.5f, floating ? 7.0f : 3.0f));
        const auto top = on ? juce::Colour (0xff3a2614) : juce::Colour (0xff211810);
        const auto bottom = on ? juce::Colour (0xff1c130b) : juce::Colour (0xff130d09);
        g.setGradientFill (juce::ColourGradient (hov ? top.brighter (0.15f) : top, r.getX(), r.getY(),
                                                 bottom, r.getX(), r.getBottom(), false));
        g.fillPath (card);
        if (on)
        {
            // a soft glow from below and the honey status line along the bottom
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (card);
            g.setGradientFill (juce::ColourGradient (Colours::accent.withAlpha (0.16f), r.getCentreX(), r.getBottom(),
                                                     Colours::accent.withAlpha (0.0f), r.getCentreX(), r.getBottom() - r.getHeight() * 0.7f, false));
            g.fillRect (r);
            juce::ColourGradient line (Colours::accent.withAlpha (0.0f), r.getX() + 6.0f, 0.0f, Colours::accent.withAlpha (0.0f), r.getRight() - 6.0f, 0.0f, false);
            line.addColour (0.3, Colours::accent);
            line.addColour (0.5, Colours::accentBright);
            line.addColour (0.7, Colours::accent);
            g.setGradientFill (line);
            g.fillRect (juce::Rectangle<float> (r.getX() + 6.0f, r.getBottom() - 2.5f, r.getWidth() - 12.0f, 2.0f));
        }

        // edge: the open page's card in honey, the others a dark line with a faint light on top
        g.setColour (Ink::ink);
        g.strokePath (card, juce::PathStrokeType (2.2f));
        if (open || floating)
        {
            // the open page's card: a honey rim inside the ink and a honey bar along its top
            juce::Path rim;
            rim.addRoundedRectangle (r.reduced (2.5f), juce::jmax (0.0f, (half ? 6.0f : kCorner) - 2.5f));
            g.setGradientFill (Ink::honey (r));
            g.strokePath (rim, juce::PathStrokeType (1.8f));
            if (! half)
            {
                g.setGradientFill (Ink::honey (r.withHeight (5.0f)));
                g.fillRect (juce::Rectangle<float> (r.getX() + 8.0f, r.getY() - 2.0f, r.getWidth() - 16.0f, 3.5f));
            }
        }
        else if (hov)
        {
            juce::Path rim;
            rim.addRoundedRectangle (r.reduced (2.5f), juce::jmax (0.0f, (half ? 6.0f : kCorner) - 2.5f));
            g.setColour (Ink::bone.withAlpha (0.18f));
            g.strokePath (rim, juce::PathStrokeType (1.2f));
        }

        // power LED
        const auto led = ledRect (r);
        if (on)
        {
            g.setColour (Colours::accent.withAlpha (0.35f));
            g.fillEllipse (led.expanded (2.5f));
            g.setGradientFill (honeyGradient (led));
            g.fillEllipse (led);
        }
        else
        {
            g.setColour (Colours::inset);
            g.fillEllipse (led);
            g.setColour (Colours::textFaint.withAlpha (0.8f));
            g.drawEllipse (led, 1.0f);
        }

        // stomp wiring: VENOM purple, STING green, in the top-left corner
        const int marks = stompMarks[(size_t) b];
        float mx = r.getX() + 9.0f;
        for (int bit : { 0, 1 })
            if ((marks >> bit) & 1)
            {
                const auto dot = juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ mx, half ? r.getCentreY() - 6.0f : r.getY() + 9.0f });
                g.setColour (bit == 0 ? juce::Colour (0xffb46bff) : juce::Colour (0xff5fd36b));
                g.fillEllipse (dot);
                mx += 7.0f;
            }

        const auto nameColour = on || open ? Colours::text : Colours::textDim;
        auto strokeIcon = [&] (juce::Rectangle<float> box, float thickness)
        {
            const auto icon = iconFor (b, box);
            const juce::PathStrokeType stroke (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            if (on)
            {
                g.setColour (Colours::accent.withAlpha (0.25f));
                g.strokePath (icon, juce::PathStrokeType (thickness + 2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setGradientFill (honeyGradient (box));
            }
            else
            {
                g.setColour (open ? Colours::textDim : Colours::textFaint.brighter (0.3f));
            }
            g.strokePath (icon, stroke);
        };

        if (half)
        {
            // parallel paths: icon and name on one line
            const auto iconBox = juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ r.getX() + 14.0f, r.getCentreY() });
            strokeIcon (iconBox, 1.3f);
            g.setFont (font (12.0f, true).withExtraKerningFactor (0.06f));
            g.setColour (nameColour);
            g.drawFittedText (Chain::names[b], r.withTrimmedLeft (25.0f).withTrimmedRight (17.0f).toNearestInt(),
                              juce::Justification::centredLeft, 1, 0.7f);
            return;
        }

        const bool showValue = on || open || floating;
        const float shift = showValue ? 0.0f : 5.0f;   // without the value line the icon and name sit lower
        const auto iconBox = juce::Rectangle<float> (18.0f, 18.0f).withCentre ({ r.getCentreX(), r.getY() + 15.0f + shift });
        strokeIcon (iconBox, 1.5f);
        g.setFont (font (13.0f, true).withExtraKerningFactor (0.08f));
        g.setColour (nameColour);
        g.drawFittedText (Chain::names[b], juce::Rectangle<float> (r.getX() + 4.0f, r.getY() + 25.0f + shift, r.getWidth() - 8.0f, 14.0f).toNearestInt(),
                          juce::Justification::centred, 1, 0.7f);
        if (showValue)
        {
            g.setFont (font (10.5f, true));
            g.setColour (open ? Colours::accentBright.withAlpha (0.85f) : Colours::textDim);
            g.drawFittedText (subtitles[(size_t) b].isNotEmpty() ? subtitles[(size_t) b] : juce::String (Chain::subtitles[b]),
                              juce::Rectangle<float> (r.getX() + 4.0f, r.getY() + 38.0f, r.getWidth() - 8.0f, 12.0f).toNearestInt(),
                              juce::Justification::centred, 1, 0.6f);
        }
    };

    paintZones (g);

    for (int b = 0; b < Chain::numBlocks; ++b)
        if (! (dragging && b == pressed))
            drawTile (b, current[(size_t) b], false);

    // the open page's card points down at the page
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (highlighted[(size_t) b] && ! (dragging && b == pressed))
        {
            const auto r = current[(size_t) b];
            if (isHalf (r, tileAreaHeight()))
                continue;
            juce::Path caret;
            const float cx = r.getCentreX(), y0 = r.getBottom() + 3.0f;
            caret.addTriangle (cx - 6.0f, y0, cx + 6.0f, y0, cx, y0 + 6.0f);
            g.setGradientFill (honeyGradient (r.withY (y0).withHeight (6.0f)));
            g.fillPath (caret);
        }

    if (dragging && pressed >= 0)
    {
        // where it will land, then the lifted card
        const auto target = geo.rects[(size_t) pressed];
        juce::Path slot;
        slot.addRoundedRectangle (target, kCorner);
        g.setColour (Colours::accentBright.withAlpha (0.10f));
        g.fillPath (slot);
        g.setColour (Colours::accentBright.withAlpha (0.6f));
        g.strokePath (slot, juce::PathStrokeType (1.0f));
        drawTile (pressed, target.withPosition (dragPos - grabOffset), true);

        g.setFont (font (11.0f, true));
        g.setColour (Colours::accentBright);
        const char* where = dragLane == Chain::pathA ? "PARALLEL A" : (dragLane == Chain::pathB ? "PARALLEL B" : "SERIES");
        g.drawText (where, juce::Rectangle<float> (target.getX() - 20.0f, target.getY() - 1.0f, target.getWidth() + 40.0f, 11.0f),
                    juce::Justification::centredTop, false);
    }
}

juce::Path ChainStrip::iconFor (int block, juce::Rectangle<float> box)
{
    // drawn on a 24 x 24 grid, then fitted into box
    juce::Path p;
    auto hex = [&p] (float cx, float cy, float r)
    {
        for (int i = 0; i < 6; ++i)
        {
            const float a = juce::MathConstants<float>::pi / 3.0f * (float) i;
            const juce::Point<float> pt (cx + r * std::cos (a), cy + r * std::sin (a));
            if (i == 0) p.startNewSubPath (pt); else p.lineTo (pt);
        }
        p.closeSubPath();
    };
    switch (block)
    {
        case Chain::honey:   // a drop
            p.startNewSubPath (12.0f, 3.0f);
            p.cubicTo (16.0f, 9.0f, 19.0f, 12.0f, 19.0f, 15.0f);
            p.cubicTo (19.0f, 19.0f, 16.0f, 21.5f, 12.0f, 21.5f);
            p.cubicTo (8.0f, 21.5f, 5.0f, 19.0f, 5.0f, 15.0f);
            p.cubicTo (5.0f, 12.0f, 8.0f, 9.0f, 12.0f, 3.0f);
            p.closeSubPath();
            break;
        case Chain::smoke:   // rising curls
            for (float x0 : { 7.0f, 12.0f, 17.0f })
            {
                p.startNewSubPath (x0, 21.0f);
                p.cubicTo (x0 - 3.0f, 17.0f, x0 + 3.0f, 13.0f, x0, 9.0f);
                p.cubicTo (x0 - 2.0f, 6.5f, x0 + 1.0f, 4.5f, x0 + 0.5f, 3.0f);
            }
            break;
        case Chain::shift:   // up and down
            p.startNewSubPath (8.0f, 20.0f); p.lineTo (8.0f, 4.0f);
            p.startNewSubPath (4.0f, 8.0f); p.lineTo (8.0f, 4.0f); p.lineTo (12.0f, 8.0f);
            p.startNewSubPath (16.0f, 4.0f); p.lineTo (16.0f, 20.0f);
            p.startNewSubPath (12.0f, 16.0f); p.lineTo (16.0f, 20.0f); p.lineTo (20.0f, 16.0f);
            break;
        case Chain::pitch:   // the hive: three cells
            hex (8.5f, 9.0f, 4.6f);
            hex (15.5f, 13.0f, 4.6f);
            hex (8.5f, 17.0f, 4.6f);
            break;
        case Chain::drive:   // a bolt
            p.startNewSubPath (14.0f, 2.5f);
            p.lineTo (6.0f, 13.5f);
            p.lineTo (11.5f, 13.5f);
            p.lineTo (9.5f, 21.5f);
            p.lineTo (18.0f, 10.0f);
            p.lineTo (12.5f, 10.0f);
            p.closeSubPath();
            break;
        case Chain::amp:     // an amp head: grille and knobs
            p.addRoundedRectangle (3.0f, 6.0f, 18.0f, 13.0f, 2.0f);
            p.startNewSubPath (3.0f, 14.0f); p.lineTo (21.0f, 14.0f);
            for (float kx : { 7.0f, 10.5f, 14.0f, 17.5f })
                p.addEllipse (kx - 0.9f, 15.6f, 1.8f, 1.8f);
            p.startNewSubPath (9.0f, 6.0f); p.lineTo (9.0f, 4.0f); p.lineTo (15.0f, 4.0f); p.lineTo (15.0f, 6.0f);
            break;
        case Chain::cab:     // a cabinet with a speaker
            p.addRoundedRectangle (4.0f, 3.0f, 16.0f, 18.0f, 2.0f);
            p.addEllipse (7.0f, 7.0f, 10.0f, 10.0f);
            p.addEllipse (10.5f, 10.5f, 3.0f, 3.0f);
            break;
        case Chain::swarm:   // voices: two waves
            for (float off : { 0.0f, 4.0f })
            {
                p.startNewSubPath (3.0f, 10.0f + off);
                p.cubicTo (6.0f, 6.0f + off, 9.0f, 6.0f + off, 12.0f, 10.0f + off);
                p.cubicTo (15.0f, 14.0f + off, 18.0f, 14.0f + off, 21.0f, 10.0f + off);
            }
            break;
        case Chain::wings:   // a pair of wings
            p.startNewSubPath (12.0f, 18.0f);
            p.cubicTo (10.0f, 9.0f, 5.0f, 4.0f, 2.5f, 6.0f);
            p.cubicTo (1.5f, 10.0f, 6.0f, 15.0f, 12.0f, 18.0f);
            p.cubicTo (14.0f, 9.0f, 19.0f, 4.0f, 21.5f, 6.0f);
            p.cubicTo (22.5f, 10.0f, 18.0f, 15.0f, 12.0f, 18.0f);
            break;
        case Chain::comb:    // graphic EQ: faders
        {
            const float hs[] { 9.0f, 14.0f, 6.0f, 11.0f, 15.0f };
            for (int k = 0; k < 5; ++k)
            {
                const float fx = 4.0f + 4.0f * (float) k;
                p.startNewSubPath (fx, 21.0f); p.lineTo (fx, 21.0f - hs[k]);
            }
            break;
        }
        case Chain::carve:   // a parametric curve
            p.startNewSubPath (2.5f, 16.0f);
            p.cubicTo (7.0f, 16.0f, 8.0f, 5.0f, 12.0f, 5.0f);
            p.cubicTo (16.0f, 5.0f, 17.0f, 16.0f, 21.5f, 16.0f);
            p.startNewSubPath (2.5f, 20.0f); p.lineTo (21.5f, 20.0f);
            break;
        case Chain::haunt:   // echoes: a note and its fading repeats
            p.addEllipse (2.5f, 8.5f, 7.0f, 7.0f);
            p.addEllipse (11.0f, 9.5f, 5.0f, 5.0f);
            p.addEllipse (18.0f, 10.5f, 3.0f, 3.0f);
            break;
        case Chain::crypt:   // an arched doorway with the space around it
            p.startNewSubPath (7.0f, 21.0f);
            p.lineTo (7.0f, 12.0f);
            p.cubicTo (7.0f, 6.0f, 17.0f, 6.0f, 17.0f, 12.0f);
            p.lineTo (17.0f, 21.0f);
            p.startNewSubPath (3.0f, 21.0f); p.lineTo (21.0f, 21.0f);
            p.startNewSubPath (3.0f, 11.0f);
            p.cubicTo (3.0f, 1.0f, 21.0f, 1.0f, 21.0f, 11.0f);
            break;
        default:
            p.addEllipse (6.0f, 6.0f, 12.0f, 12.0f);
            break;
    }
    p.applyTransform (juce::AffineTransform::scale (box.getWidth() / 24.0f, box.getHeight() / 24.0f).translated (box.getX(), box.getY()));
    return p;
}

void ChainStrip::paintZones (juce::Graphics& g) const
{
    // PRE = everything in front of the amp, RIG = AMP + CAB, POST = after them (from the tiles' targets, so
    // a block dragged across the amp changes its zone as it lands)
    const auto& rects = geometry.rects;
    const auto amp = rects[(size_t) Chain::amp], cab = rects[(size_t) Chain::cab];
    const float rigL = juce::jmin (amp.getX(), cab.getX()), rigR = juce::jmax (amp.getRight(), cab.getRight());
    float preL = 1.0e6f, preR = -1.0f, postL = 1.0e6f, postR = -1.0f;
    for (int b = 0; b < Chain::numBlocks; ++b)
    {
        if (b == Chain::amp || b == Chain::cab)
            continue;
        const auto& r = rects[(size_t) b];
        if (r.getCentreX() < rigL)       { preL = juce::jmin (preL, r.getX()); preR = juce::jmax (preR, r.getRight()); }
        else if (r.getCentreX() > rigR)  { postL = juce::jmin (postL, r.getX()); postR = juce::jmax (postR, r.getRight()); }
    }

    const float y = tileAreaHeight() + 5.0f;
    auto zone = [&] (float x0, float x1, const char* name, bool rig)
    {
        if (x1 <= x0)
            return;
        x0 += 6.0f;
        x1 -= 6.0f;
        const auto colour = rig ? Colours::accent.withAlpha (0.75f) : Colours::textFaint;
        g.setFont (font (10.5f, true));
        const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name) + 12.0f;
        const float cx = (x0 + x1) * 0.5f;
        g.setColour (colour.withAlpha (rig ? 0.45f : 0.35f));
        g.fillRect (juce::Rectangle<float> (x0, y, juce::jmax (0.0f, cx - tw * 0.5f - x0), 1.0f));
        g.fillRect (juce::Rectangle<float> (cx + tw * 0.5f, y, juce::jmax (0.0f, x1 - cx - tw * 0.5f), 1.0f));
        g.fillRect (juce::Rectangle<float> (x0, y - 4.0f, 1.0f, 5.0f));
        g.fillRect (juce::Rectangle<float> (x1 - 1.0f, y - 4.0f, 1.0f, 5.0f));
        g.setColour (colour);
        g.drawText (name, juce::Rectangle<float> (tw, 12.0f).withCentre ({ cx, y + 0.5f }), juce::Justification::centred, false);
    };
    zone (preL, preR, "PRE", false);
    zone (rigL, rigR, "RIG", true);
    zone (postL, postR, "POST", false);
}

//==============================================================================
void ChainStrip::mouseMove (const juce::MouseEvent& e)
{
    const int h = blockAt (e.position);
    if (h != hover)
    {
        hover = h;
        repaint();
    }
    setMouseCursor (h >= 0 ? (powerParamFor (h) != nullptr && ledRect (current[(size_t) h]).expanded (4.0f).contains (e.position)
                                  ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor)
                           : juce::MouseCursor::NormalCursor);
}

void ChainStrip::mouseExit (const juce::MouseEvent&)
{
    hover = -1;
    repaint();
}

void ChainStrip::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        pressed = -1;
        const int block = blockAt (e.position);
        if (block >= 0 && onBlockRightClick != nullptr)
            onBlockRightClick (block);
        return;
    }
    pressed = blockAt (e.position);
    dragging = false;
    if (pressed < 0)
        return;
    const auto r = current[(size_t) pressed];
    pressedOnLed = powerParamFor (pressed) != nullptr && ledRect (r).expanded (4.0f).contains (e.position);
    grabOffset = e.position - r.getPosition();
    dragPos = e.position;
}

void ChainStrip::mouseDrag (const juce::MouseEvent& e)
{
    if (pressed < 0 || pressedOnLed)
        return;
    if (! dragging && e.getDistanceFromDragStart() < 5)
        return;

    dragging = true;
    dragPos = e.position;

    // lane from the height: up = path A, down = path B, middle = series
    const float h = tileAreaHeight();
    dragLane = e.position.y < h * 0.28f ? Chain::pathA : (e.position.y > h * 0.72f ? Chain::pathB : Chain::series);

    // position: how many of the other tiles lie to the left of the dragged tile's centre
    const float cx = e.position.x - grabOffset.x + current[(size_t) pressed].getWidth() * 0.5f;
    Chain::Layout base = layout;
    int n = 0;
    for (int b : layout.order)
        if (b != pressed)
            base.order[(size_t) n++] = b;
    const auto baseGeo = computeGeometry (base);
    int insert = 0;
    for (int i = 0; i < Chain::numBlocks - 1; ++i)
        if (baseGeo.rects[(size_t) base.order[(size_t) i]].getCentreX() < cx)
            insert = i + 1;
    dragInsert = insert;

    refresh();
    repaint();
}

void ChainStrip::mouseUp (const juce::MouseEvent& e)
{
    if (pressed < 0)
        return;

    if (dragging)
    {
        const auto newLayout = displayLayout();
        current[(size_t) pressed] = geometry.rects[(size_t) pressed].withPosition (dragPos - grabOffset);   // animate from the drop point
        dragging = false;
        if (newLayout != layout && setLayout != nullptr)
        {
            layout = newLayout;
            setLayout (newLayout);
        }
    }
    else if (pressedOnLed && ledRect (current[(size_t) pressed]).expanded (4.0f).contains (e.position))
    {
        if (auto* param = state.getParameter (powerParamFor (pressed)))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost (param->getValue() > 0.5f ? 0.0f : 1.0f);
            param->endChangeGesture();
        }
    }
    else if (onBlockClicked != nullptr && blockAt (e.position) == pressed)
    {
        onBlockClicked (pressed);
    }

    pressed = -1;
    dragInsert = -1;
    refresh();
    repaint();
}

juce::String ChainStrip::getTooltip()
{
    return tooltipFor (hover);
}

std::pair<juce::String, juce::Rectangle<int>> ChainStrip::getHelpAt (juce::Point<int> p)
{
    const int block = blockAt (p.toFloat());
    return { tooltipFor (block), block >= 0 ? current[(size_t) block].toNearestInt() : getLocalBounds() };
}

juce::String ChainStrip::tooltipFor (int block) const
{
    if (block < 0)
        return "The signal chain, left to right. Drag a block sideways to move it, up / down to run it in parallel "
               "(path A / B), back to the middle for series. Click a block to open its controls";

    static const char* what[Chain::numBlocks] {
        "HIVE - harmony: harmonies and pitch-shifting repeats; the VENOM footswitch switches it on while held",
        "SMOKE - fuzz, with three voices",
        "SWARM - modulation: chorus, flanger, phaser, vibe, vibrato or a rotary speaker",
        "WINGS - rhythm: a step pattern plays the level, the pan, a filter or stutter actions",
        "COMB - a 10-band graphic EQ",
        "CARVE - a parametric EQ with low / high cut",
        "CRYPT - reverb: spring, rooms, plate, halls, bloom, reverse, gated, shimmer, or your impulse response",
        "SHIFT - pitch: on = SHIFT A all the time; the SHIFT A / B footswitches engage it while held",
        "AMP - the amp: VELVET, BRIT, STEEL or a NAM capture; with DUAL, a second rig",
        "CAB - the cabinet: four modelled cabinets (drag the mic, set its distance) or two IRs",
        "WASP - overdrive in front of the amp: tightens the lows and pushes the gain, or a NAM pedal capture",
        "HONEY - a sustainer / compressor: sticky, even sustain in front of the amp",
        "HAUNT - delay: digital, tape, analog or reverse; mono, ping-pong or dual; free, tapped or synced" };
    juce::String tip (what[block]);
    tip << ". Click to open; drag sideways to move, up / down for parallel paths";
    if (powerParamFor (block) != nullptr)
        tip << "; LED = on / off; right-click = MIDI learn for on / off";
    return tip;
}

juce::Rectangle<float> ChainStrip::cardInPosition (int n) const
{
    std::vector<juce::Rectangle<float>> full;
    for (const auto& r : current)
        if (! r.isEmpty() && ! isHalf (r, tileAreaHeight()))
            full.push_back (r);
    std::sort (full.begin(), full.end(), [] (const auto& a, const auto& b) { return a.getX() < b.getX(); });
    return n >= 0 && n < (int) full.size() ? full[(size_t) n] : juce::Rectangle<float>();
}
